#include "Medical/ProximaMedicalComponent.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/StrongObjectPtr.h"

UProximaMedicalComponent::UProximaMedicalComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
}

bool UProximaMedicalComponent::IsServerReady() const
{
    return IsValid(GetOwner()) && GetOwner()->HasAuthority() && !GetOwner()->IsActorBeingDestroyed() &&
        GetWorld() && GetWorld()->GetNetMode() != NM_Client && IsValid(Health) &&
        Health->GetOwner() == GetOwner() && Health->HasAuthoritativeHealthPolicy() &&
        ResolveEffect.IsBound() && Eligibility.IsBound() && VerifyReservation.IsBound() && VerifyCommit.IsBound();
}

bool UProximaMedicalComponent::ConfigureOnServer(UProximaHealthComponent* InHealth,
    FProximaResolveMedicalEffect InResolveEffect, FProximaMedicalEligibility InEligibility,
    FProximaVerifyMedicalReservation InVerifyReservation, FProximaVerifyMedicalCommit InVerifyCommit)
{
    if (Health || bProcessing || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
        !GetWorld() || GetWorld()->GetNetMode() == NM_Client || !IsValid(InHealth) ||
        InHealth->GetOwner() != GetOwner() || !InResolveEffect.IsBound() || !InEligibility.IsBound() ||
        !InVerifyReservation.IsBound() || !InVerifyCommit.IsBound())
    {
        return false;
    }
    Health = InHealth;
    ResolveEffect = MoveTemp(InResolveEffect);
    Eligibility = MoveTemp(InEligibility);
    VerifyReservation = MoveTemp(InVerifyReservation);
    VerifyCommit = MoveTemp(InVerifyCommit);
    Health->OnDamageTransactionApplied.AddDynamic(this, &UProximaMedicalComponent::HandleDamage);
    return true;
}

bool UProximaMedicalComponent::StartOnServer(const FProximaMedicalRequest& Request)
{
    if (!IsServerReady() || !Request.ActionId.IsValid()) return false;
    if (const FProximaMedicalAction* Existing = Actions.Find(Request.ActionId))
    {
        return Existing->Request == Request;
    }
    if (bProcessing || ActiveActionId.IsValid() || Request.RaidId.IsEmpty() ||
        Request.ParticipantId.IsEmpty() || !Request.ItemInstanceId.IsValid() ||
        Request.ItemDefinitionId.IsNone() || !Request.ReservationId.IsValid() ||
        Health->IsEliminated() || Health->GetHealth() <= 0.0f ||
        Health->GetHealth() >= Health->GetMaxHealth())
    {
        return false;
    }

    TStrongObjectPtr<UProximaMedicalComponent> KeepAlive(this);
    TStrongObjectPtr<AActor> KeepOwnerAlive(GetOwner());
    TGuardValue<bool> Guard(bProcessing, true);
    FProximaMedicalEffect Effect;
    if (!ResolveEffect.Execute(Request, Effect) || !IsServerReady() ||
        Effect.DefinitionId.IsNone() || Effect.Version.IsNone() ||
        !FMath::IsFinite(Effect.HealthRecovery) || Effect.HealthRecovery <= 0.0f ||
        !FMath::IsFinite(Effect.DurationSeconds) || Effect.DurationSeconds < 0.0f ||
        !Eligibility.Execute(Request) || !IsServerReady() ||
        !VerifyReservation.Execute(Request, Effect) || !IsServerReady() ||
        !Eligibility.Execute(Request) || !IsServerReady() ||
        Health->IsEliminated() || Health->GetHealth() <= 0.0f || Health->GetHealth() >= Health->GetMaxHealth())
    {
        return false;
    }
    const double Now = GetWorld()->GetTimeSeconds();
    const double End = Now + static_cast<double>(Effect.DurationSeconds);
    if (!FMath::IsFinite(Now) || !FMath::IsFinite(End)) return false;
    FProximaMedicalAction Action;
    Action.Request = Request;
    Action.Effect = Effect;
    Action.StartedAt = Now;
    Action.CompletesAt = End;
    Action.DamageAtStart = Health->GetLastAppliedDamageResult().TransactionId;
    Actions.Add(Request.ActionId, Action);
    ActiveActionId = Request.ActionId;
    return true;
}

