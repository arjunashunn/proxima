#include "Core/ProximaGameApiSubsystem.h"

#include "Core/ProximaLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	FString LossOutcomeName(const EProximaRaidOutcome Outcome)
	{
		switch (Outcome)
		{
		case EProximaRaidOutcome::Killed: return TEXT("Killed");
		case EProximaRaidOutcome::Abandoned: return TEXT("Abandoned");
		case EProximaRaidOutcome::Disconnected: return TEXT("Disconnected");
		default: return FString();
		}
	}

	TSharedPtr<FJsonObject> SerializeLossResult(const FProximaRaidResult& Result)
	{
		TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("schemaVersion"), Result.SchemaVersion);
		Object->SetNumberField(TEXT("resultVersion"), Result.ResultVersion);
		Object->SetStringField(TEXT("raidInstanceId"), Result.RaidInstanceId.Value);
		Object->SetStringField(TEXT("participantId"), Result.ParticipantId.Value);
		Object->SetStringField(TEXT("outcome"), LossOutcomeName(Result.Outcome));
		Object->SetStringField(TEXT("reason"), Result.Reason);
		Object->SetStringField(TEXT("lootSnapshotRef"), Result.LootSnapshotRef);
		Object->SetNumberField(TEXT("finalizedSequence"), Result.FinalizedSequence);
		Object->SetStringField(TEXT("idempotencyKey"), Result.IdempotencyKey.Value);
		return Object;
	}

	bool ReadLossResult(const TSharedPtr<FJsonObject>& Object, FProximaRaidResult& OutResult)
	{
		double SchemaVersion = 0.0;
		double ResultVersion = 0.0;
		double Sequence = 0.0;
		FString Outcome;
		if (!Object.IsValid() || Object->Values.Num() != 9 ||
			!Object->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != 1.0 ||
			!Object->TryGetNumberField(TEXT("resultVersion"), ResultVersion) || ResultVersion != 1.0 ||
			!Object->TryGetStringField(TEXT("raidInstanceId"), OutResult.RaidInstanceId.Value) ||
			!Object->TryGetStringField(TEXT("participantId"), OutResult.ParticipantId.Value) ||
			!Object->TryGetStringField(TEXT("outcome"), Outcome) ||
			!Object->TryGetStringField(TEXT("reason"), OutResult.Reason) || OutResult.Reason.Len() > 256 ||
			!Object->TryGetStringField(TEXT("lootSnapshotRef"), OutResult.LootSnapshotRef) ||
			!Object->TryGetNumberField(TEXT("finalizedSequence"), Sequence) ||
			!FMath::IsFinite(Sequence) || Sequence < 0.0 || Sequence > MAX_int32 ||
			FMath::FloorToDouble(Sequence) != Sequence ||
			!Object->TryGetStringField(TEXT("idempotencyKey"), OutResult.IdempotencyKey.Value))
		{
			return false;
		}
		if (Outcome == TEXT("Killed")) OutResult.Outcome = EProximaRaidOutcome::Killed;
		else if (Outcome == TEXT("Abandoned")) OutResult.Outcome = EProximaRaidOutcome::Abandoned;
		else if (Outcome == TEXT("Disconnected")) OutResult.Outcome = EProximaRaidOutcome::Disconnected;
		else return false;
		OutResult.FinalizedSequence = static_cast<int32>(Sequence);
		FGuid RaidGuid;
		return OutResult.RaidInstanceId.TryToGuid(RaidGuid) && OutResult.ParticipantId.IsValid() &&
			OutResult.IdempotencyKey.IsValid();
	}

	bool ReadRaidLossJournal(const FString& Path, TSharedPtr<FJsonObject>& OutRoot)
	{
		FString Json;
		return FFileHelper::LoadFileToString(Json, *Path) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), OutRoot) && OutRoot.IsValid();
	}

	bool WriteRaidLossJournal(const FString& Path, const TSharedPtr<FJsonObject>& Root)
	{
		FString Json;
		if (!FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Json)) ||
			!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true))
		{
			return false;
		}
		const FString StagingPath = Path + TEXT(".pending");
		return FFileHelper::SaveStringToFile(Json, *StagingPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
			IFileManager::Get().Move(*Path, *StagingPath, true, true);
	}
}

FString UProximaGameApiSubsystem::GetRaidLossJournalPath(
	const FString& RaidId, const FProximaRaidResult& Result) const
{
	const FString Identity = RaidId + TEXT("|") + Result.RaidInstanceId.Value + TEXT("|") + Result.ParticipantId.Value;
	return FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-loss-outbox"),
		FMD5::HashAnsiString(*Identity) + TEXT(".json"));
}

