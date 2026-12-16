#pragma once

#include "CoreMinimal.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"

class AProximaGameMode;
class FJsonObject;

namespace ProximaNpcEncounter
{
    PROXIMA_API FGuid DeriveDeterministicNpcGuid(const FGuid& RaidId, const FString& SeedKey);

    PROXIMA_API bool ConfigureEncountersFromCatalogOnServer(AProximaGameMode* GameMode,
        const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId, FString& OutFailureReason);

    // Resolves authored map tags on the authoritative server. Ambiguous or missing markers fail closed.
    PROXIMA_API bool ResolveGuardRouteOnServer(const AProximaGuardActor* Guard, FName AreaId,
        FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaGuardPatrolConfig& InOutPatrol);

    // Policies, identities, equipment and patrol tuning are supplied by raid composition.
    PROXIMA_API bool ConfigureGuardFromMarkersOnServer(AProximaGuardActor* Guard, FName AreaId,
        FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaGuardActorConfig Config,
        FProximaGuardActorPolicies Policies);

    PROXIMA_API bool ResolveCivilianRouteOnServer(const AProximaCivilianActor* Civilian, FName AreaId,
        FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaCivilianRoutineConfig& InOutRoutine);

    // Requires an already spawned civilian and real presentation assets supplied by raid composition.
    PROXIMA_API bool ConfigureCivilianFromMarkersOnServer(AProximaCivilianActor* Civilian, FName AreaId,
        FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaCivilianActorConfig Config,
        FProximaCivilianActorPolicies Policies);
}
