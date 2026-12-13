#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"
#include "Inventory/ProximaInventoryComponent.h"

class FJsonObject;
struct FProximaRaidRuntimeCatalog;

namespace ProximaRaidServices
{
	bool ParseCurrentInventorySnapshot(const TSharedPtr<FJsonObject>& Body, FName MapId,
		const FGuid& RaidId, const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
		const FProximaRaidRuntimeCatalog& Catalog, TArray<FProximaInventoryItem>& OutItems,
		TMap<FGuid, TSharedPtr<FJsonObject>>& OutProvenance, FString& OutFailure);
	bool ValidateLiveLootSnapshotProvenance(const TArray<FProximaInventoryItem>& Items,
		const TMap<FGuid, TSharedPtr<FJsonObject>>& Current,
		const TMap<FGuid, TSharedPtr<FJsonObject>>& Previous,
		const FProximaInventoryDurableTransferRequest& Request);
}
