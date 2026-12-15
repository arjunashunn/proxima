#include "Raid/ProximaGameMode.h"

#include "Core/ProximaLog.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaRaidMapCatalog.h"

bool AProximaGameMode::FinalizeParticipantOutcomeById(
	const FProximaParticipantId& ParticipantId,
	const EProximaRaidOutcome Outcome,
	const FString& Reason)
{
	AProximaGameState* State = GetProximaGameState();
	if (!HasAuthority() || !ParticipantId.IsValid() || !State ||
		(Outcome != EProximaRaidOutcome::Killed && Outcome != EProximaRaidOutcome::Abandoned &&
			Outcome != EProximaRaidOutcome::Disconnected) ||
		(State->RaidPhase != EProximaRaidPhase::WaitingPlayers && State->RaidPhase != EProximaRaidPhase::Active &&
			State->RaidPhase != EProximaRaidPhase::Paused && State->RaidPhase != EProximaRaidPhase::Closing) ||
		(State->RaidPhase == EProximaRaidPhase::WaitingPlayers && Outcome != EProximaRaidOutcome::Disconnected) ||
		!RegisteredParticipants.Contains(ParticipantId.Value))
	{
		return false;
	}
	if (const FProximaRaidResult* Finalized = FinalizedResults.Find(ParticipantId.Value))
	{
		return Finalized->Outcome == Outcome;
	}
	if (InFlightParticipantLosses.Contains(ParticipantId.Value))
	{
		return false;
	}
	FName MapId;
	UGameInstance* Instance = GetGameInstance();
	UProximaGameApiSubsystem* Api = Instance ? Instance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api || !GetWorld() || !GetWorld()->GetOutermost() ||
		!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(GetWorld()->GetOutermost()->GetName(), MapId))
	{
		UE_LOG(LogProxima, Error, TEXT("Terminal outcome remains unconfirmed: durable loss service/map binding unavailable."));
		return false;
	}

	FProximaRaidResult* Existing = PendingParticipantLosses.Find(ParticipantId.Value);
	if (Existing && (Existing->Outcome != Outcome || Existing->Reason != Reason.Left(256)))
	{
		return false;
	}
	if (!Existing)
	{
		FProximaRaidResult Draft;
		Draft.RaidInstanceId = State->RaidInstanceId;
		Draft.ParticipantId = ParticipantId;
		Draft.Outcome = Outcome;
		Draft.Reason = Reason.Left(256);
		Draft.FinalizedSequence = State->RaidSequence + FinalizedResults.Num() + PendingParticipantLosses.Num() + 1;
		Draft.IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
		FString Failure;
		if (!Api->PrepareRaidLoss(MapId.ToString(), Draft, Failure))
		{
			UE_LOG(LogProxima, Error, TEXT("Terminal outcome remains unconfirmed: %s"), *Failure);
			return false;
		}
		Existing = &PendingParticipantLosses.Add(ParticipantId.Value, Draft);
	}
	const FProximaRaidResult Draft = *Existing;
	if (const TWeakObjectPtr<UProximaExtractionComponent>* Ptr = RegisteredParticipants.Find(ParticipantId.Value))
	{
		if (UProximaExtractionComponent* Participant = Ptr->Get())
		{
			Participant->bParticipantEligible = false;
			Participant->CancelOnServer(TEXT("AwaitingDurableLossSettlement"));
			Participant->CancellationReason = TEXT("AwaitingDurableLossSettlement");
			++Participant->Sequence;
			if (AActor* ParticipantOwner = Participant->GetOwner()) ParticipantOwner->ForceNetUpdate();
		}
	}
	InFlightParticipantLosses.Add(ParticipantId.Value);
	const TWeakObjectPtr<AProximaGameMode> WeakThis(this);
	FString Failure;
	const bool bQueued = Api->SubmitRaidLoss(MapId.ToString(), Draft,
		FProximaGameApiCompletion::CreateLambda([WeakThis, Draft](const FProximaGameApiResponse& Response)
		{
			AProximaGameMode* Mode = WeakThis.Get();
			if (!Mode || !Mode->HasAuthority()) return;
			Mode->InFlightParticipantLosses.Remove(Draft.ParticipantId.Value);
			const AProximaGameState* CurrentState = Mode->GetProximaGameState();
			if (!CurrentState || CurrentState->RaidInstanceId.Value != Draft.RaidInstanceId.Value) return;
			if (Response.bSucceeded && Mode->StoreFinalizedResult(Draft.ParticipantId, Draft.Outcome,
				Draft.Reason, Draft.IdempotencyKey, Draft.LootSnapshotRef, Draft.FinalizedSequence))
			{
				Mode->PendingParticipantLosses.Remove(Draft.ParticipantId.Value);
				Mode->UpdateRaidCompletionState();
				const TWeakObjectPtr<UProximaExtractionComponent>* Registered =
					Mode->RegisteredParticipants.Find(Draft.ParticipantId.Value);
				const UProximaExtractionComponent* Component = Registered ? Registered->Get() : nullptr;
				const APawn* Pawn = Component ? Cast<APawn>(Component->GetOwner()) : nullptr;
				const UGameInstance* GameInstance = Mode->GetGameInstance();
				const UProximaGameApiSubsystem* Api = GameInstance
					? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
				if (AProximaGameState* RaidState = Mode->GetProximaGameState();
					RaidState && Mode->RegisteredParticipants.Num() == 1 && Pawn && Pawn->IsLocallyControlled() &&
					Api && Api->IsLocalListenServerMode() &&
					(Mode->GetNetMode() == NM_Standalone || Mode->GetNetMode() == NM_ListenServer))
				{
					RaidState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Results, FString(),
						TEXT("A terminal raid outcome was committed by the durable service."));
				}
				return;
			}
			UE_LOG(LogProxima, Error, TEXT("Loss settlement remains pending (%s); stable journal preserved."),
				*Response.ErrorCode.ToString());
			if (const TWeakObjectPtr<UProximaExtractionComponent>* Ptr =
				Mode->RegisteredParticipants.Find(Draft.ParticipantId.Value))
			{
				if (UProximaExtractionComponent* Participant = Ptr->Get())
				{
					Participant->CancellationReason = FString::Printf(
						TEXT("Loss settlement unconfirmed: %s. Retry uses the same durable request."),
						*Response.ErrorCode.ToString());
					++Participant->Sequence;
					if (AActor* Owner = Participant->GetOwner()) Owner->ForceNetUpdate();
				}
			}
			if (Response.bSucceeded || Response.bRetryable)
			{
				FTimerHandle Retry;
				Mode->GetWorldTimerManager().SetTimer(Retry, FTimerDelegate::CreateWeakLambda(Mode, [WeakThis, Draft]()
				{
					if (AProximaGameMode* RetryMode = WeakThis.Get())
					{
						RetryMode->FinalizeParticipantOutcomeById(Draft.ParticipantId, Draft.Outcome, Draft.Reason);
					}
				}), 5.0f, false);
			}
		}), Failure);
	if (!bQueued)
	{
		InFlightParticipantLosses.Remove(ParticipantId.Value);
		FTimerHandle Retry;
		GetWorldTimerManager().SetTimer(Retry, FTimerDelegate::CreateWeakLambda(this, [WeakThis, Draft]()
		{
			if (AProximaGameMode* Mode = WeakThis.Get())
			{
				Mode->FinalizeParticipantOutcomeById(Draft.ParticipantId, Draft.Outcome, Draft.Reason);
			}
		}), 5.0f, false);
	}
	// Queuing is not terminal success. Only the validated committed callback records a result.
	return false;
}
