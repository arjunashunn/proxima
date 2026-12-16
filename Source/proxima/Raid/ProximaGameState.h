#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Core/ProximaTypes.h"
#include "Raid/ProximaRaidResult.h"
#include "ProximaGameState.generated.h"

UENUM(BlueprintType)
enum class EProximaRaidPhase : uint8
{
	Creating,
	WaitingPlayers,
	Active,
	Paused,
	Closing,
	Complete,
	Aborted
};

UENUM(BlueprintType)
enum class EProximaFrontendMode : uint8
{
	Title,
	AdmissionPending,
	Raid,
	Results,
	Rejected
};

UENUM(BlueprintType)
enum class EProximaProviderReadiness : uint8
{
	Unknown,
	Available,
	Eliminated,
	Unavailable
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaProviderReadiness
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Provider")
	EProximaProviderReadiness Status = EProximaProviderReadiness::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Provider")
	FString RaidInstanceId;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Provider")
	FString ProviderId;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Provider")
	FString DisplayName;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Provider")
	FString Reason;
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaActiveBossStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	FName BossId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	FString Title;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	float Health = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	float MaxHealth = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	bool bAlive = false;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	FName CurrentPhase = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Boss")
	int32 DeckIndex = 0;
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaActiveDynamicEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Event")
	FName EventId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Event")
	FString DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Event")
	FString Description;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Event")
	float RemainingSeconds = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Event")
	bool bActive = false;
};

UCLASS()
class PROXIMA_API AProximaGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AProximaGameState();

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	FProximaRaidId RaidInstanceId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	EProximaRaidPhase RaidPhase = EProximaRaidPhase::Creating;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	int32 RaidSequence = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Frontend")
	EProximaFrontendMode FrontendMode = EProximaFrontendMode::Title;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Frontend")
	FString FrontendFailureReason;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Frontend")
	FString FrontendStatusMessage;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Provider")
	FProximaProviderReadiness ProviderReadiness;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Provider")
	FString ActiveProviderId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Provider")
	FString ActiveProviderDisplayName;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Security")
	bool bCivilianHarmAlertActive = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Security")
	FString CivilianHarmAlertMessage;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Boss")
	TArray<FProximaActiveBossStatus> ActiveBosses;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Event")
	FProximaActiveDynamicEvent ActiveDynamicEvent;

	UFUNCTION(BlueprintPure, Category = "Proxima|Provider")
	EProximaProviderReadiness GetProviderReadinessStatus() const { return ProviderReadiness.Status; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Provider")
	FString GetActiveProviderId() const { return ActiveProviderId; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Provider")
	FString GetActiveProviderDisplayName() const { return ActiveProviderDisplayName; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Security")
	bool IsCivilianHarmAlertActive() const { return bCivilianHarmAlertActive; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Security")
	FString GetCivilianHarmAlertMessage() const { return CivilianHarmAlertMessage; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Boss")
	const TArray<FProximaActiveBossStatus>& GetActiveBosses() const { return ActiveBosses; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Boss")
	bool HasActiveBoss() const;

	UFUNCTION(BlueprintPure, Category = "Proxima|Boss")
	FProximaActiveBossStatus GetPrimaryActiveBoss() const;

	UFUNCTION(BlueprintPure, Category = "Proxima|Event")
	const FProximaActiveDynamicEvent& GetActiveDynamicEvent() const { return ActiveDynamicEvent; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Event")
	bool IsDynamicEventActive() const { return ActiveDynamicEvent.bActive; }

	// Server-local result history; intentionally not reflected or replicated.
	TArray<FProximaRaidResult> FinalizedRaidResults;

private:
	friend class AProximaGameMode;
	friend class FProximaProviderReadinessResetTest;

	void SetAuthoritativeRaidState(const FProximaRaidId& NewRaidInstanceId, EProximaRaidPhase NewPhase, int32 NewSequence);
	void SetAuthoritativeFrontendMode(
		EProximaFrontendMode NewMode,
		const FString& FailureReason = FString(),
		const FString& StatusMessage = FString());
	void SetAuthoritativeProviderReadiness(const FProximaProviderReadiness& Value);
	void SetAuthoritativeCivilianHarmAlert(bool bActive, const FString& Message = FString());
	void SetAuthoritativeActiveBosses(const TArray<FProximaActiveBossStatus>& InBosses);
	void SetAuthoritativeActiveDynamicEvent(const FProximaActiveDynamicEvent& InEvent);
	bool AddAuthoritativeRaidResult(const FProximaRaidResult& Result);

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};
