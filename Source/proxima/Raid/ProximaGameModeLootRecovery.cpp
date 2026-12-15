#include "Raid/ProximaGameMode.h"

#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaNpcHealthComponent.h"
#include "Core/ProximaLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaRaidInventorySnapshot.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"
#include "Raid/ProximaRaidWorldLootComposition.h"
#include "TimerManager.h"

void AProximaGameMode::RecoverAndComposeAdmittedLocalParticipant(AProximaCharacter* Character, FName MapId,
	const FProximaParticipantId& ParticipantId)
{
	if (!CanContinueLocalRaidStartup()) return;
	UProximaGameApiSubsystem* Api = GetGameInstance() ? GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	FGuid RaidId;
	if (!Api || !ServiceAdmittedRaidInstanceId.TryToGuid(RaidId))
	{
		FinishLocalRaidStartup(false, ParticipantId, TEXT("Committed admission cannot start current-inventory recovery."));
		return;
	}
	TWeakObjectPtr<AProximaGameMode> WeakMode(this);
	TWeakObjectPtr<AProximaCharacter> WeakCharacter(Character);
	FString Failure;
	const bool bQueued = Api->RecoverLootClaimsAndGetInventory(MapId.ToString(), RaidId, ParticipantId,
		FProximaGameApiCompletion::CreateLambda(
			[WeakMode, WeakCharacter, MapId, RaidId, ParticipantId](const FProximaGameApiResponse& Response)
			{
				AProximaGameMode* Mode = WeakMode.Get();
				if (!Mode || !Mode->CanContinueLocalRaidStartup()) return;
				FString Error = Response.ErrorMessage;
				if (!Response.bSucceeded || !Mode->RuntimeCatalog.IsValid() ||
					!ProximaRaidServices::ParseCurrentInventorySnapshot(Response.Body, MapId, RaidId, ParticipantId,
						Mode->ServiceAdmissionId, *Mode->RuntimeCatalog, Mode->AdmittedLoadoutItems,
						Mode->AdmittedLoadoutProvenance, Error) ||
					!Mode->ComposeAdmittedLocalParticipant(WeakCharacter.Get(), MapId, Error))
				{
					Mode->FinishLocalRaidStartup(false, ParticipantId,
						Error.IsEmpty() ? TEXT("Authoritative inventory recovery or composition is unresolved.") : Error);
					return;
				}
				UProximaGameApiSubsystem* CurrentApi = Mode->GetGameInstance()
					? Mode->GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
				if (!CurrentApi || !CurrentApi->ReconcileLootClaimJournalAfterInventoryRestore(
					MapId.ToString(), RaidId, ParticipantId, Error))
				{
					Mode->FinishLocalRaidStartup(false, ParticipantId, Error);
					return;
				}
				const bool bLootQueued = ProximaRaidServices::ComposeCatalogWorldLoot(Mode, CurrentApi,
					Mode->RuntimeCatalog->Document, MapId, RaidId, ParticipantId, Mode->ServiceAdmissionId,
					FProximaWorldLootCompositionCompletion::CreateLambda(
						[WeakMode, WeakCharacter, ParticipantId](bool bReady, const FString& LootFailure)
						{
							AProximaGameMode* Current = WeakMode.Get();
							if (!Current || !Current->CanContinueLocalRaidStartup()) return;
							AProximaCharacter* Character = WeakCharacter.Get();
							const bool bSafePlacement = IsValid(Character) && Character->HasSafeAuthoritativePlacement();
							const bool bActive = bReady && bSafePlacement && Current->ActivateRaid();
							Current->FinishLocalRaidStartup(bActive, ParticipantId, bActive ? FString() :
								(!LootFailure.IsEmpty() ? LootFailure : (!bSafePlacement
									? TEXT("Participant placement or view clearance could not be validated.")
									: TEXT("Composed raid could not activate."))));
						}), Error);
				if (!bLootQueued) Mode->FinishLocalRaidStartup(false, ParticipantId, Error);
			}), Failure);
	if (!bQueued) FinishLocalRaidStartup(false, ParticipantId, Failure);
}

