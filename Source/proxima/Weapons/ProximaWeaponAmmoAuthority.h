#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace ProximaWeaponAmmoAuthority
{
	struct FAmmoItem
	{
		FString InstanceId;
		FString DefinitionId;
		int64 Quantity = 0;
	};

	struct FMagazine
	{
		FString WeaponInstanceId;
		FString AmmoDefinitionId;
		int32 Capacity = 0;
		int32 LoadedRounds = 0;
		int64 Revision = 0;
	};

	struct FSnapshot
	{
		FString RaidId;
		FString RaidInstanceId;
		FString ParticipantId;
		FString AccountId;
		FString CharacterId;
		int64 LeaseEpoch = 0;
		int64 CustodyRevision = 0;
		FString Digest;
		TArray<FAmmoItem> Items;
		TArray<FMagazine> Magazines;
		TArray<FString> PendingEffectOperationIds;
		TArray<FString> PendingLootOperationIds;
		TArray<FString> PendingProjectionOperationIds;

		bool CanStartOperation() const;
		const FAmmoItem* FindItem(const FString& InstanceId) const;
		const FMagazine* FindMagazine(const FString& WeaponInstanceId) const;
	};

	bool ParseSnapshotResponse(
		const TSharedPtr<FJsonObject>& Response,
		const FString& ExpectedRaidId,
		const FString& ExpectedRaidInstanceId,
		const FString& ExpectedParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const FString& ExpectedWeaponInstanceId,
		const FString& ExpectedWeaponDefinitionId,
		const FString& ExpectedAmmoDefinitionId,
		int32 ExpectedCapacity,
		FSnapshot& OutSnapshot,
		FString& OutFailure);

	bool BuildReloadRequest(
		const FSnapshot& Snapshot,
		const FString& WeaponInstanceId,
		const FString& AmmoDefinitionId,
		int32 RequestedRounds,
		const FGuid& OperationId,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure);

	bool BuildFireRequest(
		const FSnapshot& Snapshot,
		const FString& WeaponInstanceId,
		const FGuid& OperationId,
		const FGuid& EffectId,
		const TSharedPtr<FJsonObject>& EffectPayload,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure);

	bool BuildProjectionAcknowledgement(
		const FSnapshot& CurrentSnapshot,
		const FGuid& OperationId,
		const FString& PayloadDigest,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure);
}
