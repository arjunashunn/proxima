#include "AI/ProximaNpcEncounter.h"

#include "Animation/AnimInstance.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Core/ProximaLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Misc/SecureHash.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

namespace
{
    FGuid MakeDeterministicNpcGuid(const FGuid& RaidId, const FString& SeedKey)
    {
        const FString Material = FString::Printf(TEXT("%s|%s"),
            *RaidId.ToString(EGuidFormats::DigitsLower), *SeedKey);
        FTCHARToUTF8 Utf8(*Material);
        uint8 Hash[FSHA1::DigestSize];
        FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash);
        uint32 A = (static_cast<uint32>(Hash[0]) << 24) | (static_cast<uint32>(Hash[1]) << 16) |
            (static_cast<uint32>(Hash[2]) << 8) | static_cast<uint32>(Hash[3]);
        uint32 B = (static_cast<uint32>(Hash[4]) << 24) | (static_cast<uint32>(Hash[5]) << 16) |
            (static_cast<uint32>(Hash[6]) << 8) | static_cast<uint32>(Hash[7]);
        uint32 C = (static_cast<uint32>(Hash[8]) << 24) | (static_cast<uint32>(Hash[9]) << 16) |
            (static_cast<uint32>(Hash[10]) << 8) | static_cast<uint32>(Hash[11]);
        uint32 D = (static_cast<uint32>(Hash[12]) << 24) | (static_cast<uint32>(Hash[13]) << 16) |
            (static_cast<uint32>(Hash[14]) << 8) | static_cast<uint32>(Hash[15]);
        // Set deterministic v5 version/variant bits so result is always a valid non-zero canonical GUID.
        B = (B & 0xFFFF0FFFu) | 0x00005000u;
        C = (C & 0x3FFFFFFFu) | 0x80000000u;
        FGuid Result(A, B, C, D);
        if (!Result.IsValid())
        {
            Result = FGuid(1u, B, C, D);
        }
        return Result;
    }
    bool Text(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out)
    {
        return Object.IsValid() && Object->TryGetStringField(Key, Out) && !Out.IsEmpty() &&
            Out.Len() <= 256 && Out == Out.TrimStartAndEnd();
    }

    bool Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Min, double Max,
        float& Out, bool bInteger = false)
    {
        double Value = 0;
        if (!Object.IsValid() || !Object->HasTypedField<EJson::Number>(Key) ||
            !Object->TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) ||
            Value < Min || Value > Max || (bInteger && FMath::FloorToDouble(Value) != Value))
        {
            return false;
        }
        Out = static_cast<float>(Value);
        return true;
    }

    TSharedPtr<FJsonObject> ObjectField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
    {
        const TSharedPtr<FJsonObject>* Result = nullptr;
        return Object.IsValid() && Object->TryGetObjectField(Key, Result) && Result
            ? *Result : nullptr;
    }

    bool ParsePresentation(const TSharedPtr<FJsonObject>& Record, TObjectPtr<USkeletalMesh>& Mesh,
        TSubclassOf<UAnimInstance>& Animation, FTransform& OutTransform)
    {
        FString MeshPath, AnimationPath;
        const TSharedPtr<FJsonObject> Presentation = ObjectField(Record, TEXT("presentation"));
        if (!Text(Presentation, TEXT("character_mesh_asset"), MeshPath) ||
            !Text(Presentation, TEXT("animation_class"), AnimationPath) ||
            !MeshPath.StartsWith(TEXT("/Game/")) || !AnimationPath.StartsWith(TEXT("/Game/")))
        {
            return false;
        }
        Mesh = LoadObject<USkeletalMesh>(nullptr, *MeshPath);
        Animation = LoadClass<UAnimInstance>(nullptr, *AnimationPath);
        const TArray<TSharedPtr<FJsonValue>>* Transform = nullptr;
        if (!IsValid(Mesh.Get()) || !Animation ||
            !Presentation->TryGetArrayField(TEXT("mesh_relative_transform"), Transform) ||
            !Transform || Transform->Num() != 7)
        {
            return false;
        }
        double V[7];
        for (int32 Index = 0; Index < 7; ++Index)
        {
            if (!(*Transform)[Index].IsValid() || (*Transform)[Index]->Type != EJson::Number ||
                !(*Transform)[Index]->TryGetNumber(V[Index]) || !FMath::IsFinite(V[Index]) ||
                FMath::Abs(V[Index]) > 10000)
            {
                return false;
            }
        }
        if (V[6] <= 0) return false;
        OutTransform = FTransform(FRotator(V[3], V[4], V[5]),
            FVector(V[0], V[1], V[2]), FVector(V[6]));
        return true;
    }

    bool ParseWaypoints(const TSharedPtr<FJsonObject>& Record, TArray<FName>& OutWaypoints)
    {
        const TArray<TSharedPtr<FJsonValue>>* Waypoints = nullptr;
        if (!Record->TryGetArrayField(TEXT("waypoint_markers"), Waypoints) ||
            !Waypoints || Waypoints->IsEmpty() || Waypoints->Num() > 64) return false;
        for (const TSharedPtr<FJsonValue>& Value : *Waypoints)
        {
            FString Marker;
            if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Marker) ||
                Marker.IsEmpty() || Marker.Len() > 128 || Marker != Marker.TrimStartAndEnd()) return false;
            OutWaypoints.Add(FName(*Marker));
        }
        return true;
    }

    bool ParseGuard(const TSharedPtr<FJsonObject>& Catalog, const TSharedPtr<FJsonObject>& Record,
        AProximaGameMode* GameMode, const FGuid& RaidId, FProximaGuardActorConfig& Config,
        FName& OutPost, TArray<FName>& OutWaypoints)
    {
        FString Role, Seed, Post, WeaponId, AmmoId, Policy;
        if (!Text(Record, TEXT("role"), Role) || Role != TEXT("security_guard") ||
            !Text(Record, TEXT("npc_entity_seed"), Seed) ||
            !Text(Record, TEXT("post_marker"), Post) ||
            !Text(Record, TEXT("weapon_definition_id"), WeaponId) ||
            !Text(Record, TEXT("ammo_definition_id"), AmmoId) ||
            !Text(Record, TEXT("corpse_drop_policy"), Policy) || Policy != TEXT("exact_equipment_on_death") ||
            !ParsePresentation(Record, Config.CharacterMesh, Config.AnimationClass, Config.MeshRelativeTransform) ||
            !ParseWaypoints(Record, OutWaypoints))
        {
            return false;
        }
        OutPost = FName(*Post);

        const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
        if (!Catalog->TryGetArrayField(TEXT("items"), Items) || !Items) return false;
        TSharedPtr<FJsonObject> Weapon;
        for (const TSharedPtr<FJsonValue>& Value : *Items)
        {
            const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object
                ? Value->AsObject() : nullptr;
            FString Definition;
            if (Text(Item, TEXT("definition_id"), Definition) && Definition == WeaponId)
            {
                if (Weapon.IsValid()) return false;
                Weapon = ObjectField(Item, TEXT("weapon"));
            }
        }
        FString WeaponAmmo, Channel, Rewind;
        float Capacity, Initial, Transactions;
        if (!Text(Weapon, TEXT("ammo_definition_id"), WeaponAmmo) || WeaponAmmo != AmmoId ||
            !Text(Weapon, TEXT("channel"), Channel) || Channel != TEXT("ECC_Visibility") ||
            !Text(Weapon, TEXT("rewind_policy"), Rewind) || Rewind != TEXT("none") ||
            !Number(Weapon, TEXT("capacity"), 1, 1000, Capacity, true) ||
            !Number(Weapon, TEXT("initial_ammo"), 0, Capacity, Initial, true) ||
            !Number(Weapon, TEXT("max_shot_transactions"), 1, 100000, Transactions, true) ||
            !Number(Weapon, TEXT("fire_interval"), 0.01, 60, Config.WeaponFireInterval) ||
            !Number(Weapon, TEXT("reload_duration"), 0.01, 60, Config.ReloadDuration) ||
            !Number(Weapon, TEXT("range"), 1, 100000, Config.HitscanRange) ||
            !Number(Weapon, TEXT("damage"), 0.01, 10000, Config.HitscanDamage) ||
            !Weapon->TryGetBoolField(TEXT("approved_trace_policy"), Config.bApprovedTracePolicy) ||
            !Weapon->TryGetBoolField(TEXT("no_mitigation"), Config.bApprovedNoMitigation)) return false;
        Config.Capacity = static_cast<int32>(Capacity);
        Config.InitialAmmo = static_cast<int32>(Initial);
        Config.MaxShotTransactions = static_cast<int32>(Transactions);
        Config.HitscanChannel = ECC_Visibility;
        Config.WeaponDefinition = FName(*WeaponId);
        Config.AmmoDefinition = FName(*AmmoId);
        Config.RaidId = RaidId;
        if (!GameMode->IsLootItemDefinitionApprovedOnServer(Config.WeaponDefinition, 1)) return false;

        const TArray<TSharedPtr<FJsonValue>>* Equipment = nullptr;
        if (!Record->TryGetArrayField(TEXT("additional_equipment"), Equipment) ||
            !Equipment || Equipment->Num() > 63) return false;
        for (const TSharedPtr<FJsonValue>& Value : *Equipment)
        {
            const TSharedPtr<FJsonObject> Object = Value.IsValid() && Value->Type == EJson::Object
                ? Value->AsObject() : nullptr;
            FString Definition;
            float Quantity;
            if (!Text(Object, TEXT("definition_id"), Definition) ||
                !Number(Object, TEXT("quantity"), 1, 1000000, Quantity, true) ||
                !GameMode->IsLootItemDefinitionApprovedOnServer(FName(*Definition), static_cast<int32>(Quantity)))
                return false;
            FProximaInventoryItem Item;
            Item.DefinitionId = FName(*Definition);
            Item.Quantity = static_cast<int32>(Quantity);
            Item.RaidInstanceId = RaidId;
            Item.ProvenanceSource = TEXT("NpcEquipment");
            Config.AdditionalEquipmentItems.Add(Item);
        }
        const TSharedPtr<FJsonObject> Behavior = ObjectField(Record, TEXT("behavior"));
        const TSharedPtr<FJsonObject> Actor = ObjectField(Record, TEXT("actor"));
        const TSharedPtr<FJsonObject> Patrol = ObjectField(Record, TEXT("patrol"));
        float Candidates;
        FString Incoming, Obstacle;
        if (!Number(Behavior, TEXT("sight_range_cm"), 1, 100000, Config.Behavior.SightRange) ||
            !Number(Behavior, TEXT("attack_range_cm"), 1, 100000, Config.Behavior.AttackRange) ||
            !Number(Behavior, TEXT("sense_interval_seconds"), 0.01, 60, Config.Behavior.SenseInterval) ||
            !Number(Behavior, TEXT("attack_interval_seconds"), 0.01, 60, Config.Behavior.AttackInterval) ||
            !Number(Behavior, TEXT("retry_interval_seconds"), 0.01, 60, Config.Behavior.RetryInterval) ||
            !Number(Behavior, TEXT("warning_interval_seconds"), 0.01, 60, Config.Behavior.WarningInterval) ||
            !Number(Behavior, TEXT("max_candidates"), 1, 64, Candidates, true) ||
            !Number(Actor, TEXT("initial_health"), 0.01, 100000, Config.InitialHealth) ||
            !Number(Actor, TEXT("max_accepted_damage"), 0.01, 100000, Config.MaxAcceptedDamage) ||
            !Number(Actor, TEXT("collision_radius_cm"), 0.01, 1000, Config.CollisionRadius) ||
            !Text(Actor, TEXT("incoming_damage_channel"), Incoming) || Incoming != TEXT("ECC_Visibility") ||
            !Number(Patrol, TEXT("speed_cm_per_second"), 0.01, 10000, Config.Patrol.Speed) ||
            !Number(Patrol, TEXT("acceptance_radius_cm"), 0.01, 10000, Config.Patrol.AcceptanceRadius) ||
            !Number(Patrol, TEXT("waypoint_pause_seconds"), 0, 3600, Config.Patrol.WaypointPause) ||
            !Number(Patrol, TEXT("nav_surface_offset_cm"), 0, 10000, Config.Patrol.NavSurfaceOffset) ||
            !Text(Patrol, TEXT("obstacle_trace_channel"), Obstacle) || Obstacle != TEXT("ECC_Visibility"))
            return false;
        Config.Behavior.MaxCandidates = static_cast<int32>(Candidates);
        // Ensure shorter-range Helios weapons (e.g. shotguns/pistols/SMGs) do not fail guard validation when
        // an encounter's nominal attack_range_cm exceeds the catalog weapon's effective range.
        if (Config.Behavior.AttackRange > Config.HitscanRange)
        {
            Config.Behavior.AttackRange = Config.HitscanRange;
        }
        if (Config.Behavior.SightRange < Config.Behavior.AttackRange)
        {
            Config.Behavior.SightRange = Config.Behavior.AttackRange;
        }
        Config.IncomingDamageChannel = ECC_Visibility;
        Config.Patrol.ObstacleTraceChannel = ECC_Visibility;
        return true;
    }

    bool ParseProvider(const TSharedPtr<FJsonObject>& Catalog, const TSharedPtr<FJsonObject>& Record,
        const FGuid& RaidId, FProximaCivilianActorConfig& Config, FName& OutAnchor,
        FName& OutPost, TArray<FName>& OutWaypoints)
    {
        FString Provider, RootProvider, NpcId, Anchor, Post, Incoming, Obstacle;
        const TSharedPtr<FJsonObject> Actor = ObjectField(Record, TEXT("actor"));
        const TSharedPtr<FJsonObject> Routine = ObjectField(Record, TEXT("routine"));
        if (!Text(Record, TEXT("provider_id"), Provider) || !Text(Catalog, TEXT("provider_id"), RootProvider) ||
            Provider != RootProvider || !Text(Record, TEXT("npc_provider_id"), NpcId) ||
            !Text(Record, TEXT("post_anchor_marker"), Anchor) ||
            !Text(Record, TEXT("actor_post_marker"), Post) || Anchor == Post ||
            !ParsePresentation(Record, Config.CharacterMesh, Config.AnimationClass, Config.MeshRelativeTransform) ||
            !ParseWaypoints(Record, OutWaypoints) ||
            !Number(Actor, TEXT("initial_health"), 0.01, 100000, Config.InitialHealth) ||
            !Number(Actor, TEXT("max_accepted_damage"), 0.01, 100000, Config.MaxAcceptedDamage) ||
            !Number(Actor, TEXT("collision_radius_cm"), 0.01, 1000, Config.CollisionRadius) ||
            !Text(Actor, TEXT("incoming_damage_channel"), Incoming) || Incoming != TEXT("ECC_Visibility") ||
            !Number(Routine, TEXT("speed_cm_per_second"), 0.01, 10000, Config.Routine.Speed) ||
            !Number(Routine, TEXT("acceptance_radius_cm"), 0.01, 10000, Config.Routine.AcceptanceRadius) ||
            !Number(Routine, TEXT("waypoint_pause_seconds"), 0.01, 3600, Config.Routine.WaypointPause) ||
            !Number(Routine, TEXT("nav_surface_offset_cm"), 0, 10000, Config.Routine.NavSurfaceOffset) ||
            !Text(Routine, TEXT("obstacle_trace_channel"), Obstacle) || Obstacle != TEXT("ECC_Visibility"))
        {
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>>* MissionIds = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Missions = nullptr;
        if (!Record->TryGetArrayField(TEXT("mission_ids"), MissionIds) || !MissionIds || MissionIds->IsEmpty() ||
            !Catalog->TryGetArrayField(TEXT("missions"), Missions) || !Missions) return false;
        TSet<FString> Seen;
        for (const TSharedPtr<FJsonValue>& Value : *MissionIds)
        {
            FString Id;
            if (!Value.IsValid() || Value->Type != EJson::String || !Value->TryGetString(Id) ||
                Id.IsEmpty() || Seen.Contains(Id)) return false;
            Seen.Add(Id);
            int32 Matches = 0;
            for (const TSharedPtr<FJsonValue>& MissionValue : *Missions)
            {
                const TSharedPtr<FJsonObject> Mission =
                    MissionValue.IsValid() && MissionValue->Type == EJson::Object ? MissionValue->AsObject() : nullptr;
                FString MissionId, MissionNpc;
                if (Text(Mission, TEXT("mission_id"), MissionId) && MissionId == Id &&
                    Text(Mission, TEXT("npc_provider_id"), MissionNpc) && MissionNpc == NpcId) ++Matches;
            }
            if (Matches != 1) return false;
        }
        Config.RaidId = RaidId;
        Config.MissionProviderId = Provider;
        Config.IncomingDamageChannel = ECC_Visibility;
        Config.Routine.ObstacleTraceChannel = ECC_Visibility;
        OutAnchor = FName(*Anchor);
        OutPost = FName(*Post);
        return true;
    }

    struct FStagedCivilian
    {
        AProximaCivilianActor* Actor = nullptr;
        bool bCommitted = false;
        ~FStagedCivilian()
        {
            if (!bCommitted && IsValid(Actor)) Actor->Destroy();
        }
    };

    bool ConfigureProvider(UWorld* World, AProximaGameMode* GameMode, const TSharedPtr<FJsonObject>& Catalog,
        const TSharedPtr<FJsonObject>& Record, FName MapId, const FGuid& RaidId,
        const TSet<FGuid>& DeadVictimIds, FStagedCivilian& Staged)
    {
        FProximaCivilianActorConfig Config;
        FName Anchor, Post;
        TArray<FName> Waypoints;
        if (!ParseProvider(Catalog, Record, RaidId, Config, Anchor, Post, Waypoints)) return false;
        FString NpcProviderId;
        Record->TryGetStringField(TEXT("npc_provider_id"), NpcProviderId);
        Config.NpcEntityId = MakeDeterministicNpcGuid(RaidId,
            FString::Printf(TEXT("provider|%s|%s"), *Config.MissionProviderId, *NpcProviderId));
        if (DeadVictimIds.Contains(Config.NpcEntityId))
        {
            // Respect already-committed civilian death on resumed admission; do not respawn.
            return true;
        }
        const FName AreaTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
        const FName AnchorTag(*FString::Printf(TEXT("ShipMarker.%s"), *Anchor.ToString()));
        const FName PostTag(*FString::Printf(TEXT("ShipMarker.%s"), *Post.ToString()));
        ATargetPoint* AnchorActor = nullptr;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (!IsValid(*It) || !It->ActorHasTag(AreaTag)) continue;
            if (It->ActorHasTag(PostTag)) return false;
            if (!It->ActorHasTag(AnchorTag)) continue;
            if (AnchorActor || !It->IsA<ATargetPoint>()) return false;
            AnchorActor = CastChecked<ATargetPoint>(*It);
        }
        if (!AnchorActor || AnchorActor->GetActorLocation().ContainsNaN()) return false;
        FActorSpawnParameters Parameters;
        Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Staged.Actor = World->SpawnActor<AProximaCivilianActor>(AnchorActor->GetActorLocation(),
            AnchorActor->GetActorRotation(), Parameters);
        if (!IsValid(Staged.Actor)) return false;
        Staged.Actor->Tags.Add(AreaTag);
        Staged.Actor->Tags.Add(PostTag);
        FProximaCivilianActorPolicies Policies;
        Policies.ResolveInstigator = GameMode->MakeNpcDeathInstigatorResolverOnServer();
        Policies.NpcDeath = GameMode->MakeNpcDeathHandlerOnServer();
        return ProximaNpcEncounter::ConfigureCivilianFromMarkersOnServer(
            Staged.Actor, MapId, Post, Waypoints, Config, MoveTemp(Policies));
    }
}

