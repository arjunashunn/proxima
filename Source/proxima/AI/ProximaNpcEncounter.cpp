#include "AI/ProximaNpcEncounter.h"

#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Raid/ProximaGameMode.h"

namespace
{
    bool ResolveUniqueWaypoint(UWorld* World, FName AreaTag, FName MarkerTag, FVector& OutLocation)
    {
        const ATargetPoint* Found = nullptr;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            const AActor* Candidate = *It;
            if (!IsValid(Candidate) || !Candidate->ActorHasTag(AreaTag) || !Candidate->ActorHasTag(MarkerTag))
            {
                continue;
            }
            if (Found || !Candidate->IsA<ATargetPoint>())
            {
                return false;
            }
            Found = CastChecked<ATargetPoint>(Candidate);
        }
        if (!Found || Found->GetActorLocation().ContainsNaN())
        {
            return false;
        }
        OutLocation = Found->GetActorLocation();
        return true;
    }
    bool ResolveRouteOnServer(const AActor* Npc, FName AreaId, FName PostMarker,
        const TArray<FName>& WaypointMarkers, TArray<FVector>& OutWaypoints)
    {
        UWorld* World = IsValid(Npc) ? Npc->GetWorld() : nullptr;
        if (!IsValid(Npc) || !Npc->HasAuthority() || !World || World->GetNetMode() == NM_Client ||
            !World->GetAuthGameMode<AProximaGameMode>() || AreaId.IsNone() || PostMarker.IsNone() ||
            WaypointMarkers.IsEmpty() || Npc->GetActorLocation().ContainsNaN())
        {
            return false;
        }

        const FName AreaTag(*FString::Printf(TEXT("ShipLayout.%s"), *AreaId.ToString()));
        const FName PostTag(*FString::Printf(TEXT("ShipMarker.%s"), *PostMarker.ToString()));
        if (!Npc->ActorHasTag(AreaTag) || !Npc->ActorHasTag(PostTag))
        {
            return false;
        }
        int32 PostCount = 0;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (IsValid(*It) && It->ActorHasTag(AreaTag) && It->ActorHasTag(PostTag))
            {
                ++PostCount;
            }
        }
        if (PostCount != 1)
        {
            return false;
        }

        TSet<FName> SeenMarkers;
        TArray<FVector> Waypoints;
        for (const FName Marker : WaypointMarkers)
        {
            FVector Location;
            if (Marker.IsNone() || Marker == PostMarker || SeenMarkers.Contains(Marker) ||
                !ResolveUniqueWaypoint(World, AreaTag,
                    FName(*FString::Printf(TEXT("ShipMarker.%s"), *Marker.ToString())), Location))
            {
                return false;
            }
            SeenMarkers.Add(Marker);
            Waypoints.Add(Location);
        }

        OutWaypoints = MoveTemp(Waypoints);
        return true;
    }
}

bool ProximaNpcEncounter::ResolveGuardRouteOnServer(const AProximaGuardActor* Guard, FName AreaId,
    FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaGuardPatrolConfig& InOutPatrol)
{
    TArray<FVector> Waypoints;
    if (!ResolveRouteOnServer(Guard, AreaId, PostMarker, WaypointMarkers, Waypoints))
    {
        return false;
    }
    FProximaGuardPatrolConfig Resolved = InOutPatrol;
    Resolved.bHasPost = true;
    Resolved.Post = Guard->GetActorLocation();
    Resolved.Waypoints = MoveTemp(Waypoints);
    if (!Resolved.IsValid())
    {
        return false;
    }
    InOutPatrol = MoveTemp(Resolved);
    return true;
}

bool ProximaNpcEncounter::ConfigureGuardFromMarkersOnServer(AProximaGuardActor* Guard, FName AreaId,
    FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaGuardActorConfig Config,
    FProximaGuardActorPolicies Policies)
{
    if (!ResolveGuardRouteOnServer(Guard, AreaId, PostMarker, WaypointMarkers, Config.Patrol))
    {
        return false;
    }
    Config.bEnablePatrol = true;
    return Guard->ConfigureGuard(Config, MoveTemp(Policies));
}

bool ProximaNpcEncounter::ResolveCivilianRouteOnServer(const AProximaCivilianActor* Civilian, FName AreaId,
    FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaCivilianRoutineConfig& InOutRoutine)
{
    TArray<FVector> Waypoints;
    if (!ResolveRouteOnServer(Civilian, AreaId, PostMarker, WaypointMarkers, Waypoints))
    {
        return false;
    }
    FProximaCivilianRoutineConfig Resolved = InOutRoutine;
    Resolved.Post = Civilian->GetActorLocation();
    Resolved.Waypoints = MoveTemp(Waypoints);
    if (!Resolved.IsValid())
    {
        return false;
    }
    InOutRoutine = MoveTemp(Resolved);
    return true;
}

bool ProximaNpcEncounter::ConfigureCivilianFromMarkersOnServer(AProximaCivilianActor* Civilian, FName AreaId,
    FName PostMarker, const TArray<FName>& WaypointMarkers, FProximaCivilianActorConfig Config,
    FProximaCivilianActorPolicies Policies)
{
    return ResolveCivilianRouteOnServer(Civilian, AreaId, PostMarker, WaypointMarkers, Config.Routine) &&
        Civilian->ConfigureCivilian(Config, MoveTemp(Policies));
}
