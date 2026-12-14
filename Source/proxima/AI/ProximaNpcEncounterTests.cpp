#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaNpcEncounter.h"
#include "AI/ProximaNpcRecovery.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcEncounterMarkerTest,
    "Proxima.AI.Encounter.GuardRouteMarkers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcEncounterMarkerTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaNpcEncounterMarkerWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world exists"), World))
    {
        return false;
    }
    World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
    World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
    World->SetGameMode(FURL());
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AProximaGuardActor* Guard = World->SpawnActor<AProximaGuardActor>(
        FVector(100, 100, 100), FRotator::ZeroRotator);
    ATargetPoint* Waypoint = World->SpawnActor<ATargetPoint>(
        FVector(600, 100, 100), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Guard exists"), Guard) || !TestNotNull(TEXT("Waypoint exists"), Waypoint))
    {
        World->DestroyWorld(false);
        return false;
    }
    Guard->Tags = { FName(TEXT("ShipLayout.ship_test")), FName(TEXT("ShipMarker.GuardPost")) };
    Waypoint->Tags = { FName(TEXT("ShipLayout.ship_test")), FName(TEXT("ShipMarker.GuardPatrolEast")) };

    FProximaGuardPatrolConfig Patrol;
    Patrol.Speed = 100.0f;
    Patrol.AcceptanceRadius = 20.0f;
    Patrol.WaypointPause = 1.0f;
    Patrol.NavSurfaceOffset = 100.0f;
    Patrol.ObstacleTraceChannel = ECC_WorldStatic;
    const TArray<FName> Route = { FName(TEXT("GuardPatrolEast")) };
    TestTrue(TEXT("A unique same-layout route resolves"),
        ProximaNpcEncounter::ResolveGuardRouteOnServer(Guard, TEXT("ship_test"), TEXT("GuardPost"), Route, Patrol));
    TestTrue(TEXT("Post and waypoint use authored world positions"),
        Patrol.Post == Guard->GetActorLocation() && Patrol.Waypoints.Num() == 1 &&
        Patrol.Waypoints[0] == Waypoint->GetActorLocation());

    const FVector PreviousWaypoint = Patrol.Waypoints[0];
    Waypoint->Tags.Remove(FName(TEXT("ShipLayout.ship_test")));
    TestFalse(TEXT("A different layout cannot supply a waypoint"),
        ProximaNpcEncounter::ResolveGuardRouteOnServer(Guard, TEXT("ship_test"), TEXT("GuardPost"), Route, Patrol));
    TestTrue(TEXT("A failed resolution leaves the prior route unchanged"),
        Patrol.Waypoints.Num() == 1 && Patrol.Waypoints[0] == PreviousWaypoint);
    Waypoint->Tags.Add(FName(TEXT("ShipLayout.ship_test")));

    ATargetPoint* Duplicate = World->SpawnActor<ATargetPoint>();
    if (!TestNotNull(TEXT("Duplicate waypoint exists"), Duplicate))
    {
        World->DestroyWorld(false);
        return false;
    }
    Duplicate->Tags = Waypoint->Tags;
    TestFalse(TEXT("Ambiguous route markers fail closed"),
        ProximaNpcEncounter::ResolveGuardRouteOnServer(Guard, TEXT("ship_test"), TEXT("GuardPost"), Route, Patrol));
    Duplicate->Destroy();
    TestFalse(TEXT("Repeated markers fail closed"),
        ProximaNpcEncounter::ResolveGuardRouteOnServer(Guard, TEXT("ship_test"), TEXT("GuardPost"),
            { FName(TEXT("GuardPatrolEast")), FName(TEXT("GuardPatrolEast")) }, Patrol));

    AProximaCivilianActor* Civilian = World->SpawnActor<AProximaCivilianActor>(
        FVector(100, 300, 100), FRotator::ZeroRotator);
    ATargetPoint* CivilianWaypoint = World->SpawnActor<ATargetPoint>(
        FVector(600, 300, 100), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Civilian exists"), Civilian) ||
        !TestNotNull(TEXT("Second civilian waypoint exists"), CivilianWaypoint))
    {
        World->DestroyWorld(false);
        return false;
    }
    Civilian->Tags = { FName(TEXT("ShipLayout.ship_test")), FName(TEXT("ShipMarker.CivilianPost")) };
    CivilianWaypoint->Tags = { FName(TEXT("ShipLayout.ship_test")), FName(TEXT("ShipMarker.CivilianWaypoint")) };
    FProximaCivilianRoutineConfig Routine;
    Routine.Speed = 100.0f;
    Routine.AcceptanceRadius = 20.0f;
    Routine.WaypointPause = 1.0f;
    Routine.NavSurfaceOffset = 100.0f;
    Routine.ObstacleTraceChannel = ECC_WorldStatic;
    const TArray<FName> CivilianRoute = { FName(TEXT("GuardPatrolEast")), FName(TEXT("CivilianWaypoint")) };
    TestTrue(TEXT("A civilian routine resolves unique route markers"),
        ProximaNpcEncounter::ResolveCivilianRouteOnServer(Civilian, TEXT("ship_test"),
            TEXT("CivilianPost"), CivilianRoute, Routine));
    TestTrue(TEXT("The civilian route contains the authored positions"),
        Routine.Post == Civilian->GetActorLocation() && Routine.Waypoints.Num() == 2 &&
        Routine.Waypoints[0] == Waypoint->GetActorLocation() &&
        Routine.Waypoints[1] == CivilianWaypoint->GetActorLocation());
    FProximaCivilianActorConfig MissingAssets;
    MissingAssets.Routine = Routine;
    TestFalse(TEXT("Marker binding does not configure a civilian without real assets and policies"),
        ProximaNpcEncounter::ConfigureCivilianFromMarkersOnServer(Civilian, TEXT("ship_test"),
            TEXT("CivilianPost"), CivilianRoute, MissingAssets, FProximaCivilianActorPolicies()));

    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcEncounterCatalogGateTest,
    "Proxima.AI.Encounter.CatalogFailsClosed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcEncounterCatalogGateTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaNpcCatalogTestWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world exists"), World))
    {
        return false;
    }
    World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
    World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
    World->SetGameMode(FURL());
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
    AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
    FGuid RaidId;
    if (!TestNotNull(TEXT("Game mode exists"), GameMode) || !TestNotNull(TEXT("Raid exists"), Raid) ||
        !TestTrue(TEXT("Raid identity exists"), Raid->RaidInstanceId.TryToGuid(RaidId)))
    {
        World->DestroyWorld(false);
        return false;
    }

    TSharedPtr<FJsonObject> Catalog = MakeShared<FJsonObject>();
    TSharedPtr<FJsonObject> Guard = MakeShared<FJsonObject>();
    Guard->SetStringField(TEXT("map_id"), TEXT("ship_test"));
    Guard->SetStringField(TEXT("role"), TEXT("security_guard"));
    Guard->SetStringField(TEXT("npc_entity_seed"), TEXT("shipboard.npc.test"));
    Guard->SetStringField(TEXT("post_marker"), TEXT("GuardPost"));
    Guard->SetStringField(TEXT("weapon_definition_id"), TEXT("shipboard.weapon.test"));
    Guard->SetStringField(TEXT("ammo_definition_id"), TEXT("shipboard.ammo.test"));
    Guard->SetStringField(TEXT("corpse_drop_policy"), TEXT("exact_equipment_on_death"));
    TSharedPtr<FJsonObject> Presentation = MakeShared<FJsonObject>();
    Presentation->SetField(TEXT("character_mesh_asset"), MakeShared<FJsonValueNull>());
    Presentation->SetField(TEXT("animation_class"), MakeShared<FJsonValueNull>());
    Guard->SetObjectField(TEXT("presentation"), Presentation);
    Guard->SetBoolField(TEXT("spawn_enabled"), false);
    TSharedPtr<FJsonObject> Provider = MakeShared<FJsonObject>();
    Provider->SetStringField(TEXT("area_id"), TEXT("ship_test"));
    Provider->SetStringField(TEXT("provider_id"), TEXT("proxima.test-provider"));
    Provider->SetStringField(TEXT("npc_provider_id"), TEXT("shipboard.npc.test"));
    Provider->SetStringField(TEXT("post_anchor_marker"), TEXT("CivilianPostAnchor"));
    Provider->SetStringField(TEXT("actor_post_marker"), TEXT("CivilianPost"));
    Provider->SetObjectField(TEXT("presentation"), Presentation);
    Provider->SetBoolField(TEXT("spawn_enabled"), false);
    Catalog->SetStringField(TEXT("provider_id"), TEXT("proxima.test-provider"));
    Catalog->SetArrayField(TEXT("encounters"), { MakeShared<FJsonValueObject>(Guard) });
    Catalog->SetArrayField(TEXT("npc_providers"), { MakeShared<FJsonValueObject>(Provider) });
    FString Failure;
    TestTrue(TEXT("Disabled entries require no actors or assets"),
        ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(GameMode, Catalog, TEXT("ship_test"), RaidId, Failure));
    TestTrue(TEXT("Successful disabled composition clears the diagnostic"), Failure.IsEmpty());
    TestFalse(TEXT("Wrong raid is rejected"),
        ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(GameMode, Catalog, TEXT("ship_test"),
            FGuid::NewGuid(), Failure));
    Guard->SetBoolField(TEXT("spawn_enabled"), true);
    TestFalse(TEXT("An enabled guard without real presentation assets is rejected"),
        ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(GameMode, Catalog, TEXT("SHIP_TEST"), RaidId, Failure));
    TestFalse(TEXT("Enabled guard reports a diagnostic"), Failure.IsEmpty());
    Guard->SetBoolField(TEXT("spawn_enabled"), false);
    Provider->SetBoolField(TEXT("spawn_enabled"), true);
    TestFalse(TEXT("An enabled provider without real assets is not silently skipped"),
        ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(GameMode, Catalog, TEXT("ship_test"), RaidId, Failure));
    Provider->RemoveField(TEXT("spawn_enabled"));
    TestFalse(TEXT("Missing enabled flag is rejected"),
        ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(GameMode, Catalog, TEXT("ship_test"), RaidId, Failure));
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcRecoveryIdentityTest,
    "Proxima.AI.Encounter.RecoveryIdentityFailsClosed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcRecoveryIdentityTest::RunTest(const FString& Parameters)
{
    const FGuid Raid = FGuid::NewGuid();
    const FString Digest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    FProximaNpcRecoveryIdentity Guard;
    Guard.EncounterKey = TEXT("ship.guard");
    Guard.RaidInstanceId = Raid;
    Guard.NpcEntityId = FGuid::NewGuid();
    Guard.WeaponInstanceId = FGuid::NewGuid();
    FProximaInventoryItem Weapon;
    Weapon.InstanceId = Guard.WeaponInstanceId;
    Weapon.DefinitionId = TEXT("guard.weapon");
    Weapon.Quantity = 1;
    Weapon.RaidInstanceId = Raid;
    Weapon.ProvenanceSource = TEXT("NpcEquipment");
    FProximaInventoryItem Equipment = Weapon;
    Equipment.InstanceId = FGuid::NewGuid();
    Equipment.DefinitionId = TEXT("guard.tool");
    Equipment.Quantity = 2;
    Guard.OriginalEquipment = { Weapon, Equipment };
    FProximaNpcRecoveryIdentity Civilian;
    Civilian.EncounterKey = TEXT("ship.provider");
    Civilian.RaidInstanceId = Raid;
    Civilian.NpcEntityId = FGuid::NewGuid();
    Civilian.Role = EProximaNpcRole::Civilian;
    FProximaNpcRecoveryIdentitySnapshot Snapshot;
    Snapshot.RaidInstanceId = Raid;
    Snapshot.CatalogDigest = Digest;
    Snapshot.Revision = 1;
    Snapshot.Encounters = { Guard, Civilian };
    const TArray<FProximaNpcRecoveryExpectedEncounter> Expected = {
        { TEXT("ship.guard"), EProximaNpcRole::Combatant },
        { TEXT("ship.provider"), EProximaNpcRole::Civilian }
    };
    TestTrue(TEXT("Matching complete identity set is structurally accepted"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, Expected));
    TestFalse(TEXT("Wrong raid is rejected"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, FGuid::NewGuid(), Digest, Expected));
    TestFalse(TEXT("Different catalog digest is rejected"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, FString::ChrN(64, TEXT('f')), Expected));
    Snapshot.Encounters.Pop();
    TestFalse(TEXT("Missing encounter fails closed"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, Expected));
    Snapshot.Encounters.Add(Civilian);
    Snapshot.Encounters[1].NpcEntityId = Guard.NpcEntityId;
    TestFalse(TEXT("Duplicate NPC identities fail closed"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, Expected));
    Snapshot.Encounters[1] = Civilian;
    Snapshot.Encounters[0].OriginalEquipment[1].InstanceId = Guard.WeaponInstanceId;
    TestFalse(TEXT("Duplicate equipment identities fail closed"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, Expected));
    Snapshot.Encounters[0] = Guard;
    FProximaNpcRecoveryIdentity SecondGuard = Guard;
    SecondGuard.EncounterKey = TEXT("ship.guard.two");
    SecondGuard.NpcEntityId = FGuid::NewGuid();
    SecondGuard.WeaponInstanceId = FGuid::NewGuid();
    SecondGuard.OriginalEquipment[0].InstanceId = SecondGuard.WeaponInstanceId;
    SecondGuard.OriginalEquipment[1].InstanceId = FGuid::NewGuid();
    FProximaNpcRecoveryIdentity DeadGuard = Guard;
    DeadGuard.Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    DeadGuard.DeathEventId = FGuid::NewGuid();
    DeadGuard.CorpseContainerId = FGuid::NewGuid();
    DeadGuard.LootCustodyId = FGuid::NewGuid();
    DeadGuard.CustodyRevision = 1;
    SecondGuard.Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    SecondGuard.DeathEventId = DeadGuard.DeathEventId;
    SecondGuard.CorpseContainerId = FGuid::NewGuid();
    SecondGuard.LootCustodyId = FGuid::NewGuid();
    SecondGuard.CustodyRevision = 1;
    const TArray<FProximaNpcRecoveryExpectedEncounter> TwoGuards = {
        { TEXT("ship.guard"), EProximaNpcRole::Combatant },
        { TEXT("ship.guard.two"), EProximaNpcRole::Combatant }
    };
    Snapshot.Encounters = { DeadGuard, SecondGuard };
    TestFalse(TEXT("One death transaction cannot identify two distinct victims"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, TwoGuards));
    Snapshot.Encounters[1].DeathEventId = FGuid::NewGuid();
    Snapshot.Encounters[1].LootCustodyId = DeadGuard.LootCustodyId;
    TestFalse(TEXT("One committed custody cannot be replayed as two corpses"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, TwoGuards));
    Snapshot.Encounters[1].LootCustodyId = FGuid::NewGuid();
    Snapshot.Encounters[1].CorpseContainerId = DeadGuard.CorpseContainerId;
    TestFalse(TEXT("One corpse container cannot be replayed for two victims"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, TwoGuards));
    Snapshot.Encounters[1].CorpseContainerId = FGuid::NewGuid();
    TestTrue(TEXT("Distinct committed death identities remain distinct"),
        ProximaNpcRecovery::ValidateIdentitySnapshot(Snapshot, Raid, Digest, TwoGuards));

    FProximaGuardActorConfig GuardConfig;
    GuardConfig.RaidId = Raid;
    GuardConfig.WeaponDefinition = Weapon.DefinitionId;
    FProximaInventoryItem ExpectedEquipment = Equipment;
    ExpectedEquipment.InstanceId = FGuid();
    GuardConfig.AdditionalEquipmentItems = { ExpectedEquipment };
    TestTrue(TEXT("Living guard identity binds without generating new IDs"),
        ProximaNpcRecovery::BindLivingGuardIdentity(Guard, GuardConfig));
    TestTrue(TEXT("Stable NPC, weapon and equipment IDs are retained"),
        GuardConfig.NpcEntityId == Guard.NpcEntityId && GuardConfig.WeaponId == Guard.WeaponInstanceId &&
        GuardConfig.AdditionalEquipmentItems[0].InstanceId == Equipment.InstanceId);
    FProximaGuardActorConfig MismatchedConfig = GuardConfig;
    MismatchedConfig.AdditionalEquipmentItems[0].Quantity = 3;
    const FGuid OriginalNpc = MismatchedConfig.NpcEntityId;
    TestFalse(TEXT("Catalog equipment mismatch is rejected"),
        ProximaNpcRecovery::BindLivingGuardIdentity(Guard, MismatchedConfig));
    TestTrue(TEXT("Failed identity binding does not mutate the config"),
        MismatchedConfig.NpcEntityId == OriginalNpc &&
        MismatchedConfig.AdditionalEquipmentItems[0].Quantity == 3);
    TestTrue(TEXT("Identity alone requires a live-state checkpoint"),
        ProximaNpcRecovery::GetRequiredAction(Guard) == EProximaNpcRecoveryAction::RequireLiveCheckpoint);
    FProximaNpcRecoveryIdentity Pending = Guard;
    Pending.Lifecycle = EProximaNpcRecoveryLifecycle::DeathPending;
    Pending.DeathEventId = FGuid::NewGuid();
    TestTrue(TEXT("Pending death requires original outbox replay"),
        ProximaNpcRecovery::GetRequiredAction(Pending) == EProximaNpcRecoveryAction::RequireDeathOutboxReplay);
    TestFalse(TEXT("Pending death cannot resurrect a living guard"),
        ProximaNpcRecovery::BindLivingGuardIdentity(Pending, GuardConfig));
    Pending.Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    Pending.CorpseContainerId = FGuid::NewGuid();
    Pending.LootCustodyId = FGuid::NewGuid();
    Pending.CustodyRevision = 1;
    TestTrue(TEXT("Committed death requires current custody before any corpse"),
        ProximaNpcRecovery::GetRequiredAction(Pending) == EProximaNpcRecoveryAction::RequireCurrentCustodySnapshot);
    TestFalse(TEXT("Committed death cannot resurrect a living guard"),
        ProximaNpcRecovery::BindLivingGuardIdentity(Pending, GuardConfig));
    Pending.LootCustodyId.Invalidate();
    TestTrue(TEXT("Incomplete committed custody fails closed"),
        ProximaNpcRecovery::GetRequiredAction(Pending) == EProximaNpcRecoveryAction::Invalid);
    FProximaCivilianActorConfig CivilianConfig;
    CivilianConfig.RaidId = Raid;
    TestTrue(TEXT("Living civilian identity binds without generating a new ID"),
        ProximaNpcRecovery::BindLivingCivilianIdentity(Civilian, CivilianConfig) &&
        CivilianConfig.NpcEntityId == Civilian.NpcEntityId);
    Civilian.Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    Civilian.DeathEventId = FGuid::NewGuid();
    Civilian.ConsequenceId = TEXT("committed-consequence");
    TestTrue(TEXT("Committed civilian is suppressed"),
        ProximaNpcRecovery::GetRequiredAction(Civilian) == EProximaNpcRecoveryAction::SuppressCommittedCivilian);
    TestFalse(TEXT("Committed civilian cannot be reconfigured alive"),
        ProximaNpcRecovery::BindLivingCivilianIdentity(Civilian, CivilianConfig));
    return true;
}

#endif
