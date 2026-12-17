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
    bAutoActivate = true;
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
    return bDurableAmmoAuthorityVerified;
}

bool UProximaWeaponComponent::SetDurableAmmoAuthorityVerifiedOnServer(const bool bVerified)
{
    if (!GetOwner() || !GetOwner()->HasAuthority())
    {
        return false;
    }
    bDurableAmmoAuthorityVerified = bVerified;
    return true;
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
        InDefinitionId.IsNone() || InAmmoDefinitionId.IsNone() || InCapacity <= 0 ||
        InitialLoadedAmmo < 0 || InitialLoadedAmmo > InCapacity ||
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
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (!IsValid(Owner) || !Owner->HasAuthority() || !World || !RequestId.IsValid())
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

    const bool bProjectionFenceActive = MagazineProjectionRevision > 0 &&
        (!HasDurableAmmoAuthority() ||
            MagazineProjectionState == EMagazineProjectionState::Prepared ||
            MagazineProjectionState == EMagazineProjectionState::Staged);
    if (bProjectionFenceActive)
    {
        NotifyActionResolved(RequestId, FName(TEXT("MagazineProjectionPending")));
        return;
    }

    auto RecordAndNotify = [this, RequestId, &RequestAim](const FName Result)
    {
        FShotRequestRecord Record;
        Record.AimDirection = RequestAim;
        Record.Result = Result;
        ShotRequests.Add(RequestId, Record);
        NotifyActionResolved(RequestId, Result);
    };

    if (!HasDurableAmmoAuthority())
    {
        const FName Result = State == EProximaWeaponState::Disabled
            ? FName(TEXT("Disabled")) : FName(TEXT("DurableAmmoUnavailable"));
        RecordAndNotify(Result);
        return;
    }

    if (State == EProximaWeaponState::Disabled)
    {
        RecordAndNotify(FName(TEXT("Disabled")));
        return;
    }
    if (State == EProximaWeaponState::Unconfigured)
    {
        RecordAndNotify(FName(TEXT("Unconfigured")));
        return;
    }
    if (State == EProximaWeaponState::Reloading)
    {
        RecordAndNotify(FName(TEXT("Reloading")));
        return;
    }

    const FName EligibilityFailure = GetActionEligibilityFailure();
    if (!EligibilityFailure.IsNone())
    {
        RecordAndNotify(EligibilityFailure);
        return;
    }

    if (LoadedAmmo <= 0)
    {
        RecordAndNotify(FName(TEXT("Empty")));
        return;
    }

    const double Now = World->GetTimeSeconds();
    if (!FMath::IsFinite(Now) || Now < NextFireTime)
    {
        RecordAndNotify(FName(TEXT("NotReady")));
        return;
    }

    FVector AuthoritativeAim = RequestAim;
    if (const APawn* PawnOwner = Cast<APawn>(Owner))
    {
        if (const APlayerController* PlayerController = Cast<APlayerController>(PawnOwner->GetController()))
        {
            const FRotator ControlRot = PlayerController->GetControlRotation();
            if (ControlRot.ContainsNaN())
            {
                RecordAndNotify(FName(TEXT("InvalidAim")));
                return;
            }
            AuthoritativeAim = ControlRot.Vector().GetSafeNormal();
        }
    }
    if (AuthoritativeAim.ContainsNaN() || AuthoritativeAim.IsNearlyZero())
    {
        RecordAndNotify(FName(TEXT("InvalidAim")));
        return;
    }

    FVector ShotOrigin = FVector::ZeroVector;
    if (!ResolveAuthoritativeShotOrigin(ShotOrigin))
    {
        RecordAndNotify(FName(TEXT("ViewUnavailable")));
        return;
    }

    UProximaHitscanComponent* Consumer = HitscanConsumer.Get();
    if (!IsValid(Consumer) ||
        !Consumer->CanResolveWeaponShot(this, RaidInstanceId, WeaponInstanceId, DefinitionId, BallisticPolicy))
    {
        RecordAndNotify(FName(TEXT("BallisticsUnavailable")));
        return;
    }

    --LoadedAmmo;
    ++ServerSequence;
    NextFireTime = Now + static_cast<double>(FireInterval);

    FProximaAcceptedShot Shot;
    Shot.ShotId = FGuid::NewGuid();
    Shot.RequestId = RequestId;
    Shot.RaidInstanceId = RaidInstanceId;
    Shot.Attacker = Owner;
    Shot.WeaponInstanceId = WeaponInstanceId;
    Shot.DefinitionId = DefinitionId;
    Shot.Origin = ShotOrigin;
    Shot.AimDirection = FVector_NetQuantizeNormal(AuthoritativeAim);
    Shot.BallisticPolicy = BallisticPolicy;
    Shot.ServerSequence = ServerSequence;
    Shot.ServerTimeSeconds = Now;

    Owner->ForceNetUpdate();
    RecordAndNotify(FName(TEXT("Accepted")));
    if (IsValid(Consumer))
    {
        Consumer->OnAcceptedShot(Shot);
    }
    OnAcceptedShot.Broadcast(Shot);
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
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (!IsValid(Owner) || !Owner->HasAuthority() || !OperationId.IsValid())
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

    const bool bProjectionFenceActive = MagazineProjectionRevision > 0 &&
        (!HasDurableAmmoAuthority() ||
            MagazineProjectionState == EMagazineProjectionState::Prepared ||
            MagazineProjectionState == EMagazineProjectionState::Staged);
    if (bProjectionFenceActive)
    {
        NotifyActionResolved(OperationId, FName(TEXT("MagazineProjectionPending")));
        return;
    }

    if (!HasDurableAmmoAuthority())
    {
        ReloadResults.Add(OperationId, FName(TEXT("DurableAmmoUnavailable")));
        NotifyActionResolved(OperationId, FName(TEXT("DurableAmmoUnavailable")));
        return;
    }

    if (State == EProximaWeaponState::Disabled)
    {
        ReloadResults.Add(OperationId, FName(TEXT("Disabled")));
        NotifyActionResolved(OperationId, FName(TEXT("Disabled")));
        return;
    }
    if (State != EProximaWeaponState::Ready || !World)
    {
        ReloadResults.Add(OperationId, FName(TEXT("NotReady")));
        NotifyActionResolved(OperationId, FName(TEXT("NotReady")));
        return;
    }

    const FName EligibilityFailure = GetActionEligibilityFailure();
    if (!EligibilityFailure.IsNone())
    {
        ReloadResults.Add(OperationId, EligibilityFailure);
        NotifyActionResolved(OperationId, EligibilityFailure);
        return;
    }

    const int32 Needed = Capacity - LoadedAmmo;
    if (Needed <= 0)
    {
        ReloadResults.Add(OperationId, FName(TEXT("MagazineFull")));
        NotifyActionResolved(OperationId, FName(TEXT("MagazineFull")));
        return;
    }

    UProximaInventoryComponent* Inventory = Owner->FindComponentByClass<UProximaInventoryComponent>();
    int32 Reserved = 0;
    if (!IsValid(Inventory) || !Inventory->ReserveAmmo(AmmoDefinitionId, Needed, OperationId, Reserved) || Reserved <= 0)
    {
        ReloadResults.Add(OperationId, FName(TEXT("NoReserveAmmo")));
        NotifyActionResolved(OperationId, FName(TEXT("NoReserveAmmo")));
        return;
    }

    State = EProximaWeaponState::Reloading;
    ActiveReloadOperationId = OperationId;
    ActiveReloadRequestId = OperationId;
    ReservedAmmo = Reserved;
    ReloadInventory = Inventory;
    ++ServerSequence;
    Owner->ForceNetUpdate();
    World->GetTimerManager().SetTimer(ReloadTimerHandle, this, &UProximaWeaponComponent::CompleteReload, ReloadDuration, false);
    NotifyActionResolved(OperationId, FName(TEXT("ReloadStarted")));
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
    AActor* Owner = GetOwner();
    if (!IsValid(Owner) || !Owner->HasAuthority())
    {
        return;
    }
    if (!OperationId.IsValid() || ActiveReloadOperationId != OperationId)
    {
        NotifyActionResolved(OperationId, FName(TEXT("OperationUnavailable")));
        return;
    }
    if (!HasDurableAmmoAuthority())
    {
        NotifyActionResolved(OperationId, FName(TEXT("ReloadResolutionPending")));
        return;
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    if (UProximaInventoryComponent* Inventory = ReloadInventory.Get())
    {
        Inventory->ReleaseAmmoReservation(OperationId);
    }
    ActiveReloadOperationId.Invalidate();
    ActiveReloadRequestId.Invalidate();
    ReservedAmmo = 0;
    ReloadInventory.Reset();
    if (State == EProximaWeaponState::Reloading)
    {
        State = EProximaWeaponState::Ready;
    }
    ++ServerSequence;
    Owner->ForceNetUpdate();
    ReloadResults.Add(OperationId, FName(TEXT("ReloadCancelled")));
    NotifyActionResolved(OperationId, FName(TEXT("ReloadCancelled")));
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
    if (HasDurableAmmoAuthority() && ActiveReloadOperationId.IsValid())
    {
        const FGuid CancelledOp = ActiveReloadOperationId;
        if (UProximaInventoryComponent* Inventory = ReloadInventory.Get())
        {
            Inventory->ReleaseAmmoReservation(CancelledOp);
        }
        ActiveReloadOperationId.Invalidate();
        ActiveReloadRequestId.Invalidate();
        ReservedAmmo = 0;
        ReloadInventory.Reset();
        ReloadResults.Add(CancelledOp, FName(TEXT("ReloadCancelled")));
    }
    State = EProximaWeaponState::Disabled;
    ++ServerSequence;
    GetOwner()->ForceNetUpdate();
    NotifyActionResolved(FGuid(), Reason.IsNone() ? FName(TEXT("Disabled")) : Reason);
}

void UProximaWeaponComponent::CompleteReload()
{
    AActor* Owner = GetOwner();
    if (!HasDurableAmmoAuthority() || !IsValid(Owner) || !Owner->HasAuthority() ||
        State != EProximaWeaponState::Reloading || !ActiveReloadOperationId.IsValid())
    {
        return;
    }

    const FGuid OperationId = ActiveReloadOperationId;
    UProximaInventoryComponent* Inventory = ReloadInventory.Get();
    const FName EligibilityFailure = GetActionEligibilityFailure();
    if (!EligibilityFailure.IsNone() || !IsValid(Inventory))
    {
        if (IsValid(Inventory))
        {
            Inventory->ReleaseAmmoReservation(OperationId);
        }
        ActiveReloadOperationId.Invalidate();
        ActiveReloadRequestId.Invalidate();
        ReservedAmmo = 0;
        ReloadInventory.Reset();
        State = EProximaWeaponState::Ready;
        ++ServerSequence;
        Owner->ForceNetUpdate();
        ReloadResults.Add(OperationId, FName(TEXT("ReloadCancelled")));
        NotifyActionResolved(OperationId, FName(TEXT("ReloadCancelled")));
        return;
    }

    int32 Committed = 0;
    const bool bCommitted = Inventory->CommitVerifiedAmmoReservationOnServer(OperationId, Committed) && Committed > 0;
    if (!bCommitted)
    {
        Inventory->ReleaseAmmoReservation(OperationId);
    }
    ActiveReloadOperationId.Invalidate();
    ActiveReloadRequestId.Invalidate();
    ReservedAmmo = 0;
    ReloadInventory.Reset();
    if (bCommitted)
    {
        LoadedAmmo = FMath::Clamp(LoadedAmmo + Committed, 0, Capacity);
    }
    State = EProximaWeaponState::Ready;
    ++ServerSequence;
    Owner->ForceNetUpdate();
    const FName Result = bCommitted ? FName(TEXT("ReloadCompleted")) : FName(TEXT("ReloadCancelled"));
    ReloadResults.Add(OperationId, Result);
    NotifyActionResolved(OperationId, Result);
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

