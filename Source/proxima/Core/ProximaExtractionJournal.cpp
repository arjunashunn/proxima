#include "Core/ProximaGameApiSubsystem.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	bool ValidRaidDirectory(const FString& RaidId)
	{
		if (RaidId.IsEmpty() || RaidId.Len() > 128) return false;
		for (const TCHAR C : RaidId)
			if (!((C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('A') && C <= TEXT('Z')) ||
				(C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('_') || C == TEXT('-'))) return false;
		return true;
	}

	FString ExtractionPath(const FString& Directory, const FString& RaidId, const FGuid& Operation)
	{
		return FPaths::Combine(Directory, TEXT("extraction-outbox"), RaidId,
			Operation.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	}

	bool ParseExtraction(const TArray<uint8>& Bytes, const FGuid& Operation, TArray<FString>& OutItems)
	{
		OutItems.Reset();
		if (Bytes.IsEmpty() || Bytes.Num() > 1024 * 1024) return false;
		FString Text;
		FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
		TSharedPtr<FJsonObject> Body;
		const TSharedPtr<FJsonObject>* Result = nullptr;
		const TSharedPtr<FJsonObject>* Snapshot = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		FString Key, Raid, SnapshotRaid, Participant, SnapshotParticipant, Reference, SnapshotReference, Outcome, Reason;
		double Schema = 0, ResultSchema = 0, ResultVersion = 0, SnapshotSchema = 0, SnapshotVersion = 0;
		double Sequence = 0, SnapshotSequence = 0;
		FGuid RaidGuid;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Body) || !Body.IsValid() ||
			Body->Values.Num() != 3 || !Body->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 ||
			!Body->TryGetObjectField(TEXT("result"), Result) || !Result || !Result->IsValid() ||
			!Body->TryGetObjectField(TEXT("snapshot"), Snapshot) || !Snapshot || !Snapshot->IsValid() ||
			(*Result)->Values.Num() != 9 || (*Snapshot)->Values.Num() != 7 ||
			!(*Result)->TryGetNumberField(TEXT("schemaVersion"), ResultSchema) || ResultSchema != 1 ||
			!(*Result)->TryGetNumberField(TEXT("resultVersion"), ResultVersion) || ResultVersion != 1 ||
			!(*Snapshot)->TryGetNumberField(TEXT("schemaVersion"), SnapshotSchema) || SnapshotSchema != 1 ||
			!(*Snapshot)->TryGetNumberField(TEXT("snapshotVersion"), SnapshotVersion) || SnapshotVersion != 1 ||
			!(*Result)->TryGetStringField(TEXT("idempotencyKey"), Key) ||
			!Key.Equals(Operation.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
			!(*Result)->TryGetStringField(TEXT("outcome"), Outcome) || Outcome != TEXT("Extracted") ||
			!(*Result)->TryGetStringField(TEXT("raidInstanceId"), Raid) ||
			!FGuid::ParseExact(Raid, EGuidFormats::DigitsLower, RaidGuid) || !RaidGuid.IsValid() ||
			RaidGuid.ToString(EGuidFormats::DigitsLower) != Raid ||
			!(*Snapshot)->TryGetStringField(TEXT("raidInstanceId"), SnapshotRaid) ||
			!Raid.Equals(SnapshotRaid, ESearchCase::CaseSensitive) ||
			!(*Result)->TryGetStringField(TEXT("participantId"), Participant) || Participant.IsEmpty() ||
			!(*Snapshot)->TryGetStringField(TEXT("participantId"), SnapshotParticipant) ||
			!Participant.Equals(SnapshotParticipant, ESearchCase::CaseSensitive) ||
			!(*Result)->TryGetStringField(TEXT("reason"), Reason) ||
			!(*Result)->TryGetStringField(TEXT("lootSnapshotRef"), Reference) || Reference.IsEmpty() ||
			!(*Snapshot)->TryGetStringField(TEXT("reference"), SnapshotReference) ||
			!Reference.Equals(SnapshotReference, ESearchCase::CaseSensitive) ||
			!(*Result)->TryGetNumberField(TEXT("finalizedSequence"), Sequence) ||
			!FMath::IsFinite(Sequence) || Sequence < 0 || Sequence > MAX_int32 ||
			FMath::FloorToDouble(Sequence) != Sequence ||
			!(*Snapshot)->TryGetNumberField(TEXT("finalizedSequence"), SnapshotSequence) || Sequence != SnapshotSequence ||
			!(*Snapshot)->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() > 128)
			return false;
		TSet<FString> Seen;
		for (const TSharedPtr<FJsonValue>& Value : *Items)
		{
			FString Id, Definition;
			FGuid Parsed;
			double ItemSchema = 0, Quantity = 0;
			const TSharedPtr<FJsonObject>* Provenance = nullptr;
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid() || Item->Values.Num() != 5 ||
				!Item->TryGetNumberField(TEXT("schemaVersion"), ItemSchema) || ItemSchema != 1 ||
				!Item->TryGetStringField(TEXT("definitionId"), Definition) || Definition.IsEmpty() ||
				!Item->TryGetNumberField(TEXT("quantity"), Quantity) || !FMath::IsFinite(Quantity) ||
				Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
				!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
				!Item->TryGetStringField(TEXT("instanceId"), Id) ||
				!FGuid::ParseExact(Id, EGuidFormats::DigitsLower, Parsed) || !Parsed.IsValid() ||
				Parsed.ToString(EGuidFormats::DigitsLower) != Id || Seen.Contains(Id)) return false;
			Seen.Add(Id);
			OutItems.Add(Id);
		}
		return true;
	}

	bool ValidReceipt(const TSharedPtr<FJsonObject>& Receipt, const TArray<FString>& ExpectedItems,
		const bool bAllowCurrentProfile = false)
	{
		bool bOk = false, bReplayed = false;
		FString Settlement;
		const TArray<TSharedPtr<FJsonValue>>* Retained = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Lost = nullptr;
		if (!Receipt.IsValid() ||
			(Receipt->Values.Num() != 5 &&
				!(bAllowCurrentProfile && Receipt->Values.Num() == 6 && Receipt->HasField(TEXT("retained_inventory")))) ||
			!Receipt->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Receipt->TryGetBoolField(TEXT("replayed"), bReplayed) ||
			!Receipt->TryGetStringField(TEXT("settlement_id"), Settlement) || Settlement.IsEmpty() ||
			!Receipt->TryGetArrayField(TEXT("retained_item_ids"), Retained) || !Retained ||
			!Receipt->TryGetArrayField(TEXT("lost_item_ids"), Lost) || !Lost ||
			Retained->Num() != ExpectedItems.Num()) return false;
		TSet<FString> Seen;
		for (const TSharedPtr<FJsonValue>& Value : *Retained)
		{
			FString Id;
			if (!Value.IsValid() || !Value->TryGetString(Id) || !ExpectedItems.Contains(Id) || Seen.Contains(Id))
				return false;
			Seen.Add(Id);
		}
		for (const TSharedPtr<FJsonValue>& Value : *Lost)
		{
			FString Id;
			FGuid Parsed;
			if (!Value.IsValid() || !Value->TryGetString(Id) || !FGuid::ParseExact(Id, EGuidFormats::DigitsLower, Parsed) ||
				!Parsed.IsValid() || Parsed.ToString(EGuidFormats::DigitsLower) != Id || Seen.Contains(Id)) return false;
			Seen.Add(Id);
		}
		return true;
	}
}

