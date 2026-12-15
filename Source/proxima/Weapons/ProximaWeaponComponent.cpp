#include "ProximaWeaponComponent.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Player/ProximaCharacter.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

UProximaWeaponComponent::UProximaWeaponComponent()
{
    SetIsReplicatedByDefault(true);
}

void UProximaWeaponComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    Super::EndPlay(EndPlayReason);
}

bool UProximaWeaponComponent::SetEligibilityValidator(FProximaWeaponEligibilityCheck Validator)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Validator.IsBound() ||
        (bRequiredEligibilityValidatorInstalled && bEligibilityValidatorInstalled))
    {
        return false;
    }
    EligibilityValidator = MoveTemp(Validator);
    bEligibilityValidatorInstalled = true;
    return true;
}

bool UProximaWeaponComponent::InstallRequiredEligibilityValidator(FProximaWeaponEligibilityCheck Validator)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || bRequiredEligibilityValidatorInstalled || !Validator.IsBound())
    {
        return false;
    }
    RequiredEligibilityValidator = MoveTemp(Validator);
    bRequiredEligibilityValidatorInstalled = true;
    return true;
}

bool UProximaWeaponComponent::EnsureEligibilityValidator(FProximaWeaponEligibilityCheck Validator)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Validator.IsBound())
    {
        return false;
    }
    return bEligibilityValidatorInstalled ? EligibilityValidator.IsBound() : SetEligibilityValidator(MoveTemp(Validator));
}

bool UProximaWeaponComponent::MatchesConfiguration(const FGuid& InRaidInstanceId, const FGuid& InWeaponInstanceId) const
{
    return GetOwner() && GetOwner()->HasAuthority() && InRaidInstanceId.IsValid() && InWeaponInstanceId.IsValid() &&
        RaidInstanceId == InRaidInstanceId && WeaponInstanceId == InWeaponInstanceId;
}

bool UProximaWeaponComponent::RegisterHitscanConsumer(UProximaHitscanComponent* Consumer)
{
    if (!IsValid(GetOwner()) || !GetOwner()->HasAuthority() || !IsRegistered() ||
        !IsValid(Consumer) || !Consumer->IsRegistered() || Consumer->GetOwner() != GetOwner() ||
        HitscanConsumer.IsValid())
    {
        return false;
    }
    HitscanConsumer = Consumer;
    return true;
}

void UProximaWeaponComponent::UnregisterHitscanConsumer(const UProximaHitscanComponent* Consumer)
{
    if (HitscanConsumer.Get() == Consumer)
    {
        HitscanConsumer.Reset();
    }
}

bool UProximaWeaponComponent::ResolveAuthoritativeShotOrigin(FVector& OutOrigin) const
{
    const AActor* Owner = GetOwner();
    if (!IsValid(Owner) || !Owner->HasAuthority() || !GetWorld() || GetWorld()->GetNetMode() == NM_Client)
    {
        return false;
    }
    FVector Resolved;
    if (const AProximaCharacter* Character = Cast<AProximaCharacter>(Owner))
    {
        if (!Character->ResolveTrustedViewOrigin(Resolved)) return false;
    }
    else
    {
        Resolved = Owner->GetActorLocation();
    }
    if (Resolved.ContainsNaN()) return false;
    OutOrigin = Resolved;
    return true;
}

bool UProximaWeaponComponent::HasDurableAmmoAuthority() const
{
    // Replace the legacy mutation paths with durable transactions and an effects outbox
    // before ever enabling this gate.
    return false;
}

void UProximaWeaponComponent::InterruptReload()
{
    if (GetOwner() && GetOwner()->HasAuthority() && State == EProximaWeaponState::Reloading && ActiveReloadOperationId.IsValid())
    {
        ServerRequestCancelReload_Implementation(ActiveReloadOperationId);
    }
}

FName UProximaWeaponComponent::GetActionEligibilityFailure() const
{
    const AActor* WeaponOwner = GetOwner();
    if (!IsValid(WeaponOwner) || !WeaponOwner->HasAuthority())
    {
        return FName(TEXT("UnauthorizedOwner"));
    }

    if (const APawn* PawnOwner = Cast<APawn>(WeaponOwner))
    {
        const AController* Controller = PawnOwner->GetController();
        if (!IsValid(Controller) || Controller->GetPawn() != PawnOwner ||
            (Controller->IsA<APlayerController>() && PawnOwner->GetOwner() != Controller) ||
            (!Controller->IsA<APlayerController>() && WeaponOwner->GetNetConnection()))
        {
            return FName(TEXT("UnauthorizedOwner"));
        }
    }
    else if (WeaponOwner->GetNetConnection())
    {
        return FName(TEXT("UnauthorizedOwner"));
    }

    const UProximaHealthComponent* Health = WeaponOwner->FindComponentByClass<UProximaHealthComponent>();
    if (!Health || Health->IsEliminated() || Health->GetHealth() <= 0.0f ||
        !EligibilityValidator.IsBound() || !EligibilityValidator.Execute(WeaponOwner) ||
        (bRequiredEligibilityValidatorInstalled && (!RequiredEligibilityValidator.IsBound() || !RequiredEligibilityValidator.Execute(WeaponOwner))))
    {
        return FName(TEXT("AttackerUnavailable"));
    }
    return NAME_None;
}

