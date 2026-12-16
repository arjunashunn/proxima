#include "Core/ProximaGameApiSubsystem.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	struct FClaimRecord
	{
		FString RaidId;
		FString CustodyRoute;
		FString CustodyId;
		FString State;
		FString DefinitionIdText;
		FGuid OperationId;
		FGuid SourceId;
		FGuid DestinationId;
		FProximaParticipantId ParticipantId;
		uint64 ExpectedRevision = 0;
		FProximaInventoryItem Item;
		TSharedPtr<FJsonObject> Root;
		TSharedPtr<FJsonObject> Request;
	};

	bool LootGuidField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FGuid& Out)
	{
		FString Text;
		return Object.IsValid() && Object->TryGetStringField(Key, Text) &&
			FGuid::ParseExact(Text, EGuidFormats::DigitsLower, Out) && Out.IsValid() &&
			Out.ToString(EGuidFormats::DigitsLower) == Text;
	}

	bool ReadRecord(const TSharedPtr<FJsonObject>& Root, FClaimRecord& Out)
	{
		double Version = 0, RequestVersion = 0, ItemVersion = 0, Revision = 0, Quantity = 0;
		const TSharedPtr<FJsonObject>* Request = nullptr;
		const TSharedPtr<FJsonObject>* Item = nullptr;
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
		FString Source, DefinitionId, HistoryOperation;
		if (!Root.IsValid() || !Root->HasTypedField<EJson::Number>(TEXT("schema_version")) ||
			!Root->TryGetNumberField(TEXT("schema_version"), Version) || Version != 1 ||
			!Root->TryGetStringField(TEXT("raid_id"), Out.RaidId) || Out.RaidId.IsEmpty() ||
			!Root->TryGetStringField(TEXT("custody_route"), Out.CustodyRoute) ||
			(Out.CustodyRoute != TEXT("corpses") && Out.CustodyRoute != TEXT("loot-custodies")) ||
			!Root->TryGetStringField(TEXT("custody_id"), Out.CustodyId) ||
			!Root->TryGetStringField(TEXT("state"), Out.State) ||
			(Out.State != TEXT("Pending") && Out.State != TEXT("Committed") &&
				Out.State != TEXT("Reconciled") && Out.State != TEXT("NeedsReview")) ||
			!Root->TryGetObjectField(TEXT("request"), Request) || !Request || !Request->IsValid() ||
			(*Request)->Values.Num() != 7 ||
			!(*Request)->HasTypedField<EJson::Number>(TEXT("schema_version")) ||
			!(*Request)->TryGetNumberField(TEXT("schema_version"), RequestVersion) || RequestVersion != 1 ||
			!LootGuidField(*Request, TEXT("operation_id"), Out.OperationId) ||
			!LootGuidField(*Request, TEXT("source_container_id"), Out.SourceId) ||
			!LootGuidField(*Request, TEXT("destination_container_id"), Out.DestinationId) ||
			Out.SourceId == Out.DestinationId ||
			!(*Request)->TryGetStringField(TEXT("participant_id"), Out.ParticipantId.Value) || !Out.ParticipantId.IsValid() ||
			!(*Request)->HasTypedField<EJson::Number>(TEXT("expected_revision")) ||
			!(*Request)->TryGetNumberField(TEXT("expected_revision"), Revision) ||
			!FMath::IsFinite(Revision) || Revision < 1 || Revision >= 9007199254740991.0 ||
			FMath::FloorToDouble(Revision) != Revision ||
			!(*Request)->TryGetObjectField(TEXT("item"), Item) || !Item || !Item->IsValid() ||
			(*Item)->Values.Num() != 5 ||
			!(*Item)->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
			!(*Item)->TryGetNumberField(TEXT("schemaVersion"), ItemVersion) || ItemVersion != 1 ||
			!LootGuidField(*Item, TEXT("instanceId"), Out.Item.InstanceId) ||
			!(*Item)->TryGetStringField(TEXT("definitionId"), DefinitionId) || DefinitionId.IsEmpty() ||
			!(*Item)->HasTypedField<EJson::Number>(TEXT("quantity")) ||
			!(*Item)->TryGetNumberField(TEXT("quantity"), Quantity) ||
			!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
			!(*Item)->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
			(*Provenance)->Values.Num() != 3 ||
			!LootGuidField(*Provenance, TEXT("raidInstanceId"), Out.Item.RaidInstanceId) ||
			!(*Provenance)->TryGetStringField(TEXT("source"), Source) ||
			Source != (Out.CustodyRoute == TEXT("corpses") ? TEXT("NpcEquipment") : TEXT("WorldLoot")) ||
			!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History || History->Num() != 1 ||
			!(*History)[0].IsValid() || !(*History)[0]->TryGetString(HistoryOperation) ||
			HistoryOperation != Out.OperationId.ToString(EGuidFormats::DigitsLower)) return false;
		FGuid CustodyGuid;
		if (!FGuid::ParseExact(Out.CustodyId, EGuidFormats::DigitsLower, CustodyGuid) || !CustodyGuid.IsValid() ||
			CustodyGuid.ToString(EGuidFormats::DigitsLower) != Out.CustodyId) return false;
		Out.Root = Root;
		Out.Request = *Request;
		Out.ExpectedRevision = static_cast<uint64>(Revision);
		Out.Item.DefinitionId = FName(*DefinitionId);
		Out.DefinitionIdText = DefinitionId;
		Out.Item.Quantity = static_cast<int32>(Quantity);
		Out.Item.ProvenanceSource = FName(*Source);
		Out.Item.TransferHistory = {Out.OperationId};
		return true;
	}

	bool ReadFile(const FString& Path, FClaimRecord& Out)
	{
		FString Json;
		TSharedPtr<FJsonObject> Root;
		return FFileHelper::LoadFileToString(Json, *Path) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && ReadRecord(Root, Out);
	}

	bool WriteFile(const FString& Path, const TSharedPtr<FJsonObject>& Root)
	{
		FString Json;
		if (!Root.IsValid() || !FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Json)) ||
			!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)) return false;
		const FString PendingPath = Path + TEXT(".pending");
		return FFileHelper::SaveStringToFile(Json, *PendingPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
			IFileManager::Get().Move(*Path, *PendingPath, true, true);
	}

	bool SameClaim(const FClaimRecord& A, const FClaimRecord& B)
	{
		return A.RaidId == B.RaidId && A.CustodyRoute == B.CustodyRoute && A.CustodyId == B.CustodyId &&
			A.OperationId == B.OperationId && A.ParticipantId.Value == B.ParticipantId.Value &&
			A.SourceId == B.SourceId && A.DestinationId == B.DestinationId && A.ExpectedRevision == B.ExpectedRevision &&
			A.Item.InstanceId == B.Item.InstanceId && A.DefinitionIdText == B.DefinitionIdText &&
			A.Item.Quantity == B.Item.Quantity && A.Item.RaidInstanceId == B.Item.RaidInstanceId &&
			A.Item.ProvenanceSource == B.Item.ProvenanceSource && A.Item.TransferHistory == B.Item.TransferHistory;
	}

	FProximaGameApiResponse RecoveryFailure(const FString& Message)
	{
		FProximaGameApiResponse Response;
		Response.ErrorCode = FName(TEXT("LOOT_RECOVERY_UNCERTAIN"));
		Response.ErrorMessage = Message;
		Response.bRetryable = true;
		return Response;
	}
}

