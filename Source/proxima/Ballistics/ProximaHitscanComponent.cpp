#include "Ballistics/ProximaHitscanComponent.h"

#include "Combat/ProximaHealthComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

UProximaHitscanComponent::UProximaHitscanComponent()
{
    SetAutoActivate(true);
}

bool UProximaHitscanComponent::ConfigureHitscan(UProximaWeaponComponent* InWeapon, const FGuid InRaidId,
    const FGuid InWeaponId, const FName InDefinitionId, const float InRange, const float InDamage,
    const ECollisionChannel InChannel, const int32 InMaxTransactions, const bool bApprovedTracePolicy,
    const bool bApprovedNoMitigation, FProximaHitscanShotValidator InShotValidator,
    FProximaHitscanTargetValidator InTargetValidator)
{
    const UWorld* World = GetWorld();
    if (bConfigured || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() || !World ||
        World->GetNetMode() == NM_Client || !IsRegistered() || !IsValid(InWeapon) || !InWeapon->IsRegistered() ||
        InWeapon->GetOwner() != GetOwner() ||
        !InRaidId.IsValid() || !InWeaponId.IsValid() || InDefinitionId.IsNone() ||
        !FMath::IsFinite(InRange) || InRange <= 0.0f || !FMath::IsFinite(InDamage) || InDamage <= 0.0f ||
        static_cast<int32>(InChannel) < 0 || InChannel >= ECC_MAX || InMaxTransactions <= 0 ||
        !bApprovedTracePolicy || !bApprovedNoMitigation || !InShotValidator.IsBound() || !InTargetValidator.IsBound())
    {
        return false;
    }

    if (!InWeapon->RegisterHitscanConsumer(this))
    {
        return false;
    }
    Weapon = InWeapon;
    RaidId = InRaidId;
    WeaponId = InWeaponId;
    DefinitionId = InDefinitionId;
    Range = InRange;
    Damage = InDamage;
    Channel = InChannel;
    MaxTransactions = InMaxTransactions;
    ShotValidator = MoveTemp(InShotValidator);
    TargetValidator = MoveTemp(InTargetValidator);
    bConfigured = true;
    return true;
}

bool UProximaHitscanComponent::CanResolveWeaponShot(const UProximaWeaponComponent* ExpectedWeapon,
    const FGuid& ExpectedRaidId, const FGuid& ExpectedWeaponId, const FName ExpectedDefinitionId,
    const EProximaBallisticPolicy ExpectedPolicy) const
{
    const UWorld* World = GetWorld();
    return bConfigured && IsRegistered() && IsActive() && IsValid(GetOwner()) && GetOwner()->HasAuthority() &&
        World && World->GetNetMode() != NM_Client && IsValid(ExpectedWeapon) && ExpectedWeapon->IsRegistered() &&
        ExpectedWeapon->HasDurableAmmoAuthority() &&
        Weapon.Get() == ExpectedWeapon && ExpectedWeapon->GetOwner() == GetOwner() &&
        ExpectedRaidId.IsValid() && RaidId == ExpectedRaidId &&
        ExpectedWeaponId.IsValid() && WeaponId == ExpectedWeaponId &&
        !ExpectedDefinitionId.IsNone() && DefinitionId == ExpectedDefinitionId &&
        ExpectedPolicy == EProximaBallisticPolicy::ServerTrace &&
        FMath::IsFinite(Range) && Range > 0.0f && FMath::IsFinite(Damage) && Damage > 0.0f &&
        static_cast<int32>(Channel) >= 0 && Channel < ECC_MAX &&
        MaxTransactions > 0 && ProcessedShots.Num() < MaxTransactions &&
        ShotValidator.IsBound() && TargetValidator.IsBound();
}

void UProximaHitscanComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UProximaWeaponComponent* BoundWeapon = Weapon.Get())
    {
        BoundWeapon->UnregisterHitscanConsumer(this);
    }
    bConfigured = false;
    Super::EndPlay(EndPlayReason);
}

