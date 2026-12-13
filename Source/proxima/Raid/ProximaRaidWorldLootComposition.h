#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"

class AProximaGameMode;
class FJsonObject;
class UProximaGameApiSubsystem;

DECLARE_DELEGATE_TwoParams(FProximaWorldLootCompositionCompletion, bool, const FString&);

namespace ProximaRaidServices
{
	bool ComposeCatalogWorldLoot(AProximaGameMode* GameMode, UProximaGameApiSubsystem* Api,
		const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId,
		const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
		FProximaWorldLootCompositionCompletion Completion, FString& OutFailure);
}
