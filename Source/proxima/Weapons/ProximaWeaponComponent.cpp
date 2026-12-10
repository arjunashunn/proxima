#include "ProximaWeaponComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"

UProximaWeaponComponent::UProximaWeaponComponent()
{
    SetIsReplicatedByDefault(true);
}

void UProximaWeaponComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GetOwner() && GetOwner()->HasAuthority() && State == EProximaWeaponState::Reloading && ReloadInventory.IsValid())
    {
        ReloadInventory->ReleaseAmmoReservation(ActiveReloadOperationId);
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    Super::EndPlay(EndPlayReason);
}

void UProximaWeaponComponent::SetEligibilityValidator(FProximaWeaponEligibilityCheck Validator)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        EligibilityValidator = MoveTemp(Validator);
    }
}

bool UProximaWeaponComponent::ConfigureWeapon(const FGuid InRaidInstanceId, const FGuid InWeaponInstanceId, const FName InDefinitionId, const int32 InCapacity, const int32 InitialLoadedAmmo,
    const float InFireInterval, const float InReloadDuration, const FName InAmmoDefinitionId, const EProximaBallisticPolicy InBallisticPolicy)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || State != EProximaWeaponState::Unconfigured || !InRaidInstanceId.IsValid() || !InWeaponInstanceId.IsValid() ||
        InDefinitionId.IsNone() || InAmmoDefinitionId.IsNone() || InCapacity <= 0 || InitialLoadedAmmo < 0 || InitialLoadedAmmo > InCapacity ||
        !FMath::IsFinite(InFireInterval) || InFireInterval <= 0.0f || !FMath::IsFinite(InReloadDuration) || InReloadDuration <= 0.0f ||
        (InBallisticPolicy != EProximaBallisticPolicy::ServerTrace && InBallisticPolicy != EProximaBallisticPolicy::ServerProjectile))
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

    const FVector Aim = AimDirection.GetSafeNormal();
    if (const FShotRequestRecord* Existing = ShotRequests.Find(RequestId))
    {
        const bool bSamePayload = Existing->AimDirection.Equals(Aim, 0.0f);
        NotifyActionResolved(RequestId, bSamePayload ? Existing->Result : FName(TEXT("IdempotencyPayloadMismatch")));
        return;
    }

    FName Result = NAME_None;
    FProximaAcceptedShot AcceptedShot;
    bool bHasAcceptedShot = false;
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    if (State == EProximaWeaponState::Unconfigured)
    {
        Result = FName(TEXT("Unconfigured"));
    }
    else if (State == EProximaWeaponState::Disabled)
    {
        Result = FName(TEXT("Disabled"));
    }
    else if (State == EProximaWeaponState::Reloading)
    {
        Result = FName(TEXT("Reloading"));
    }
    else if (AimDirection.ContainsNaN() || !FMath::IsFinite(Aim.X) || !FMath::IsFinite(Aim.Y) || !FMath::IsFinite(Aim.Z) || Aim.IsNearlyZero())
    {
        Result = FName(TEXT("InvalidAim"));
    }
    else if (BallisticPolicy == EProximaBallisticPolicy::Unconfigured)
    {
        Result = FName(TEXT("BallisticPolicyUnavailable"));
    }
    else if (!OnAcceptedShot.IsBound())
    {
        Result = FName(TEXT("BallisticsUnavailable"));
    }
    else if (LoadedAmmo <= 0)
    {
        Result = FName(TEXT("Empty"));
    }
    else if (Now < NextFireTime)
    {
        Result = FName(TEXT("Cadence"));
    }
    else
    {
        AActor* WeaponOwner = GetOwner();
        const UProximaHealthComponent* HealthComponent = WeaponOwner->FindComponentByClass<UProximaHealthComponent>();
        if (!HealthComponent || HealthComponent->IsEliminated() || HealthComponent->GetHealth() <= 0.0f ||
            !EligibilityValidator.IsBound() || !EligibilityValidator.Execute(WeaponOwner))
        {
            Result = FName(TEXT("AttackerUnavailable"));
        }
        else if (const APawn* PawnOwner = Cast<APawn>(WeaponOwner))
        {
            if (PawnOwner->GetController() && PawnOwner->GetController()->GetPawn() != PawnOwner)
            {
                Result = FName(TEXT("UnauthorizedOwner"));
            }
        }

        if (Result.IsNone())
        {
            --LoadedAmmo;
            NextFireTime = Now + FireInterval;
            ++ServerSequence;

            AcceptedShot.ShotId = FGuid::NewGuid();
            AcceptedShot.RequestId = RequestId;
            AcceptedShot.RaidInstanceId = RaidInstanceId;
            AcceptedShot.Attacker = WeaponOwner;
            AcceptedShot.WeaponInstanceId = WeaponInstanceId;
            AcceptedShot.DefinitionId = DefinitionId;
            AcceptedShot.Origin = WeaponOwner->GetActorLocation();
            AcceptedShot.AimDirection = Aim;
            AcceptedShot.BallisticPolicy = BallisticPolicy;
            AcceptedShot.ServerSequence = ServerSequence;
            AcceptedShot.ServerTimeSeconds = Now;
            bHasAcceptedShot = true;
            Result = FName(TEXT("Accepted"));
            GetOwner()->ForceNetUpdate();
        }
    }

    FShotRequestRecord Record;
    Record.AimDirection = Aim;
    Record.Result = Result;
    ShotRequests.Add(RequestId, Record);
    if (bHasAcceptedShot)
    {
        OnAcceptedShot.Broadcast(AcceptedShot);
    }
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

    ReloadInventory = GetOwner()->FindComponentByClass<UProximaInventoryComponent>();
    if (State != EProximaWeaponState::Ready || !GetWorld() || !ReloadInventory.IsValid() || LoadedAmmo >= Capacity || ActiveReloadOperationId.IsValid())
    {
        ReloadResults.Add(OperationId, FName(TEXT("ReloadUnavailable")));
        NotifyActionResolved(OperationId, FName(TEXT("ReloadUnavailable")));
        return;
    }

    const FGuid ServerReloadOperationId = FGuid::NewGuid();
    int32 Quantity = 0;
    if (!ReloadInventory->ReserveAmmo(AmmoDefinitionId, Capacity - LoadedAmmo, ServerReloadOperationId, Quantity))
    {
        ReloadResults.Add(OperationId, FName(TEXT("NoReserve")));
        NotifyActionResolved(OperationId, FName(TEXT("NoReserve")));
        return;
    }

    ReservedAmmo = Quantity;
    ActiveReloadOperationId = ServerReloadOperationId;
    ActiveReloadRequestId = OperationId;
    ReloadRequestByOperation.Add(ServerReloadOperationId, OperationId);
    State = EProximaWeaponState::Reloading;
    ++ServerSequence;
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimer(ReloadTimerHandle, this, &UProximaWeaponComponent::CompleteReload, ReloadDuration, false);
    }
    GetOwner()->ForceNetUpdate();
    ReloadResults.Add(OperationId, FName(TEXT("ReloadStarted")));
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
    if (!GetOwner() || !GetOwner()->HasAuthority())
    {
        return;
    }
    if (const FName* PriorResult = CancelReloadResults.Find(OperationId))
    {
        NotifyActionResolved(OperationId, *PriorResult);
        return;
    }
    if (State != EProximaWeaponState::Reloading || ActiveReloadOperationId != OperationId)
    {
        NotifyActionResolved(OperationId, FName(TEXT("OperationUnavailable")));
        return;
    }

    if (ReloadInventory.IsValid())
    {
        ReloadInventory->ReleaseAmmoReservation(OperationId);
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    ActiveReloadOperationId.Invalidate();
    ActiveReloadRequestId.Invalidate();
    ReservedAmmo = 0;
    State = EProximaWeaponState::Ready;
    ++ServerSequence;
    if (const FGuid* RequestId = ReloadRequestByOperation.Find(OperationId))
    {
        ReloadResults.Add(*RequestId, FName(TEXT("ReloadCancelled")));
    }
    GetOwner()->ForceNetUpdate();
    CancelReloadResults.Add(OperationId, FName(TEXT("ReloadCancelled")));
    NotifyActionResolved(OperationId, FName(TEXT("ReloadCancelled")));
}