FGuid ProximaNpcEncounter::DeriveDeterministicNpcGuid(const FGuid& RaidId, const FString& SeedKey)
{
    return MakeDeterministicNpcGuid(RaidId, SeedKey);
}

bool ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(AProximaGameMode* GameMode,
    const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId, FString& OutFailureReason)
{
    auto FailEncounters = [&](const FString& Reason) -> bool
    {
        OutFailureReason = Reason;
        if (GIsAutomationTesting)
        {
            UE_LOG(LogProxima, Display, TEXT("ConfigureEncountersFromCatalogOnServer failed (Map=%s): %s"),
                *MapId.ToString(), *OutFailureReason);
        }
        else
        {
            UE_LOG(LogProxima, Error, TEXT("ConfigureEncountersFromCatalogOnServer failed (Map=%s): %s"),
                *MapId.ToString(), *OutFailureReason);
        }
        return false;
    };

    OutFailureReason = TEXT("NPC catalog composition requires an authoritative matching raid.");
    UWorld* World = IsValid(GameMode) ? GameMode->GetWorld() : nullptr;
    const AProximaGameState* Raid = World ? World->GetGameState<AProximaGameState>() : nullptr;
    FGuid CurrentRaidId;
    if (!GameMode || !GameMode->HasAuthority() || !World || World->GetNetMode() == NM_Client ||
        World->GetAuthGameMode<AProximaGameMode>() != GameMode || !Catalog.IsValid() ||
        MapId.IsNone() || !RaidId.IsValid() || !Raid ||
        !Raid->RaidInstanceId.TryToGuid(CurrentRaidId) || CurrentRaidId != RaidId)
    {
        return FailEncounters(OutFailureReason);
    }

    TSharedPtr<FJsonObject> EnabledGuard;
    TSharedPtr<FJsonObject> EnabledProvider;
    const TCHAR* Arrays[] = { TEXT("encounters"), TEXT("npc_providers") };
    const TCHAR* MapFields[] = { TEXT("map_id"), TEXT("area_id") };
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Arrays); ++Index)
    {
        const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
        if (!Catalog->TryGetArrayField(Arrays[Index], Records) || !Records || Records->IsEmpty())
        {
            return FailEncounters(FString::Printf(TEXT("NPC catalog has no valid %s array."), Arrays[Index]));
        }
        for (const TSharedPtr<FJsonValue>& Value : *Records)
        {
            const TSharedPtr<FJsonObject> Record = Value.IsValid() && Value->Type == EJson::Object
                ? Value->AsObject() : nullptr;
            FString RecordMap;
            bool bEnabled = false;
            if (!Record.IsValid() || !Record->TryGetStringField(MapFields[Index], RecordMap) ||
                RecordMap.IsEmpty() || RecordMap != RecordMap.TrimStartAndEnd() ||
                !Record->TryGetBoolField(TEXT("spawn_enabled"), bEnabled))
            {
                return FailEncounters(FString::Printf(TEXT("NPC catalog contains an invalid %s record."), Arrays[Index]));
            }
            if (FName(*RecordMap) == MapId && bEnabled)
            {
                TSharedPtr<FJsonObject>& Selected = Index == 0 ? EnabledGuard : EnabledProvider;
                if (Selected.IsValid())
                {
                    return FailEncounters(FString::Printf(TEXT("Multiple enabled %s records for one map are not supported."),
                        Arrays[Index]));
                }
                Selected = Record;
            }
        }
    }
    TSet<FGuid> DeadVictimIds;
    if (UGameInstance* GameInstance = GameMode->GetGameInstance())
    {
        if (const UProximaGameApiSubsystem* Api = GameInstance->GetSubsystem<UProximaGameApiSubsystem>())
        {
            FString OutboxError;
            Api->GetNpcDeathOutboxVictimEntityIds(MapId.ToString(), RaidId, DeadVictimIds, OutboxError);
        }
    }

    FStagedCivilian StagedProvider;
    if (EnabledProvider.IsValid() &&
        !ConfigureProvider(World, GameMode, Catalog, EnabledProvider, MapId, RaidId, DeadVictimIds, StagedProvider))
    {
        return FailEncounters(TEXT("Enabled civilian provider has invalid assets, catalog settings, or map markers."));
    }
    if (!EnabledGuard.IsValid())
    {
        StagedProvider.bCommitted = true;
        OutFailureReason.Reset();
        return true;
    }

    FProximaGuardActorConfig Config;
    FName Post;
    TArray<FName> Waypoints;
    if (!ParseGuard(Catalog, EnabledGuard, GameMode, RaidId, Config, Post, Waypoints))
    {
        return FailEncounters(TEXT("Enabled guard has invalid catalog settings, equipment, or presentation assets."));
    }
    FString EncounterId;
    if (!EnabledGuard->TryGetStringField(TEXT("encounter_id"), EncounterId) || EncounterId.IsEmpty())
    {
        EncounterId = MapId.ToString();
    }
    FString EntitySeed;
    EnabledGuard->TryGetStringField(TEXT("npc_entity_seed"), EntitySeed);
    const FString GuardSeedPrefix = FString::Printf(TEXT("guard|%s|%s"), *EncounterId, *EntitySeed);
    Config.NpcEntityId = MakeDeterministicNpcGuid(RaidId, GuardSeedPrefix);
    Config.WeaponId = MakeDeterministicNpcGuid(RaidId,
        FString::Printf(TEXT("%s|weapon|%s"), *GuardSeedPrefix, *Config.WeaponDefinition.ToString()));
    for (int32 EquipIndex = 0; EquipIndex < Config.AdditionalEquipmentItems.Num(); ++EquipIndex)
    {
        FProximaInventoryItem& Item = Config.AdditionalEquipmentItems[EquipIndex];
        Item.InstanceId = MakeDeterministicNpcGuid(RaidId,
            FString::Printf(TEXT("%s|item|%d|%s"), *GuardSeedPrefix, EquipIndex, *Item.DefinitionId.ToString()));
    }
    const FName AreaTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
    const FName PostTag(*FString::Printf(TEXT("ShipMarker.%s"), *Post.ToString()));
    AProximaGuardActor* Guard = nullptr;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (!IsValid(*It) || !It->ActorHasTag(AreaTag) || !It->ActorHasTag(PostTag)) continue;
        if (Guard || !It->IsA<AProximaGuardActor>())
        {
            return FailEncounters(TEXT("Guard post marker is ambiguous or has the wrong actor class."));
        }
        Guard = CastChecked<AProximaGuardActor>(*It);
    }
    if (DeadVictimIds.Contains(Config.NpcEntityId))
    {
        if (IsValid(Guard))
        {
            Guard->SetActorHiddenInGame(true);
            Guard->SetActorEnableCollision(false);
        }
        StagedProvider.bCommitted = true;
        OutFailureReason.Reset();
        return true;
    }
    if (!Guard || Guard->IsGuardConfigured() ||
        !ResolveGuardRouteOnServer(Guard, MapId, Post, Waypoints, Config.Patrol))
    {
        return FailEncounters(TEXT("Enabled guard post or patrol route is unavailable."));
    }
    Config.bEnablePatrol = true;
    if (!Config.IsValid())
    {
        return FailEncounters(TEXT("Enabled guard configuration is invalid."));
    }
    const TWeakObjectPtr<AProximaGameMode> WeakMode(GameMode);
    const TWeakObjectPtr<AProximaGuardActor> WeakGuard(Guard);
    auto IsGuardOrParticipant = [WeakMode, WeakGuard](const AActor* Actor)
    {
        const AProximaGameMode* Mode = WeakMode.Get();
        const AProximaGuardActor* ExpectedGuard = WeakGuard.Get();
        if (!Mode || !ExpectedGuard || !IsValid(Actor)) return false;
        if (Actor == ExpectedGuard) return ExpectedGuard->IsGuardConfigured();
        const APawn* Pawn = Cast<APawn>(Actor);
        return Pawn && Mode->IsActiveParticipant(Pawn);
    };
    FProximaGuardActorPolicies Policies;
    Policies.Participant = FProximaGuardParticipantCheck::CreateLambda(IsGuardOrParticipant);
    Policies.WeaponEligibility = FProximaWeaponEligibilityCheck::CreateLambda(
        [WeakGuard](const AActor* Actor)
        {
            return WeakGuard.IsValid() && Actor == WeakGuard.Get() && WeakGuard->IsGuardConfigured();
        });
    Policies.Shot = FProximaHitscanShotValidator::CreateLambda(
        [WeakGuard, RaidId](const FProximaAcceptedShot& Shot)
        {
            const AProximaGuardActor* Attacker = WeakGuard.Get();
            return Attacker && Attacker->IsGuardConfigured() && Shot.Attacker == Attacker &&
                Shot.RaidInstanceId == RaidId && !Shot.Origin.ContainsNaN() &&
                Shot.Origin.Equals(Attacker->GetActorLocation(), 1.0f) &&
                !Shot.AimDirection.ContainsNaN() && Shot.AimDirection.IsNormalized();
        });
    Policies.Target = FProximaHitscanTargetValidator::CreateLambda(
        [WeakMode, WeakGuard, RaidId](const FProximaAcceptedShot& Shot, const AActor* Target)
        {
            const AProximaGameMode* Mode = WeakMode.Get();
            const APawn* Pawn = Cast<APawn>(Target);
            return Mode && WeakGuard.IsValid() && WeakGuard->IsGuardConfigured() &&
                Shot.Attacker == WeakGuard.Get() && Shot.RaidInstanceId == RaidId &&
                Pawn && Mode->IsActiveParticipant(Pawn);
        });
    Policies.ResolveInstigator = GameMode->MakeNpcDeathInstigatorResolverOnServer();
    Policies.NpcDeath = GameMode->MakeNpcDeathHandlerOnServer();
    if (!ConfigureGuardFromMarkersOnServer(Guard, MapId, Post, Waypoints, Config, MoveTemp(Policies)))
    {
        return FailEncounters(TEXT("Enabled guard could not be configured on the authoritative server."));
    }
    StagedProvider.bCommitted = true;
    OutFailureReason.Reset();
    return true;
}