struct FProximaLootClaimRecoveryBatch
{
	FString RaidId;
	FGuid RaidInstanceId;
	FProximaParticipantId ParticipantId;
	TArray<FString> Paths;
	int32 Next = 0;
	FProximaGameApiCompletion Completion;
};

bool UProximaGameApiSubsystem::PrepareLootClaimJournal(const FString& RaidId, const FString& CustodyRoute,
	const FString& CustodyId, const TSharedPtr<FJsonObject>& Request, FString& OutPath, FString& OutFailure)
{
	OutFailure = TEXT("Cannot persist the exact authoritative claim before dispatch.");
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema_version"), 1);
	Root->SetStringField(TEXT("raid_id"), RaidId);
	Root->SetStringField(TEXT("custody_route"), CustodyRoute);
	Root->SetStringField(TEXT("custody_id"), CustodyId);
	Root->SetStringField(TEXT("state"), TEXT("Pending"));
	Root->SetObjectField(TEXT("request"), Request);
	FClaimRecord Record;
	if (!ReadRecord(Root, Record) || !IsValidServiceId(RaidId)) return false;
	OutPath = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"),
		Record.OperationId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	if (FPaths::FileExists(OutPath))
	{
		FClaimRecord Existing;
		if (!ReadFile(OutPath, Existing) || !SameClaim(Existing, Record))
		{
			OutFailure = TEXT("Persisted claim is unreadable or this operation ID is bound to another exact payload.");
			return false;
		}
	}
	else if (!WriteFile(OutPath, Root)) return false;
	OutFailure.Reset();
	return true;
}

