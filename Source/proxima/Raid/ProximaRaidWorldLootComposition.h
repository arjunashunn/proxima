#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"

class AProximaGameMode;
class AProximaCharacter;
class AProximaLootSource;
class FJsonObject;
class UProximaGameApiSubsystem;

DECLARE_DELEGATE_TwoParams(FProximaWorldLootCompositionCompletion, bool, const FString&);

namespace ProximaRaidServices
{
	// Conservative spatial certificate only: no navigation, admission, source
	// placement, or future dynamic-obstacle guarantee. Never moves the player.
	// Route certification also needs built player-agent nav, a complete supported
	// path, and standing collision/floor validation along the entire path.
	bool HasWorldLootStandingInteractionAt(AProximaCharacter* Witness, AProximaLootSource* Source,
		const FVector& CapsuleCenter, FString& OutFailure);

	// Conservative physical route certificate on one flat, static box floor.
	// This alone does not establish a navigation path or loot interaction.
	bool HasClearFlatStandingRoute(AProximaCharacter* Witness, const TArray<FVector>& Centers, FString& OutFailure);

	// Accepts direct interaction or a conservatively certified player-agent route.
	bool ValidateWorldLootPlacement(AProximaCharacter* Witness, AProximaLootSource* Source, FString& OutFailure);

	bool ComposeCatalogWorldLoot(AProximaGameMode* GameMode, UProximaGameApiSubsystem* Api,
		const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId,
		const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
		FProximaWorldLootCompositionCompletion Completion, FString& OutFailure);
}
