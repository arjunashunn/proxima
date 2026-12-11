#include "AI/ProximaGuardActor.h"

#include "AI/ProximaGuardDecision.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "Raid/ProximaGameState.h"

namespace
{
    bool IsValidChannel(ECollisionChannel Channel)
    {
        return static_cast<int32>(Channel) >= 0 && Channel < ECC_MAX;
    }
}

bool FProximaGuardActorConfig::IsValid() const
{
    return RaidId.IsValid() && WeaponId.IsValid() && !WeaponDefinition.IsNone() && !AmmoDefinition.IsNone() &&
        ProximaGuardDecision::IsConfigurationValid(Behavior.SightRange, Behavior.AttackRange, Behavior.SenseInterval,
            Behavior.AttackInterval, Behavior.RetryInterval, Behavior.WarningInterval, Behavior.MaxCandidates) &&
        FMath::IsFinite(InitialHealth) && InitialHealth > 0.0f &&
        FMath::IsFinite(MaxAcceptedDamage) && MaxAcceptedDamage > 0.0f &&
        FMath::IsFinite(CollisionRadius) && CollisionRadius > 0.0f &&
        FMath::IsFinite(WeaponFireInterval) && WeaponFireInterval > 0.0f &&
        FMath::IsFinite(ReloadDuration) && ReloadDuration > 0.0f &&
        Capacity > 0 && InitialAmmo > 0 && InitialAmmo <= Capacity &&
        FMath::IsFinite(HitscanRange) && HitscanRange >= Behavior.AttackRange &&
        FMath::IsFinite(HitscanDamage) && HitscanDamage > 0.0f &&
        IsValidChannel(HitscanChannel) && IsValidChannel(IncomingDamageChannel) &&
        MaxShotTransactions >= InitialAmmo && bApprovedTracePolicy && bApprovedNoMitigation &&
        (!bEnablePatrol || Patrol.IsValid());
}

AProximaGuardActor::AProximaGuardActor()
{
    bReplicates = true;
    SetReplicateMovement(false);
    Collision = CreateDefaultSubobject<USphereComponent>(TEXT("GuardCollision"));
    SetRootComponent(Collision);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
    Guard = CreateDefaultSubobject<UProximaGuardComponent>(TEXT("GuardBehavior"));
    Guard->SetAutoActivate(false);
    Health = CreateDefaultSubobject<UProximaGuardHealthComponent>(TEXT("GuardHealth"));
    Weapon = CreateDefaultSubobject<UProximaWeaponComponent>(TEXT("GuardWeapon"));
    Hitscan = CreateDefaultSubobject<UProximaHitscanComponent>(TEXT("GuardHitscan"));
    Patrol = CreateDefaultSubobject<UProximaGuardPatrolComponent>(TEXT("GuardPatrol"));
}

void AProximaGuardActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    Health->OnEliminated.AddUniqueDynamic(this, &AProximaGuardActor::HandleEliminated);
}