bool UProximaGameApiSubsystem::PrepareRaidLoss(
	const FString& RaidId, FProximaRaidResult& InOutResult, FString& OutFailureReason)
{
	FGuid RaidGuid;
	if (!IsValidServiceId(RaidId) || !InOutResult.RaidInstanceId.TryToGuid(RaidGuid) ||
		!IsValidServiceId(InOutResult.ParticipantId.Value) ||
		!IsValidServiceId(InOutResult.IdempotencyKey.Value) ||
		InOutResult.SchemaVersion != 1 || InOutResult.ResultVersion != 1 ||
		InOutResult.Reason.Len() > 256 || InOutResult.FinalizedSequence < 0 ||
		LossOutcomeName(InOutResult.Outcome).IsEmpty() ||
		(!InOutResult.LootSnapshotRef.IsEmpty() && !IsValidServiceId(InOutResult.LootSnapshotRef)))
	{
		OutFailureReason = TEXT("Raid loss requires a canonical server-authored terminal result.");
		return false;
	}
	const FString Path = GetRaidLossJournalPath(RaidId, InOutResult);
	if (IFileManager::Get().FileExists(*Path))
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedPtr<FJsonObject>* ResultObject = nullptr;
		FString SavedRaidId;
		FProximaRaidResult Saved;
		if (!ReadRaidLossJournal(Path, Root) || !Root->TryGetStringField(TEXT("raid_id"), SavedRaidId) ||
			SavedRaidId != RaidId || !Root->TryGetObjectField(TEXT("result"), ResultObject) ||
			!ResultObject || !ReadLossResult(*ResultObject, Saved) ||
			Saved.RaidInstanceId.Value != InOutResult.RaidInstanceId.Value ||
			Saved.ParticipantId.Value != InOutResult.ParticipantId.Value ||
			Saved.Outcome != InOutResult.Outcome || Saved.Reason != InOutResult.Reason)
		{
			OutFailureReason = TEXT("Existing raid-loss journal is unreadable or conflicts; refusing to replace its request identity.");
			return false;
		}
		InOutResult = Saved;
		return true;
	}
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema_version"), 1);
	Root->SetStringField(TEXT("raid_id"), RaidId);
	Root->SetObjectField(TEXT("result"), SerializeLossResult(InOutResult));
	if (!WriteRaidLossJournal(Path, Root))
	{
		OutFailureReason = TEXT("Could not persist raid-loss request before service dispatch.");
		return false;
	}
	return true;
}