void AProximaGameMode::FinishLocalRaidStartup(bool bSucceeded, const FProximaParticipantId& ParticipantId,
	const FString& Failure)
{
	if (bLocalRaidStartupFinished) return;
	bLocalRaidStartupFinished = true;
	FProximaLocalRaidStartupCompletion Completion = MoveTemp(LocalRaidStartupCompletion);
	LocalRaidStartupCompletion.Unbind();
	if (AProximaGameState* State = GetProximaGameState())
	{
		State->SetAuthoritativeFrontendMode(bSucceeded ? EProximaFrontendMode::Raid : EProximaFrontendMode::Rejected, Failure);
		if (!bSucceeded) State->SetAuthoritativeProviderReadiness(FProximaProviderReadiness());
	}
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(LocalStartupTimeoutTimer);
		if (bSucceeded)
		{
			GetWorld()->GetTimerManager().SetTimer(LootRecoveryNoticeTimer,
				this, &AProximaGameMode::RouteLootRecoveryNotices, 0.5f, true);
			RouteLootRecoveryNotices();
		}
	}
	Completion.ExecuteIfBound(bSucceeded, ParticipantId, Failure);
}

void AProximaGameMode::RefreshProviderReadiness()
{
	AProximaGameState* State = GetProximaGameState();
	if (!HasAuthority() || !State) return;
	FProximaProviderReadiness Value;
	FGuid RaidId;
	const TArray<TSharedPtr<FJsonValue>>* Providers = nullptr;
	if (State->RaidPhase != EProximaRaidPhase::Active ||
		!State->RaidInstanceId.TryToGuid(RaidId) || !RuntimeCatalog.IsValid() ||
		!RuntimeCatalog->Document.IsValid() ||
		!RuntimeCatalog->Document->TryGetArrayField(TEXT("npc_providers"), Providers) || !Providers)
	{
		State->SetAuthoritativeProviderReadiness(Value);
		return;
	}
	Value.RaidInstanceId = State->RaidInstanceId.Value;
	Value.Status = EProximaProviderReadiness::Unavailable;
	Value.Reason = TEXT("NoProviderForCurrentMap");
	TSharedPtr<FJsonObject> Selected;
	bool bSelectedEnabled = false;
	for (const TSharedPtr<FJsonValue>& Entry : *Providers)
	{
		const TSharedPtr<FJsonObject> Record = Entry.IsValid() ? Entry->AsObject() : nullptr;
		FString Area, ProviderId;
		bool bEnabled = false;
		if (!Record.IsValid() || !Record->TryGetStringField(TEXT("area_id"), Area) ||
			!Record->TryGetStringField(TEXT("provider_id"), ProviderId) || ProviderId.IsEmpty() ||
			!Record->TryGetBoolField(TEXT("spawn_enabled"), bEnabled))
		{
			State->SetAuthoritativeProviderReadiness(FProximaProviderReadiness());
			return;
		}
		if (Area != ServiceAdmittedMapId.ToString()) continue;
		if (bEnabled && bSelectedEnabled)
		{
			State->SetAuthoritativeProviderReadiness(FProximaProviderReadiness());
			return;
		}
		if (!Selected.IsValid() || bEnabled)
		{
			Selected = Record;
			bSelectedEnabled = bEnabled;
		}
	}
	if (Selected.IsValid())
	{
		Selected->TryGetStringField(TEXT("provider_id"), Value.ProviderId);
		Value.Reason = bSelectedEnabled ? TEXT("ProviderNotActive") : TEXT("ProviderDisabled");
		if (bSelectedEnabled)
		{
			for (TActorIterator<AProximaCivilianActor> It(GetWorld()); It; ++It)
			{
				const AProximaCivilianActor* Actor = *It;
				if (!IsValid(Actor)) continue;
				const UProximaNpcHealthComponent* Health = Actor->GetCivilianHealthComponent();
				if (Actor->IsConfiguredForRaid(RaidId) &&
					Actor->GetMissionProviderId() == Value.ProviderId && IsValid(Health) && !Health->IsEliminated())
				{
					Value.Status = EProximaProviderReadiness::Available;
					Value.Reason.Reset();
					break;
				}
			}
		}
	}
	if (State->ProviderReadiness.Status != Value.Status || State->ProviderReadiness.RaidInstanceId != Value.RaidInstanceId ||
		State->ProviderReadiness.ProviderId != Value.ProviderId || State->ProviderReadiness.Reason != Value.Reason)
		State->SetAuthoritativeProviderReadiness(Value);
}