bool UProximaGameApiSubsystem::StoreLootClaimReceipt(const FString& Path, const TSharedPtr<FJsonObject>& Receipt)
{
	FClaimRecord Record;
	if (!ReadFile(Path, Record) || !IsCommittedNpcClaimReceipt(Receipt, Record.CustodyId, Record.OperationId,
		Record.ExpectedRevision, Record.SourceId, Record.DestinationId, Record.Item)) return false;
	if (Record.State == TEXT("Reconciled")) return true;
	Record.Root->SetStringField(TEXT("state"), TEXT("Committed"));
	Record.Root->SetObjectField(TEXT("receipt"), Receipt);
	return WriteFile(Path, Record.Root);
}

bool UProximaGameApiSubsystem::RecordLootClaimConflict(const FString& Path, FName Reason)
{
	FClaimRecord Record;
	if (!ReadFile(Path, Record) || Record.State == TEXT("Committed") || Record.State == TEXT("Reconciled")) return false;
	Record.Root->SetStringField(TEXT("state"), TEXT("NeedsReview"));
	if (Reason.IsNone()) Reason = FName(TEXT("ClaimConflictRequiresReview"));
	Record.Root->SetStringField(TEXT("review_reason"), Reason.ToString());
	if (!WriteFile(Path, Record.Root)) return false;
	FProximaLootRecoveryNotice Notice;
	Notice.OperationId = Record.OperationId;
	Notice.ItemId = Record.Item.InstanceId;
	Notice.RaidInstanceId = Record.Item.RaidInstanceId;
	Notice.ParticipantId = Record.ParticipantId;
	Notice.Status = FName(TEXT("Conflict"));
	Notice.Reason = Reason;
	if (FProximaLootRecoveryNotice* Existing = PendingLootRecoveryNotices.FindByPredicate(
		[&Record](const FProximaLootRecoveryNotice& Entry) { return Entry.OperationId == Record.OperationId; }))
	{
		if (Existing->Status != FName(TEXT("Committed"))) *Existing = Notice;
	}
	else PendingLootRecoveryNotices.Add(Notice);
	return true;
}

