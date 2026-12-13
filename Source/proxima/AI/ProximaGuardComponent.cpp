#include "AI/ProximaGuardComponent.h"

#include "AI/ProximaGuardDecision.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaGameState.h"
#include "Weapons/ProximaWeaponComponent.h"

namespace
{
    struct FCandidate
    {
        TWeakObjectPtr<APawn> Pawn;
        int32 PlayerId;
        FString Path;
    };

    bool IsLiving(const AActor* Actor)
    {
        const UProximaHealthComponent* Health = IsValid(Actor) ? Actor->FindComponentByClass<UProximaHealthComponent>() : nullptr;
        return Health && !Health->IsEliminated() && Health->GetHealth() > 0.0f;
    }
}

UProximaGuardComponent::UProximaGuardComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetIsReplicatedByDefault(false);
}

void UProximaGuardComponent::SetParticipantValidator(FProximaGuardParticipantCheck Validator)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ParticipantValidator = MoveTemp(Validator);
    }
}

bool UProximaGuardComponent::ConfigureBehavior(const FProximaGuardBehaviorConfig& Config)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || IsActive() ||
        !ProximaGuardDecision::IsConfigurationValid(Config.SightRange, Config.AttackRange, Config.SenseInterval,
            Config.AttackInterval, Config.RetryInterval, Config.WarningInterval, Config.MaxCandidates))
    {
        return false;
    }
    SightRange = Config.SightRange;
    AttackRange = Config.AttackRange;
    SenseInterval = Config.SenseInterval;
    AttackInterval = Config.AttackInterval;
    RetryInterval = Config.RetryInterval;
    WarningInterval = Config.WarningInterval;
    MaxCandidates = Config.MaxCandidates;
    return true;
}

void UProximaGuardComponent::Deactivate()
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ClearObservedTarget();
        if (State != EProximaGuardState::Terminal)
        {
            State = EProximaGuardState::Inactive;
        }
        UnbindWeapon();
    }
    Super::Deactivate();
}

void UProximaGuardComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ClearObservedTarget();
    }
    UnbindWeapon();
    ParticipantValidator.Unbind();
    Super::EndPlay(EndPlayReason);
}

void UProximaGuardComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (!IsValid(Owner) || !Owner->HasAuthority() || !World)
    {
        return;
    }

    const UProximaHealthComponent* Health = Owner->FindComponentByClass<UProximaHealthComponent>();
    if (State == EProximaGuardState::Terminal || (Health && Health->IsEliminated()))
    {
        State = EProximaGuardState::Terminal;
        ClearObservedTarget();
        UnbindWeapon();
        return;
    }

    const AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
    if (!ProximaGuardDecision::IsConfigurationValid(SightRange, AttackRange, SenseInterval, AttackInterval, RetryInterval, WarningInterval, MaxCandidates) ||
        !Raid || !Raid->RaidInstanceId.IsValid() || Raid->RaidPhase != EProximaRaidPhase::Active ||
        !IsLiving(Owner) || !ParticipantValidator.IsBound() || !ParticipantValidator.Execute(Owner))
    {
        State = EProximaGuardState::Inactive;
        ClearObservedTarget();
        UnbindWeapon();
        return;
    }

    const double Now = World->GetTimeSeconds();
    if (ObservedTarget.IsValid() || ObservedWarning.IsValid())
    {
        APawn* Target = Cast<APawn>(ObservedTarget.Get());
        const APlayerController* Controller = IsValid(Target) ? Cast<APlayerController>(Target->GetController()) : nullptr;
        const UProximaThreatWarningComponent* Warning = ObservedWarning.Get();
        if (!IsLiving(Target) || !IsValid(Controller) || Controller->GetPawn() != Target ||
            Target->GetOwner() != Controller || !Target->GetIsReplicated() ||
            !IsValid(Warning) || Warning->GetOwner() != Target || !Warning->IsRegistered() ||
            !Warning->IsActive() || !Warning->GetIsReplicated() || !Warning->HasThreatSource(this) ||
            !IsValid(Controller->GetPlayerState<APlayerState>()) || !ParticipantValidator.Execute(Target) ||
            !ProximaGuardDecision::IsWithinRange(Owner->GetActorLocation(), Target->GetActorLocation(), SightRange))
        {
            ClearObservedTarget();
            State = EProximaGuardState::Idle;
            NextSenseTime = Now;
            return;
        }
    }
    if (State == EProximaGuardState::Inactive)
    {
        State = EProximaGuardState::Idle;
        NextSenseTime = Now;
    }
    if (Now >= NextSenseTime)
    {
        NextSenseTime = Now + SenseInterval;
        SenseAndAct(Now);
    }
}