bool UProximaGameApiSubsystem::SubmitRaidLoss(
	const FString& RaidId, const FProximaRaidResult& Result,
	FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	FProximaRaidResult Prepared = Result;
	if (!Completion.IsBound() || !PrepareRaidLoss(RaidId, Prepared, OutFailureReason))
	{
		return false;
	}
	const FString Path = GetRaidLossJournalPath(RaidId, Prepared);
	if (InFlightRaidLosses.Contains(Path))
	{
		OutFailureReason = TEXT("The stable raid-loss request is already in flight; retry after its response.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("schema_version"), 1);
	Body->SetObjectField(TEXT("result"), SerializeLossResult(Prepared));
	const TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	InFlightRaidLosses.Add(Path);
	const bool bQueued = QueueRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/losses"), *RaidId),
		Body, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[WeakThis, Path, Prepared, Completion](const FProximaGameApiResponse& Response)
			{
				UProximaGameApiSubsystem* Api = WeakThis.Get();
				if (!Api) return;
				Api->InFlightRaidLosses.Remove(Path);
				FProximaGameApiResponse Validated = Response;
				if (Validated.bSucceeded)
				{
					const TSharedPtr<FJsonObject> Receipt = Response.Body;
					bool bOk = false;
					bool bReplayed = false;
					FString State, Outcome, LossId, AccountId, RaidInstanceId, ParticipantId;
					const TArray<TSharedPtr<FJsonValue>>* Lost = nullptr;
					const TArray<TSharedPtr<FJsonValue>>* Retained = nullptr;
					const TSharedPtr<FJsonObject>* Inventory = nullptr;
					FString InventoryAccountId;
					bool bValid = Receipt.IsValid() && Receipt->Values.Num() == 11 &&
						Receipt->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
						Receipt->TryGetBoolField(TEXT("replayed"), bReplayed) &&
						Receipt->TryGetStringField(TEXT("state"), State) && State == TEXT("COMMITTED") &&
						Receipt->TryGetStringField(TEXT("outcome"), Outcome) && Outcome == LossOutcomeName(Prepared.Outcome) &&
						Receipt->TryGetStringField(TEXT("loss_id"), LossId) && IsValidServiceId(LossId) &&
						Receipt->TryGetStringField(TEXT("account_id"), AccountId) && IsValidServiceId(AccountId) &&
						Receipt->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceId) &&
						RaidInstanceId == Prepared.RaidInstanceId.Value &&
						Receipt->TryGetStringField(TEXT("participant_id"), ParticipantId) &&
						ParticipantId == Prepared.ParticipantId.Value &&
						Receipt->TryGetArrayField(TEXT("lost_item_ids"), Lost) && Lost &&
						Receipt->TryGetArrayField(TEXT("retained_item_ids"), Retained) && Retained && Retained->IsEmpty() &&
						Receipt->TryGetObjectField(TEXT("retained_inventory"), Inventory) &&
						Inventory && Inventory->IsValid() &&
						(*Inventory)->TryGetStringField(TEXT("account_id"), InventoryAccountId) &&
						InventoryAccountId == AccountId;
					TSet<FGuid> SeenIds;
					if (bValid)
					{
						for (const TSharedPtr<FJsonValue>& Value : *Lost)
						{
							FString Id;
							FGuid Guid;
							if (!Value.IsValid() || !Value->TryGetString(Id) ||
								!FGuid::ParseExact(Id, EGuidFormats::DigitsLower, Guid) || !Guid.IsValid() ||
								Guid.ToString(EGuidFormats::DigitsLower) != Id || SeenIds.Contains(Guid))
							{
								bValid = false;
								break;
							}
							SeenIds.Add(Guid);
						}
					}
					if (!bValid)
					{
						Validated.bSucceeded = false;
						Validated.bRetryable = true;
						Validated.ErrorCode = FName(TEXT("LOSS_RECEIPT_INVALID"));
						Validated.ErrorMessage = TEXT("Loss provider returned no matching committed receipt; stable request remains queued.");
					}
					else
					{
						TSharedPtr<FJsonObject> Journal;
						if (ReadRaidLossJournal(Path, Journal))
						{
							Journal->SetObjectField(TEXT("receipt"), Receipt);
							if (!WriteRaidLossJournal(Path, Journal))
							{
								UE_LOG(LogProxima, Error, TEXT("Committed loss receipt could not be cached; stable outbox will replay."));
							}
						}
					}
				}
				if (!Validated.bSucceeded && !Validated.bRetryable)
				{
					TSharedPtr<FJsonObject> Journal;
					if (ReadRaidLossJournal(Path, Journal))
					{
						Journal->SetStringField(TEXT("rejected_reason"), Validated.ErrorCode.ToString());
						WriteRaidLossJournal(Path, Journal);
					}
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
	if (!bQueued) InFlightRaidLosses.Remove(Path);
	return bQueued;
}

void UProximaGameApiSubsystem::ReplayPendingRaidLosses()
{
	if (!IsLocalListenServerMode() && !IsDedicatedServerMode()) return;
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), TEXT("raid-loss-outbox"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	for (const FString& File : Files)
	{
		const FString Path = FPaths::Combine(Directory, File);
		if (InFlightRaidLosses.Contains(Path)) continue;
		TSharedPtr<FJsonObject> Root;
		const TSharedPtr<FJsonObject>* ResultObject = nullptr;
		FString RaidId;
		FProximaRaidResult Result;
		if (!ReadRaidLossJournal(Path, Root))
		{
			UE_LOG(LogProxima, Error, TEXT("Unreadable raid-loss outbox record preserved without dispatch: %s"), *Path);
			continue;
		}
		if (Root->HasField(TEXT("receipt")) || Root->HasField(TEXT("rejected_reason")) ||
			!Root->TryGetStringField(TEXT("raid_id"), RaidId) ||
			!Root->TryGetObjectField(TEXT("result"), ResultObject) || !ResultObject ||
			!ReadLossResult(*ResultObject, Result) || GetRaidLossJournalPath(RaidId, Result) != Path)
		{
			continue;
		}
		FString Failure;
		SubmitRaidLoss(RaidId, Result,
			FProximaGameApiCompletion::CreateLambda([](const FProximaGameApiResponse&) {}), Failure);
	}
}
