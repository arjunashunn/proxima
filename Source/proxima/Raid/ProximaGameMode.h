#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidResult.h"
#include "ProximaGameMode.generated.h"

class AController;
class APlayerController;
class APawn;
class UProximaExtractionComponent;

UCLASS()
class PROXIMA_API AProximaGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AProximaGameMode();

	virtual void BeginPlay() override;
	virtual void Logout(AController* Exiting) override;

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool TransitionRaidPhase(EProximaRaidPhase NewPhase);

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool ActivateRaid();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool BeginRaidClosing();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool CompleteRaid();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool AbortRaid();

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Raid")
	bool FinalizeParticipantOutcome(UProximaExtractionComponent* Participant, EProximaRaidOutcome Outcome, const FString& Reason);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Raid", meta = (DisplayName = "Finalize Participant Outcome By Id"))
	bool FinalizeParticipantOutcomeById(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason);

	// Server-side membership and current eligibility, derived from the possessed pawn.
	bool IsActiveParticipant(const APawn* Pawn) const;
	bool RegisterLootInstanceOnServer(const FGuid& RaidId, const FGuid& ItemInstanceId);

private:
	friend class UProximaExtractionComponent;
	friend class FProximaRaidLifecycleTest;

	static bool IsTransitionAllowed(EProximaRaidPhase CurrentPhase, EProximaRaidPhase NewPhase);
	static bool CanFinalizeRaid(int32 RegisteredParticipantCount, int32 FinalizedParticipantCount);
	AProximaGameState* GetProximaGameState() const;
	bool RegisterParticipant(UProximaExtractionComponent* Participant);
	bool HasEligibleParticipant() const;
	bool FindParticipantId(const UProximaExtractionComponent* Participant, FProximaParticipantId& OutParticipantId) const;
	bool RecordExtractionOutcome(UProximaExtractionComponent* Participant);
	bool StoreFinalizedResult(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason, const FProximaIdempotencyKey& IdempotencyKey);
	bool TransitionRaidPhaseInternal(EProximaRaidPhase NewPhase, const TCHAR* ExtractionCancellationReason);
	void UpdateRaidCompletionState();
	bool FinalizeUnresolvedParticipants(EProximaRaidOutcome Outcome, const FString& Reason);
	void CancelActiveExtractions(const TCHAR* Reason);

	TMap<FString, TWeakObjectPtr<UProximaExtractionComponent>> RegisteredParticipants;
	TMap<TWeakObjectPtr<APlayerController>, FProximaParticipantId> ParticipantIdsByController;
	TMap<FString, FProximaRaidResult> FinalizedResults;
	TSet<FGuid> LootInstanceIds;
};