bool UProximaGameApiSubsystem::ImportLootOperationEnvelope(const TSharedPtr<FJsonObject>& Body,
	const FString& RaidId, const FGuid& RaidInstanceId, const FProximaParticipantId& ParticipantId,
	const FGuid& ExpectedOperation, FString& OutFailure)
{
	OutFailure = TEXT("Service loot operation envelope is invalid or conflicts with the local journal.");
	bool bOk = false;
	FString ReturnedRaid, ReturnedInstance, ReturnedParticipant;
	const TArray<TSharedPtr<FJsonValue>>* Operations = nullptr;
	if (!Body.IsValid() || Body->Values.Num() != 5 || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("raid_id"), ReturnedRaid) || ReturnedRaid != RaidId ||
		!Body->TryGetStringField(TEXT("raid_instance_id"), ReturnedInstance) ||
		ReturnedInstance != RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
		!Body->TryGetStringField(TEXT("participant_id"), ReturnedParticipant) || ReturnedParticipant != ParticipantId.Value ||
		!Body->TryGetArrayField(TEXT("operations"), Operations) || !Operations || Operations->Num() > 10000 ||
		(ExpectedOperation.IsValid() && Operations->Num() != 1)) return false;
	TArray<FClaimRecord> Records;
	TArray<TSharedPtr<FJsonObject>> Receipts;
	TSet<FGuid> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Operations)
	{
		const TSharedPtr<FJsonObject> Op = Value.IsValid() ? Value->AsObject() : nullptr;
		const TSharedPtr<FJsonObject>* Request = nullptr;
		FString Kind, Custody, Status;
		bool bApplied = false;
		if (!Op.IsValid() || Op->Values.Num() != 6 ||
			!Op->TryGetStringField(TEXT("source_kind"), Kind) ||
			(Kind != TEXT("NpcEquipment") && Kind != TEXT("WorldLoot")) ||
			!Op->TryGetStringField(TEXT("custody_id"), Custody) ||
			!Op->TryGetStringField(TEXT("status"), Status) ||
			!Op->TryGetBoolField(TEXT("mutation_applied"), bApplied) ||
			!Op->TryGetObjectField(TEXT("request"), Request) || !Request || !Request->IsValid()) return false;
		TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("schema_version"), 1);
		Root->SetStringField(TEXT("raid_id"), RaidId);
		Root->SetStringField(TEXT("custody_route"), Kind == TEXT("NpcEquipment") ? TEXT("corpses") : TEXT("loot-custodies"));
		Root->SetStringField(TEXT("custody_id"), Custody);
		Root->SetStringField(TEXT("state"), TEXT("Pending"));
		Root->SetObjectField(TEXT("request"), *Request);
		FClaimRecord Record;
		if (!ReadRecord(Root, Record) || Record.Item.RaidInstanceId != RaidInstanceId ||
			Record.ParticipantId.Value != ParticipantId.Value || Seen.Contains(Record.OperationId) ||
			(ExpectedOperation.IsValid() && Record.OperationId != ExpectedOperation)) return false;
		Seen.Add(Record.OperationId);
		TSharedPtr<FJsonObject> Receipt;
		if (Status == TEXT("Pending"))
		{
			if (bApplied || !Op->HasTypedField<EJson::Null>(TEXT("receipt"))) return false;
		}
		else if (Status == TEXT("Committed"))
		{
			const TSharedPtr<FJsonObject>* Stored = nullptr;
			if (!Op->TryGetObjectField(TEXT("receipt"), Stored) || !Stored ||
				!IsCommittedNpcClaimReceipt(*Stored, Custody, Record.OperationId, Record.ExpectedRevision,
					Record.SourceId, Record.DestinationId, Record.Item)) return false;
			Receipt = *Stored;
		}
		else return false;
		Records.Add(Record);
		Receipts.Add(Receipt);
	}
	for (int32 Index = 0; Index < Records.Num(); ++Index)
	{
		const FClaimRecord& Record = Records[Index];
		const FString ExistingPath = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"),
			Record.OperationId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
		if (FPaths::FileExists(ExistingPath))
		{
			FClaimRecord Existing;
			if (!ReadFile(ExistingPath, Existing) || !SameClaim(Existing, Record)) return false;
			if (Existing.State == TEXT("Committed") || Existing.State == TEXT("Reconciled"))
			{
				const TSharedPtr<FJsonObject>* OldReceipt = nullptr;
				double OldRevision = 0, NewRevision = 0;
				if (!Receipts[Index].IsValid() ||
					!Existing.Root->TryGetObjectField(TEXT("receipt"), OldReceipt) || !OldReceipt ||
					!IsCommittedNpcClaimReceipt(*OldReceipt, Existing.CustodyId, Existing.OperationId,
						Existing.ExpectedRevision, Existing.SourceId, Existing.DestinationId, Existing.Item) ||
					!(*OldReceipt)->TryGetNumberField(TEXT("committed_custody_revision"), OldRevision) ||
					!Receipts[Index]->TryGetNumberField(TEXT("committed_custody_revision"), NewRevision) ||
					OldRevision != NewRevision) return false;
			}
		}
		FString Path;
		if (!PrepareLootClaimJournal(RaidId, Record.CustodyRoute, Record.CustodyId, Record.Request, Path, OutFailure) ||
			(Receipts[Index].IsValid() && !StoreLootClaimReceipt(Path, Receipts[Index]))) return false;
	}
	OutFailure.Reset();
	return true;
}