bool UProximaMedicalComponent::CompleteOnServer(const FGuid& ActionId, const FGuid& CommitReceiptId)
{
    if (!IsServerReady() || !ActionId.IsValid() || !CommitReceiptId.IsValid()) return false;
    FProximaMedicalAction* Action = Actions.Find(ActionId);
    if (!Action) return false;
    if (Action->Status == EProximaMedicalActionStatus::Completed)
    {
        return Action->CommitReceiptId == CommitReceiptId;
    }
    if (bProcessing || Action->Status != EProximaMedicalActionStatus::Treating || ActiveActionId != ActionId ||
        UsedReceipts.Contains(CommitReceiptId))
    {
        return false;
    }
    TStrongObjectPtr<UProximaMedicalComponent> KeepAlive(this);
    TStrongObjectPtr<AActor> KeepOwnerAlive(GetOwner());
    TGuardValue<bool> Guard(bProcessing, true);
    const double Now = GetWorld()->GetTimeSeconds();
    if (!FMath::IsFinite(Now) || Now < Action->StartedAt || Now < Action->CompletesAt) return false;
    const auto StillEligible = [&]()
    {
        if (!IsServerReady() || Action->Status != EProximaMedicalActionStatus::Treating ||
            ActiveActionId != ActionId || Health->IsEliminated() ||
            Health->GetLastAppliedDamageResult().TransactionId != Action->DamageAtStart)
        {
            return false;
        }
        if (!Eligibility.Execute(Action->Request) || !IsServerReady()) return false;
        return Action->Status == EProximaMedicalActionStatus::Treating && ActiveActionId == ActionId &&
            !Health->IsEliminated() && Health->GetLastAppliedDamageResult().TransactionId == Action->DamageAtStart;
    };
    if (!StillEligible())
    {
        InterruptActive(TEXT("EligibilityOrDamage"));
        return false;
    }
    if (!VerifyCommit.Execute(Action->Request, Action->Effect, CommitReceiptId) || !IsServerReady()) return false;
    // The verifier can call arbitrary server code, so recheck all mutable eligibility.
    if (!StillEligible())
    {
        InterruptActive(TEXT("EligibilityOrDamage"));
        return false;
    }
    Action->CommitReceiptId = CommitReceiptId;
    Action->Status = EProximaMedicalActionStatus::Completed;
    UsedReceipts.Add(CommitReceiptId, ActionId);
    ActiveActionId.Invalidate();
    if (!Health->ApplyMedicalRecoveryOnServer(ActionId, Action->Effect.HealthRecovery))
    {
        UsedReceipts.Remove(CommitReceiptId);
        Action->CommitReceiptId.Invalidate();
        Action->Status = EProximaMedicalActionStatus::Treating;
        ActiveActionId = ActionId;
        return false;
    }
    return true;
}

void UProximaMedicalComponent::InterruptActive(const FName Reason)
{
    if (FProximaMedicalAction* Action = Actions.Find(ActiveActionId))
    {
        if (Action->Status == EProximaMedicalActionStatus::Treating)
        {
            Action->Status = EProximaMedicalActionStatus::Interrupted;
            Action->InterruptionReason = Reason;
        }
    }
    ActiveActionId.Invalidate();
}

bool UProximaMedicalComponent::InterruptOnServer(const FGuid& ActionId, const FName Reason)
{
    if (!IsServerReady() || bProcessing || !ActionId.IsValid() || Reason.IsNone()) return false;
    const FProximaMedicalAction* Action = Actions.Find(ActionId);
    if (!Action) return false;
    if (Action->Status == EProximaMedicalActionStatus::Interrupted) return Action->InterruptionReason == Reason;
    if (Action->Status != EProximaMedicalActionStatus::Treating || ActiveActionId != ActionId) return false;
    InterruptActive(Reason);
    return true;
}

bool UProximaMedicalComponent::GetActionOnServer(const FGuid& ActionId, FProximaMedicalAction& OutAction) const
{
    if (!IsServerReady()) return false;
    const FProximaMedicalAction* Action = Actions.Find(ActionId);
    if (!Action) return false;
    OutAction = *Action;
    return true;
}

void UProximaMedicalComponent::HandleDamage(const FProximaDamageResult& Result)
{
    if (GetOwner() && GetOwner()->HasAuthority() && ActiveActionId.IsValid())
    {
        InterruptActive(TEXT("Damage"));
    }
}

void UProximaMedicalComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    InterruptActive(TEXT("EndPlay"));
    if (IsValid(Health)) Health->OnDamageTransactionApplied.RemoveDynamic(this, &UProximaMedicalComponent::HandleDamage);
    Super::EndPlay(EndPlayReason);
}