void UProximaHitscanComponent::OnAcceptedShot(const FProximaAcceptedShot& Shot)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    UProximaWeaponComponent* BoundWeapon = Weapon.Get();
    if (!bConfigured || !IsValid(Owner) || !Owner->HasAuthority() || !World || World->GetNetMode() == NM_Client ||
        !IsValid(BoundWeapon) || BoundWeapon->GetOwner() != Owner)
    {
        return;
    }
    if (!BoundWeapon->HasDurableAmmoAuthority())
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Rejected);
        return;
    }

    if (Shot.ShotId.IsValid() && ProcessedShots.Contains(Shot.ShotId))
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Duplicate);
        return;
    }
    if (!Shot.ShotId.IsValid() || ProcessedShots.Num() >= MaxTransactions)
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Rejected);
        return;
    }

    // Reserve before executing any external validator or health delegate, including on rejection.
    ProcessedShots.Add(Shot.ShotId);
    FVector CurrentOrigin;
    if (!Shot.RequestId.IsValid() || Shot.RaidInstanceId != RaidId || Shot.WeaponInstanceId != WeaponId ||
        Shot.DefinitionId != DefinitionId || Shot.Attacker != Owner ||
        Shot.BallisticPolicy != EProximaBallisticPolicy::ServerTrace || Shot.ServerSequence <= LastSequence ||
        !FMath::IsFinite(Shot.ServerTimeSeconds) || Shot.ServerTimeSeconds < 0.0 ||
        Shot.ServerTimeSeconds > World->GetTimeSeconds() ||
        Shot.Origin.ContainsNaN() || !BoundWeapon->ResolveAuthoritativeShotOrigin(CurrentOrigin) ||
        !Shot.Origin.Equals(CurrentOrigin, 0.0) ||
        Shot.AimDirection.ContainsNaN() || !Shot.AimDirection.IsUnit() ||
        !ShotValidator.IsBound() || !TargetValidator.IsBound())
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Rejected);
        return;
    }
    LastSequence = Shot.ServerSequence;

    const UProximaHealthComponent* AttackerHealth = Owner->FindComponentByClass<UProximaHealthComponent>();
    const FVector End = Shot.Origin + FVector(Shot.AimDirection) * Range;
    if (!IsValid(AttackerHealth) || AttackerHealth->IsEliminated() || AttackerHealth->GetHealth() <= 0.0f ||
        End.ContainsNaN() || !ShotValidator.Execute(Shot) || !IsValid(this) || !bConfigured ||
        !IsValid(Owner) || !IsValid(BoundWeapon) || BoundWeapon->GetOwner() != Owner ||
        !BoundWeapon->ResolveAuthoritativeShotOrigin(CurrentOrigin) || !Shot.Origin.Equals(CurrentOrigin, 0.0) ||
        !TargetValidator.IsBound() || !IsValid(AttackerHealth) ||
        AttackerHealth->IsEliminated() || AttackerHealth->GetHealth() <= 0.0f)
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Rejected);
        return;
    }

    FHitResult Hit;
    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaHitscan), false, Owner);
    if (!World->LineTraceSingleByChannel(Hit, Shot.Origin, End, Channel, QueryParams))
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Miss);
        return;
    }

    AActor* Target = Hit.GetActor();
    UProximaHealthComponent* TargetHealth = IsValid(Target) ? Target->FindComponentByClass<UProximaHealthComponent>() : nullptr;
    if (!IsValid(Target) || Target == Owner || !IsValid(TargetHealth) ||
        TargetHealth->IsEliminated() || TargetHealth->GetHealth() <= 0.0f)
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Blocked);
        return;
    }
    const FTransform TargetTransform = Target->GetActorTransform();
    if (!TargetValidator.Execute(Shot, Target) || !IsValid(this) || !bConfigured ||
        !IsValid(Owner) || !IsValid(BoundWeapon) || BoundWeapon->GetOwner() != Owner || !IsValid(Target) ||
        !BoundWeapon->ResolveAuthoritativeShotOrigin(CurrentOrigin) || !Shot.Origin.Equals(CurrentOrigin, 0.0) ||
        !TargetTransform.Equals(Target->GetActorTransform()) ||
        !IsValid(AttackerHealth) || AttackerHealth->IsEliminated() || AttackerHealth->GetHealth() <= 0.0f ||
        !IsValid(TargetHealth) || TargetHealth->GetOwner() != Target ||
        TargetHealth->IsEliminated() || TargetHealth->GetHealth() <= 0.0f)
    {
        OnHitscanResolved.Broadcast(Shot.ShotId, EProximaHitscanResult::Rejected);
        return;
    }

    FProximaDamageContext DamageContext;
    DamageContext.WeaponInstanceId = Shot.WeaponInstanceId;
    DamageContext.WeaponDefinitionId = Shot.DefinitionId;
    DamageContext.FinalDamageSource = TEXT("BallisticHitscan");
    const bool bApplied = TargetHealth->ApplyDamageTransaction(Shot.ShotId, Owner, Damage, DamageContext);
    OnHitscanResolved.Broadcast(Shot.ShotId, bApplied ? EProximaHitscanResult::DamageApplied : EProximaHitscanResult::DamageRejected);
}