bool AProximaGuardActor::ConfigureGuard(const FProximaGuardActorConfig& Config, FProximaGuardActorPolicies Policies)
{
    UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid CurrentRaidId;
    if (!HasAuthority() || GetOwner() || !World || World->GetNetMode() == NM_Client || bConfigurationAttempted ||
        !Config.IsValid() || !Policies.IsBound() || !Raid || !Raid->RaidInstanceId.TryToGuid(CurrentRaidId) ||
        CurrentRaidId != Config.RaidId || !IsValid(Guard) || !Guard->IsRegistered() || Guard->IsActive() ||
        !IsValid(Health) || !Health->IsRegistered() || !IsValid(Weapon) || !Weapon->IsRegistered() ||
        !IsValid(Hitscan) || !Hitscan->IsRegistered() || !IsValid(Collision) || !Collision->IsRegistered() ||
        (Config.bEnablePatrol && (!IsValid(Patrol) || !Patrol->IsRegistered() || Patrol->IsActive())))
    {
        return false;
    }

    bConfigurationAttempted = true;
    RaidId = Config.RaidId;
    BoundPolicies = MoveTemp(Policies);
    Guard->SetParticipantValidator(FProximaGuardParticipantCheck::CreateUObject(this, &AProximaGuardActor::IsParticipantEligible));
    Weapon->SetEligibilityValidator(FProximaWeaponEligibilityCheck::CreateUObject(this, &AProximaGuardActor::IsWeaponEligible));
    const bool bInstalled = Guard->ConfigureBehavior(Config.Behavior) &&
        Health->InitializeGuardHealth(Config.InitialHealth, Config.MaxAcceptedDamage) &&
        Hitscan->ConfigureHitscan(Weapon, Config.RaidId, Config.WeaponId, Config.WeaponDefinition,
            Config.HitscanRange, Config.HitscanDamage, Config.HitscanChannel, Config.MaxShotTransactions,
            Config.bApprovedTracePolicy, Config.bApprovedNoMitigation,
            FProximaHitscanShotValidator::CreateUObject(this, &AProximaGuardActor::IsShotEligible),
            FProximaHitscanTargetValidator::CreateUObject(this, &AProximaGuardActor::IsTargetEligible)) &&
        Weapon->ConfigureWeapon(Config.RaidId, Config.WeaponId, Config.WeaponDefinition, Config.Capacity,
            Config.InitialAmmo, Config.WeaponFireInterval, Config.ReloadDuration, Config.AmmoDefinition,
            EProximaBallisticPolicy::ServerTrace) &&
        (!Config.bEnablePatrol || Patrol->ConfigurePatrol(Config.Patrol, Guard,
            FProximaGuardPatrolEligibility::CreateUObject(this, &AProximaGuardActor::CanAct)));
    if (!bInstalled || !IsValid(this) || IsActorBeingDestroyed() || Health->IsEliminated() || Health->GetHealth() <= 0.0f)
    {
        DisableGuard();
        return false;
    }

    Collision->SetSphereRadius(Config.CollisionRadius);
    Collision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Collision->SetCollisionResponseToChannel(Config.IncomingDamageChannel, ECR_Block);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    bConfigured = true;
    SetReplicateMovement(Config.bEnablePatrol);
    Guard->Activate(true);
    if (Config.bEnablePatrol)
    {
        Patrol->Activate(true);
    }
    return true;
}

bool AProximaGuardActor::HasActiveRaid() const
{
    const UWorld* World = GetWorld();
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid CurrentRaidId;
    return HasAuthority() && !GetOwner() && World && World->GetNetMode() != NM_Client &&
        Raid && Raid->RaidPhase == EProximaRaidPhase::Active &&
        Raid->RaidInstanceId.TryToGuid(CurrentRaidId) && CurrentRaidId == RaidId;
}

bool AProximaGuardActor::CanAct() const
{
    return bConfigured && HasActiveRaid() && IsValid(Health) && !Health->IsEliminated() &&
        Health->GetHealth() > 0.0f && BoundPolicies.Participant.IsBound() && BoundPolicies.Participant.Execute(this);
}

bool AProximaGuardActor::IsParticipantEligible(const AActor* Actor) const
{
    return CanAct() && IsValid(Actor) && (Actor == this || BoundPolicies.Participant.Execute(Actor));
}

bool AProximaGuardActor::IsWeaponEligible(const AActor* Actor) const
{
    return Actor == this && CanAct() && BoundPolicies.WeaponEligibility.IsBound() &&
        BoundPolicies.WeaponEligibility.Execute(Actor);
}

bool AProximaGuardActor::IsShotEligible(const FProximaAcceptedShot& Shot) const
{
    return Shot.Attacker == this && CanAct() && BoundPolicies.Shot.IsBound() && BoundPolicies.Shot.Execute(Shot);
}

bool AProximaGuardActor::IsTargetEligible(const FProximaAcceptedShot& Shot, const AActor* Target) const
{
    return Shot.Attacker == this && IsParticipantEligible(Target) && Target != this &&
        BoundPolicies.Target.IsBound() && BoundPolicies.Target.Execute(Shot, Target);
}

void AProximaGuardActor::HandleEliminated(AActor* DamageSource)
{
    if (HasAuthority())
    {
        DisableGuard();
    }
}

void AProximaGuardActor::DisableGuard()
{
    bConfigured = false;
    if (IsValid(Guard))
    {
        Guard->Deactivate();
    }
    if (IsValid(Patrol))
    {
        Patrol->Deactivate();
    }
    if (IsValid(Weapon))
    {
        Weapon->DisableWeapon(TEXT("GuardUnavailable"));
    }
    if (IsValid(Collision))
    {
        Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
}

void AProximaGuardActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (HasAuthority())
    {
        DisableGuard();
    }
    Super::EndPlay(EndPlayReason);
}