bool UProximaGameApiSubsystem::RecoverLootClaimsAndGetInventory(const FString& RaidId, const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId, FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	if (!IsInGameThread() || !IsValidServiceId(RaidId) || !RaidInstanceId.IsValid() ||
		!ParticipantId.IsValid() || !IsValidServiceId(ParticipantId.Value) ||
		!GetWorld() || !GetWorld()->GetAuthGameMode() || !Completion.IsBound())
	{
		OutFailureReason = TEXT("Claim recovery requires the current authenticated authoritative admission.");
		return false;
	}
	const TSharedRef<FProximaLootClaimRecoveryBatch> Batch = MakeShared<FProximaLootClaimRecoveryBatch>();
	Batch->RaidId = RaidId;
	Batch->RaidInstanceId = RaidInstanceId;
	Batch->ParticipantId = ParticipantId;
	Batch->Completion = MoveTemp(Completion);
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("GET"), FString::Printf(TEXT("/v1/raids/%s/participants/%s/loot-operations"),
		*RaidId, *ParticipantId.Value), nullptr, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda([WeakThis, Batch](const FProximaGameApiResponse& Response)
		{
			UProximaGameApiSubsystem* Api = WeakThis.Get();
			if (!Api) return;
			FString Failure;
			if (!Response.bSucceeded || !Api->ImportLootOperationEnvelope(Response.Body, Batch->RaidId,
				Batch->RaidInstanceId, Batch->ParticipantId, FGuid(), Failure))
			{
				Batch->Completion.ExecuteIfBound(RecoveryFailure(Failure.IsEmpty() ? Response.ErrorMessage : Failure));
				return;
			}
			Api->BeginLootClaimRecovery(Batch);
		}), OutFailureReason);
}

void UProximaGameApiSubsystem::BeginLootClaimRecovery(const TSharedRef<FProximaLootClaimRecoveryBatch>& Batch)
{
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"));
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	Names.Sort();
	for (const FString& Name : Names)
	{
		FClaimRecord Record;
		const FString Path = FPaths::Combine(Directory, Name);
		if (!ReadFile(Path, Record) || FPaths::GetBaseFilename(Name) != Record.OperationId.ToString(EGuidFormats::DigitsLower))
		{
			Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Claim recovery journal is corrupt; refusing to replace operation identities.")));
			return;
		}
		if (Record.RaidId == Batch->RaidId && Record.Item.RaidInstanceId == Batch->RaidInstanceId &&
			Record.ParticipantId.Value == Batch->ParticipantId.Value && Record.State != TEXT("Reconciled")) Batch->Paths.Add(Path);
	}
	RecoverNextLootClaim(Batch);
}