bool UProximaGameApiSubsystem::LoadExtractionJournal(const FString& RaidId, const FGuid& Operation,
	TArray<uint8>& OutBytes, FString& OutFailureReason) const
{
	OutBytes.Reset();
	OutFailureReason = TEXT("Extraction journal is missing, incomplete, corrupt, or mismatched.");
	if (!ValidRaidDirectory(RaidId) || !Operation.IsValid()) return false;
	const FString Path = ExtractionPath(GetLocalStateDirectory(), RaidId, Operation);
	if (IFileManager::Get().FileExists(*(Path + TEXT(".pending"))) ||
		IFileManager::Get().FileSize(*Path) <= 0 || IFileManager::Get().FileSize(*Path) > 2 * 1024 * 1024) return false;
	FString Text, SavedRaid, Encoded, Digest;
	double Schema = 0;
	TSharedPtr<FJsonObject> Journal;
	TArray<FString> Items;
	if (!FFileHelper::LoadFileToString(Text, *Path) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Journal) || !Journal.IsValid() ||
		Journal->Values.Num() != 4 || !Journal->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 ||
		!Journal->TryGetStringField(TEXT("raid_id"), SavedRaid) || !SavedRaid.Equals(RaidId, ESearchCase::CaseSensitive) ||
		!Journal->TryGetStringField(TEXT("request_base64"), Encoded) || !FBase64::Decode(Encoded, OutBytes) ||
		!Journal->TryGetStringField(TEXT("request_md5"), Digest) ||
		Digest != FMD5::HashBytes(OutBytes.GetData(), OutBytes.Num()) || !ParseExtraction(OutBytes, Operation, Items))
	{
		OutBytes.Reset();
		return false;
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::PrepareExtractionJournal(const FString& RaidId, const FGuid& Operation,
	const TArray<uint8>& RequestBytes, FString& OutFailureReason)
{
	TArray<FString> Items;
	OutFailureReason = TEXT("Extraction request cannot be journaled.");
	if (!ValidRaidDirectory(RaidId) || !Operation.IsValid() || !ParseExtraction(RequestBytes, Operation, Items)) return false;
	const FString Path = ExtractionPath(GetLocalStateDirectory(), RaidId, Operation);
	if (IFileManager::Get().FileExists(*Path) || IFileManager::Get().FileExists(*(Path + TEXT(".pending"))))
	{
		TArray<uint8> Existing;
		if (!LoadExtractionJournal(RaidId, Operation, Existing, OutFailureReason)) return false;
		if (Existing != RequestBytes)
		{
			OutFailureReason = TEXT("Extraction operation already has different immutable request bytes.");
			return false;
		}
		return true;
	}
	if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)) return false;
	TSharedPtr<FJsonObject> Journal = MakeShared<FJsonObject>();
	Journal->SetNumberField(TEXT("schema_version"), 1);
	Journal->SetStringField(TEXT("raid_id"), RaidId);
	Journal->SetStringField(TEXT("request_base64"), FBase64::Encode(RequestBytes));
	Journal->SetStringField(TEXT("request_md5"), FMD5::HashBytes(RequestBytes.GetData(), RequestBytes.Num()));
	FString Text;
	if (!FJsonSerializer::Serialize(Journal.ToSharedRef(), TJsonWriterFactory<>::Create(&Text))) return false;
	IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> File(Platform.OpenWrite(*(Path + TEXT(".pending")), false, false));
	if (!File) return false;
	FTCHARToUTF8 Utf8(*Text);
	if (!File->Write(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()) || !File->Flush(true)) return false;
	File.Reset();
	if (!IFileManager::Get().Move(*Path, *(Path + TEXT(".pending")), false, true)) return false;
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::GetExtractionJournalOperations(const FString& RaidId,
	TArray<FGuid>& OutOperations, FString& OutFailureReason) const
{
	OutOperations.Reset();
	OutFailureReason = TEXT("Extraction journal discovery failed or contains incomplete records.");
	if (!ValidRaidDirectory(RaidId)) return false;
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), TEXT("extraction-outbox"), RaidId);
	if (!IFileManager::Get().MakeDirectory(*Directory, true)) return false;
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(FPaths::Combine(Directory, TEXT("*"))), true, false);
	for (const FString& Name : Names)
	{
		FGuid Operation;
		TArray<uint8> Bytes;
		if (!Name.EndsWith(TEXT(".json"), ESearchCase::CaseSensitive) ||
			!FGuid::ParseExact(FPaths::GetBaseFilename(Name), EGuidFormats::DigitsLower, Operation) ||
			Operation.ToString(EGuidFormats::DigitsLower) != FPaths::GetBaseFilename(Name) ||
			!LoadExtractionJournal(RaidId, Operation, Bytes, OutFailureReason))
		{
			OutOperations.Reset();
			return false;
		}
		OutOperations.Add(Operation);
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::RetryJournaledExtraction(const FString& RaidId, const FGuid& Operation,
	UProximaInventoryComponent* FencedInventory, FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	TArray<uint8> Bytes;
	TArray<uint8> BoundBytes;
	TArray<FString> ExpectedItems;
	FGuid FenceOperation;
	bool bSubmitted = false, bPreimageIntact = false;
	if (!IsLocalListenServerMode() || !Completion.IsBound() ||
		!LoadExtractionJournal(RaidId, Operation, Bytes, OutFailureReason) ||
		!ParseExtraction(Bytes, Operation, ExpectedItems) || !IsValid(FencedInventory) ||
		!FencedInventory->InspectInventoryMutationFenceOnServer(FenceOperation, bSubmitted, bPreimageIntact) ||
		FenceOperation != Operation || !bSubmitted || !bPreimageIntact ||
		!FencedInventory->CopyInventoryMutationFenceRequestOnServer(Operation, BoundBytes) || BoundBytes != Bytes)
	{
		if (OutFailureReason.IsEmpty())
			OutFailureReason = TEXT("Extraction replay requires the intact submitted fence and original journal bytes.");
		return false;
	}
	return QueueBytesRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/extractions"), *RaidId),
		&Bytes, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[ExpectedItems, Completion](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Validated.bSucceeded && !ValidReceipt(Response.Body, ExpectedItems, true))
				{
					Validated.bSucceeded = false;
					Validated.ErrorCode = FName(TEXT("INVALID_SETTLEMENT_RECEIPT"));
					Validated.ErrorMessage = TEXT("Extraction receipt does not match the journaled snapshot.");
					Validated.Body.Reset();
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::IsValidExtractionStatus(const TSharedPtr<FJsonObject>& Body,
	const TArray<FString>& ExpectedItems)
{
	bool bOk = false;
	FString State;
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	return Body.IsValid() && Body->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
		Body->TryGetStringField(TEXT("state"), State) &&
		((State.Equals(TEXT("UNKNOWN"), ESearchCase::CaseSensitive) && Body->Values.Num() == 2) ||
		(State.Equals(TEXT("COMMITTED"), ESearchCase::CaseSensitive) && Body->Values.Num() == 3 &&
			Body->TryGetObjectField(TEXT("receipt"), Receipt) && Receipt && ValidReceipt(*Receipt, ExpectedItems)));
}

bool UProximaGameApiSubsystem::QueryJournaledExtractionStatus(const FString& RaidId, const FGuid& Operation,
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	TArray<uint8> Bytes;
	TArray<FString> ExpectedItems;
	if (!IsLocalListenServerMode() || !Completion.IsBound() ||
		!LoadExtractionJournal(RaidId, Operation, Bytes, OutFailureReason) ||
		!ParseExtraction(Bytes, Operation, ExpectedItems)) return false;
	return QueueBytesRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/extraction-status"), *RaidId),
		&Bytes, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[ExpectedItems, Completion](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Validated.bSucceeded && !IsValidExtractionStatus(Response.Body, ExpectedItems))
				{
					Validated.bSucceeded = false;
					Validated.ErrorCode = FName(TEXT("INVALID_EXTRACTION_STATUS"));
					Validated.ErrorMessage = TEXT("Extraction status does not match the journaled snapshot.");
					Validated.Body.Reset();
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}
