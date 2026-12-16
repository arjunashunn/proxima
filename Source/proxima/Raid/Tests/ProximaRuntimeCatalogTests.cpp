#if WITH_DEV_AUTOMATION_TESTS

#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Raid/ProximaRaidInventorySnapshot.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	TSharedPtr<FJsonObject> Clone(const TSharedPtr<FJsonObject>& Object)
	{
		FString Json;
		TSharedPtr<FJsonObject> Result;
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result);
		return Result;
	}

	bool Parse(const TSharedPtr<FJsonObject>& Object, FProximaRaidRuntimeCatalog& Catalog)
	{
		FString Json, Failure;
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
		return FProximaRaidRuntimeCatalog::Parse(Json, Catalog, Failure);
	}

	TSharedPtr<FJsonObject> ItemJson(const FGuid& Instance, FName Definition, const FGuid& Origin, const FGuid& Operation)
	{
		TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("schemaVersion"), 1);
		Item->SetStringField(TEXT("instanceId"), Instance.ToString(EGuidFormats::DigitsLower));
		Item->SetStringField(TEXT("definitionId"), Definition.ToString());
		Item->SetNumberField(TEXT("quantity"), 1);
		TSharedPtr<FJsonObject> Provenance = MakeShared<FJsonObject>();
		Provenance->SetStringField(TEXT("raidInstanceId"), Origin.ToString(EGuidFormats::DigitsLower));
		Provenance->SetStringField(TEXT("source"), TEXT("WorldLoot"));
		Provenance->SetArrayField(TEXT("transferHistory"),
			{MakeShared<FJsonValueString>(Operation.ToString(EGuidFormats::DigitsLower))});
		Item->SetObjectField(TEXT("provenance"), Provenance);
		return Item;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRuntimeCatalogTest,
	"Proxima.Raid.Catalog.RejectsAmbiguousOrUnsupportedConfiguration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRuntimeCatalogTest::RunTest(const FString& Parameters)
{
	FProximaRaidRuntimeCatalog Source, Parsed;
	FString Failure;
	if (!TestTrue(TEXT("Canonical source catalog loads"), FProximaRaidRuntimeCatalog::Load(Source, Failure))) return false;
	TSharedPtr<FJsonObject> Mutated = Clone(Source.Document);
	TArray<TSharedPtr<FJsonValue>> Items = Mutated->GetArrayField(TEXT("items"));
	const TSharedPtr<FJsonValue> DuplicateItem = Items[0];
	Items.Add(DuplicateItem);
	Mutated->SetArrayField(TEXT("items"), Items);
	TestFalse(TEXT("Duplicate item definitions cannot enter the native approval catalog"), Parse(Mutated, Parsed));
	TestTrue(TEXT("A failed parse exposes no partial approval catalog"), Parsed.ItemLimits.IsEmpty());
	Mutated = Clone(Source.Document);
	Mutated->SetStringField(TEXT("selected_weapon_slot_id"), TEXT("unconfigured.slot"));
	TestFalse(TEXT("No inferred primary weapon slot"), Parse(Mutated, Parsed));
	Mutated = Clone(Source.Document);
	Mutated->SetNumberField(TEXT("schema_version"), 2);
	TestFalse(TEXT("Unsupported schema does not receive silent defaults"), Parse(Mutated, Parsed));
	Mutated = Clone(Source.Document);
	for (const TSharedPtr<FJsonValue>& Item : Mutated->GetArrayField(TEXT("items")))
	{
		if (!Item->AsObject()->HasTypedField<EJson::Object>(TEXT("weapon"))) continue;
		Item->AsObject()->GetObjectField(TEXT("weapon"))->SetNumberField(TEXT("capacity"), 1.5);
		break;
	}
	TestFalse(TEXT("Fractional weapon capacity is rejected before integer conversion"), Parse(Mutated, Parsed));
	Mutated = Clone(Source.Document);
	TArray<TSharedPtr<FJsonValue>> Endpoints = Mutated->GetArrayField(TEXT("extractions"));
	const TSharedPtr<FJsonValue> DuplicateEndpoint = Endpoints[0];
	Endpoints.Add(DuplicateEndpoint);
	Mutated->SetArrayField(TEXT("extractions"), Endpoints);
	TestFalse(TEXT("Duplicate endpoint/marker bindings are rejected"), Parse(Mutated, Parsed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaPlayerHealthPolicyTest,
	"Proxima.Raid.Catalog.ExplicitPlayerHealthPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerHealthPolicyTest::RunTest(const FString& Parameters)
{
	const FString Catalog = TEXT("proxima.shipboard.first_playable");
	const FString Version = TEXT("1.0.0");
	FString Json, Failure;
	FProximaPlayerHealthPolicy Policy;
	if (!TestTrue(TEXT("Authored health policy exists"), FFileHelper::LoadFileToString(Json,
		*FPaths::Combine(FPaths::ProjectContentDir(), TEXT("game"), TEXT("player-health-policy.json"))))) return false;
	TestTrue(TEXT("Matching policy loads"), FProximaPlayerHealthPolicy::Parse(Json, Catalog, Version, Policy, Failure));
	TestTrue(TEXT("Authored starting, maximum and damage limits are retained"),
		Policy.InitialHealth == 100.0f && Policy.MaxHealth == 100.0f && Policy.MaxAcceptedDamage == 100.0f);
	TestFalse(TEXT("Another catalog version cannot use this policy"),
		FProximaPlayerHealthPolicy::Parse(Json, Catalog, TEXT("2.0.0"), Policy, Failure));
	TSharedPtr<FJsonObject> Document;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Document);
	if (!Document.IsValid()) return false;
	Document->SetNumberField(TEXT("initial_health"), 99);
	FString Mutated;
	FJsonSerializer::Serialize(Document.ToSharedRef(), TJsonWriterFactory<>::Create(&Mutated));
	TestFalse(TEXT("Changed values require a new approved policy"),
		FProximaPlayerHealthPolicy::Parse(Mutated, Catalog, Version, Policy, Failure));
	Document->SetNumberField(TEXT("initial_health"), 100);
	Document->SetStringField(TEXT("persistence"), TEXT("profile"));
	Mutated.Reset();
	FJsonSerializer::Serialize(Document.ToSharedRef(), TJsonWriterFactory<>::Create(&Mutated));
	TestFalse(TEXT("Health cannot claim profile persistence"),
		FProximaPlayerHealthPolicy::Parse(Mutated, Catalog, Version, Policy, Failure));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaResumedEncounterSafetyTest,
	"Proxima.Raid.Recovery.RejectsRegeneratedEncounterIdentities",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaResumedEncounterSafetyTest::RunTest(const FString& Parameters)
{
	FProximaRaidRuntimeCatalog Catalog;
	Catalog.Document = MakeShared<FJsonObject>();
	const FName MapId(TEXT("ship_maintenance_bay"));
	FString Failure;
	TSharedPtr<FJsonObject> Guard = MakeShared<FJsonObject>();
	Guard->SetStringField(TEXT("map_id"), MapId.ToString());
	Guard->SetBoolField(TEXT("spawn_enabled"), false);
	TSharedPtr<FJsonObject> Provider = MakeShared<FJsonObject>();
	Provider->SetStringField(TEXT("area_id"), MapId.ToString());
	Provider->SetBoolField(TEXT("spawn_enabled"), false);
	Catalog.Document->SetArrayField(TEXT("encounters"), {MakeShared<FJsonValueObject>(Guard)});
	Catalog.Document->SetArrayField(TEXT("npc_providers"), {MakeShared<FJsonValueObject>(Provider)});
	TestTrue(TEXT("Disabled encounters permit inventory-only resume"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	Guard->SetBoolField(TEXT("spawn_enabled"), true);
	TestFalse(TEXT("Resumed guard cannot regenerate entity/equipment IDs"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	TestTrue(TEXT("Fresh admission may proceed to normal encounter validation"),
		Catalog.CanComposeEncounters(MapId, false, Failure));
	Guard->SetBoolField(TEXT("spawn_enabled"), false);
	Provider->SetBoolField(TEXT("spawn_enabled"), true);
	TestFalse(TEXT("Resumed civilian cannot regenerate entity IDs without deterministic seeds"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	Guard->SetBoolField(TEXT("spawn_enabled"), true);
	Guard->SetStringField(TEXT("encounter_id"), TEXT("shipboard.encounter.maintenance_watch"));
	Guard->SetStringField(TEXT("npc_entity_seed"), TEXT("shipboard.npc.maintenance_watch_a"));
	Provider->SetStringField(TEXT("provider_id"), TEXT("proxima.shipboard-operations"));
	Provider->SetStringField(TEXT("npc_provider_id"), TEXT("shipboard.npc.iven_daro"));
	TestTrue(TEXT("Resumed encounters with deterministic seeds are allowed on local host"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	Guard->SetBoolField(TEXT("spawn_enabled"), false);
	Provider->SetStringField(TEXT("area_id"), TEXT("ship_transit_concourse"));
	TestTrue(TEXT("Other-map encounter does not block this resume"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	Provider->RemoveField(TEXT("spawn_enabled"));
	TestFalse(TEXT("Malformed resume configuration fails closed"),
		Catalog.CanComposeEncounters(MapId, true, Failure));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCurrentInventorySnapshotTest,
	"Proxima.Raid.Recovery.CurrentSnapshotPreservesOriginAndRejectsCrossIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCurrentInventorySnapshotTest::RunTest(const FString& Parameters)
{
	FProximaRaidRuntimeCatalog Catalog;
	FString Failure;
	if (!FProximaRaidRuntimeCatalog::Load(Catalog, Failure)) return false;
	const FGuid Raid = FGuid::NewGuid(), Origin = FGuid::NewGuid(), ItemId = FGuid::NewGuid(), Operation = FGuid::NewGuid();
	FProximaParticipantId Participant;
	Participant.Value = TEXT("authenticated.test.participant");
	const FName Map = Catalog.Extractions[0].MapId;
	const FName Definition = Catalog.Weapons.CreateConstIterator().Key();
	TSharedPtr<FJsonObject> Snapshot = MakeShared<FJsonObject>();
	Snapshot->SetBoolField(TEXT("ok"), true);
	Snapshot->SetStringField(TEXT("raid_id"), Map.ToString());
	Snapshot->SetStringField(TEXT("raid_instance_id"), Raid.ToString(EGuidFormats::DigitsLower));
	Snapshot->SetStringField(TEXT("participant_id"), Participant.Value);
	Snapshot->SetStringField(TEXT("admission_id"), TEXT("server.admission"));
	Snapshot->SetStringField(TEXT("catalog_id"), Catalog.CatalogId);
	Snapshot->SetStringField(TEXT("catalog_version"), Catalog.CatalogVersion);
	const TSharedPtr<FJsonObject> Item = ItemJson(ItemId, Definition, Origin, Operation);
	Snapshot->SetArrayField(TEXT("items"), {MakeShared<FJsonValueObject>(Item)});
	TArray<FProximaInventoryItem> Parsed;
	TMap<FGuid, TSharedPtr<FJsonObject>> Provenance;
	auto Read = [&]() { return ProximaRaidServices::ParseCurrentInventorySnapshot(
		Snapshot, Map, Raid, Participant, TEXT("server.admission"), Catalog, Parsed, Provenance, Failure); };
	Item->SetStringField(TEXT("definitionId"), Definition.ToString().ToUpper());
	TestFalse(TEXT("Definition spelling must match canonical catalog identity exactly"), Read());
	Item->SetStringField(TEXT("definitionId"), Definition.ToString());
	if (!TestTrue(TEXT("Current snapshot restores carried ownership"), Read())) return false;
	TestTrue(TEXT("Runtime ownership uses active raid; original provenance is not rewritten"),
		Parsed[0].RaidInstanceId == Raid && Parsed[0].TransferHistory == TArray<FGuid>{Operation} &&
		Provenance[ItemId]->GetStringField(TEXT("raidInstanceId")) == Origin.ToString(EGuidFormats::DigitsLower));
	TMap<FGuid, TSharedPtr<FJsonObject>> Previous;
	Previous.Add(ItemId, Clone(Provenance[ItemId]));
	const FGuid ClaimedId = FGuid::NewGuid(), ClaimOperation = FGuid::NewGuid();
	const TSharedPtr<FJsonObject> Claimed = ItemJson(ClaimedId, Definition, Raid, ClaimOperation);
	Snapshot->SetArrayField(TEXT("items"), {MakeShared<FJsonValueObject>(Item), MakeShared<FJsonValueObject>(Claimed)});
	if (!TestTrue(TEXT("Live snapshot parses both carried and claimed items"), Read())) return false;
	FProximaInventoryDurableTransferRequest Request;
	Request.Item = Parsed[1];
	TestTrue(TEXT("Matching original and claimed provenance are accepted"),
		ProximaRaidServices::ValidateLiveLootSnapshotProvenance(Parsed, Provenance, Previous, Request));
	Provenance[ItemId]->SetStringField(TEXT("raidInstanceId"), Raid.ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Unrelated carried item cannot have its original raid replaced"),
		ProximaRaidServices::ValidateLiveLootSnapshotProvenance(Parsed, Provenance, Previous, Request));
	Provenance[ItemId] = Clone(Previous[ItemId]);
	Provenance[ClaimedId]->SetStringField(TEXT("source"), TEXT("worldloot"));
	TestFalse(TEXT("Claim provenance spelling must match the committed request"),
		ProximaRaidServices::ValidateLiveLootSnapshotProvenance(Parsed, Provenance, Previous, Request));
	Item->SetObjectField(TEXT("provenance"), Clone(Previous[ItemId]));
	Snapshot->SetStringField(TEXT("participant_id"), TEXT("another.participant"));
	TestFalse(TEXT("Another participant's inventory cannot be restored"), Read());
	TestTrue(TEXT("Failed restore exposes no partial grants"), Parsed.IsEmpty() && Provenance.IsEmpty());
	Snapshot->SetStringField(TEXT("participant_id"), Participant.Value);
	Snapshot->SetArrayField(TEXT("items"), {MakeShared<FJsonValueObject>(Item), MakeShared<FJsonValueObject>(Item)});
	TestFalse(TEXT("Duplicate instance IDs cannot produce duplicate grants"), Read());
	Snapshot->SetArrayField(TEXT("items"), {});
	TestTrue(TEXT("An empty current snapshot does not replay historical committed items"), Read());
	TestTrue(TEXT("No historical claim receipt is used as an inventory source"), Parsed.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaLootClaimJournalTest,
	"Proxima.Raid.Recovery.ExactClaimPayloadSurvivesSubsystemRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLootClaimJournalTest::RunTest(const FString& Parameters)
{
	struct FScopedState
	{
		FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"));
		FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
			TEXT("Automation"), TEXT("ClaimRecovery"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower)));
		FScopedState() { FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Directory); }
		~FScopedState()
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Previous);
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	} State;
	const FGuid Operation = FGuid::NewGuid(), Raid = FGuid::NewGuid(), Custody = FGuid::NewGuid();
	const FGuid Source = FGuid::NewGuid(), Destination = FGuid::NewGuid();
	TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetNumberField(TEXT("schema_version"), 1);
	Request->SetStringField(TEXT("operation_id"), Operation.ToString(EGuidFormats::DigitsLower));
	Request->SetStringField(TEXT("participant_id"), TEXT("authenticated.test.participant"));
	Request->SetNumberField(TEXT("expected_revision"), 3);
	Request->SetStringField(TEXT("source_container_id"), Source.ToString(EGuidFormats::DigitsLower));
	Request->SetStringField(TEXT("destination_container_id"), Destination.ToString(EGuidFormats::DigitsLower));
	Request->SetObjectField(TEXT("item"), ItemJson(FGuid::NewGuid(), TEXT("test.salvage"), Raid, Operation));
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProximaGameApiSubsystem* Api = NewObject<UProximaGameApiSubsystem>(GameInstance);
	FString Path, RetryPath, Failure;
	if (!TestTrue(TEXT("Exact request persists before any HTTP submission"), Api->PrepareLootClaimJournal(
		TEXT("ship_maintenance_bay"), TEXT("loot-custodies"), Custody.ToString(EGuidFormats::DigitsLower), Request, Path, Failure))) return false;
	UProximaGameApiSubsystem* Restarted = NewObject<UProximaGameApiSubsystem>(GameInstance);
	TestTrue(TEXT("Recreated subsystem preserves the original operation and exact payload"), Restarted->PrepareLootClaimJournal(
		TEXT("ship_maintenance_bay"), TEXT("loot-custodies"), Custody.ToString(EGuidFormats::DigitsLower), Clone(Request), RetryPath, Failure));
	TestEqual(TEXT("Restart reuses the same journal identity"), RetryPath, Path);
	TSharedPtr<FJsonObject> Conflict = Clone(Request);
	Conflict->SetNumberField(TEXT("expected_revision"), 4);
	TestFalse(TEXT("Operation cannot be rebound to a newer custody revision"), Restarted->PrepareLootClaimJournal(
		TEXT("ship_maintenance_bay"), TEXT("loot-custodies"), Custody.ToString(EGuidFormats::DigitsLower), Conflict, RetryPath, Failure));
	TestFalse(TEXT("A claimed success without a matching committed receipt is not cached"),
		Restarted->StoreLootClaimReceipt(Path, MakeShared<FJsonObject>()));
	TestTrue(TEXT("Authoritative conflict preserves the operation for review without blocking unrelated inventory"),
		Restarted->RecordLootClaimConflict(Path, FName(TEXT("CUSTODY_REVISION_CONFLICT"))));
	TestTrue(TEXT("Conflict does not pretend the original operation was rejected or committed"),
		Restarted->GetPendingLootRecoveryNotices().Num() == 1 &&
		Restarted->GetPendingLootRecoveryNotices()[0].Status == FName(TEXT("Conflict")));
	TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetBoolField(TEXT("ok"), true);
	Receipt->SetBoolField(TEXT("replayed"), true);
	Receipt->SetStringField(TEXT("status"), TEXT("Committed"));
	Receipt->SetStringField(TEXT("operation_id"), Operation.ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("custody_id"), Custody.ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("source_container_id"), Source.ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("destination_container_id"), Destination.ToString(EGuidFormats::DigitsLower));
	Receipt->SetNumberField(TEXT("committed_custody_revision"), 4);
	Receipt->SetObjectField(TEXT("item"), Request->GetObjectField(TEXT("item")));
	TestTrue(TEXT("Exact committed receipt can be durably cached without applying a grant"),
		Restarted->StoreLootClaimReceipt(Path, Receipt));
	FString JournalJson;
	TSharedPtr<FJsonObject> Journal;
	if (FFileHelper::LoadFileToString(JournalJson, *Path) &&
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JournalJson), Journal))
		TestEqual(TEXT("Receipt persistence is not local mutation reconciliation"),
			Journal->GetStringField(TEXT("state")), FString(TEXT("Committed")));
	FProximaParticipantId Participant;
	Participant.Value = TEXT("authenticated.test.participant");
	TSharedPtr<FJsonObject> OperationRecord = MakeShared<FJsonObject>();
	OperationRecord->SetStringField(TEXT("source_kind"), TEXT("WorldLoot"));
	OperationRecord->SetStringField(TEXT("custody_id"), Custody.ToString(EGuidFormats::DigitsLower));
	OperationRecord->SetStringField(TEXT("status"), TEXT("Committed"));
	OperationRecord->SetObjectField(TEXT("request"), Clone(Request));
	OperationRecord->SetObjectField(TEXT("receipt"), Clone(Receipt));
	OperationRecord->SetBoolField(TEXT("mutation_applied"), false);
	TSharedPtr<FJsonObject> Envelope = MakeShared<FJsonObject>();
	Envelope->SetBoolField(TEXT("ok"), true);
	Envelope->SetStringField(TEXT("raid_id"), TEXT("ship_maintenance_bay"));
	Envelope->SetStringField(TEXT("raid_instance_id"), Raid.ToString(EGuidFormats::DigitsLower));
	Envelope->SetStringField(TEXT("participant_id"), Participant.Value);
	Envelope->SetArrayField(TEXT("operations"), {MakeShared<FJsonValueObject>(OperationRecord)});
	TestTrue(TEXT("Discovery imports an exact bound committed operation"),
		Restarted->ImportLootOperationEnvelope(Envelope, TEXT("ship_maintenance_bay"), Raid, Participant, Operation, Failure));
	OperationRecord->GetObjectField(TEXT("receipt"))->SetNumberField(TEXT("committed_custody_revision"), 5);
	TestFalse(TEXT("Discovery cannot replace a committed receipt with a different custody revision"),
		Restarted->ImportLootOperationEnvelope(Envelope, TEXT("ship_maintenance_bay"), Raid, Participant, Operation, Failure));
	OperationRecord->SetObjectField(TEXT("receipt"), Clone(Receipt));
	OperationRecord->SetStringField(TEXT("status"), TEXT("Pending"));
	OperationRecord->SetField(TEXT("receipt"), MakeShared<FJsonValueNull>());
	TestFalse(TEXT("A committed operation cannot regress to pending"),
		Restarted->ImportLootOperationEnvelope(Envelope, TEXT("ship_maintenance_bay"), Raid, Participant, Operation, Failure));
	OperationRecord->SetStringField(TEXT("status"), TEXT("Committed"));
	OperationRecord->SetObjectField(TEXT("receipt"), Clone(Receipt));
	OperationRecord->GetObjectField(TEXT("request"))->SetNumberField(TEXT("expected_revision"), 4);
	TestFalse(TEXT("Discovery rejects mismatched immutable operation payload"),
		Restarted->ImportLootOperationEnvelope(Envelope, TEXT("ship_maintenance_bay"), Raid, Participant, Operation, Failure));
	OperationRecord->SetObjectField(TEXT("request"), Clone(Request));
	Envelope->SetStringField(TEXT("raid_instance_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Discovery rejects another raid instance"),
		Restarted->ImportLootOperationEnvelope(Envelope, TEXT("ship_maintenance_bay"), Raid, Participant, Operation, Failure));
	FFileHelper::SaveStringToFile(TEXT("{corrupt"), *Path);
	TestFalse(TEXT("Corruption cannot cause a replacement operation to be minted"), Restarted->PrepareLootClaimJournal(
		TEXT("ship_maintenance_bay"), TEXT("loot-custodies"), Custody.ToString(EGuidFormats::DigitsLower), Request, RetryPath, Failure));
	return true;
}

#endif
