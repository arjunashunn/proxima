#include "Core/ProximaGameApiSubsystem.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	bool CanonicalGuid(const FString& Value, FGuid& Out)
	{
		return FGuid::ParseExact(Value, EGuidFormats::DigitsLower, Out) && Out.IsValid() &&
			Out.ToString(EGuidFormats::DigitsLower).Equals(Value, ESearchCase::CaseSensitive);
	}

	bool CanonicalServiceId(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 128) return false;
		for (const TCHAR C : Value)
		{
			if (!((C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('A') && C <= TEXT('Z')) ||
				(C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('_') || C == TEXT('.') ||
				C == TEXT(':') || C == TEXT('-'))) return false;
		}
		return true;
	}

	bool EqualValue(const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right);

	bool EqualObject(const TSharedPtr<FJsonObject>& Left, const TSharedPtr<FJsonObject>& Right)
	{
		if (!Left.IsValid() || !Right.IsValid() || Left->Values.Num() != Right->Values.Num())
		{
			return false;
		}
		for (const auto& Entry : Left->Values)
		{
			const TSharedPtr<FJsonValue>* Other = Right->Values.Find(Entry.Key);
			if (!Other || !EqualValue(Entry.Value, *Other))
			{
				return false;
			}
		}
		return true;
	}

	bool EqualValue(const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	{
		if (!Left.IsValid() || !Right.IsValid() || Left->Type != Right->Type) return false;
		switch (Left->Type)
		{
		case EJson::Null: return true;
		case EJson::String: return Left->AsString().Equals(Right->AsString(), ESearchCase::CaseSensitive);
		case EJson::Number: return Left->AsNumber() == Right->AsNumber();
		case EJson::Boolean: return Left->AsBool() == Right->AsBool();
		case EJson::Object: return EqualObject(Left->AsObject(), Right->AsObject());
		case EJson::Array:
		{
			const auto& A = Left->AsArray();
			const auto& B = Right->AsArray();
			if (A.Num() != B.Num()) return false;
			for (int32 Index = 0; Index < A.Num(); ++Index)
				if (!EqualValue(A[Index], B[Index])) return false;
			return true;
		}
		default: return false;
		}
	}

	bool ValidCurrentCustody(const TSharedPtr<FJsonObject>& Body, const TSharedPtr<FJsonObject>& Receipt,
		const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId)
	{
		if (!Body.IsValid() || Body->Values.Num() != 11 || !Receipt.IsValid()) return false;
		FString Raid, RaidInstance, Event, Corpse, Custody, Participant, State, ExpectedCorpse, ExpectedCustody;
		double Revision = 0, InitialRevision = 0;
		bool bOk = false, bAvailable = false;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* OriginalItems = nullptr;
		if (!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Body->TryGetStringField(TEXT("raid_id"), Raid) || !Raid.Equals(RaidId, ESearchCase::CaseSensitive) ||
			!Body->TryGetStringField(TEXT("raid_instance_id"), RaidInstance) ||
			!RaidInstance.Equals(RaidInstanceId.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
			!Body->TryGetStringField(TEXT("event_id"), Event) ||
			!Event.Equals(EventId.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
			!Body->TryGetStringField(TEXT("corpse_container_id"), Corpse) ||
			!Receipt->TryGetStringField(TEXT("corpse_container_id"), ExpectedCorpse) ||
			!Corpse.Equals(ExpectedCorpse, ESearchCase::CaseSensitive) ||
			!Body->TryGetStringField(TEXT("loot_custody_id"), Custody) ||
			!Receipt->TryGetStringField(TEXT("loot_custody_id"), ExpectedCustody) ||
			!Custody.Equals(ExpectedCustody, ESearchCase::CaseSensitive) ||
			!Body->TryGetStringField(TEXT("participant_id"), Participant) || !CanonicalServiceId(Participant) ||
			!Body->TryGetNumberField(TEXT("snapshot_revision"), Revision) ||
			!Receipt->TryGetNumberField(TEXT("snapshot_revision"), InitialRevision) ||
			!FMath::IsFinite(Revision) || Revision < InitialRevision || Revision > 9007199254740991.0 ||
			FMath::FloorToDouble(Revision) != Revision ||
			!Body->TryGetArrayField(TEXT("items"), Items) || !Items ||
			!Receipt->TryGetArrayField(TEXT("items"), OriginalItems) || !OriginalItems ||
			(Revision == InitialRevision && Items->Num() != OriginalItems->Num()) ||
			!Body->TryGetBoolField(TEXT("claim_available"), bAvailable) ||
			!Body->TryGetStringField(TEXT("state"), State) ||
			(!State.Equals(TEXT("AVAILABLE"), ESearchCase::CaseSensitive) &&
			 !State.Equals(TEXT("EMPTY"), ESearchCase::CaseSensitive) &&
			 !State.Equals(TEXT("CLAIMED"), ESearchCase::CaseSensitive)) ||
			bAvailable != !Items->IsEmpty() ||
			bAvailable != State.Equals(TEXT("AVAILABLE"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		TSet<int32> Matched;
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			int32 Index = INDEX_NONE;
			for (int32 Candidate = 0; Candidate < OriginalItems->Num(); ++Candidate)
			{
				if (!Matched.Contains(Candidate) && EqualValue(Item, (*OriginalItems)[Candidate]))
				{
					Index = Candidate;
					break;
				}
			}
			if (Index == INDEX_NONE) return false;
			Matched.Add(Index);
		}
		return true;
	}

	FString JournalPath(const FString& Directory, const FGuid& EventId)
	{
		return FPaths::Combine(Directory, TEXT("npc-death-outbox"),
			EventId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	}

	bool ReadJournal(const FString& Path, TSharedPtr<FJsonObject>& Out)
	{
		FString Text;
		return FFileHelper::LoadFileToString(Text, *Path) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
	}

	bool WriteJournal(const FString& Path, const TSharedPtr<FJsonObject>& Journal)
	{
		FString Text;
		if (!Journal.IsValid() || !FJsonSerializer::Serialize(Journal.ToSharedRef(),
			TJsonWriterFactory<>::Create(&Text)) ||
			!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true))
		{
			return false;
		}
		const FString Staging = Path + TEXT(".pending");
		IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
		TUniquePtr<IFileHandle> File(Platform.OpenWrite(*Staging, false, false));
		if (!File) return false;
		FTCHARToUTF8 Bytes(*Text);
		if (!File->Write(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) || !File->Flush(true))
			return false;
		File.Reset();
		return IFileManager::Get().Move(*Path, *Staging, true, true);
	}
}

bool UProximaGameApiSubsystem::IsValidNpcDeathOutboxRequest(
	const TSharedPtr<FJsonObject>& Request, const FGuid& RaidInstanceId, const FGuid& EventId)
{
	double Schema = 0, Damage = 0;
	FString Event, Raid, VictimId, Role, WeaponId, WeaponDefinition, Source;
	const TSharedPtr<FJsonObject>* Victim = nullptr;
	const TSharedPtr<FJsonObject>* Weapon = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	FGuid Parsed;
	if (!Request.IsValid() || Request->Values.Num() != 9 ||
		!Request->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 ||
		!Request->TryGetStringField(TEXT("event_id"), Event) || !CanonicalGuid(Event, Parsed) || Parsed != EventId ||
		!Request->TryGetStringField(TEXT("raid_instance_id"), Raid) || !CanonicalGuid(Raid, Parsed) || Parsed != RaidInstanceId ||
		!Request->TryGetObjectField(TEXT("victim"), Victim) || !Victim || !Victim->IsValid() || (*Victim)->Values.Num() != 2 ||
		!(*Victim)->TryGetStringField(TEXT("entity_id"), VictimId) || !CanonicalGuid(VictimId, Parsed) ||
		!(*Victim)->TryGetStringField(TEXT("role"), Role) ||
		(!Role.Equals(TEXT("Combatant"), ESearchCase::CaseSensitive) &&
			!Role.Equals(TEXT("Civilian"), ESearchCase::CaseSensitive)) ||
		!Request->TryGetObjectField(TEXT("weapon"), Weapon) || !Weapon || !Weapon->IsValid() || (*Weapon)->Values.Num() != 2 ||
		!(*Weapon)->TryGetStringField(TEXT("instance_id"), WeaponId) || !CanonicalGuid(WeaponId, Parsed) ||
		!(*Weapon)->TryGetStringField(TEXT("definition_id"), WeaponDefinition) || !CanonicalServiceId(WeaponDefinition) ||
		!Request->TryGetNumberField(TEXT("damage"), Damage) || !FMath::IsFinite(Damage) || Damage <= 0 ||
		!Request->TryGetStringField(TEXT("final_damage_source"), Source) || Source.TrimStartAndEnd().IsEmpty() || Source.Len() > 256 ||
		!Request->TryGetArrayField(TEXT("equipment_items"), Items) || !Items || Items->Num() > 128 ||
		(Role.Equals(TEXT("Combatant"), ESearchCase::CaseSensitive) && Items->IsEmpty()) ||
		(Role.Equals(TEXT("Civilian"), ESearchCase::CaseSensitive) && !Items->IsEmpty()))
	{
		return false;
	}
	const TSharedPtr<FJsonValue>* Instigator = Request->Values.Find(TEXT("instigator_player_id"));
	if (!Instigator || !Instigator->IsValid() ||
		((*Instigator)->Type != EJson::Null && ((*Instigator)->Type != EJson::String ||
			!CanonicalServiceId((*Instigator)->AsString()))))
	{
		return false;
	}
	TSet<FGuid> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Items)
	{
		if (!Value.IsValid() || Value->Type != EJson::Object) return false;
		const TSharedPtr<FJsonObject> Item = Value->AsObject();
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
		FString Id, Definition, ItemRaid, ItemSource;
		double Version = 0, Quantity = 0;
		FGuid ItemGuid, ItemRaidGuid;
		if (!Item.IsValid() || Item->Values.Num() != 5 ||
			!Item->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
			!Item->TryGetStringField(TEXT("instanceId"), Id) || !CanonicalGuid(Id, ItemGuid) || Seen.Contains(ItemGuid) ||
			!Item->TryGetStringField(TEXT("definitionId"), Definition) || !CanonicalServiceId(Definition) ||
			!Item->TryGetNumberField(TEXT("quantity"), Quantity) || !FMath::IsFinite(Quantity) ||
			Quantity <= 0 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
			!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
			(*Provenance)->Values.Num() != 3 ||
			!(*Provenance)->TryGetStringField(TEXT("raidInstanceId"), ItemRaid) ||
			!CanonicalGuid(ItemRaid, ItemRaidGuid) || ItemRaidGuid != RaidInstanceId ||
			!(*Provenance)->TryGetStringField(TEXT("source"), ItemSource) ||
			!ItemSource.Equals(TEXT("NpcEquipment"), ESearchCase::CaseSensitive) ||
			!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History || !History->IsEmpty())
			return false;
		Seen.Add(ItemGuid);
	}
	return true;
}

bool UProximaGameApiSubsystem::IsValidNpcDeathOutboxReceipt(
	const TSharedPtr<FJsonObject>& Request, const TSharedPtr<FJsonObject>& Receipt)
{
	FString Event, Raid, ReturnedEvent, Role;
	FGuid EventId, RaidId;
	const TSharedPtr<FJsonObject>* Victim = nullptr;
	bool bOk = false, bReplayed = false;
	if (!Request.IsValid() || !Request->TryGetStringField(TEXT("event_id"), Event) || !CanonicalGuid(Event, EventId) ||
		!Request->TryGetStringField(TEXT("raid_instance_id"), Raid) || !CanonicalGuid(Raid, RaidId) ||
		!IsValidNpcDeathOutboxRequest(Request, RaidId, EventId) ||
		!Request->TryGetObjectField(TEXT("victim"), Victim) || !Victim ||
		!(*Victim)->TryGetStringField(TEXT("role"), Role) ||
		!Receipt.IsValid() || !Receipt->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Receipt->TryGetBoolField(TEXT("replayed"), bReplayed) ||
		!Receipt->TryGetStringField(TEXT("event_id"), ReturnedEvent) ||
		!ReturnedEvent.Equals(Event, ESearchCase::CaseSensitive)) return false;
	if (Role.Equals(TEXT("Civilian"), ESearchCase::CaseSensitive))
	{
		FString Consequence;
		return Receipt->Values.Num() == 4 &&
			Receipt->TryGetStringField(TEXT("consequence_id"), Consequence) && CanonicalServiceId(Consequence);
	}
	FString Corpse, Custody;
	FGuid Parsed;
	double Revision = 0;
	bool bAvailable = false;
	const TArray<TSharedPtr<FJsonValue>>* RequestedItems = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* ReturnedItems = nullptr;
	if (Receipt->Values.Num() != 8 ||
		!Receipt->TryGetStringField(TEXT("corpse_container_id"), Corpse) || !CanonicalGuid(Corpse, Parsed) ||
		!Receipt->TryGetStringField(TEXT("loot_custody_id"), Custody) || !CanonicalGuid(Custody, Parsed) ||
		!Receipt->TryGetBoolField(TEXT("claim_available"), bAvailable) || !bAvailable ||
		!Receipt->TryGetNumberField(TEXT("snapshot_revision"), Revision) || !FMath::IsFinite(Revision) ||
		Revision < 1 || Revision > 9007199254740991.0 || FMath::FloorToDouble(Revision) != Revision ||
		!Request->TryGetArrayField(TEXT("equipment_items"), RequestedItems) ||
		!Receipt->TryGetArrayField(TEXT("items"), ReturnedItems) || !RequestedItems || !ReturnedItems ||
		RequestedItems->Num() != ReturnedItems->Num()) return false;
	for (int32 Index = 0; Index < RequestedItems->Num(); ++Index)
		if (!EqualValue((*RequestedItems)[Index], (*ReturnedItems)[Index])) return false;
	return true;
}

bool UProximaGameApiSubsystem::LoadNpcDeathOutbox(const FString& RaidId, const FGuid& RaidInstanceId,
	const FGuid& EventId, TSharedPtr<FJsonObject>& OutJournal, FString& OutFailureReason) const
{
	OutFailureReason.Reset();
	OutJournal.Reset();
	const FString Path = JournalPath(GetLocalStateDirectory(), EventId);
	FString SavedRaid;
	double Schema = 0;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!CanonicalServiceId(RaidId) || !RaidInstanceId.IsValid() || !EventId.IsValid() ||
		IFileManager::Get().FileExists(*(Path + TEXT(".pending"))) ||
		!ReadJournal(Path, OutJournal) || OutJournal->Values.Num() != 4 ||
		!OutJournal->TryGetNumberField(TEXT("schema_version"), Schema) || Schema != 1 ||
		!OutJournal->TryGetStringField(TEXT("raid_id"), SavedRaid) ||
		!SavedRaid.Equals(RaidId, ESearchCase::CaseSensitive) ||
		!OutJournal->TryGetObjectField(TEXT("request"), Request) || !Request ||
		!IsValidNpcDeathOutboxRequest(*Request, RaidInstanceId, EventId))
	{
		OutJournal.Reset();
		OutFailureReason = TEXT("NPC death outbox is missing, incomplete, corrupt, or bound to another raid.");
		return false;
	}
	const TSharedPtr<FJsonValue>* Receipt = OutJournal->Values.Find(TEXT("receipt"));
	if (!Receipt || !Receipt->IsValid() ||
		((*Receipt)->Type != EJson::Null && ((*Receipt)->Type != EJson::Object ||
			!IsValidNpcDeathOutboxReceipt(*Request, (*Receipt)->AsObject()))))
	{
		OutJournal.Reset();
		OutFailureReason = TEXT("NPC death outbox receipt is corrupt or does not match the original event.");
		return false;
	}
	return true;
}

bool UProximaGameApiSubsystem::PrepareNpcDeathOutbox(const FString& RaidId,
	const TSharedPtr<FJsonObject>& Request, FString& OutFailureReason)
{
	OutFailureReason.Reset();
	FString Event, Raid;
	FGuid EventId, RaidInstanceId;
	if (!CanonicalServiceId(RaidId) || !Request.IsValid() ||
		!Request->TryGetStringField(TEXT("event_id"), Event) || !CanonicalGuid(Event, EventId) ||
		!Request->TryGetStringField(TEXT("raid_instance_id"), Raid) || !CanonicalGuid(Raid, RaidInstanceId) ||
		!IsValidNpcDeathOutboxRequest(Request, RaidInstanceId, EventId))
	{
		OutFailureReason = TEXT("NPC death outbox requires an exact canonical event and equipment snapshot.");
		return false;
	}
	const FString Path = JournalPath(GetLocalStateDirectory(), EventId);
	if (IFileManager::Get().FileExists(*Path) || IFileManager::Get().FileExists(*(Path + TEXT(".pending"))))
	{
		TSharedPtr<FJsonObject> Existing;
		const TSharedPtr<FJsonObject>* SavedRequest = nullptr;
		if (!LoadNpcDeathOutbox(RaidId, RaidInstanceId, EventId, Existing, OutFailureReason) ||
			!Existing->TryGetObjectField(TEXT("request"), SavedRequest) || !SavedRequest ||
			!EqualObject(*SavedRequest, Request))
		{
			OutFailureReason = TEXT("Existing NPC death outbox conflicts or is incomplete; original identity retained.");
			return false;
		}
		return true;
	}
	TSharedPtr<FJsonObject> Journal = MakeShared<FJsonObject>();
	Journal->SetNumberField(TEXT("schema_version"), 1);
	Journal->SetStringField(TEXT("raid_id"), RaidId);
	Journal->SetObjectField(TEXT("request"), Request);
	Journal->SetField(TEXT("receipt"), MakeShared<FJsonValueNull>());
	if (!WriteJournal(Path, Journal))
	{
		OutFailureReason = TEXT("NPC death event could not be persisted before dispatch.");
		return false;
	}
	return true;
}

bool UProximaGameApiSubsystem::GetNpcDeathOutboxEvents(const FString& RaidId, const FGuid& RaidInstanceId,
	TArray<FGuid>& OutEventIds, FString& OutFailureReason) const
{
	OutFailureReason.Reset();
	OutEventIds.Reset();
	if (!CanonicalServiceId(RaidId) || !RaidInstanceId.IsValid())
	{
		OutFailureReason = TEXT("NPC death recovery requires an exact raid binding.");
		return false;
	}
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), TEXT("npc-death-outbox"));
	struct FDeathOutboxVisitor final : IPlatformFile::FDirectoryVisitor
	{
		TArray<FString> Files;
		bool bIncomplete = false;
		virtual bool Visit(const TCHAR* Name, bool bIsDirectory) override
		{
			if (!bIsDirectory)
			{
				const FString File = FPaths::GetCleanFilename(Name);
				if (File.EndsWith(TEXT(".pending"), ESearchCase::CaseSensitive)) bIncomplete = true;
				else if (File.EndsWith(TEXT(".json"), ESearchCase::CaseSensitive)) Files.Add(File);
			}
			return true;
		}
	} Visitor;
	if (!IFileManager::Get().MakeDirectory(*Directory, true) ||
		!FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*Directory, Visitor))
	{
		OutFailureReason = TEXT("NPC death outbox could not be enumerated.");
		return false;
	}
	if (Visitor.bIncomplete)
	{
		OutFailureReason = TEXT("An incomplete NPC death outbox write requires reconciliation.");
		return false;
	}
	for (const FString& File : Visitor.Files)
	{
		FGuid EventId, SavedRaidId;
		TSharedPtr<FJsonObject> Journal;
		const TSharedPtr<FJsonObject>* Request = nullptr;
		FString SavedRaid, SavedRaidInstance;
		if (!CanonicalGuid(FPaths::GetBaseFilename(File), EventId) ||
			!ReadJournal(FPaths::Combine(Directory, File), Journal) ||
			!Journal->TryGetStringField(TEXT("raid_id"), SavedRaid) || !CanonicalServiceId(SavedRaid) ||
			!Journal->TryGetObjectField(TEXT("request"), Request) || !Request || !Request->IsValid() ||
			!(*Request)->TryGetStringField(TEXT("raid_instance_id"), SavedRaidInstance) ||
			!CanonicalGuid(SavedRaidInstance, SavedRaidId) ||
			!LoadNpcDeathOutbox(SavedRaid, SavedRaidId, EventId, Journal, OutFailureReason))
		{
			OutEventIds.Reset();
			OutFailureReason = TEXT("An NPC death outbox record is corrupt; refusing partial discovery.");
			return false;
		}
		if (SavedRaid.Equals(RaidId, ESearchCase::CaseSensitive) && SavedRaidId == RaidInstanceId)
			OutEventIds.Add(EventId);
	}
	return true;
}

