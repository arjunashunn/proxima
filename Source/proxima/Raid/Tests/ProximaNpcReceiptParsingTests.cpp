#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Raid/ProximaGameMode.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNpcReceiptParsingTest,
	"Proxima.Raid.Service.NpcEquipmentReceiptParsing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcReceiptParsingTest::RunTest(const FString& Parameters)
{
	FProximaInventoryItem Expected;
	FGuid::ParseExact(TEXT("abcdef0123456789abcdef0123456789"), EGuidFormats::DigitsLower, Expected.InstanceId);
	Expected.RaidInstanceId = FGuid::NewGuid();
	Expected.DefinitionId = TEXT("test.guard.weapon");
	Expected.Quantity = 1;
	Expected.ProvenanceSource = TEXT("NpcEquipment");
	TArray<FProximaInventoryItem> Equipment;
	Equipment.Add(Expected);

	TSharedPtr<FJsonObject> Provenance = MakeShared<FJsonObject>();
	Provenance->SetStringField(TEXT("raidInstanceId"), Expected.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Provenance->SetStringField(TEXT("source"), TEXT("NpcEquipment"));
	Provenance->SetArrayField(TEXT("transferHistory"), TArray<TSharedPtr<FJsonValue>>());
	TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
	Item->SetNumberField(TEXT("schemaVersion"), 1);
	Item->SetStringField(TEXT("instanceId"), Expected.InstanceId.ToString(EGuidFormats::DigitsLower));
	Item->SetStringField(TEXT("definitionId"), Expected.DefinitionId.ToString());
	Item->SetNumberField(TEXT("quantity"), Expected.Quantity);
	Item->SetObjectField(TEXT("provenance"), Provenance);
	const TSharedPtr<FJsonValue> Value = MakeShared<FJsonValueObject>(Item);
	FProximaInventoryItem Parsed;
	TestTrue(TEXT("Canonical committed equipment item is accepted"),
		AProximaGameMode::TryParseNpcEquipmentItem(Value, Expected.RaidInstanceId, Equipment, Parsed));
	TestTrue(TEXT("Canonical inventory fields survive receipt parsing"),
		Parsed.InstanceId == Expected.InstanceId && Parsed.DefinitionId == Expected.DefinitionId &&
		Parsed.Quantity == Expected.Quantity && Parsed.RaidInstanceId == Expected.RaidInstanceId &&
		Parsed.ProvenanceSource == Expected.ProvenanceSource && Parsed.TransferHistory.IsEmpty());

	Item->SetStringField(TEXT("instanceId"), Expected.InstanceId.ToString(EGuidFormats::Digits));
	TestFalse(TEXT("Case-altered service item IDs are rejected"),
		AProximaGameMode::TryParseNpcEquipmentItem(Value, Expected.RaidInstanceId, Equipment, Parsed));
	Item->SetStringField(TEXT("instanceId"), Expected.InstanceId.ToString(EGuidFormats::DigitsLower));
	Item->SetNumberField(TEXT("quantity"), 2);
	TestFalse(TEXT("A committed item cannot increase the victim's equipment quantity"),
		AProximaGameMode::TryParseNpcEquipmentItem(Value, Expected.RaidInstanceId, Equipment, Parsed));
	Item->SetNumberField(TEXT("quantity"), 1);
	Provenance->SetStringField(TEXT("raidInstanceId"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Cross-raid equipment is rejected"),
		AProximaGameMode::TryParseNpcEquipmentItem(Value, Expected.RaidInstanceId, Equipment, Parsed));
	Provenance->SetStringField(TEXT("raidInstanceId"), Expected.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	TArray<TSharedPtr<FJsonValue>> TransferHistory;
	TransferHistory.Add(MakeShared<FJsonValueString>(FGuid::NewGuid().ToString(EGuidFormats::DigitsLower)));
	Provenance->SetArrayField(TEXT("transferHistory"), TransferHistory);
	TestFalse(TEXT("Previously transferred equipment cannot seed a fresh corpse receipt"),
		AProximaGameMode::TryParseNpcEquipmentItem(Value, Expected.RaidInstanceId, Equipment, Parsed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNpcClaimTransportTest,
	"Proxima.Raid.Service.NpcClaimCommittedReceipt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcClaimTransportTest::RunTest(const FString& Parameters)
{
	const FGuid OperationId = FGuid::NewGuid();
	const FGuid SourceId = FGuid::NewGuid();
	const FGuid DestinationId = FGuid::NewGuid();
	const FString CustodyId = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	FProximaInventoryItem Expected;
	Expected.InstanceId = FGuid::NewGuid();
	Expected.RaidInstanceId = FGuid::NewGuid();
	Expected.DefinitionId = TEXT("test.guard.weapon");
	Expected.Quantity = 1;
	Expected.ProvenanceSource = TEXT("NpcEquipment");
	Expected.TransferHistory.Add(OperationId);

	TSharedPtr<FJsonObject> Provenance = MakeShared<FJsonObject>();
	Provenance->SetStringField(TEXT("raidInstanceId"), Expected.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Provenance->SetStringField(TEXT("source"), TEXT("NpcEquipment"));
	TArray<TSharedPtr<FJsonValue>> History;
	History.Add(MakeShared<FJsonValueString>(OperationId.ToString(EGuidFormats::DigitsLower)));
	Provenance->SetArrayField(TEXT("transferHistory"), History);
	TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
	Item->SetNumberField(TEXT("schemaVersion"), 1);
	Item->SetStringField(TEXT("instanceId"), Expected.InstanceId.ToString(EGuidFormats::DigitsLower));
	Item->SetStringField(TEXT("definitionId"), Expected.DefinitionId.ToString());
	Item->SetNumberField(TEXT("quantity"), Expected.Quantity);
	Item->SetObjectField(TEXT("provenance"), Provenance);
	TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetBoolField(TEXT("ok"), true);
	Receipt->SetStringField(TEXT("status"), TEXT("Committed"));
	Receipt->SetBoolField(TEXT("replayed"), false);
	Receipt->SetStringField(TEXT("operation_id"), OperationId.ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("custody_id"), CustodyId);
	Receipt->SetStringField(TEXT("source_container_id"), SourceId.ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("destination_container_id"), DestinationId.ToString(EGuidFormats::DigitsLower));
	Receipt->SetNumberField(TEXT("committed_custody_revision"), 2);
	Receipt->SetObjectField(TEXT("item"), Item);
	const auto IsValidReceipt = [&]()
	{
		return UProximaGameApiSubsystem::IsCommittedNpcClaimReceipt(
			Receipt, CustodyId, OperationId, 1, SourceId, DestinationId, Expected);
	};
	TestTrue(TEXT("Matching committed canonical transfer receipt is accepted"), IsValidReceipt());
	Receipt->SetBoolField(TEXT("replayed"), true);
	TestTrue(TEXT("Exact committed replay remains successful"), IsValidReceipt());
	Receipt->SetStringField(TEXT("destination_container_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Receipt for another destination is rejected"), IsValidReceipt());
	Receipt->SetStringField(TEXT("destination_container_id"), DestinationId.ToString(EGuidFormats::DigitsLower));
	Receipt->SetNumberField(TEXT("committed_custody_revision"), 1);
	TestFalse(TEXT("Receipt must advance the expected custody revision"), IsValidReceipt());
	Receipt->SetNumberField(TEXT("committed_custody_revision"), 2);
	Item->SetNumberField(TEXT("quantity"), 2);
	TestFalse(TEXT("Provider cannot change transferred quantity"), IsValidReceipt());
	Item->SetNumberField(TEXT("quantity"), 1);
	Provenance->SetArrayField(TEXT("transferHistory"), TArray<TSharedPtr<FJsonValue>>());
	TestFalse(TEXT("Receipt must preserve the stable transfer operation"), IsValidReceipt());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidLossOutboxTest,
	"Proxima.Raid.Service.LossOutboxPreservesRequestIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidLossOutboxTest::RunTest(const FString& Parameters)
{
	struct FScopedLossState
	{
		FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"));
		FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("RaidLossOutbox"),
			FGuid::NewGuid().ToString(EGuidFormats::DigitsLower)));
		FScopedLossState()
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Directory);
		}
		~FScopedLossState()
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Previous);
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	} State;
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProximaGameApiSubsystem* Api = NewObject<UProximaGameApiSubsystem>(GameInstance);
	FProximaRaidResult First;
	First.RaidInstanceId.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	First.ParticipantId.Value = TEXT("test.authenticated.participant");
	First.Outcome = EProximaRaidOutcome::Killed;
	First.Reason = TEXT("KilledByServerDamageTransaction");
	First.FinalizedSequence = 4;
	First.IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	FString Failure;
	TestTrue(TEXT("Loss payload is durably prepared before any HTTP request"),
		Api->PrepareRaidLoss(TEXT("ship_maintenance_bay"), First, Failure));
	FProximaRaidResult Retry = First;
	Retry.IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	Retry.FinalizedSequence = 99;
	UProximaGameApiSubsystem* RecreatedApi = NewObject<UProximaGameApiSubsystem>(GameInstance);
	TestTrue(TEXT("A recreated subsystem reuses the saved request"),
		RecreatedApi->PrepareRaidLoss(TEXT("ship_maintenance_bay"), Retry, Failure));
	TestTrue(TEXT("Retry retains the original idempotency key and finalized sequence"),
		Retry.IdempotencyKey.Value == First.IdempotencyKey.Value && Retry.FinalizedSequence == First.FinalizedSequence);
	FProximaRaidResult Conflicting = First;
	Conflicting.Outcome = EProximaRaidOutcome::Abandoned;
	TestFalse(TEXT("Another terminal outcome cannot replace a possibly committed loss"),
		Api->PrepareRaidLoss(TEXT("ship_maintenance_bay"), Conflicting, Failure));

	TArray<FString> Journals;
	const FString Outbox = FPaths::Combine(State.Directory, TEXT("raid-loss-outbox"));
	IFileManager::Get().FindFiles(Journals, *FPaths::Combine(Outbox, TEXT("*.json")), true, false);
	if (TestEqual(TEXT("One stable record exists for this admitted participant"), Journals.Num(), 1))
	{
		const FString Path = FPaths::Combine(Outbox, Journals[0]);
		TestTrue(TEXT("Test corrupts only its isolated outbox record"),
			FFileHelper::SaveStringToFile(TEXT("{invalid"), *Path));
		TestFalse(TEXT("Unreadable journal cannot regenerate the request identity"),
			Api->PrepareRaidLoss(TEXT("ship_maintenance_bay"), Retry, Failure));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNpcDeathOutboxTest,
	"Proxima.Raid.Service.NpcDeathActorIndependentOutbox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcDeathOutboxTest::RunTest(const FString& Parameters)
{
	struct FScopedState
	{
		FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"));
		FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("NpcDeathOutbox"),
			FGuid::NewGuid().ToString(EGuidFormats::DigitsLower)));
		FScopedState() { FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Directory); }
		~FScopedState()
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Previous);
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	} State;
	const FString Map = TEXT("ship_maintenance_bay");
	const FGuid Raid = FGuid::NewGuid();
	const FGuid Event = FGuid::NewGuid();
	const FString RaidText = Raid.ToString(EGuidFormats::DigitsLower);
	const FString EventText = Event.ToString(EGuidFormats::DigitsLower);
	TSharedPtr<FJsonObject> Victim = MakeShared<FJsonObject>();
	Victim->SetStringField(TEXT("entity_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Victim->SetStringField(TEXT("role"), TEXT("Combatant"));
	TSharedPtr<FJsonObject> Weapon = MakeShared<FJsonObject>();
	Weapon->SetStringField(TEXT("instance_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Weapon->SetStringField(TEXT("definition_id"), TEXT("test.weapon"));
	TSharedPtr<FJsonObject> Provenance = MakeShared<FJsonObject>();
	Provenance->SetStringField(TEXT("raidInstanceId"), RaidText);
	Provenance->SetStringField(TEXT("source"), TEXT("NpcEquipment"));
	Provenance->SetArrayField(TEXT("transferHistory"), {});
	TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
	Item->SetNumberField(TEXT("schemaVersion"), 1);
	Item->SetStringField(TEXT("instanceId"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Item->SetStringField(TEXT("definitionId"), TEXT("test.equipment"));
	Item->SetNumberField(TEXT("quantity"), 1);
	Item->SetObjectField(TEXT("provenance"), Provenance);
	TArray<TSharedPtr<FJsonValue>> Items;
	Items.Add(MakeShared<FJsonValueObject>(Item));
	TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetNumberField(TEXT("schema_version"), 1);
	Request->SetStringField(TEXT("event_id"), EventText);
	Request->SetStringField(TEXT("raid_instance_id"), RaidText);
	Request->SetObjectField(TEXT("victim"), Victim);
	Request->SetField(TEXT("instigator_player_id"), MakeShared<FJsonValueNull>());
	Request->SetObjectField(TEXT("weapon"), Weapon);
	Request->SetNumberField(TEXT("damage"), 10);
	Request->SetStringField(TEXT("final_damage_source"), TEXT("test.damage"));
	Request->SetArrayField(TEXT("equipment_items"), Items);
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProximaGameApiSubsystem* Api = NewObject<UProximaGameApiSubsystem>(GameInstance);
	FString Failure;
	TestTrue(TEXT("Actor-independent canonical event can be journaled"),
		Api->PrepareNpcDeathOutbox(Map, Request, Failure));
	TestTrue(TEXT("Exact event can be prepared again"), Api->PrepareNpcDeathOutbox(Map, Request, Failure));
	Item->SetNumberField(TEXT("quantity"), 2);
	TestFalse(TEXT("Same event ID cannot replace equipment snapshot"),
		Api->PrepareNpcDeathOutbox(Map, Request, Failure));
	Item->SetNumberField(TEXT("quantity"), 1);
	UProximaGameApiSubsystem* Restarted = NewObject<UProximaGameApiSubsystem>(GameInstance);
	TArray<FGuid> Recovered;
	TestTrue(TEXT("Fresh subsystem discovers original actorless event"),
		Restarted->GetNpcDeathOutboxEvents(Map, Raid, Recovered, Failure));
	TestTrue(TEXT("Discovery preserves exact event ID"), Recovered.Num() == 1 && Recovered[0] == Event);
	TSharedPtr<FJsonObject> MissingReceipt;
	TestFalse(TEXT("A pending event does not invent a committed receipt"),
		Restarted->GetNpcDeathOutboxReceipt(Map, Raid, Event, MissingReceipt, Failure));
	TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetBoolField(TEXT("ok"), true);
	Receipt->SetStringField(TEXT("event_id"), EventText);
	Receipt->SetBoolField(TEXT("replayed"), true);
	Receipt->SetStringField(TEXT("corpse_container_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Receipt->SetStringField(TEXT("loot_custody_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Receipt->SetArrayField(TEXT("items"), Items);
	Receipt->SetBoolField(TEXT("claim_available"), true);
	Receipt->SetNumberField(TEXT("snapshot_revision"), 1);
	TestTrue(TEXT("Exact replay receipt validates without an actor"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, Receipt));
	Receipt->SetStringField(TEXT("event_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Another event's receipt is rejected"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, Receipt));
	Receipt->SetStringField(TEXT("event_id"), EventText);
	TSharedPtr<FJsonObject> AlteredItem = MakeShared<FJsonObject>(*Item);
	AlteredItem->SetNumberField(TEXT("quantity"), 2);
	TArray<TSharedPtr<FJsonValue>> AlteredItems;
	AlteredItems.Add(MakeShared<FJsonValueObject>(AlteredItem));
	Receipt->SetArrayField(TEXT("items"), AlteredItems);
	TestFalse(TEXT("Changed equipment in a receipt is rejected"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, Receipt));
	Receipt->SetArrayField(TEXT("items"), Items);
	Receipt->SetNumberField(TEXT("snapshot_revision"), 0);
	TestFalse(TEXT("A receipt without committed custody revision is rejected"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, Receipt));
	Receipt->SetNumberField(TEXT("snapshot_revision"), 1);
	TSharedPtr<FJsonObject> Current = MakeShared<FJsonObject>();
	Current->SetBoolField(TEXT("ok"), true);
	Current->SetStringField(TEXT("raid_id"), Map);
	Current->SetStringField(TEXT("raid_instance_id"), RaidText);
	Current->SetStringField(TEXT("event_id"), EventText);
	Current->SetStringField(TEXT("corpse_container_id"), Receipt->GetStringField(TEXT("corpse_container_id")));
	Current->SetStringField(TEXT("loot_custody_id"), Receipt->GetStringField(TEXT("loot_custody_id")));
	Current->SetStringField(TEXT("participant_id"), TEXT("participant.test"));
	Current->SetNumberField(TEXT("snapshot_revision"), 1);
	Current->SetArrayField(TEXT("items"), Items);
	Current->SetBoolField(TEXT("claim_available"), true);
	Current->SetStringField(TEXT("state"), TEXT("AVAILABLE"));
	TestTrue(TEXT("Current custody accepts matching event and equipment"),
		UProximaGameApiSubsystem::IsValidNpcCurrentCustody(Current, Receipt, Map, Raid, Event));
	Current->SetStringField(TEXT("event_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Current custody rejects another event"),
		UProximaGameApiSubsystem::IsValidNpcCurrentCustody(Current, Receipt, Map, Raid, Event));
	Current->SetStringField(TEXT("event_id"), EventText);
	Current->SetArrayField(TEXT("items"), AlteredItems);
	TestFalse(TEXT("Current custody rejects equipment not in original receipt"),
		UProximaGameApiSubsystem::IsValidNpcCurrentCustody(Current, Receipt, Map, Raid, Event));
	Current->SetArrayField(TEXT("items"), {});
	Current->SetBoolField(TEXT("claim_available"), false);
	Current->SetStringField(TEXT("state"), TEXT("CLAIMED"));
	Current->SetNumberField(TEXT("snapshot_revision"), 2);
	TestTrue(TEXT("A later empty claimed snapshot remains observable, not repopulated"),
		UProximaGameApiSubsystem::IsValidNpcCurrentCustody(Current, Receipt, Map, Raid, Event));
	Victim->SetStringField(TEXT("role"), TEXT("Civilian"));
	Request->SetArrayField(TEXT("equipment_items"), {});
	TSharedPtr<FJsonObject> CivilianReceipt = MakeShared<FJsonObject>();
	CivilianReceipt->SetBoolField(TEXT("ok"), true);
	CivilianReceipt->SetStringField(TEXT("event_id"), EventText);
	CivilianReceipt->SetBoolField(TEXT("replayed"), false);
	CivilianReceipt->SetStringField(TEXT("consequence_id"), TEXT("consequence.test"));
	TestTrue(TEXT("Civilian consequence validates without an actor"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, CivilianReceipt));
	CivilianReceipt->SetStringField(TEXT("loot_custody_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	TestFalse(TEXT("Civilian consequence cannot claim corpse custody"),
		UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(Request, CivilianReceipt));
	const FString Path = FPaths::Combine(State.Directory, TEXT("npc-death-outbox"), EventText + TEXT(".json"));
	FFileHelper::SaveStringToFile(TEXT("{"), *(Path + TEXT(".pending")));
	TestFalse(TEXT("An interrupted staged write blocks discovery"),
		Restarted->GetNpcDeathOutboxEvents(Map, Raid, Recovered, Failure));
	IFileManager::Get().Delete(*(Path + TEXT(".pending")));
	FFileHelper::SaveStringToFile(TEXT("{"), *Path);
	TestFalse(TEXT("Corrupt journal blocks discovery"), Restarted->GetNpcDeathOutboxEvents(Map, Raid, Recovered, Failure));
	return true;
}

#endif
