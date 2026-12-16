#if WITH_DEV_AUTOMATION_TESTS

#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaExtractionJournalTest,
	"Proxima.Raid.Extraction.ImmutableJournal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaExtractionJournalTest::RunTest(const FString& Parameters)
{
	struct FScopedState
	{
		FString Previous = FPlatformMisc::GetEnvironmentVariable(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"));
		FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
			TEXT("ExtractionJournal"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
		FScopedState() { FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Directory); }
		~FScopedState()
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("PROXIMA_LOCAL_STATE_DIRECTORY"), *Previous);
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	} State;
	const FString Map = TEXT("ship_maintenance_bay");
	const FGuid Operation = FGuid::NewGuid();
	const FString Key = Operation.ToString(EGuidFormats::DigitsLower);
	const FString Raid = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	const FString Payload = FString::Printf(
		TEXT("{\"schema_version\":1,\"result\":{\"schemaVersion\":1,\"resultVersion\":1,\"reason\":\"test\",")
		TEXT("\"idempotencyKey\":\"%s\",\"outcome\":\"Extracted\",")
		TEXT("\"raidInstanceId\":\"%s\",\"participantId\":\"p\",\"lootSnapshotRef\":\"r\",\"finalizedSequence\":1},")
		TEXT("\"snapshot\":{\"schemaVersion\":1,\"snapshotVersion\":1,\"raidInstanceId\":\"%s\",\"participantId\":\"p\",\"reference\":\"r\",")
		TEXT("\"finalizedSequence\":1,\"items\":[]}}"), *Key, *Raid, *Raid);
	FTCHARToUTF8 Utf8(*Payload);
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
	UProximaGameApiSubsystem* Api = NewObject<UProximaGameApiSubsystem>(GameInstance);
	FString Failure;
	TestTrue(TEXT("Original request is durably journaled"), Api->PrepareExtractionJournal(Map, Operation, Bytes, Failure));
	TestTrue(TEXT("Identical bytes are idempotent"), Api->PrepareExtractionJournal(Map, Operation, Bytes, Failure));
	TArray<uint8> Changed = Bytes;
	Changed.Add(' ');
	TestFalse(TEXT("Changed bytes cannot replace request"), Api->PrepareExtractionJournal(Map, Operation, Changed, Failure));
	TArray<uint8> Loaded;
	TestTrue(TEXT("Original bytes survive subsystem recreation"),
		NewObject<UProximaGameApiSubsystem>(GameInstance)->LoadExtractionJournal(Map, Operation, Loaded, Failure));
	TestTrue(TEXT("Exact bytes are retained"), Loaded == Bytes);
	TArray<FGuid> Operations;
	TestTrue(TEXT("Journal is discoverable"), Api->GetExtractionJournalOperations(Map, Operations, Failure));
	TestTrue(TEXT("Discovery returns original operation"), Operations.Num() == 1 && Operations[0] == Operation);
	const FString Path = FPaths::Combine(State.Directory, TEXT("extraction-outbox"), Map, Key + TEXT(".json"));
	FFileHelper::SaveStringToFile(TEXT("interrupted"), *(Path + TEXT(".pending")));
	TestFalse(TEXT("Interrupted write blocks recovery"), Api->LoadExtractionJournal(Map, Operation, Loaded, Failure));
	TestFalse(TEXT("Interrupted write blocks discovery"), Api->GetExtractionJournalOperations(Map, Operations, Failure));
	IFileManager::Get().Delete(*(Path + TEXT(".pending")));
	FFileHelper::SaveStringToFile(TEXT("{}"), *Path);
	TestFalse(TEXT("Corrupt journal blocks replay"), Api->LoadExtractionJournal(Map, Operation, Loaded, Failure));
	TSharedPtr<FJsonObject> Status = MakeShared<FJsonObject>();
	Status->SetBoolField(TEXT("ok"), true);
	Status->SetStringField(TEXT("state"), TEXT("UNKNOWN"));
	TestTrue(TEXT("UNKNOWN remains an observable nonterminal state"),
		UProximaGameApiSubsystem::IsValidExtractionStatus(Status, {}));
	Status->SetStringField(TEXT("state"), TEXT("NOT_COMMITTED"));
	TestFalse(TEXT("No fabricated not-committed status is accepted"),
		UProximaGameApiSubsystem::IsValidExtractionStatus(Status, {}));
	TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetBoolField(TEXT("ok"), true);
	Receipt->SetBoolField(TEXT("replayed"), false);
	Receipt->SetStringField(TEXT("settlement_id"), TEXT("local_test"));
	Receipt->SetArrayField(TEXT("retained_item_ids"), {});
	Receipt->SetArrayField(TEXT("lost_item_ids"), {});
	Status->SetStringField(TEXT("state"), TEXT("COMMITTED"));
	Status->SetObjectField(TEXT("receipt"), Receipt);
	TestTrue(TEXT("Frozen committed receipt is accepted"),
		UProximaGameApiSubsystem::IsValidExtractionStatus(Status, {}));
	TestFalse(TEXT("Receipt missing expected retained item is rejected"),
		UProximaGameApiSubsystem::IsValidExtractionStatus(Status, {FGuid::NewGuid().ToString(EGuidFormats::DigitsLower)}));
	return true;
}

#endif
