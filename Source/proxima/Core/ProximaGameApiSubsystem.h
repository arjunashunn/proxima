#pragma once

#include "CoreMinimal.h"
#include "Combat/ProximaCombatEvent.h"
#include "Containers/Ticker.h"
#include "Core/ProximaTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Raid/ProximaRaidResult.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaGameApiSubsystem.generated.h"

struct FProximaLootClaimRecoveryBatch;

struct FProximaLootRecoveryNotice
{
	FGuid OperationId;
	FGuid ItemId;
	FGuid RaidInstanceId;
	FProximaParticipantId ParticipantId;
	FName Status;
	FName Reason;
};

struct FProximaLootReconciliationAck
{
	FString RaidId;
	FGuid RaidInstanceId;
	FProximaParticipantId ParticipantId;
	FGuid ItemId;
};

class FJsonObject;
class UWorld;

struct PROXIMA_API FProximaGameApiResponse
{
	bool bSucceeded = false;
	int32 HttpStatus = 0;
	FName ErrorCode = NAME_None;
	FString ErrorMessage;
	bool bRetryable = false;
	bool bResumedAdmission = false;
	FString CorrelationId;
	TSharedPtr<FJsonObject> Body;
};

struct PROXIMA_API FProximaGameApiLoadoutSlot
{
	FName SlotId = NAME_None;
	FGuid InstanceId;
};

struct PROXIMA_API FProximaSecurityProbationState
{
	bool bActive = false;
	FString Status;
	FString ConsequenceId;
	FString Effect;
	FString RecoveryRequirement;
};

struct PROXIMA_API FProximaMissionAvailability
{
	FString MissionId;
	bool bAvailable = true;
	FString UnavailableReason;
};

DECLARE_DELEGATE_OneParam(FProximaGameApiCompletion, const FProximaGameApiResponse&);