void AProximaGameMode::RouteLootRecoveryNotices()
{
	if (!HasAuthority() || !IsInGameThread()) return;
	RefreshProviderReadiness();
	const TWeakObjectPtr<UProximaExtractionComponent>* LocalRegistered =
		RegisteredParticipants.Find(ServiceAdmittedParticipantId.Value);
	AProximaCharacter* LocalCharacter = LocalRegistered && LocalRegistered->IsValid()
		? Cast<AProximaCharacter>((*LocalRegistered)->GetOwner()) : nullptr;
	UProximaInventoryComponent* LocalInventory = LocalCharacter ? LocalCharacter->GetInventoryComponent() : nullptr;
	if (IsValid(LocalInventory) && IsActiveParticipant(LocalCharacter))
	{
		TArray<TPair<FGuid, FGuid>> PendingOperations;
		LocalInventory->GetPendingLootRecoveryOperationsOnServer(PendingOperations);
		for (const TPair<FGuid, FGuid>& Operation : PendingOperations)
			RequestLiveLootClaimRecoveryOnServer(LocalCharacter, Operation.Key, Operation.Value);
	}
	RetryLiveLootClaimRecovery();
	UProximaGameApiSubsystem* Api = GetGameInstance() ? GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	const AProximaGameState* State = GetProximaGameState();
	FGuid RaidId;
	if (!Api || !State || State->RaidPhase != EProximaRaidPhase::Active ||
		!State->RaidInstanceId.TryToGuid(RaidId)) return;
	const TArray<FProximaLootRecoveryNotice> Notices = Api->GetPendingLootRecoveryNotices();
	if (GetWorld()->GetTimeSeconds() >= NextLootAcknowledgmentTime)
	{
		NextLootAcknowledgmentTime = GetWorld()->GetTimeSeconds() + 5.0;
		RetryAppliedLootReconciliation();
		Api->RetryLootReconciliationAcknowledgments();
	}
	for (const FProximaLootRecoveryNotice& Notice : Notices)
	{
		if (Notice.RaidInstanceId != RaidId) continue;
		const TWeakObjectPtr<UProximaExtractionComponent>* Registered = RegisteredParticipants.Find(Notice.ParticipantId.Value);
		UProximaExtractionComponent* Extraction = Registered ? Registered->Get() : nullptr;
		AProximaCharacter* Character = Extraction ? Cast<AProximaCharacter>(Extraction->GetOwner()) : nullptr;
		UProximaInteractionComponent* Interaction = Character ? Character->GetInteractionComponent() : nullptr;
		if (!IsValid(Interaction) || !IsActiveParticipant(Character)) continue;
		const FGuid Session = Interaction->GetLootRecoverySessionIdOnServer();
		if (!Session.IsValid()) continue;
		TPair<FGuid, int32>& Refusals = LootRecoveryNoticeRefusals.FindOrAdd(Notice.OperationId);
		if (Refusals.Key != Session) Refusals = TPair<FGuid, int32>(Session, 0);
		if (Refusals.Value >= 20) continue;
		const EProximaLootRecoveryStatus Status = Notice.Status == FName(TEXT("Committed"))
			? EProximaLootRecoveryStatus::Committed : (Notice.Status == FName(TEXT("Conflict"))
				? EProximaLootRecoveryStatus::Conflict : EProximaLootRecoveryStatus::Pending);
		if (!Interaction->QueueLootRecoveryUpdateOnServer(Notice.OperationId, Notice.ItemId, Status, Notice.Reason))
		{
			if (++Refusals.Value == 20)
				UE_LOG(LogProxima, Error, TEXT("Loot recovery notice %s for item %s repeatedly conflicted with the current possession session; retained for authoritative investigation."),
					*Notice.OperationId.ToString(), *Notice.ItemId.ToString());
		}
		else Refusals.Value = 0;
	}
}

