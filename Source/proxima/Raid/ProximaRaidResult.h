#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"
#include "ProximaRaidResult.generated.h"

UENUM(BlueprintType)
enum class EProximaRaidOutcome : uint8
{
	Extracted,
	Killed,
	Abandoned,
	Disconnected,
	Aborted,
	ServerStopped
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaRaidResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	int32 SchemaVersion = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	int32 ResultVersion = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	FProximaRaidId RaidInstanceId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	FProximaParticipantId ParticipantId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	EProximaRaidOutcome Outcome = EProximaRaidOutcome::Aborted;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	FString Reason;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	FString LootSnapshotRef;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	int32 FinalizedSequence = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	FProximaIdempotencyKey IdempotencyKey;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid Result")
	double FinalizedAtServerTime = 0.0;
};
