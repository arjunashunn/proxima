#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidResult.h"
#include "ProximaGameMode.generated.h"

class AController;
class AProximaCharacter;
class APlayerController;
class APawn;
class UProximaExtractionComponent;
class FProximaExtractionEligibilityCheck;
class FProximaHitscanShotValidator;
class FProximaWeaponEligibilityCheck;

// Server-only, synchronous, side-effect-free admission policy for an identity already authenticated by its issuer.
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaRaidParticipantAdmissionPolicy, const FProximaRaidId&, const FProximaParticipantId&);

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

	// Trusted C++ server composition entry point. The caller supplies an identity already authenticated
	// by its issuer; this method checks raid admission but does not authenticate or derive that identity.
	// All policies are required and server-injected. A configured extraction endpoint must exist in the
	// current map; weapon/loadout provisioning remains owned by its existing server subsystem.
	// Weapon and extraction delegates are retained by their owning objects, so captured state must outlive them.
	bool BootstrapAuthenticatedParticipant(
		AProximaCharacter* Character,
		const FProximaParticipantId& AuthenticatedParticipantId,
		const FGuid& WeaponInstanceId,
		const FProximaRaidParticipantAdmissionPolicy& AdmissionPolicy,
		const FProximaWeaponEligibilityCheck& WeaponPolicy,
		const FProximaHitscanShotValidator& ShotPolicy,
		const FProximaExtractionEligibilityCheck& ExtractionPolicy);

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