void AProximaGameMode::RecordAppliedLootTransferOnServer(const FProximaInventoryDurableTransferRequest& Request)
{
	if (!HasAuthority() || !IsInGameThread() || Request.ParticipantId.Value != ServiceAdmittedParticipantId.Value ||
		!Request.OperationId.IsValid() || !Request.Item.InstanceId.IsValid()) return;
	AppliedLootReconciliationPending.Add(Request.OperationId, Request);
	TSharedPtr<FJsonObject> Provenance = MakeShared<FJsonObject>();
	Provenance->SetStringField(TEXT("raidInstanceId"), Request.Item.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Provenance->SetStringField(TEXT("source"), Request.Item.ProvenanceSource.ToString());
	TArray<TSharedPtr<FJsonValue>> History;
	for (const FGuid& OperationId : Request.Item.TransferHistory)
		History.Add(MakeShared<FJsonValueString>(OperationId.ToString(EGuidFormats::DigitsLower)));
	Provenance->SetArrayField(TEXT("transferHistory"), History);
	AdmittedLoadoutProvenance.Add(Request.Item.InstanceId, Provenance);
}

void AProximaGameMode::RetryAppliedLootReconciliation()
{
	UProximaGameApiSubsystem* Api = GetGameInstance() ? GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!HasAuthority() || !IsInGameThread() || !Api) return;
	TArray<FGuid> Completed;
	for (const auto& Entry : AppliedLootReconciliationPending)
	{
		const FProximaInventoryDurableTransferRequest& Request = Entry.Value;
		FString Failure;
		if (Api->MarkLootClaimReconciledOnServer(Request.OperationId, Request.RaidInstanceId,
			Request.ParticipantId, Request.Item.InstanceId, Failure))
		{
			Completed.Add(Entry.Key);
		}
	}
	for (const FGuid& OperationId : Completed)
	{
		AppliedLootReconciliationPending.Remove(OperationId);
		CompleteLiveLootClaimRecoveryOnServer(OperationId);
	}
}

		bool AProximaGameMode::RequestLiveLootClaimRecoveryOnServer(APawn* Pawn,
			const FGuid& OperationId, const FGuid& ItemId)
		{
			if (!HasAuthority() || !IsInGameThread() || !IsActiveParticipant(Pawn) ||
				!OperationId.IsValid() || !ItemId.IsValid()) return false;
			FProximaParticipantId Participant;
			const FProximaNpcDeathInstigatorResolver Resolver = MakeNpcDeathInstigatorResolverOnServer();
			if (!Resolver.IsBound() || !Resolver.Execute(Pawn, Participant) ||
				Participant.Value != ServiceAdmittedParticipantId.Value) return false;
			const FGuid* Existing = LiveLootRecoveryRequests.Find(OperationId);
			if (Existing && *Existing != ItemId) return false;
			LiveLootRecoveryRequests.Add(OperationId, ItemId);
			return true;
		}

		void AProximaGameMode::CompleteLiveLootClaimRecoveryOnServer(const FGuid& OperationId)
		{
			if (HasAuthority() && IsInGameThread())
			{
				LiveLootRecoveryRequests.Remove(OperationId);
				LiveLootRecoveryAttempts.Remove(OperationId);
			}
		}

		void AProximaGameMode::RetryLiveLootClaimRecovery()
		{
			UWorld* World = GetWorld();
			if (!World || bLiveLootRecoveryInFlight || LiveLootRecoveryRequests.IsEmpty() ||
				World->GetTimeSeconds() < NextLiveLootRecoveryTime) return;
			NextLiveLootRecoveryTime = World->GetTimeSeconds() + 5.0;
			TArray<FGuid> PendingIds;
			LiveLootRecoveryRequests.GetKeys(PendingIds);
			const FGuid PendingId = PendingIds[LiveLootRecoveryCursor++ % PendingIds.Num()];
			const TPair<FGuid, FGuid> Pending(PendingId, LiveLootRecoveryRequests.FindChecked(PendingId));
			if (++LiveLootRecoveryAttempts.FindOrAdd(PendingId) == 20)
				UE_LOG(LogProxima, Error, TEXT("Loot recovery %s remains unresolved; exact operation retained for investigation."),
					*PendingId.ToString());
			const TWeakObjectPtr<UProximaExtractionComponent>* Registered =
				RegisteredParticipants.Find(ServiceAdmittedParticipantId.Value);
			AProximaCharacter* Character = Registered && Registered->IsValid()
				? Cast<AProximaCharacter>((*Registered)->GetOwner()) : nullptr;
			UProximaInventoryComponent* Inventory = Character ? Character->GetInventoryComponent() : nullptr;
			UProximaInteractionComponent* Interaction = Character ? Character->GetInteractionComponent() : nullptr;
			UProximaGameApiSubsystem* Api = GetGameInstance() ? GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
			FGuid RaidId, DestinationId;
			uint64 DestinationRevision = 0;
			if (!IsValid(Character) || !IsActiveParticipant(Character) || !IsValid(Inventory) || !IsValid(Interaction) ||
				!Interaction->GetLootRecoverySessionIdOnServer().IsValid() || !Api ||
				!ServiceAdmittedRaidInstanceId.TryToGuid(RaidId) ||
				!Inventory->CaptureLootRecoveryDestinationOnServer(DestinationId, DestinationRevision)) return;
			bLiveLootRecoveryInFlight = true;
			TWeakObjectPtr<AProximaGameMode> WeakMode(this);
			TWeakObjectPtr<AProximaCharacter> WeakCharacter(Character);
			const FGuid Session = Interaction->GetLootRecoverySessionIdOnServer();
			const FName MapId = ServiceAdmittedMapId;
			const FProximaParticipantId Participant = ServiceAdmittedParticipantId;
			FString Failure;
			if (!Api->RecoverLootClaimsAndGetInventory(MapId.ToString(), RaidId, Participant,
				FProximaGameApiCompletion::CreateLambda(
					[WeakMode, WeakCharacter, Pending, RaidId, DestinationId, DestinationRevision, Session, MapId, Participant]
					(const FProximaGameApiResponse& Response)
					{
						AProximaGameMode* Mode = WeakMode.Get();
						if (!Mode) return;
						Mode->bLiveLootRecoveryInFlight = false;
						AProximaCharacter* Current = WeakCharacter.Get();
						UProximaInventoryComponent* CurrentInventory = Current ? Current->GetInventoryComponent() : nullptr;
						UProximaInteractionComponent* CurrentInteraction = Current ? Current->GetInteractionComponent() : nullptr;
						UProximaGameApiSubsystem* CurrentApi = Mode->GetGameInstance()
							? Mode->GetGameInstance()->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
						if (!Response.bSucceeded || !Mode->RuntimeCatalog.IsValid() || !IsValid(Current) ||
							!Mode->IsActiveParticipant(Current) || !IsValid(CurrentInventory) || !IsValid(CurrentInteraction) ||
							CurrentInteraction->GetLootRecoverySessionIdOnServer() != Session || !CurrentApi ||
							Mode->LiveLootRecoveryRequests.FindRef(Pending.Key) != Pending.Value) return;
						TArray<FProximaInventoryItem> Items;
						TMap<FGuid, TSharedPtr<FJsonObject>> Provenance;
						FString Error;
						FProximaInventoryDurableTransferRequest Request;
						FProximaInventoryDurableTransferReceipt Receipt;
						if (!ProximaRaidServices::ParseCurrentInventorySnapshot(Response.Body, MapId, RaidId, Participant,
							Mode->ServiceAdmissionId, *Mode->RuntimeCatalog, Items, Provenance, Error) ||
							!CurrentApi->GetCommittedLootClaimOnServer(Pending.Key, RaidId, Participant, Pending.Value, Request, Receipt) ||
							Request.DestinationContainerId != DestinationId ||
							!ProximaRaidServices::ValidateLiveLootSnapshotProvenance(
								Items, Provenance, Mode->AdmittedLoadoutProvenance, Request)) return;
						Request.Participant = Current;
						FName Reason;
						if (CurrentInventory->ReconcileLootFromCurrentSnapshotOnServer(Request, Receipt, Items, DestinationRevision, Reason))
						{
							Mode->AdmittedLoadoutProvenance = MoveTemp(Provenance);
						}
					}), Failure))
				bLiveLootRecoveryInFlight = false;
		}