void UProximaGameApiSubsystem::RecoverNextLootClaim(const TSharedRef<FProximaLootClaimRecoveryBatch>& Batch)
{
	FString Failure;
	if (Batch->Next >= Batch->Paths.Num())
	{
		if (!QueueRequest(TEXT("GET"), FString::Printf(TEXT("/v1/raids/%s/inventory"), *Batch->RaidId),
			nullptr, ECredentialScope::Server, Batch->Completion, Failure))
			Batch->Completion.ExecuteIfBound(RecoveryFailure(Failure));
		return;
	}
	const FString Path = Batch->Paths[Batch->Next++];
	FClaimRecord Record;
	if (!ReadFile(Path, Record))
	{
		Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Claim journal changed during recovery.")));
		return;
	}
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	const bool bQueued = QueueRequest(TEXT("GET"),
		FString::Printf(TEXT("/v1/raids/%s/loot-operations/%s"), *Record.RaidId,
			*Record.OperationId.ToString(EGuidFormats::DigitsLower)),
		nullptr, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[WeakThis, Batch, Path, Record](const FProximaGameApiResponse& Response)
			{
				UProximaGameApiSubsystem* Api = WeakThis.Get();
				if (!Api) return;
				bool bOk = false;
				FString Status, Operation, Raid;
				const TSharedPtr<FJsonObject>& Body = Response.Body;
				const bool bRegisteredPending = !Response.bSucceeded && Response.HttpStatus == 409 &&
					Response.ErrorCode == FName(TEXT("LOOT_OPERATION_PENDING"));
				if (!bRegisteredPending && (!Response.bSucceeded || !Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
					!Body->TryGetStringField(TEXT("status"), Status) ||
					!Body->TryGetStringField(TEXT("operation_id"), Operation) ||
					Operation != Record.OperationId.ToString(EGuidFormats::DigitsLower) ||
					!Body->TryGetStringField(TEXT("raid_id"), Raid) || Raid != Record.RaidId))
				{
					Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Claim status lookup is unavailable or mismatched.")));
					return;
				}
				if (Status == TEXT("Committed"))
				{
					FString RaidInstance, Participant, Kind, Custody;
					const TSharedPtr<FJsonObject>* Receipt = nullptr;
					if (Body->Values.Num() != 9 ||
						!Body->TryGetStringField(TEXT("raid_instance_id"), RaidInstance) ||
						RaidInstance != Batch->RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
						!Body->TryGetStringField(TEXT("participant_id"), Participant) || Participant != Batch->ParticipantId.Value ||
						!Body->TryGetStringField(TEXT("source_kind"), Kind) || Kind != Record.Item.ProvenanceSource.ToString() ||
						!Body->TryGetStringField(TEXT("custody_id"), Custody) || Custody != Record.CustodyId ||
						!Body->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt ||
						!Api->StoreLootClaimReceipt(Path, *Receipt))
					{
						Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Committed claim does not match the journal or cannot be persisted.")));
						return;
					}
					Api->RecoverNextLootClaim(Batch);
					return;
				}
				if (!bRegisteredPending && (Status != TEXT("Unknown") || Body->Values.Num() != 4))
				{
					Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Unsupported claim recovery status; no item was granted.")));
					return;
				}
				if (Record.State == TEXT("NeedsReview"))
				{
					FString Reason;
					if (!Record.Root->TryGetStringField(TEXT("review_reason"), Reason) ||
						!Api->RecordLootClaimConflict(Path, FName(*Reason)))
					{
						Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Conflicting claim cannot be safely reconciled.")));
						return;
					}
					Api->RecoverNextLootClaim(Batch);
					return;
				}
				FString ReplayFailure;
				const bool bReplayQueued = Api->ClaimLootCustodyItem(Record.RaidId, Record.CustodyId,
					Record.ParticipantId, Record.OperationId, Record.ExpectedRevision, Record.SourceId,
					Record.DestinationId, Record.Item, FProximaGameApiCompletion::CreateLambda(
						[WeakThis, Batch, Path](const FProximaGameApiResponse& Replay)
						{
							UProximaGameApiSubsystem* Current = WeakThis.Get();
							if (!Current) return;
							if (!Replay.bSucceeded && (Replay.HttpStatus == 400 || Replay.HttpStatus == 409) &&
								Current->RecordLootClaimConflict(Path, Replay.ErrorCode))
							{
								Current->RecoverNextLootClaim(Batch);
								return;
							}
							if (!Replay.bSucceeded || !Current->StoreLootClaimReceipt(Path, Replay.Body))
							{
								Batch->Completion.ExecuteIfBound(RecoveryFailure(TEXT("Exact original claim replay remains unresolved.")));
								return;
							}
							Current->RecoverNextLootClaim(Batch);
						}), ReplayFailure);
				if (!bReplayQueued) Batch->Completion.ExecuteIfBound(RecoveryFailure(ReplayFailure));
			}), Failure);
	if (!bQueued) Batch->Completion.ExecuteIfBound(RecoveryFailure(Failure));
}

