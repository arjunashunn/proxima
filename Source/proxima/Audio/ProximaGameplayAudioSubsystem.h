#pragma once

#include "CoreMinimal.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "ProximaGameplayAudioSubsystem.generated.h"

class AProximaCharacter;
class UProximaAudioSubsystem;

namespace ProximaGameplayAudio
{
	enum class EExtractionNotice : uint8 { None, Hold, Cancel, Complete };

	struct PROXIMA_API FFootstepTracker
	{
		bool Sample(FVector Location, bool bMovingOnGround, float DeltaTime);
		void Reset();
		FVector LastLocation = FVector::ZeroVector;
		float Distance = 0.0f;
		bool bHasLocation = false;
	};

	struct PROXIMA_API FExtractionTracker
	{
		EExtractionNotice Sample(EProximaExtractionState State, int32 Sequence,
			const FString& AttemptId, const FProximaIdempotencyKey& Key,
			const FProximaRaidId& CurrentRaid, const FProximaRaidResult& Result);
		void Reset();
		EProximaExtractionState LastState = EProximaExtractionState::Inactive;
		int32 LastSequence = 0;
		FString LastAttempt;
		FString LastCompletionKey;
		bool bInitialized = false;
	};
}

/**
 * Presentation observer for the primary local player only. It never mutates
 * gameplay, ammo, extraction, authentication or network state.
 */
UCLASS()
class PROXIMA_API UProximaGameplayAudioSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;

private:
	void BindCharacter(AProximaCharacter* Character);
	void UnbindCharacter();
	bool IsCurrentLocalCharacter() const;
	UProximaAudioSubsystem* GetAudio() const;

	UFUNCTION()
	void HandleAcceptedShot(const FProximaAcceptedShot& Shot);

	UFUNCTION()
	void HandleWeaponActionResolved(FGuid RequestId, FName Result);

	UFUNCTION()
	void HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason);

	void HandleHitscanResolved(const FGuid& ShotId, EProximaHitscanResult Result);

	TWeakObjectPtr<AProximaCharacter> TrackedCharacter;
	TWeakObjectPtr<UProximaWeaponComponent> TrackedWeapon;
	TWeakObjectPtr<UProximaHitscanComponent> TrackedHitscan;
	TWeakObjectPtr<UProximaInteractionComponent> TrackedInteraction;
	TWeakObjectPtr<UProximaExtractionComponent> TrackedExtraction;
	FDelegateHandle HitscanResolvedHandle;
	FString LastAlarmRaidId;
	bool bPlayedCivilianHarmAlarm = false;
	ProximaGameplayAudio::FFootstepTracker Footsteps;
	ProximaGameplayAudio::FExtractionTracker Extraction;
};