void UProximaGuardComponent::SenseAndAct(double Now)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    TArray<FCandidate> Candidates;
    Candidates.Reserve(MaxCandidates);
    const FVector Origin = Owner->GetActorLocation();
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* Controller = It->Get();
        APawn* Pawn = IsValid(Controller) ? Controller->GetPawn() : nullptr;
        const APlayerState* PlayerState = IsValid(Controller) ? Controller->GetPlayerState<APlayerState>() : nullptr;
        const UProximaThreatWarningComponent* Warning = IsValid(Pawn) ? Pawn->FindComponentByClass<UProximaThreatWarningComponent>() : nullptr;
        if (!IsValid(Pawn) || Pawn == Owner || !IsValid(PlayerState) || !IsLiving(Pawn) ||
            Pawn->GetOwner() != Controller || !Pawn->GetIsReplicated() || !IsValid(Warning) ||
            !Warning->IsRegistered() || !Warning->IsActive() || !Warning->GetIsReplicated() ||
            !ParticipantValidator.Execute(Pawn) ||
            !ProximaGuardDecision::IsWithinRange(Origin, Pawn->GetActorLocation(), SightRange))
        {
            continue;
        }

        FCandidate Candidate{Pawn, PlayerState->GetPlayerId(), Pawn->GetPathName()};
        int32 Index = 0;
        while (Index < Candidates.Num() && ProximaGuardDecision::ComesBefore(
            Candidates[Index].PlayerId, Candidates[Index].Path, Candidate.PlayerId, Candidate.Path))
        {
            ++Index;
        }
        if (Index < MaxCandidates)
        {
            Candidates.Insert(MoveTemp(Candidate), Index);
            if (Candidates.Num() > MaxCandidates)
            {
                Candidates.Pop();
            }
        }
    }

    APawn* VisibleTarget = nullptr;
    for (const FCandidate& Candidate : Candidates)
    {
        APawn* Pawn = Candidate.Pawn.Get();
        if (!IsLiving(Pawn) || !ParticipantValidator.Execute(Pawn))
        {
            continue;
        }
        FHitResult Hit;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaGuardSight), false, Owner);
        const bool bBlocked = World->LineTraceSingleByChannel(Hit, Origin, Pawn->GetActorLocation(), ECC_Visibility, Params);
        if (!bBlocked || Hit.GetActor() == Pawn)
        {
            VisibleTarget = Pawn;
            break;
        }
    }

    if (!VisibleTarget)
    {
        ClearObservedTarget();
        State = EProximaGuardState::Idle;
        return;
    }
    if (ObservedTarget.Get() != VisibleTarget)
    {
        ClearObservedTarget();
        UProximaThreatWarningComponent* Warning = IsValid(VisibleTarget)
            ? VisibleTarget->FindComponentByClass<UProximaThreatWarningComponent>() : nullptr;
        if (!IsValid(Warning))
        {
            State = EProximaGuardState::Idle;
            return;
        }
        ObservedTarget = VisibleTarget;
        ObservedWarning = Warning;
        WarningUntil = Now + WarningInterval;
        State = Now < RecoverUntil ? EProximaGuardState::Recover : EProximaGuardState::Engage;
        if (!Warning->AddThreatSource(this))
        {
            ClearObservedTarget();
        }
        return;
    }
    if (Now < RecoverUntil)
    {
        State = EProximaGuardState::Recover;
        return;
    }
    State = EProximaGuardState::Engage;
    if (!ProximaGuardDecision::CanRequestAttack(Now, WarningUntil, NextAttemptTime,
        Origin, VisibleTarget->GetActorLocation(), AttackRange))
    {
        return;
    }

    UProximaWeaponComponent* Weapon = Owner->FindComponentByClass<UProximaWeaponComponent>();
    const FVector Aim = (VisibleTarget->GetActorLocation() - Origin).GetSafeNormal();
    if (!IsValid(Weapon) || Aim.IsNearlyZero())
    {
        State = EProximaGuardState::Recover;
        RecoverUntil = Now + RetryInterval;
        return;
    }
    if (BoundWeapon.Get() != Weapon)
    {
        UnbindWeapon();
        BoundWeapon = Weapon;
        Weapon->OnActionResolved.AddDynamic(this, &UProximaGuardComponent::OnWeaponActionResolved);
    }

    PendingRequestId = FGuid::NewGuid();
    NextAttemptTime = Now + AttackInterval;
    Weapon->RequestFire(PendingRequestId, FVector_NetQuantizeNormal(Aim));
}

void UProximaGuardComponent::OnWeaponActionResolved(FGuid RequestId, FName Result)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() ||
        !ProximaGuardDecision::IsCurrentActionResolution(PendingRequestId, RequestId))
    {
        return;
    }
    PendingRequestId.Invalidate();
    if (Result != FName(TEXT("Accepted")))
    {
        State = EProximaGuardState::Recover;
        if (const UWorld* World = GetWorld())
        {
            RecoverUntil = World->GetTimeSeconds() + RetryInterval;
        }
    }
}

void UProximaGuardComponent::UnbindWeapon()
{
    if (UProximaWeaponComponent* Weapon = BoundWeapon.Get())
    {
        Weapon->OnActionResolved.RemoveDynamic(this, &UProximaGuardComponent::OnWeaponActionResolved);
    }
    BoundWeapon.Reset();
    PendingRequestId.Invalidate();
}

void UProximaGuardComponent::ClearObservedTarget()
{
    UProximaThreatWarningComponent* Warning = ObservedWarning.Get();
    ObservedWarning.Reset();
    ObservedTarget.Reset();
    PendingRequestId.Invalidate();
    if (IsValid(Warning))
    {
        Warning->RemoveThreatSource(this);
    }
}