bool UProximaGameApiSubsystem::GetCommittedLootClaimOnServer(const FGuid& OperationId, const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId, const FGuid& ItemId,
	FProximaInventoryDurableTransferRequest& OutRequest, FProximaInventoryDurableTransferReceipt& OutReceipt) const
{
	if (!IsInGameThread() || !GetWorld() || !GetWorld()->GetAuthGameMode() || !OperationId.IsValid()) return false;
	const FString Path = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"),
		OperationId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	FClaimRecord Record;
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	double Revision = 0;
	bool bReplayed = false;
	if (!ReadFile(Path, Record) || Record.OperationId != OperationId || Record.Item.RaidInstanceId != RaidInstanceId ||
		Record.ParticipantId.Value != ParticipantId.Value || Record.Item.InstanceId != ItemId ||
		(Record.State != TEXT("Committed") && Record.State != TEXT("Reconciled")) ||
		!Record.Root->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt ||
		!IsCommittedNpcClaimReceipt(*Receipt, Record.CustodyId, OperationId, Record.ExpectedRevision,
			Record.SourceId, Record.DestinationId, Record.Item) ||
		!(*Receipt)->TryGetNumberField(TEXT("committed_custody_revision"), Revision) ||
		!(*Receipt)->TryGetBoolField(TEXT("replayed"), bReplayed)) return false;
	FGuid CustodyId;
	if (!FGuid::ParseExact(Record.CustodyId, EGuidFormats::DigitsLower, CustodyId)) return false;
	OutRequest = FProximaInventoryDurableTransferRequest();
	OutRequest.OperationId = OperationId;
	OutRequest.LootCustodyId = CustodyId;
	OutRequest.ExpectedCustodyRevision = Record.ExpectedRevision;
	OutRequest.RaidInstanceId = RaidInstanceId;
	OutRequest.SourceContainerId = Record.SourceId;
	OutRequest.DestinationContainerId = Record.DestinationId;
	OutRequest.ParticipantId = ParticipantId;
	OutRequest.Item = Record.Item;
	OutReceipt = FProximaInventoryDurableTransferReceipt();
	OutReceipt.OperationId = OperationId;
	OutReceipt.LootCustodyId = CustodyId;
	OutReceipt.CommittedCustodyRevision = static_cast<uint64>(Revision);
	OutReceipt.SourceContainerId = Record.SourceId;
	OutReceipt.DestinationContainerId = Record.DestinationId;
	OutReceipt.Item = Record.Item;
	OutReceipt.bReplayed = bReplayed;
	return true;
}

bool UProximaGameApiSubsystem::MarkLootClaimReconciledOnServer(const FGuid& OperationId, const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId, const FGuid& ItemId, FString& OutFailureReason)
{
	OutFailureReason = TEXT("Only a committed operation bound to this authoritative participant can be reconciled.");
	if (!IsInGameThread() || !GetWorld() || !GetWorld()->GetAuthGameMode() || !OperationId.IsValid()) return false;
	const FString Path = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"),
		OperationId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	FClaimRecord Record;
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	if (!ReadFile(Path, Record) || Record.OperationId != OperationId || Record.Item.RaidInstanceId != RaidInstanceId ||
		Record.ParticipantId.Value != ParticipantId.Value || Record.Item.InstanceId != ItemId ||
		(Record.State != TEXT("Committed") && Record.State != TEXT("Reconciled")) ||
		!Record.Root->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt ||
		!IsCommittedNpcClaimReceipt(*Receipt, Record.CustodyId, OperationId, Record.ExpectedRevision,
			Record.SourceId, Record.DestinationId, Record.Item)) return false;
	Record.Root->SetStringField(TEXT("state"), TEXT("Reconciled"));
	if (!WriteFile(Path, Record.Root)) return false;
	FProximaLootRecoveryNotice Notice;
	Notice.OperationId = OperationId;
	Notice.ItemId = ItemId;
	Notice.RaidInstanceId = RaidInstanceId;
	Notice.ParticipantId = ParticipantId;
	Notice.Status = FName(TEXT("Committed"));
	Notice.Reason = FName(TEXT("AuthoritativeInventoryReconciled"));
	if (FProximaLootRecoveryNotice* Existing = PendingLootRecoveryNotices.FindByPredicate(
		[OperationId](const FProximaLootRecoveryNotice& Entry) { return Entry.OperationId == OperationId; })) *Existing = Notice;
	else PendingLootRecoveryNotices.Add(Notice);
	FProximaLootReconciliationAck Ack;
	Ack.RaidId = Record.RaidId;
	Ack.RaidInstanceId = RaidInstanceId;
	Ack.ParticipantId = ParticipantId;
	Ack.ItemId = ItemId;
	PendingLootReconciliationAcks.Add(OperationId, Ack);
	OutFailureReason.Reset();
	return true;
}