bool UProximaWeaponComponent::ConfigureWeapon(const FGuid InRaidInstanceId, const FGuid InWeaponInstanceId, const FName InDefinitionId, const int32 InCapacity, const int32 InitialLoadedAmmo,
    const float InFireInterval, const float InReloadDuration, const FName InAmmoDefinitionId, const EProximaBallisticPolicy InBallisticPolicy)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !HasDurableAmmoAuthority() ||
        State != EProximaWeaponState::Unconfigured || !InRaidInstanceId.IsValid() || !InWeaponInstanceId.IsValid() ||
        InDefinitionId.IsNone() || InAmmoDefinitionId.IsNone() || InCapacity <= 0 || InitialLoadedAmmo != 0 ||
        !FMath::IsFinite(InFireInterval) || InFireInterval <= 0.0f || !FMath::IsFinite(InReloadDuration) || InReloadDuration <= 0.0f ||
        InBallisticPolicy != EProximaBallisticPolicy::ServerTrace)
    {
        return false;
    }

    RaidInstanceId = InRaidInstanceId;
    WeaponInstanceId = InWeaponInstanceId;
    DefinitionId = InDefinitionId;
    Capacity = InCapacity;
    LoadedAmmo = InitialLoadedAmmo;
    FireInterval = InFireInterval;
    ReloadDuration = InReloadDuration;
    AmmoDefinitionId = InAmmoDefinitionId;
    BallisticPolicy = InBallisticPolicy;
    State = EProximaWeaponState::Ready;
    GetOwner()->ForceNetUpdate();
    return true;
}

void UProximaWeaponComponent::RequestFire(const FGuid RequestId, const FVector_NetQuantizeNormal AimDirection)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ServerRequestFire_Implementation(RequestId, AimDirection);
    }
    else
    {
        ServerRequestFire(RequestId, AimDirection);
    }
}

void UProximaWeaponComponent::ServerRequestFire_Implementation(const FGuid RequestId, const FVector_NetQuantizeNormal AimDirection)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || !RequestId.IsValid())
    {
        return;
    }

    const FVector RequestAim = AimDirection.GetSafeNormal();
    if (const FShotRequestRecord* Existing = ShotRequests.Find(RequestId))
    {
        const bool bSamePayload = Existing->AimDirection.Equals(RequestAim, 0.0f);
        NotifyActionResolved(RequestId, bSamePayload ? Existing->Result : FName(TEXT("IdempotencyPayloadMismatch")));
        return;
    }

    if (MagazineProjectionRevision > 0)
    {
        NotifyActionResolved(RequestId, FName(TEXT("MagazineProjectionPending")));
        return;
    }

    // A round cannot be exposed until its durable effect is acknowledged.
    const FName Result = State == EProximaWeaponState::Disabled
        ? FName(TEXT("Disabled")) : FName(TEXT("DurableAmmoUnavailable"));
    FShotRequestRecord Record;
    Record.AimDirection = RequestAim;
    Record.Result = Result;
    ShotRequests.Add(RequestId, Record);
    NotifyActionResolved(RequestId, Result);
}

void UProximaWeaponComponent::RequestReload(const FGuid OperationId)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ServerRequestReload_Implementation(OperationId);
    }
    else
    {
        ServerRequestReload(OperationId);
    }
}

void UProximaWeaponComponent::ServerRequestReload_Implementation(const FGuid OperationId)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !OperationId.IsValid())
    {
        return;
    }

    if (const FName* PriorResult = ReloadResults.Find(OperationId))
    {
        NotifyActionResolved(OperationId, *PriorResult);
        return;
    }

    if (HasUnresolvedReload())
    {
        NotifyActionResolved(OperationId, FName(TEXT("ReloadResolutionPending")));
        return;
    }

    if (MagazineProjectionRevision > 0)
    {
        NotifyActionResolved(OperationId, FName(TEXT("MagazineProjectionPending")));
        return;
    }

    // Reload requires a fenced, atomic inventory/magazine projection and acknowledged handoff.
    ReloadResults.Add(OperationId, FName(TEXT("DurableAmmoUnavailable")));
    NotifyActionResolved(OperationId, FName(TEXT("DurableAmmoUnavailable")));
}

void UProximaWeaponComponent::RequestCancelReload(const FGuid OperationId)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ServerRequestCancelReload_Implementation(OperationId);
    }
    else
    {
        ServerRequestCancelReload(OperationId);
    }
}

void UProximaWeaponComponent::ServerRequestCancelReload_Implementation(const FGuid OperationId)
{
    if (!GetOwner() || !GetOwner()->HasAuthority())
    {
        return;
    }
    if (!OperationId.IsValid() || ActiveReloadOperationId != OperationId)
    {
        NotifyActionResolved(OperationId, FName(TEXT("OperationUnavailable")));
        return;
    }
    NotifyActionResolved(OperationId, FName(TEXT("ReloadResolutionPending")));
}

void UProximaWeaponComponent::DisableWeapon(const FName Reason)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || State == EProximaWeaponState::Disabled)
    {
        return;
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    State = EProximaWeaponState::Disabled;
    ++ServerSequence;
    GetOwner()->ForceNetUpdate();
    NotifyActionResolved(FGuid(), Reason.IsNone() ? FName(TEXT("Disabled")) : Reason);
}

void UProximaWeaponComponent::CompleteReload()
{
    // Unknown durable reload outcomes cannot be committed or released locally.
}

void UProximaWeaponComponent::OnRep_WeaponState()
{
}

void UProximaWeaponComponent::NotifyActionResolved(const FGuid RequestId, const FName Result)
{
    OnActionResolved.Broadcast(RequestId, Result);
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ClientActionResolved(RequestId, Result);
    }
}

void UProximaWeaponComponent::ClientActionResolved_Implementation(const FGuid RequestId, const FName Result)
{
    OnActionResolved.Broadcast(RequestId, Result);
}

void UProximaWeaponComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UProximaWeaponComponent, State, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaWeaponComponent, LoadedAmmo, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaWeaponComponent, ServerSequence, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaWeaponComponent, ActiveReloadOperationId, COND_OwnerOnly);
}