UCLASS()
class PROXIMA_API UProximaGameApiSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	bool IsLocalListenServerMode() const;
	bool IsDedicatedServerMode() const;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void SetLocalRaidTravelContext(FName MapId);
	void ClearLocalRaidTravelContext();
	bool IsLocalRaidTravelContext(FName ExpectedMapId = NAME_None) const;
	bool GetLocalRaidAdmissionIdempotencyKey(FName MapId, FString& OutIdempotencyKey) const;
	bool GetOrCreateMissionAcceptIdempotencyKey(
		const FString& AccountId,
		const FString& MissionId,
		FString& OutIdempotencyKey,
		FString& OutFailureReason);
	bool ClearMissionAcceptIdempotencyKey(
		const FString& AccountId,
		const FString& MissionId,
		const FString& IdempotencyKey);

	bool GetProfileLoadout(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetGameplayCatalog(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetRaidMapChoices(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool SaveProfileLoadout(
		const FString& ExpectedAccountId,
		int64 ExpectedRevision,
		const FString& ExpectedCatalogVersion,
		const TArray<FProximaGameApiLoadoutSlot>& Slots,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool GetMissionProviderViews(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetProfileSecurityIncidents(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	static bool TryDecodeSecurityProbation(
		const TSharedPtr<FJsonObject>& Body,
		FProximaSecurityProbationState& OutState);
	static bool TryDecodeMissionAvailability(
		const TSharedPtr<FJsonObject>& MissionObject,
		FProximaMissionAvailability& OutAvailability);
	bool AcceptMission(
		const FString& MissionId,
		const FString& ExpectedAccountId,
		const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool RequestRaidAdmission(
		const FString& RaidId,
		const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason,
		TFunction<bool()> IsStillWanted = TFunction<bool()>());
	bool GetAmmoSnapshot(
		const FString& RaidId,
		const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool SubmitAmmoOperation(
		const FString& RaidId,
		const FProximaParticipantId& ParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const TSharedPtr<FJsonObject>& Request,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool AcknowledgeAmmoProjection(
		const FString& RaidId,
		const FProximaParticipantId& ParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const TSharedPtr<FJsonObject>& Request,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool RecoverAmmoOperation(
		const FString& RaidId,
		const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const FGuid& OperationId,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool CompleteAmmoShotEffect(
		const FString& RaidId,
		const FProximaParticipantId& ParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const TSharedPtr<FJsonObject>& Request,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool GetAmmoOutboxOperationIds(
		const FString& RaidId,
		const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId,
		TArray<FGuid>& OutOperationIds,
		FString& OutFailureReason) const;
	bool RequestNpcDeath(
		const FString& RaidId,
		const FProximaNpcDeathEvent& Event,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool GetNpcDeathOutboxEvents(const FString& RaidId, const FGuid& RaidInstanceId,
		TArray<FGuid>& OutEventIds, FString& OutFailureReason) const;
	bool GetNpcDeathOutboxVictimEntityIds(const FString& RaidId, const FGuid& RaidInstanceId,
		TSet<FGuid>& OutVictimEntityIds, FString& OutFailureReason) const;
	bool RetryNpcDeathOutbox(const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool IsNpcDeathRequestInFlight(const FGuid& EventId) const { return InFlightNpcDeaths.Contains(EventId); }
	bool GetNpcDeathOutboxReceipt(const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId,
		TSharedPtr<FJsonObject>& OutReceipt, FString& OutFailureReason) const;
	bool GetNpcDeathCurrentCustody(const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool OpenWorldLootSource(const FString& RaidId, const FString& LootId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool RecoverLootClaimsAndGetInventory(const FString& RaidId, const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool MarkLootClaimReconciledOnServer(const FGuid& OperationId, const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId, const FGuid& ItemId, FString& OutFailureReason);
	bool GetCommittedLootClaimOnServer(const FGuid& OperationId, const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId, const FGuid& ItemId,
		FProximaInventoryDurableTransferRequest& OutRequest,
		FProximaInventoryDurableTransferReceipt& OutReceipt) const;
	bool ReconcileLootClaimJournalAfterInventoryRestore(const FString& RaidId, const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId, FString& OutFailureReason);
	void RetryLootReconciliationAcknowledgments();
	const TArray<FProximaLootRecoveryNotice>& GetPendingLootRecoveryNotices() const { return PendingLootRecoveryNotices; }
	bool ClaimLootCustodyItem(
		const FString& RaidId,
		const FString& CustodyId,
		const FProximaParticipantId& ParticipantId,
		const FGuid& OperationId,
		uint64 ExpectedRevision,
		const FGuid& SourceContainerId,
		const FGuid& DestinationContainerId,
		const FProximaInventoryItem& Item,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool PrepareRaidLoss(const FString& RaidId, FProximaRaidResult& InOutResult, FString& OutFailureReason);
	bool SubmitRaidLoss(const FString& RaidId, const FProximaRaidResult& Result,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool SubmitRaidExtraction(
		const FString& RaidId,
		const FProximaRaidResult& Result,
		const TArray<FProximaInventoryItem>& Items,
		const TMap<FGuid, TSharedPtr<FJsonObject>>& ProvenanceOverrides,
		const TSharedPtr<FJsonObject>& Attestation,
		UProximaInventoryComponent* FencedInventory,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool GetExtractionJournalOperations(const FString& RaidId, TArray<FGuid>& OutOperations, FString& OutFailureReason) const;
	bool RetryJournaledExtraction(const FString& RaidId, const FGuid& Operation, UProximaInventoryComponent* FencedInventory,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool QueryJournaledExtractionStatus(const FString& RaidId, const FGuid& Operation,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	// Authenticated beta service helpers (economy, marketplace, hideout, crafting, insurance,
	// factions/quests, matchmaking, social/voice, and telemetry/crash reporting).
	bool GetEconomyWallet(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetTraderCatalog(const FString& TraderId, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool BuyTraderItem(const FString& TraderId, const FString& OfferId, int32 Quantity,
		const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool SellStashItem(const FString& TraderId, const FGuid& InstanceId, int32 Quantity,
		const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool GetMarketplaceListings(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool CreateMarketplaceListing(const FGuid& InstanceId, int32 Quantity, int64 UnitPrice,
		const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool PurchaseMarketplaceListing(const FString& ListingId, int32 Quantity,
		const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool CancelMarketplaceListing(const FString& ListingId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool GetHideoutState(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool UpgradeHideoutStation(const FString& StationId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetCraftingRecipes(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool ExecuteCraftingRecipe(const FString& RecipeId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool GetInsurancePolicies(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool InsureLoadoutItems(const TArray<FGuid>& ItemInstanceIds, const FString& InsurerId,
		const FString& IdempotencyKey, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool ClaimInsuranceReturns(const FString& PolicyId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool GetFactionStandings(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetQuestCatalog(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool AcceptQuest(const FString& QuestId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool ClaimQuestReward(const FString& QuestId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool EnqueueMatchmaking(FName MapId, const FString& QueueMode, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetMatchmakingTicket(const FString& TicketId, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool CancelMatchmakingTicket(const FString& TicketId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool GetSocialOverview(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool AddFriend(const FString& RecipientAccountId, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool CreateGuild(const FString& GuildName, const FString& GuildTag, const FString& IdempotencyKey,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool GetVoiceSession(FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool SetVoiceChannel(const FString& ChannelId, bool bMuted, bool bDeafened,
		FProximaGameApiCompletion Completion, FString& OutFailureReason);

	bool SubmitTelemetryEvent(const FString& EventName, const FString& Category,
		const TSharedPtr<FJsonObject>& Payload, FProximaGameApiCompletion Completion, FString& OutFailureReason);

private:
	friend class FProximaNpcClaimTransportTest;
	friend class FProximaLootClaimJournalTest;
	friend class FProximaNpcDeathOutboxTest;
	friend class FProximaTravelFailureScopeTest;
	friend class FProximaExtractionJournalTest;
	friend class FProximaAmmoAuthorityTransportTest;
	friend class FProximaAdmissionLivenessTest;
	static bool ValidateAmmoSnapshotContractForTest(const TSharedPtr<FJsonObject>& Response,
		const FString& RaidId, const FString& RaidInstanceId, const FString& ParticipantId,
		const FString& AccountId, const FString& CharacterId);
	static bool ValidateAmmoRecoveryContractForTest(const TSharedPtr<FJsonObject>& Recovery,
		const FString& RaidId, const FString& RaidInstanceId, const FString& ParticipantId,
		const FString& AccountId, const FString& CharacterId, const FString& OperationId,
		const TSharedPtr<FJsonObject>& JournalRequest, const TSharedPtr<FJsonObject>& JournalAckRequest);
	static void ContinueAdmissionAfterLookup(
		const TFunction<bool()>& IsStillWanted,
		TFunction<void()> QueuePost,
		FProximaGameApiCompletion Completion);
	bool PrepareExtractionJournal(const FString& RaidId, const FGuid& Operation,
		const TArray<uint8>& RequestBytes, FString& OutFailureReason);
	bool LoadExtractionJournal(const FString& RaidId, const FGuid& Operation,
		TArray<uint8>& OutBytes, FString& OutFailureReason) const;
	static bool IsValidExtractionStatus(const TSharedPtr<FJsonObject>& Body, const TArray<FString>& ExpectedItems);
	bool PrepareNpcDeathOutbox(const FString& RaidId, const TSharedPtr<FJsonObject>& Request,
		FString& OutFailureReason);
	bool LoadNpcDeathOutbox(const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId,
		TSharedPtr<FJsonObject>& OutJournal, FString& OutFailureReason) const;
	static bool IsValidNpcDeathOutboxRequest(const TSharedPtr<FJsonObject>& Request,
		const FGuid& RaidInstanceId, const FGuid& EventId);
	static bool IsValidNpcDeathOutboxReceipt(const TSharedPtr<FJsonObject>& Request,
		const TSharedPtr<FJsonObject>& Receipt);
	static bool IsValidNpcCurrentCustody(const TSharedPtr<FJsonObject>& Body, const TSharedPtr<FJsonObject>& Receipt,
		const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId);
	bool PrepareLootClaimJournal(const FString& RaidId, const FString& CustodyRoute, const FString& CustodyId,
		const TSharedPtr<FJsonObject>& Request, FString& OutPath, FString& OutFailure);
	bool StoreLootClaimReceipt(const FString& Path, const TSharedPtr<FJsonObject>& Receipt);
	bool PrepareAmmoOperationJournal(
		const FString& RaidId,
		const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId,
		const FString& AccountId,
		const FString& CharacterId,
		const TSharedPtr<FJsonObject>& Request,
		FString& OutPath,
		FString& OutFailureReason);
	bool LoadAmmoOperationJournal(
		const FString& RaidId,
		const FGuid& RaidInstanceId,
		const FProximaParticipantId& ParticipantId,
		const FString& AccountId,
		const FString& CharacterId,
		const FGuid& OperationId,
		TSharedPtr<FJsonObject>& OutJournal,
		FString& OutPath,
		FString& OutFailureReason) const;
	bool StoreAmmoOperationEnvelope(
		const FString& Path,
		const TSharedPtr<FJsonObject>& Recovery,
		FString& OutFailureReason);
	bool StoreAmmoOperationReceipt(
		const FString& Path,
		const TSharedPtr<FJsonObject>& Receipt,
		FString& OutFailureReason);
	bool StoreAmmoProjectionAcknowledgement(
		const FString& Path,
		const TSharedPtr<FJsonObject>& AckRequest,
		const TSharedPtr<FJsonObject>& Acknowledgement,
		FString& OutFailureReason);
	bool StoreAmmoEffectCompletion(
		const FString& Path,
		const TSharedPtr<FJsonObject>& Completion,
		FString& OutFailureReason);
	bool RecordLootClaimConflict(const FString& Path, FName Reason);
	bool ImportLootOperationEnvelope(const TSharedPtr<FJsonObject>& Body, const FString& RaidId,
		const FGuid& RaidInstanceId, const FProximaParticipantId& ParticipantId,
		const FGuid& ExpectedOperation, FString& OutFailure);
	void BeginLootClaimRecovery(const TSharedRef<FProximaLootClaimRecoveryBatch>& Batch);
	void RecoverNextLootClaim(const TSharedRef<FProximaLootClaimRecoveryBatch>& Batch);
	TArray<FProximaLootRecoveryNotice> PendingLootRecoveryNotices;
	TMap<FGuid, FProximaLootReconciliationAck> PendingLootReconciliationAcks;
	TSet<FGuid> InFlightLootReconciliationAcks;

	static bool IsCommittedNpcClaimReceipt(const TSharedPtr<FJsonObject>& Receipt,
		const FString& CustodyId, const FGuid& OperationId, uint64 ExpectedRevision,
		const FGuid& SourceContainerId, const FGuid& DestinationContainerId,
		const FProximaInventoryItem& Item);
	enum class ECredentialScope : uint8
	{
		Player,
		Server
	};

	bool SendAuthenticatedJsonRequest(
		const FString& Verb,
		const FString& Path,
		const TSharedPtr<FJsonObject>& BodyJson,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason,
		ECredentialScope CredentialScope = ECredentialScope::Player);
	void HandleSystemError();
	bool QueueRequest(
		const FString& Method,
		const FString& Path,
		const TSharedPtr<FJsonObject>& RequestBody,
		ECredentialScope CredentialScope,
		FProximaGameApiCompletion Completion,
		FString& OutFailureReason);
	bool QueueBytesRequest(const FString& Method, const FString& Path, const TArray<uint8>* RequestBytes,
		ECredentialScope CredentialScope, FProximaGameApiCompletion Completion, FString& OutFailureReason);
	bool ResolveServiceConfiguration(
		ECredentialScope CredentialScope,
		FString& OutBaseUrl,
		FString& OutBearerToken,
		FString& OutFailureReason) const;
	static bool IsValidServiceId(const FString& Value);
	bool LoadMissionAcceptIdempotencyKeys();
	bool PersistMissionAcceptIdempotencyKeys() const;
	FString GetLocalStateDirectory() const;
	void HandleTravelFailure(UWorld* FailedWorld, ETravelFailure::Type FailureType, const FString& Error);
	void ReplayPendingRaidLosses();
	FString GetRaidLossJournalPath(const FString& RaidId, const FProximaRaidResult& Result) const;

	FName LocalRaidTravelMapId = NAME_None;
	FString LocalRaidAdmissionIdempotencyKey;
	TMap<FString, TMap<FString, FString>> MissionAcceptIdempotencyKeysByAccount;
	bool bMissionAcceptanceJournalHealthy = true;
	FDelegateHandle TravelFailureHandle;
	FDelegateHandle SystemErrorHandle;
	FTSTicker::FDelegateHandle RaidLossRetryTicker;
	TSet<FString> InFlightRaidLosses;
	TSet<FGuid> InFlightNpcDeaths;
	bool bHandlingSystemError = false;
};