void UProximaGameApiSubsystem::RetryLootReconciliationAcknowledgments()
{
	if (!IsInGameThread() || !GetWorld() || !GetWorld()->GetAuthGameMode()) return;
	for (const auto& Entry : PendingLootReconciliationAcks)
	{
		const FGuid OperationId = Entry.Key;
		const FProximaLootReconciliationAck Ack = Entry.Value;
		if (InFlightLootReconciliationAcks.Contains(OperationId)) continue;
		TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetNumberField(TEXT("schema_version"), 1);
		TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
		FString Failure;
		InFlightLootReconciliationAcks.Add(OperationId);
		if (!QueueRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/participants/%s/loot-operations/%s/reconciled"),
			*Ack.RaidId, *Ack.ParticipantId.Value, *OperationId.ToString(EGuidFormats::DigitsLower)), Body,
			ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
				[WeakThis, Ack, OperationId](const FProximaGameApiResponse& Response)
				{
					UProximaGameApiSubsystem* Api = WeakThis.Get();
					if (!Api) return;
					Api->InFlightLootReconciliationAcks.Remove(OperationId);
					FString Error;
					const TArray<TSharedPtr<FJsonValue>>* Operations = nullptr;
					bool bApplied = false;
					FString Status;
					if (!Response.bSucceeded || !Api->ImportLootOperationEnvelope(Response.Body, Ack.RaidId,
						Ack.RaidInstanceId, Ack.ParticipantId, OperationId, Error) ||
						!Response.Body->TryGetArrayField(TEXT("operations"), Operations) || !Operations ||
						Operations->Num() != 1 || !(*Operations)[0].IsValid()) return;
					const TSharedPtr<FJsonObject> Op = (*Operations)[0]->AsObject();
					if (Op.IsValid() && Op->TryGetStringField(TEXT("status"), Status) && Status == TEXT("Committed") &&
						Op->TryGetBoolField(TEXT("mutation_applied"), bApplied) && bApplied)
						Api->PendingLootReconciliationAcks.Remove(OperationId);
				}), Failure))
			InFlightLootReconciliationAcks.Remove(OperationId);
	}
}

bool UProximaGameApiSubsystem::ReconcileLootClaimJournalAfterInventoryRestore(const FString& RaidId,
	const FGuid& RaidInstanceId, const FProximaParticipantId& ParticipantId, FString& OutFailureReason)
{
	// Trusted caller has rebuilt the entire destination from the current service snapshot.
	// A historical committed item absent from that snapshot is not granted again.
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-claim-outbox"));
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	for (const FString& Name : Names)
	{
		FClaimRecord Record;
		if (!ReadFile(FPaths::Combine(Directory, Name), Record))
		{
			OutFailureReason = TEXT("Claim journal changed after inventory restoration.");
			return false;
		}
		if (Record.RaidId == RaidId && Record.Item.RaidInstanceId == RaidInstanceId &&
			Record.ParticipantId.Value == ParticipantId.Value &&
			(Record.State == TEXT("Committed") || Record.State == TEXT("Reconciled")) &&
			!MarkLootClaimReconciledOnServer(Record.OperationId, RaidInstanceId, ParticipantId, Record.Item.InstanceId,
				OutFailureReason)) return false;
	}
	OutFailureReason.Reset();
	return true;
}