void UProximaWeaponComponent::DisableWeapon(const FName Reason)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || State == EProximaWeaponState::Disabled)
    {
        return;
    }

    if (State == EProximaWeaponState::Reloading && ReloadInventory.IsValid())
    {
        ReloadInventory->ReleaseAmmoReservation(ActiveReloadOperationId);
        if (const FGuid* RequestId = ReloadRequestByOperation.Find(ActiveReloadOperationId))
        {
            ReloadResults.Add(*RequestId, FName(TEXT("Disabled")));
        }
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }
    ActiveReloadOperationId.Invalidate();
    ActiveReloadRequestId.Invalidate();
    ReservedAmmo = 0;
    State = EProximaWeaponState::Disabled;
    ++ServerSequence;
    GetOwner()->ForceNetUpdate();
    NotifyActionResolved(FGuid(), Reason.IsNone() ? FName(TEXT("Disabled")) : Reason);
}

void UProximaWeaponComponent::CompleteReload()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || State != EProximaWeaponState::Reloading || !ActiveReloadOperationId.IsValid())
    {
        return;
    }

    const FGuid OperationId = ActiveReloadOperationId;
    const FGuid RequestId = ActiveReloadRequestId;
    int32 CommittedAmmo = 0;
    const bool bCapacityValid = ReservedAmmo > 0 && LoadedAmmo + ReservedAmmo <= Capacity;
    const bool bCommitted = bCapacityValid && ReloadInventory.IsValid() && ReloadInventory->CommitAmmoReservation(OperationId, CommittedAmmo) &&
        CommittedAmmo == ReservedAmmo;
    if (bCommitted)
    {
        LoadedAmmo += CommittedAmmo;
    }
    else if (ReloadInventory.IsValid())
    {
        ReloadInventory->ReleaseAmmoReservation(OperationId);
    }

    ActiveReloadOperationId.Invalidate();
    ActiveReloadRequestId.Invalidate();
    ReservedAmmo = 0;
    State = EProximaWeaponState::Ready;
    ++ServerSequence;
    GetOwner()->ForceNetUpdate();
    const FName Result = bCommitted ? FName(TEXT("ReloadCompleted")) : FName(TEXT("ReloadRejected"));
    if (RequestId.IsValid())
    {
        ReloadResults.Add(RequestId, Result);
    }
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