bool UProximaGameApiSubsystem::GetNpcDeathOutboxVictimEntityIds(const FString& RaidId, const FGuid& RaidInstanceId,
	TSet<FGuid>& OutVictimEntityIds, FString& OutFailureReason) const
{
	OutVictimEntityIds.Reset();
	TArray<FGuid> EventIds;
	if (!GetNpcDeathOutboxEvents(RaidId, RaidInstanceId, EventIds, OutFailureReason))
	{
		return false;
	}
	for (const FGuid& EventId : EventIds)
	{
		TSharedPtr<FJsonObject> Journal;
		const TSharedPtr<FJsonObject>* Request = nullptr;
		const TSharedPtr<FJsonObject>* Victim = nullptr;
		FString VictimEntityIdText;
		FGuid VictimEntityId;
		if (!LoadNpcDeathOutbox(RaidId, RaidInstanceId, EventId, Journal, OutFailureReason) ||
			!Journal->TryGetObjectField(TEXT("request"), Request) || !Request || !Request->IsValid() ||
			!(*Request)->TryGetObjectField(TEXT("victim"), Victim) || !Victim || !Victim->IsValid() ||
			!(*Victim)->TryGetStringField(TEXT("entity_id"), VictimEntityIdText) ||
			!CanonicalGuid(VictimEntityIdText, VictimEntityId))
		{
			OutVictimEntityIds.Reset();
			return false;
		}
		OutVictimEntityIds.Add(VictimEntityId);
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::GetNpcDeathOutboxReceipt(const FString& RaidId, const FGuid& RaidInstanceId,
	const FGuid& EventId, TSharedPtr<FJsonObject>& OutReceipt, FString& OutFailureReason) const
{
	OutFailureReason.Reset();
	OutReceipt.Reset();
	TSharedPtr<FJsonObject> Journal;
	if (!LoadNpcDeathOutbox(RaidId, RaidInstanceId, EventId, Journal, OutFailureReason)) return false;
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	if (!Journal->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt || !Receipt->IsValid())
	{
		OutFailureReason = TEXT("NPC death outcome is still unknown.");
		return false;
	}
	OutReceipt = *Receipt;
	return true;
}

bool UProximaGameApiSubsystem::IsValidNpcCurrentCustody(const TSharedPtr<FJsonObject>& Body,
	const TSharedPtr<FJsonObject>& Receipt, const FString& RaidId, const FGuid& RaidInstanceId, const FGuid& EventId)
{
	return ValidCurrentCustody(Body, Receipt, RaidId, RaidInstanceId, EventId);
}

bool UProximaGameApiSubsystem::GetNpcDeathCurrentCustody(const FString& RaidId, const FGuid& RaidInstanceId,
	const FGuid& EventId, FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	TSharedPtr<FJsonObject> Receipt;
	FString Custody;
	if (!Completion.IsBound() || !GetNpcDeathOutboxReceipt(RaidId, RaidInstanceId, EventId, Receipt, OutFailureReason) ||
		!Receipt->TryGetStringField(TEXT("loot_custody_id"), Custody))
	{
		if (OutFailureReason.IsEmpty()) OutFailureReason = TEXT("Combatant death receipt is required for custody recovery.");
		return false;
	}
	return QueueRequest(TEXT("GET"), FString::Printf(TEXT("/v1/raids/%s/corpses/%s"), *RaidId, *Custody),
		nullptr, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[RaidId, RaidInstanceId, EventId, Receipt, Completion](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Validated.bSucceeded && !IsValidNpcCurrentCustody(Response.Body, Receipt, RaidId, RaidInstanceId, EventId))
				{
					Validated.bSucceeded = false;
					Validated.bRetryable = true;
					Validated.ErrorCode = FName(TEXT("CORPSE_CUSTODY_INVALID"));
					Validated.ErrorMessage = TEXT("Current custody did not match the durable NPC death event.");
					Validated.Body.Reset();
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::RetryNpcDeathOutbox(const FString& RaidId, const FGuid& RaidInstanceId,
	const FGuid& EventId, FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	OutFailureReason.Reset();
	TSharedPtr<FJsonObject> Journal;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!Completion.IsBound() || InFlightNpcDeaths.Contains(EventId) ||
		!LoadNpcDeathOutbox(RaidId, RaidInstanceId, EventId, Journal, OutFailureReason) ||
		!Journal->TryGetObjectField(TEXT("request"), Request) || !Request)
	{
		if (OutFailureReason.IsEmpty()) OutFailureReason = TEXT("NPC death replay is unavailable or already in flight.");
		return false;
	}
	const TSharedPtr<FJsonObject> OriginalRequest = *Request;
	const FString Path = JournalPath(GetLocalStateDirectory(), EventId);
	const TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	InFlightNpcDeaths.Add(EventId);
	const bool bQueued = QueueRequest(TEXT("POST"), FString::Printf(TEXT("/v1/raids/%s/deaths"), *RaidId),
		OriginalRequest, ECredentialScope::Server, FProximaGameApiCompletion::CreateLambda(
			[WeakThis, RaidId, RaidInstanceId, EventId, OriginalRequest, Path, Completion](
				const FProximaGameApiResponse& Response)
			{
				UProximaGameApiSubsystem* Api = WeakThis.Get();
				if (!Api) return;
				Api->InFlightNpcDeaths.Remove(EventId);
				FProximaGameApiResponse Validated = Response;
				if (Validated.bSucceeded)
				{
					TSharedPtr<FJsonObject> Current;
					const TSharedPtr<FJsonObject>* CurrentRequest = nullptr;
					FString Failure;
					bool bStored = Api->LoadNpcDeathOutbox(RaidId, RaidInstanceId, EventId, Current, Failure) &&
						Current->TryGetObjectField(TEXT("request"), CurrentRequest) && CurrentRequest &&
						EqualObject(*CurrentRequest, OriginalRequest) &&
						IsValidNpcDeathOutboxReceipt(OriginalRequest, Response.Body);
					if (bStored)
					{
						const TSharedPtr<FJsonObject>* Previous = nullptr;
						if (Current->TryGetObjectField(TEXT("receipt"), Previous) && Previous && Previous->IsValid())
						{
							TSharedPtr<FJsonObject> A = MakeShared<FJsonObject>(**Previous);
							TSharedPtr<FJsonObject> B = MakeShared<FJsonObject>(*Response.Body);
							A->SetBoolField(TEXT("replayed"), false);
							B->SetBoolField(TEXT("replayed"), false);
							bStored = EqualObject(A, B);
						}
						else
						{
							Current->SetObjectField(TEXT("receipt"), Response.Body);
							bStored = WriteJournal(Path, Current);
						}
					}
					if (!bStored)
					{
						Validated.bSucceeded = false;
						Validated.bRetryable = true;
						Validated.ErrorCode = FName(TEXT("NPC_DEATH_RECEIPT_UNCONFIRMED"));
						Validated.ErrorMessage = TEXT("NPC death receipt did not match or could not be persisted.");
					}
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
	if (!bQueued) InFlightNpcDeaths.Remove(EventId);
	return bQueued;
}
