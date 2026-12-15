#include "Core/ProximaGameApiSubsystem.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	constexpr int64 MaxSafeJsonInteger = 9007199254740991LL;
	constexpr int32 MaxAmmoEntries = 128;
	const TCHAR* AmmoJournalDirectory = TEXT("ammo-operation-outbox");

	bool HasExactKeys(const TSharedPtr<FJsonObject>& Object, const TArray<FString>& Keys)
	{
		if (!Object.IsValid() || Object->Values.Num() != Keys.Num()) return false;
		for (const FString& Key : Keys)
		{
			if (!Object->HasField(Key)) return false;
		}
		return true;
	}

	bool IsServiceId(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 128) return false;
		for (const TCHAR Character : Value)
		{
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) ||
				(Character >= TEXT('A') && Character <= TEXT('Z')) ||
				(Character >= TEXT('0') && Character <= TEXT('9')) ||
				Character == TEXT('_') || Character == TEXT('.') ||
				Character == TEXT(':') || Character == TEXT('-'))) return false;
		}
		return true;
	}

	bool IsCanonicalGuid(const FString& Value)
	{
		FGuid Parsed;
		return FGuid::ParseExact(Value, EGuidFormats::DigitsLower, Parsed) && Parsed.IsValid() &&
			Parsed.ToString(EGuidFormats::DigitsLower) == Value;
	}

	bool IsLowerHexDigest(const FString& Value)
	{
		if (Value.Len() != 64) return false;
		for (const TCHAR Character : Value)
		{
			if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
				(Character >= TEXT('a') && Character <= TEXT('f')))) return false;
		}
		return true;
	}

	bool ReadSafeInteger(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field,
		int64& OutValue, const int64 Minimum = 0)
	{
		double Number = 0.0;
		if (!Object.IsValid() || !Object->HasTypedField<EJson::Number>(Field) ||
			!Object->TryGetNumberField(Field, Number) || !FMath::IsFinite(Number) ||
			Number < static_cast<double>(Minimum) || Number > static_cast<double>(MaxSafeJsonInteger) ||
			FMath::FloorToDouble(Number) != Number) return false;
		OutValue = static_cast<int64>(Number);
		return true;
	}

	bool ReadExactString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field,
		FString& OutValue, const bool bGuid = false, const bool bDigest = false)
	{
		if (!Object.IsValid() || !Object->HasTypedField<EJson::String>(Field) ||
			!Object->TryGetStringField(Field, OutValue)) return false;
		return bGuid ? IsCanonicalGuid(OutValue) : bDigest ? IsLowerHexDigest(OutValue) : IsServiceId(OutValue);
	}

	bool JsonEqual(const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right);

	bool JsonObjectEqual(const TSharedPtr<FJsonObject>& Left, const TSharedPtr<FJsonObject>& Right)
	{
		if (!Left.IsValid() || !Right.IsValid() || Left->Values.Num() != Right->Values.Num()) return false;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Left->Values)
		{
			const TSharedPtr<FJsonValue>* Other = Right->Values.Find(Entry.Key);
			if (!Other || !JsonEqual(Entry.Value, *Other)) return false;
		}
		return true;
	}

	bool JsonEqual(const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	{
		if (!Left.IsValid() || !Right.IsValid() || Left->Type != Right->Type) return false;
		switch (Left->Type)
		{
		case EJson::Null:
			return true;
		case EJson::Boolean:
		{
			bool A = false, B = false;
			return Left->TryGetBool(A) && Right->TryGetBool(B) && A == B;
		}
		case EJson::Number:
		{
			double A = 0.0, B = 0.0;
			return Left->TryGetNumber(A) && Right->TryGetNumber(B) && A == B;
		}
		case EJson::String:
		{
			FString A, B;
			return Left->TryGetString(A) && Right->TryGetString(B) && A == B;
		}
		case EJson::Object:
			return JsonObjectEqual(Left->AsObject(), Right->AsObject());
		case EJson::Array:
		{
			const TArray<TSharedPtr<FJsonValue>>& A = Left->AsArray();
			const TArray<TSharedPtr<FJsonValue>>& B = Right->AsArray();
			if (A.Num() != B.Num()) return false;
			for (int32 Index = 0; Index < A.Num(); ++Index)
			{
				if (!JsonEqual(A[Index], B[Index])) return false;
			}
			return true;
		}
		default:
			return false;
		}
	}

	bool JsonEqualIgnoringReplay(const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	{
		if (!Left.IsValid() || !Right.IsValid() ||
			Left->Type != EJson::Object || Right->Type != EJson::Object) return JsonEqual(Left, Right);
		TSharedPtr<FJsonObject> LeftCopy = MakeShared<FJsonObject>();
		TSharedPtr<FJsonObject> RightCopy = MakeShared<FJsonObject>();
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Left->AsObject()->Values)
			if (Entry.Key != TEXT("replayed")) LeftCopy->SetField(Entry.Key, Entry.Value);
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Right->AsObject()->Values)
			if (Entry.Key != TEXT("replayed")) RightCopy->SetField(Entry.Key, Entry.Value);
		return JsonObjectEqual(LeftCopy, RightCopy);
	}

	bool HasExactNullOrObject(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key,
		TSharedPtr<FJsonObject>& OutObject)
	{
		OutObject.Reset();
		const TSharedPtr<FJsonValue>* Value = Object.IsValid() ? Object->Values.Find(Key) : nullptr;
		if (!Value || !Value->IsValid()) return false;
		if ((*Value)->Type == EJson::Null) return true;
		if ((*Value)->Type != EJson::Object) return false;
		OutObject = (*Value)->AsObject();
		return OutObject.IsValid();
	}

	bool ValidateSnapshot(const TSharedPtr<FJsonObject>& Snapshot, const FString& Digest,
		const FString& RaidId, const FString& RaidInstanceId, const FString& ParticipantId,
		const FString& AccountId, const FString& CharacterId)
	{
		const TArray<FString> Keys = {
			TEXT("raid_id"), TEXT("raid_instance_id"), TEXT("participant_id"), TEXT("account_id"),
			TEXT("character_id"), TEXT("lease_epoch"), TEXT("custody_revision"), TEXT("items"),
			TEXT("magazines"), TEXT("pending_effects"), TEXT("pending_loot_operations"),
			TEXT("pending_ammo_projections")
		};
		FString Value;
		int64 Number = 0;
		const TArray<TSharedPtr<FJsonValue>> *Items = nullptr, *Magazines = nullptr,
			*Effects = nullptr, *Loot = nullptr, *Projections = nullptr;
		if (!HasExactKeys(Snapshot, Keys) || !IsLowerHexDigest(Digest) ||
			!ReadExactString(Snapshot, TEXT("raid_id"), Value) || Value != RaidId ||
			!ReadExactString(Snapshot, TEXT("raid_instance_id"), Value, true) || Value != RaidInstanceId ||
			!ReadExactString(Snapshot, TEXT("participant_id"), Value) || Value != ParticipantId ||
			!ReadExactString(Snapshot, TEXT("account_id"), Value) || Value != AccountId ||
			!ReadExactString(Snapshot, TEXT("character_id"), Value) || Value != CharacterId ||
			!ReadSafeInteger(Snapshot, TEXT("lease_epoch"), Number, 1) ||
			!ReadSafeInteger(Snapshot, TEXT("custody_revision"), Number) ||
			!Snapshot->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() > MaxAmmoEntries ||
			!Snapshot->TryGetArrayField(TEXT("magazines"), Magazines) || !Magazines || Magazines->Num() > MaxAmmoEntries ||
			!Snapshot->TryGetArrayField(TEXT("pending_effects"), Effects) || !Effects || Effects->Num() > MaxAmmoEntries ||
			!Snapshot->TryGetArrayField(TEXT("pending_loot_operations"), Loot) || !Loot || Loot->Num() > MaxAmmoEntries ||
			!Snapshot->TryGetArrayField(TEXT("pending_ammo_projections"), Projections) ||
			!Projections || Projections->Num() > MaxAmmoEntries) return false;

		TSet<FString> ItemIds;
		for (const TSharedPtr<FJsonValue>& Entry : *Items)
		{
			const TSharedPtr<FJsonObject> Item = Entry.IsValid() && Entry->Type == EJson::Object
				? Entry->AsObject() : nullptr;
			const TArray<FString> ItemKeys = {
				TEXT("instance_id"), TEXT("definition_id"), TEXT("quantity"), TEXT("raid_instance_id"), TEXT("provenance")
			};
			FString Id;
			int64 Quantity = 0;
			const TSharedPtr<FJsonObject>* Provenance = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* TransferHistory = nullptr;
			FString ProvenanceRaid, ProvenanceSource;
			if (!HasExactKeys(Item, ItemKeys) || !ReadExactString(Item, TEXT("instance_id"), Id, true) ||
				ItemIds.Contains(Id) || !ReadExactString(Item, TEXT("definition_id"), Value) ||
				!ReadSafeInteger(Item, TEXT("quantity"), Quantity, 1) ||
				!ReadExactString(Item, TEXT("raid_instance_id"), Value, true) ||
				!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance ||
				!Provenance->IsValid() || (*Provenance)->Values.Num() != 3 ||
				!ReadExactString(*Provenance, TEXT("raidInstanceId"), ProvenanceRaid, true) ||
				!ReadExactString(*Provenance, TEXT("source"), ProvenanceSource) ||
				!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), TransferHistory) ||
				!TransferHistory || TransferHistory->Num() > MaxAmmoEntries) return false;
			TSet<FString> SeenTransfers;
			for (const TSharedPtr<FJsonValue>& Transfer : *TransferHistory)
			{
				FString TransferId;
				if (!Transfer.IsValid() || !Transfer->TryGetString(TransferId) ||
					!IsCanonicalGuid(TransferId) || SeenTransfers.Contains(TransferId)) return false;
				SeenTransfers.Add(TransferId);
			}
			ItemIds.Add(Id);
		}

		TSet<FString> MagazineIds;
		for (const TSharedPtr<FJsonValue>& Entry : *Magazines)
		{
			const TSharedPtr<FJsonObject> Magazine = Entry.IsValid() && Entry->Type == EJson::Object
				? Entry->AsObject() : nullptr;
			const TArray<FString> MagazineKeys = {
				TEXT("weapon_instance_id"), TEXT("ammo_definition_id"), TEXT("capacity"),
				TEXT("loaded_rounds"), TEXT("revision")
			};
			FString WeaponId;
			int64 Capacity = 0, Loaded = 0, Revision = 0;
			if (!HasExactKeys(Magazine, MagazineKeys) ||
				!ReadExactString(Magazine, TEXT("weapon_instance_id"), WeaponId, true) ||
				MagazineIds.Contains(WeaponId) || !ItemIds.Contains(WeaponId) ||
				!ReadExactString(Magazine, TEXT("ammo_definition_id"), Value) ||
				!ReadSafeInteger(Magazine, TEXT("capacity"), Capacity, 1) || Capacity > MAX_int32 ||
				!ReadSafeInteger(Magazine, TEXT("loaded_rounds"), Loaded) || Loaded > Capacity ||
				!ReadSafeInteger(Magazine, TEXT("revision"), Revision, 1)) return false;
			MagazineIds.Add(WeaponId);
		}

		TSet<FString> OperationIds;
		TSet<FString> EffectIds;
		for (const TSharedPtr<FJsonValue>& Entry : *Effects)
		{
			const TSharedPtr<FJsonObject> Effect = Entry.IsValid() && Entry->Type == EJson::Object
				? Entry->AsObject() : nullptr;
			const TArray<FString> EffectKeys = { TEXT("operation_id"), TEXT("effect_id") };
			FString OperationId, EffectId;
			if (!HasExactKeys(Effect, EffectKeys) ||
				!ReadExactString(Effect, TEXT("operation_id"), OperationId, true) ||
				!ReadExactString(Effect, TEXT("effect_id"), EffectId, true) ||
				OperationIds.Contains(OperationId) || EffectIds.Contains(EffectId)) return false;
			OperationIds.Add(OperationId);
			EffectIds.Add(EffectId);
		}

		for (const TArray<TSharedPtr<FJsonValue>>* IdArray : { Loot, Projections })
		{
			TSet<FString> Seen;
			for (const TSharedPtr<FJsonValue>& Entry : *IdArray)
			{
				FString Id;
				if (!Entry.IsValid() || !Entry->TryGetString(Id) || !IsCanonicalGuid(Id) || Seen.Contains(Id))
					return false;
				Seen.Add(Id);
			}
		}
		return true;
	}

	bool HasPendingProjection(const TSharedPtr<FJsonObject>& Snapshot, const FString& OperationId)
	{
		const TArray<TSharedPtr<FJsonValue>>* Pending = nullptr;
		if (!Snapshot.IsValid() ||
			!Snapshot->TryGetArrayField(TEXT("pending_ammo_projections"), Pending) || !Pending) return true;
		for (const TSharedPtr<FJsonValue>& Entry : *Pending)
		{
			FString Id;
			if (Entry.IsValid() && Entry->TryGetString(Id) && Id == OperationId) return true;
		}
		return false;
	}

	bool ValidateSnapshotResponse(const TSharedPtr<FJsonObject>& Response, const FString& RaidId,
		const FString& RaidInstanceId, const FString& ParticipantId, const FString& AccountId,
		const FString& CharacterId)
	{
		const TArray<FString> Keys = { TEXT("ok"), TEXT("snapshot"), TEXT("snapshot_digest") };
		bool bOk = false;
		FString Digest;
		const TSharedPtr<FJsonObject>* Snapshot = nullptr;
		return HasExactKeys(Response, Keys) && Response->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
			ReadExactString(Response, TEXT("snapshot_digest"), Digest, false, true) &&
			Response->TryGetObjectField(TEXT("snapshot"), Snapshot) && Snapshot && Snapshot->IsValid() &&
			ValidateSnapshot(*Snapshot, Digest, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId);
	}

	bool ValidateOperationRequest(const TSharedPtr<FJsonObject>& Request, const FString& RaidInstanceId,
		const FString& ParticipantId, const FString& OperationId)
	{
		const TArray<FString> Keys = {
			TEXT("schema_version"), TEXT("operation_id"), TEXT("raid_instance_id"), TEXT("participant_id"),
			TEXT("weapon_instance_id"), TEXT("lease_epoch"), TEXT("expected_custody_revision"),
			TEXT("expected_magazine_revision"), TEXT("kind"), TEXT("rounds"), TEXT("debits"), TEXT("effect")
		};
		double Version = 0.0;
		FString Id, RaidInstance, Participant, Weapon, Kind;
		int64 Lease = 0, CustodyRevision = 0, MagazineRevision = 0, Rounds = 0;
		const TArray<TSharedPtr<FJsonValue>>* Debits = nullptr;
		TSharedPtr<FJsonObject> Effect;
		if (!HasExactKeys(Request, Keys) || !Request->HasTypedField<EJson::Number>(TEXT("schema_version")) ||
			!Request->TryGetNumberField(TEXT("schema_version"), Version) ||
			Version != 1.0 || !ReadExactString(Request, TEXT("operation_id"), Id, true) || Id != OperationId ||
			!ReadExactString(Request, TEXT("raid_instance_id"), RaidInstance, true) || RaidInstance != RaidInstanceId ||
			!ReadExactString(Request, TEXT("participant_id"), Participant) || Participant != ParticipantId ||
			!ReadExactString(Request, TEXT("weapon_instance_id"), Weapon, true) ||
			!ReadSafeInteger(Request, TEXT("lease_epoch"), Lease, 1) ||
			!ReadSafeInteger(Request, TEXT("expected_custody_revision"), CustodyRevision) ||
			!ReadSafeInteger(Request, TEXT("expected_magazine_revision"), MagazineRevision, 1) ||
			!ReadExactString(Request, TEXT("kind"), Kind) || (Kind != TEXT("FIRE") && Kind != TEXT("RELOAD")) ||
			!ReadSafeInteger(Request, TEXT("rounds"), Rounds, 1) ||
			!Request->TryGetArrayField(TEXT("debits"), Debits) || !Debits || Debits->Num() > MaxAmmoEntries ||
			!HasExactNullOrObject(Request, TEXT("effect"), Effect)) return false;

		const TSharedPtr<FJsonValue>* EffectValue = Request->Values.Find(TEXT("effect"));
		if (Kind == TEXT("FIRE"))
		{
			const TArray<FString> EffectKeys = { TEXT("effect_id"), TEXT("payload") };
			FString EffectId;
			const TSharedPtr<FJsonObject>* Payload = nullptr;
			if (Rounds != 1 || Debits->Num() != 0 || !Effect.IsValid() ||
				!HasExactKeys(Effect, EffectKeys) ||
				!ReadExactString(Effect, TEXT("effect_id"), EffectId, true) ||
				!Effect->TryGetObjectField(TEXT("payload"), Payload) || !Payload || !Payload->IsValid())
				return false;
		}
		else if (EffectValue->IsValid() && (*EffectValue)->Type != EJson::Null) return false;
		if (Kind == TEXT("RELOAD"))
		{
			int64 DebitTotal = 0;
			TSet<FString> DebitIds;
			for (const TSharedPtr<FJsonValue>& DebitValue : *Debits)
			{
				const TSharedPtr<FJsonObject> Debit = DebitValue.IsValid() && DebitValue->Type == EJson::Object
					? DebitValue->AsObject() : nullptr;
				const TArray<FString> DebitKeys = {
					TEXT("instance_id"), TEXT("definition_id"), TEXT("expected_quantity"), TEXT("quantity")
				};
				FString InstanceId, DefinitionId;
				int64 ExpectedQuantity = 0, Quantity = 0;
				if (!HasExactKeys(Debit, DebitKeys) ||
					!ReadExactString(Debit, TEXT("instance_id"), InstanceId, true) ||
					DebitIds.Contains(InstanceId) ||
					!ReadExactString(Debit, TEXT("definition_id"), DefinitionId) ||
					!ReadSafeInteger(Debit, TEXT("expected_quantity"), ExpectedQuantity, 1) ||
					!ReadSafeInteger(Debit, TEXT("quantity"), Quantity, 1) ||
					Quantity > ExpectedQuantity || DebitTotal > MaxSafeJsonInteger - Quantity) return false;
				DebitIds.Add(InstanceId);
				DebitTotal += Quantity;
			}
			if (DebitTotal != Rounds || Debits->IsEmpty()) return false;
		}
		return true;
	}

	bool ValidateOperationReceipt(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Request,
		const FString& RaidId, const FString& RaidInstanceId, const FString& ParticipantId,
		const FString& AccountId, const FString& CharacterId)
	{
		const TArray<FString> Keys = {
			TEXT("ok"), TEXT("status"), TEXT("reason"), TEXT("operation_id"), TEXT("payload_digest"),
			TEXT("replayed"), TEXT("lease_epoch"), TEXT("raid_instance_id"), TEXT("participant_id"),
			TEXT("weapon_instance_id"), TEXT("kind"), TEXT("committed_rounds"), TEXT("effect_status"),
			TEXT("snapshot"), TEXT("snapshot_digest")
		};
		bool bOk = false, bReplayed = false;
		FString Status, Reason, OperationId, Digest, RaidInstance, Participant, Weapon, Kind, EffectStatus;
		int64 Lease = 0, RequestLease = 0, CommittedRounds = 0, RequestedRounds = 0;
		const TSharedPtr<FJsonValue>* ReasonValue = Receipt.IsValid() ? Receipt->Values.Find(TEXT("reason")) : nullptr;
		const TSharedPtr<FJsonObject>* Snapshot = nullptr;
		FString RequestOperation, RequestWeapon, RequestKind;
		if (!HasExactKeys(Receipt, Keys) || !Receipt->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!ReadExactString(Receipt, TEXT("status"), Status) ||
			(Status != TEXT("COMMITTED") && Status != TEXT("NOT_COMMITTED")) ||
			!ReasonValue || !ReasonValue->IsValid() ||
			(Status == TEXT("COMMITTED") && (*ReasonValue)->Type != EJson::Null) ||
			(Status == TEXT("NOT_COMMITTED") && ((*ReasonValue)->Type != EJson::String ||
				!(*ReasonValue)->TryGetString(Reason) || !IsServiceId(Reason))) ||
			!ReadExactString(Receipt, TEXT("operation_id"), OperationId, true) ||
			!Request->TryGetStringField(TEXT("operation_id"), RequestOperation) || OperationId != RequestOperation ||
			!ReadExactString(Receipt, TEXT("payload_digest"), Digest, false, true) ||
			!Receipt->TryGetBoolField(TEXT("replayed"), bReplayed) ||
			!ReadSafeInteger(Receipt, TEXT("lease_epoch"), Lease, 1) ||
			!ReadExactString(Receipt, TEXT("raid_instance_id"), RaidInstance, true) || RaidInstance != RaidInstanceId ||
			!ReadExactString(Receipt, TEXT("participant_id"), Participant) || Participant != ParticipantId ||
			!ReadExactString(Receipt, TEXT("weapon_instance_id"), Weapon, true) ||
			!Request->TryGetStringField(TEXT("weapon_instance_id"), RequestWeapon) || Weapon != RequestWeapon ||
			!ReadExactString(Receipt, TEXT("kind"), Kind) ||
			!Request->TryGetStringField(TEXT("kind"), RequestKind) || Kind != RequestKind ||
			!ReadSafeInteger(Request, TEXT("rounds"), RequestedRounds, 1) ||
			!ReadSafeInteger(Request, TEXT("lease_epoch"), RequestLease, 1) || Lease != RequestLease ||
			!ReadSafeInteger(Receipt, TEXT("committed_rounds"), CommittedRounds) ||
			!Receipt->TryGetStringField(TEXT("effect_status"), EffectStatus) ||
			(EffectStatus != TEXT("PENDING") && EffectStatus != TEXT("NONE")) ||
			!Receipt->TryGetObjectField(TEXT("snapshot"), Snapshot) || !Snapshot || !Snapshot->IsValid() ||
			!ReadExactString(Receipt, TEXT("snapshot_digest"), Reason, false, true) ||
			!ValidateSnapshot(*Snapshot, Reason, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId) ||
			!ValidateOperationRequest(Request, RaidInstanceId, ParticipantId, OperationId)) return false;

		if (Status == TEXT("COMMITTED"))
		{
			if (CommittedRounds != RequestedRounds ||
				EffectStatus != (Kind == TEXT("FIRE") ? TEXT("PENDING") : TEXT("NONE"))) return false;
		}
		else if (CommittedRounds != 0 || EffectStatus != TEXT("NONE")) return false;
		return true;
	}

	bool ValidateAckRequest(const TSharedPtr<FJsonObject>& Request, const FString& OperationId,
		const FString& RaidInstanceId, const FString& ParticipantId)
	{
		const TArray<FString> Keys = {
			TEXT("schema_version"), TEXT("operation_id"), TEXT("raid_instance_id"), TEXT("participant_id"),
			TEXT("lease_epoch"), TEXT("payload_digest"), TEXT("expected_custody_revision"), TEXT("snapshot_digest")
		};
		double Version = 0.0;
		FString Value;
		int64 Number = 0;
		return HasExactKeys(Request, Keys) && Request->HasTypedField<EJson::Number>(TEXT("schema_version")) &&
			Request->TryGetNumberField(TEXT("schema_version"), Version) &&
			Version == 1.0 && ReadExactString(Request, TEXT("operation_id"), Value, true) && Value == OperationId &&
			ReadExactString(Request, TEXT("raid_instance_id"), Value, true) && Value == RaidInstanceId &&
			ReadExactString(Request, TEXT("participant_id"), Value) && Value == ParticipantId &&
			ReadSafeInteger(Request, TEXT("lease_epoch"), Number, 1) &&
			ReadExactString(Request, TEXT("payload_digest"), Value, false, true) &&
			ReadSafeInteger(Request, TEXT("expected_custody_revision"), Number) &&
			ReadExactString(Request, TEXT("snapshot_digest"), Value, false, true);
	}

	bool ValidateAcknowledgement(const TSharedPtr<FJsonObject>& Ack, const TSharedPtr<FJsonObject>& Request,
		const FString& RaidId, const FString& RaidInstanceId, const FString& ParticipantId,
		const FString& AccountId, const FString& CharacterId)
	{
		const TArray<FString> Keys = {
			TEXT("ok"), TEXT("status"), TEXT("operation_id"), TEXT("payload_digest"), TEXT("replayed"),
			TEXT("lease_epoch"), TEXT("custody_revision"), TEXT("snapshot"), TEXT("snapshot_digest"),
			TEXT("effect_status")
		};
		bool bOk = false, bReplayed = false;
		FString Value, Status, EffectStatus, OperationId;
		int64 AckRevision = 0, ExpectedRevision = 0;
		const TSharedPtr<FJsonObject>* Snapshot = nullptr;
		int64 SnapshotRevision = 0;
		if (!(HasExactKeys(Ack, Keys) && Ack->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
			Ack->TryGetStringField(TEXT("status"), Status) && Status == TEXT("ACKNOWLEDGED") &&
			ReadExactString(Ack, TEXT("operation_id"), Value, true) &&
			Request->TryGetStringField(TEXT("operation_id"), Status) && Value == Status &&
			ReadExactString(Ack, TEXT("payload_digest"), Value, false, true) &&
			Request->TryGetStringField(TEXT("payload_digest"), Status) && Value == Status &&
			Ack->TryGetBoolField(TEXT("replayed"), bReplayed) &&
			ReadSafeInteger(Ack, TEXT("lease_epoch"), AckRevision, 1) &&
			ReadSafeInteger(Request, TEXT("lease_epoch"), ExpectedRevision, 1) && AckRevision == ExpectedRevision &&
			ReadSafeInteger(Ack, TEXT("custody_revision"), AckRevision, 1) &&
			ReadSafeInteger(Request, TEXT("expected_custody_revision"), ExpectedRevision) &&
			AckRevision == ExpectedRevision + 1 &&
			Ack->TryGetObjectField(TEXT("snapshot"), Snapshot) && Snapshot && Snapshot->IsValid() &&
			ReadExactString(Ack, TEXT("snapshot_digest"), Value, false, true) &&
			ValidateSnapshot(*Snapshot, Value, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId) &&
			ReadSafeInteger(*Snapshot, TEXT("custody_revision"), SnapshotRevision, 1) &&
			SnapshotRevision == AckRevision && Ack->TryGetStringField(TEXT("effect_status"), EffectStatus) &&
			(EffectStatus == TEXT("PENDING") || EffectStatus == TEXT("NONE")))) return false;
	FString OperationId;
	return Request->TryGetStringField(TEXT("operation_id"), OperationId) &&
		!HasPendingProjection(*Snapshot, OperationId);
	}

	bool ValidateEffectCompletion(const TSharedPtr<FJsonObject>& Completion,
		const FString& OperationId, const FString& EffectId, const FString& PayloadDigest,
		const int64 MinimumLeaseEpoch)
	{
		const TArray<FString> Keys = {
			TEXT("ok"), TEXT("status"), TEXT("operation_id"), TEXT("effect_id"), TEXT("payload_digest"),
			TEXT("commit_id"), TEXT("commit_digest"), TEXT("lease_epoch"), TEXT("replayed")
		};
		bool bOk = false, bReplayed = false;
		FString Value, Status;
		int64 Lease = 0;
		return HasExactKeys(Completion, Keys) && Completion->TryGetBoolField(TEXT("ok"), bOk) && bOk &&
			Completion->TryGetStringField(TEXT("status"), Status) && Status == TEXT("COMPLETED") &&
			ReadExactString(Completion, TEXT("operation_id"), Value, true) && Value == OperationId &&
			ReadExactString(Completion, TEXT("effect_id"), Value, true) && Value == EffectId &&
			ReadExactString(Completion, TEXT("payload_digest"), Value, false, true) && Value == PayloadDigest &&
			ReadExactString(Completion, TEXT("commit_id"), Value) &&
			ReadExactString(Completion, TEXT("commit_digest"), Value, false, true) &&
			ReadSafeInteger(Completion, TEXT("lease_epoch"), Lease, MinimumLeaseEpoch) &&
			Completion->TryGetBoolField(TEXT("replayed"), bReplayed);
	}

	bool ValidateRecovery(const TSharedPtr<FJsonObject>& Recovery, const FString& RaidId,
		const FString& RaidInstanceId, const FString& ParticipantId, const FString& AccountId,
		const FString& CharacterId, const FString& OperationId, const TSharedPtr<FJsonObject>& JournalRequest,
		const TSharedPtr<FJsonObject>& JournalAckRequest)
	{
		bool bOk = false;
		FString State;
		if (!Recovery.IsValid() || !Recovery->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Recovery->TryGetStringField(TEXT("state"), State)) return false;
		if (State == TEXT("UNKNOWN"))
			return HasExactKeys(Recovery, { TEXT("ok"), TEXT("state") });
		const TArray<FString> Keys = {
			TEXT("ok"), TEXT("state"), TEXT("request"), TEXT("receipt"), TEXT("projection_status"),
			TEXT("acknowledged_epoch"), TEXT("acknowledged_revision"), TEXT("acknowledged_digest"),
			TEXT("acknowledgement"), TEXT("effect_completion")
		};
		const TSharedPtr<FJsonObject>* Request = nullptr;
		const TSharedPtr<FJsonObject>* Receipt = nullptr;
		TSharedPtr<FJsonObject> Ack, EffectCompletion;
		FString ProjectionStatus;
		if ((State != TEXT("COMMITTED") && State != TEXT("NOT_COMMITTED")) ||
			!HasExactKeys(Recovery, Keys) || !Recovery->TryGetObjectField(TEXT("request"), Request) ||
			!Request || !Request->IsValid() || !JsonObjectEqual(*Request, JournalRequest) ||
			!ValidateOperationRequest(*Request, RaidInstanceId, ParticipantId, OperationId) ||
			!Recovery->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt || !Receipt->IsValid() ||
			!ValidateOperationReceipt(*Receipt, *Request, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId) ||
			!(*Receipt)->TryGetStringField(TEXT("status"), ProjectionStatus) || ProjectionStatus != State ||
			!Recovery->TryGetStringField(TEXT("projection_status"), ProjectionStatus) ||
			(ProjectionStatus != TEXT("PENDING") && ProjectionStatus != TEXT("ACKNOWLEDGED")) ||
			!HasExactNullOrObject(Recovery, TEXT("acknowledgement"), Ack) ||
			!HasExactNullOrObject(Recovery, TEXT("effect_completion"), EffectCompletion)) return false;

		int64 Epoch = 0, Revision = 0;
		FString AckDigest;
		const TSharedPtr<FJsonValue>* EpochValue = Recovery->Values.Find(TEXT("acknowledged_epoch"));
		const TSharedPtr<FJsonValue>* RevisionValue = Recovery->Values.Find(TEXT("acknowledged_revision"));
		const TSharedPtr<FJsonValue>* DigestValue = Recovery->Values.Find(TEXT("acknowledged_digest"));
		if (!EpochValue || !RevisionValue || !DigestValue) return false;
		if (ProjectionStatus == TEXT("PENDING"))
		{
			if ((*EpochValue)->Type != EJson::Null || (*RevisionValue)->Type != EJson::Null ||
				(*DigestValue)->Type != EJson::Null || Ack.IsValid()) return false;
			if (JournalAckRequest.IsValid() &&
				!ValidateAckRequest(JournalAckRequest, OperationId, RaidInstanceId, ParticipantId)) return false;
		}
		else if ((*EpochValue)->Type != EJson::Number || (*RevisionValue)->Type != EJson::Number ||
			(*DigestValue)->Type != EJson::String ||
			!ReadSafeInteger(Recovery, TEXT("acknowledged_epoch"), Epoch, 1) ||
			!ReadSafeInteger(Recovery, TEXT("acknowledged_revision"), Revision, 1) ||
			!ReadExactString(Recovery, TEXT("acknowledged_digest"), AckDigest, false, true) ||
			!Ack.IsValid() || !JournalAckRequest.IsValid() ||
			!ValidateAckRequest(JournalAckRequest, OperationId, RaidInstanceId, ParticipantId)) return false;

		if (Ack.IsValid())
		{
			int64 AckRequestEpoch = 0, AckExpectedRevision = 0;
			FString AckRequestDigest, ReceiptEffectStatus, AckEffectStatus;
			if (!ReadSafeInteger(JournalAckRequest, TEXT("lease_epoch"), AckRequestEpoch, 1) ||
				!ReadSafeInteger(JournalAckRequest, TEXT("expected_custody_revision"), AckExpectedRevision) ||
				!ReadExactString(JournalAckRequest, TEXT("snapshot_digest"), AckRequestDigest, false, true) ||
				Epoch != AckRequestEpoch || Revision != AckExpectedRevision + 1 || AckDigest != AckRequestDigest ||
				!ValidateAcknowledgement(Ack, JournalAckRequest, RaidId, RaidInstanceId,
					ParticipantId, AccountId, CharacterId) ||
				!(*Receipt)->TryGetStringField(TEXT("effect_status"), ReceiptEffectStatus) ||
				!Ack->TryGetStringField(TEXT("effect_status"), AckEffectStatus) ||
				ReceiptEffectStatus != AckEffectStatus) return false;
		}

		const FString Kind = [&]()
		{
			FString Out;
			(*Request)->TryGetStringField(TEXT("kind"), Out);
			return Out;
		}();
		if (EffectCompletion.IsValid())
		{
			FString EffectId, PayloadDigest;
			int64 OriginalEpoch = 0;
			const TSharedPtr<FJsonObject>* Effect = nullptr;
			if (State != TEXT("COMMITTED") || Kind != TEXT("FIRE") ||
				!(*Request)->TryGetObjectField(TEXT("effect"), Effect) || !Effect || !Effect->IsValid() ||
				!ReadExactString(*Effect, TEXT("effect_id"), EffectId, true) ||
				!ReadExactString(*Receipt, TEXT("payload_digest"), PayloadDigest, false, true) ||
				!ReadSafeInteger(*Request, TEXT("lease_epoch"), OriginalEpoch, 1) ||
				!ValidateEffectCompletion(EffectCompletion, OperationId, EffectId, PayloadDigest, OriginalEpoch))
				return false;
		}
		else if (State == TEXT("NOT_COMMITTED") && Kind == TEXT("FIRE")) return true;
		return true;
	}

	bool ReadJournal(const FString& Path, TSharedPtr<FJsonObject>& OutJournal)
	{
		OutJournal.Reset();
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *Path)) return false;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), OutJournal) &&
			OutJournal.IsValid();
	}

	bool WriteJournal(const FString& Path, const TSharedPtr<FJsonObject>& Journal)
	{
		FString Json;
		if (!Journal.IsValid() ||
			!FJsonSerializer::Serialize(Journal.ToSharedRef(), TJsonWriterFactory<>::Create(&Json)) ||
			!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)) return false;
		const FString PendingPath = Path + TEXT(".pending");
		return FFileHelper::SaveStringToFile(Json, *PendingPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
			IFileManager::Get().Move(*Path, *PendingPath, true, true);
	}

	FString AmmoJournalPath(const FString& StateDirectory, const FGuid& OperationId)
	{
		return FPaths::Combine(StateDirectory, AmmoJournalDirectory,
			OperationId.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
	}

	FProximaGameApiResponse InvalidAmmoResponse(const FString& Message, const int32 HttpStatus = 0)
	{
		FProximaGameApiResponse Response;
		Response.ErrorCode = FName(TEXT("AMMO_RESPONSE_INVALID"));
		Response.ErrorMessage = Message;
		Response.bRetryable = true;
		Response.HttpStatus = HttpStatus;
		return Response;
	}
}

bool UProximaGameApiSubsystem::ValidateAmmoSnapshotContractForTest(
	const TSharedPtr<FJsonObject>& Response, const FString& RaidId, const FString& RaidInstanceId,
	const FString& ParticipantId, const FString& AccountId, const FString& CharacterId)
{
	return ValidateSnapshotResponse(Response, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId);
}

bool UProximaGameApiSubsystem::ValidateAmmoRecoveryContractForTest(
	const TSharedPtr<FJsonObject>& Recovery, const FString& RaidId, const FString& RaidInstanceId,
	const FString& ParticipantId, const FString& AccountId, const FString& CharacterId,
	const FString& OperationId, const TSharedPtr<FJsonObject>& JournalRequest,
	const TSharedPtr<FJsonObject>& JournalAckRequest)
{
	return ValidateRecovery(Recovery, RaidId, RaidInstanceId, ParticipantId, AccountId,
		CharacterId, OperationId, JournalRequest, JournalAckRequest);
}

bool UProximaGameApiSubsystem::GetAmmoSnapshot(
	const FString& RaidId,
	const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId,
	const FString& ExpectedAccountId,
	const FString& ExpectedCharacterId,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsLocalListenServerMode() || !IsValidServiceId(RaidId) || !RaidInstanceId.IsValid() ||
		!ParticipantId.IsValid() || !IsValidServiceId(ExpectedAccountId) ||
		!IsValidServiceId(ExpectedCharacterId))
	{
		OutFailureReason = TEXT("Ammo snapshots require a bound local authoritative server admission.");
		return false;
	}
	const FString InstanceText = RaidInstanceId.ToString(EGuidFormats::DigitsLower);
	const FString Path = FString::Printf(
		TEXT("/v1/raids/%s/participants/%s/ammo-snapshot?raid_instance_id=%s"),
		*RaidId, *ParticipantId.Value, *InstanceText);
	return QueueRequest(TEXT("GET"), Path, nullptr, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[RaidId, InstanceText, ParticipantId, ExpectedAccountId, ExpectedCharacterId,
				Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Response.bSucceeded && !ValidateSnapshotResponse(Response.Body, RaidId, InstanceText,
					ParticipantId.Value, ExpectedAccountId, ExpectedCharacterId))
				{
					Validated = InvalidAmmoResponse(TEXT("Ammo snapshot was not an exact authenticated response for this admission."),
						Response.HttpStatus);
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::PrepareAmmoOperationJournal(
	const FString& RaidId,
	const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId,
	const FString& AccountId,
	const FString& CharacterId,
	const TSharedPtr<FJsonObject>& Request,
	FString& OutPath,
	FString& OutFailureReason)
{
	OutFailureReason = TEXT("Ammo operation journal could not bind the exact request to this server admission.");
	FString OperationId;
	if (!IsValidServiceId(RaidId) || !RaidInstanceId.IsValid() || !ParticipantId.IsValid() ||
		!IsValidServiceId(AccountId) || !IsValidServiceId(CharacterId) ||
		!Request.IsValid() || !Request->TryGetStringField(TEXT("operation_id"), OperationId) ||
		!IsCanonicalGuid(OperationId) ||
		!ValidateOperationRequest(Request, RaidInstanceId.ToString(EGuidFormats::DigitsLower),
			ParticipantId.Value, OperationId)) return false;

	TSharedPtr<FJsonObject> Journal = MakeShared<FJsonObject>();
	Journal->SetNumberField(TEXT("schema_version"), 1);
	Journal->SetStringField(TEXT("raid_id"), RaidId);
	Journal->SetStringField(TEXT("raid_instance_id"), RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Journal->SetStringField(TEXT("participant_id"), ParticipantId.Value);
	Journal->SetStringField(TEXT("account_id"), AccountId);
	Journal->SetStringField(TEXT("character_id"), CharacterId);
	Journal->SetObjectField(TEXT("request"), Request);
	Journal->SetField(TEXT("ack_request"), MakeShared<FJsonValueNull>());
	Journal->SetField(TEXT("receipt"), MakeShared<FJsonValueNull>());
	Journal->SetField(TEXT("acknowledgement"), MakeShared<FJsonValueNull>());
	Journal->SetField(TEXT("effect_completion"), MakeShared<FJsonValueNull>());

	FGuid ParsedOperationId;
	if (!FGuid::ParseExact(OperationId, EGuidFormats::DigitsLower, ParsedOperationId))
	{
		OutFailureReason = TEXT("Ammo operation ID is not a canonical GUID.");
		return false;
	}
	OutPath = AmmoJournalPath(GetLocalStateDirectory(), ParsedOperationId);
	if (IFileManager::Get().FileExists(*OutPath) || IFileManager::Get().FileExists(*(OutPath + TEXT(".pending"))))
	{
		TSharedPtr<FJsonObject> Existing;
		FString ExistingPath, LoadFailure;
		const TSharedPtr<FJsonObject>* ExistingRequest = nullptr;
		if (!LoadAmmoOperationJournal(RaidId, RaidInstanceId, ParticipantId, AccountId,
			CharacterId, ParsedOperationId, Existing, ExistingPath, LoadFailure) ||
			!Existing->TryGetObjectField(TEXT("request"), ExistingRequest) || !ExistingRequest ||
			!JsonObjectEqual(*ExistingRequest, Request))
		{
			OutFailureReason = TEXT("Existing ammo journal is corrupt or the operation ID is already bound to another request.");
			return false;
		}
	}
	else if (!WriteJournal(OutPath, Journal)) return false;
	OutFailureReason.Reset();
	return true;
}
bool UProximaGameApiSubsystem::LoadAmmoOperationJournal(
	const FString& RaidId,
	const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId,
	const FString& AccountId,
	const FString& CharacterId,
	const FGuid& OperationId,
	TSharedPtr<FJsonObject>& OutJournal,
	FString& OutPath,
	FString& OutFailureReason) const
{
	OutJournal.Reset();
	OutFailureReason = TEXT("Ammo operation journal is missing, incomplete, corrupt, or bound to another admission.");
	if (!IsValidServiceId(RaidId) || !RaidInstanceId.IsValid() || !ParticipantId.IsValid() ||
		!IsValidServiceId(AccountId) || !IsValidServiceId(CharacterId) || !OperationId.IsValid()) return false;
	OutPath = AmmoJournalPath(GetLocalStateDirectory(), OperationId);
	if (IFileManager::Get().FileExists(*(OutPath + TEXT(".pending"))) || !ReadJournal(OutPath, OutJournal) ||
		!HasExactKeys(OutJournal, { TEXT("schema_version"), TEXT("raid_id"), TEXT("raid_instance_id"),
			TEXT("participant_id"), TEXT("account_id"), TEXT("character_id"), TEXT("request"), TEXT("ack_request"), TEXT("receipt"),
			TEXT("acknowledgement"), TEXT("effect_completion") })) return false;
	double Version = 0.0;
	FString SavedRaid, SavedInstance, SavedParticipant, SavedAccount, SavedCharacter, OperationText;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!OutJournal->TryGetNumberField(TEXT("schema_version"), Version) || Version != 1.0 ||
		!OutJournal->TryGetStringField(TEXT("raid_id"), SavedRaid) || SavedRaid != RaidId ||
		!OutJournal->TryGetStringField(TEXT("raid_instance_id"), SavedInstance) ||
		SavedInstance != RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
		!OutJournal->TryGetStringField(TEXT("participant_id"), SavedParticipant) ||
		SavedParticipant != ParticipantId.Value ||
		!OutJournal->TryGetStringField(TEXT("account_id"), SavedAccount) || SavedAccount != AccountId ||
		!OutJournal->TryGetStringField(TEXT("character_id"), SavedCharacter) || SavedCharacter != CharacterId ||
		!OutJournal->TryGetObjectField(TEXT("request"), Request) || !Request ||
		!(*Request)->TryGetStringField(TEXT("operation_id"), OperationText) ||
		OperationText != OperationId.ToString(EGuidFormats::DigitsLower) ||
		!ValidateOperationRequest(*Request, SavedInstance, SavedParticipant, OperationText))
	{
		OutJournal.Reset();
		return false;
	}
	const TSharedPtr<FJsonValue>* ReceiptValue = OutJournal->Values.Find(TEXT("receipt"));
	const TSharedPtr<FJsonValue>* CompletionValue = OutJournal->Values.Find(TEXT("effect_completion"));
	const TSharedPtr<FJsonValue>* AckRequestValue = OutJournal->Values.Find(TEXT("ack_request"));
	const TSharedPtr<FJsonValue>* AckValue = OutJournal->Values.Find(TEXT("acknowledgement"));
	if (!ReceiptValue || !ReceiptValue->IsValid() || !CompletionValue || !CompletionValue->IsValid() ||
		!AckRequestValue || !AckRequestValue->IsValid() || !AckValue || !AckValue->IsValid() ||
		((*ReceiptValue)->Type != EJson::Null && ((*ReceiptValue)->Type != EJson::Object ||
			!ValidateOperationReceipt((*ReceiptValue)->AsObject(), *Request, SavedRaid, SavedInstance,
				SavedParticipant, SavedAccount, SavedCharacter))) ||
		((*AckRequestValue)->Type != EJson::Null && (*AckRequestValue)->Type != EJson::Object) ||
		((*AckValue)->Type != EJson::Null && (*AckValue)->Type != EJson::Object) ||
		((*CompletionValue)->Type != EJson::Null && (*CompletionValue)->Type != EJson::Object))
	{
		OutJournal.Reset();
		OutFailureReason = TEXT("Ammo journal contains a malformed receipt or completion.");
		return false;
	}
	if ((*AckRequestValue)->Type == EJson::Object)
	{
		const TSharedPtr<FJsonObject> AckRequest = (*AckRequestValue)->AsObject();
		FString ReceiptOperation, PayloadDigest, AckDigest;
		const TSharedPtr<FJsonObject> Receipt = (*ReceiptValue)->Type == EJson::Object
			? (*ReceiptValue)->AsObject() : nullptr;
		if (!Receipt.IsValid() ||
			!AckRequest->TryGetStringField(TEXT("operation_id"), ReceiptOperation) ||
			!ValidateAckRequest(AckRequest, ReceiptOperation, SavedInstance, SavedParticipant) ||
			!Receipt->TryGetStringField(TEXT("operation_id"), OperationText) ||
			OperationText != ReceiptOperation ||
			!Receipt->TryGetStringField(TEXT("payload_digest"), PayloadDigest) ||
			!AckRequest->TryGetStringField(TEXT("payload_digest"), AckDigest) || AckDigest != PayloadDigest)
		{
			OutJournal.Reset();
			OutFailureReason = TEXT("Ammo journal projection request does not match its service receipt.");
			return false;
		}
		if ((*AckValue)->Type == EJson::Object &&
			!ValidateAcknowledgement((*AckValue)->AsObject(), AckRequest, SavedRaid, SavedInstance,
				SavedParticipant, SavedAccount, SavedCharacter))
		{
			OutJournal.Reset();
			OutFailureReason = TEXT("Ammo journal projection acknowledgement is malformed.");
			return false;
		}
	}
	else if ((*AckValue)->Type == EJson::Object)
	{
		OutJournal.Reset();
		OutFailureReason = TEXT("Ammo journal has an acknowledgement without its exact request.");
		return false;
	}
	if ((*CompletionValue)->Type == EJson::Object)
	{
		const TSharedPtr<FJsonObject>* Effect = nullptr;
		FString Kind, EffectId, PayloadDigest;
		int64 OriginalLease = 0;
		const TSharedPtr<FJsonObject> Receipt = (*ReceiptValue)->Type == EJson::Object
			? (*ReceiptValue)->AsObject() : nullptr;
		if (!Receipt.IsValid() || !(*Request)->TryGetStringField(TEXT("kind"), Kind) ||
			Kind != TEXT("FIRE") || !(*Request)->TryGetObjectField(TEXT("effect"), Effect) ||
			!Effect || !Effect->IsValid() ||
			!(*Effect)->TryGetStringField(TEXT("effect_id"), EffectId) ||
			!Receipt->TryGetStringField(TEXT("payload_digest"), PayloadDigest) ||
			!ReadSafeInteger(*Request, TEXT("lease_epoch"), OriginalLease, 1) ||
			!ValidateEffectCompletion((*CompletionValue)->AsObject(), OperationText,
				EffectId, PayloadDigest, OriginalLease))
		{
			OutJournal.Reset();
			OutFailureReason = TEXT("Ammo journal completion does not match the original FIRE operation.");
			return false;
		}
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::StoreAmmoOperationReceipt(
	const FString& Path, const TSharedPtr<FJsonObject>& Receipt, FString& OutFailureReason)
{
	TSharedPtr<FJsonObject> Journal;
	FString RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!ReadJournal(Path, Journal) || !Journal->TryGetStringField(TEXT("raid_id"), RaidId) ||
		!Journal->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceId) ||
		!Journal->TryGetStringField(TEXT("participant_id"), ParticipantId) ||
		!Journal->TryGetStringField(TEXT("account_id"), AccountId) ||
		!Journal->TryGetStringField(TEXT("character_id"), CharacterId) ||
		!Journal->TryGetObjectField(TEXT("request"), Request) || !Request ||
		!ValidateOperationReceipt(Receipt, *Request, RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId))
	{
		OutFailureReason = TEXT("Ammo receipt does not match the journaled exact operation and authenticated admission.");
		return false;
	}
	const TSharedPtr<FJsonValue>* Existing = Journal->Values.Find(TEXT("receipt"));
	if (Existing && (*Existing)->Type == EJson::Object &&
		!JsonEqualIgnoringReplay(*Existing, MakeShared<FJsonValueObject>(Receipt)))
	{
		OutFailureReason = TEXT("Service returned a conflicting receipt for a previously journaled ammo operation.");
		return false;
	}
	const TSharedPtr<FJsonValue>* ExistingCompletion = Journal->Values.Find(TEXT("effect_completion"));
	if (ExistingCompletion && (*ExistingCompletion)->IsValid() &&
		(*ExistingCompletion)->Type == EJson::Object)
	{
		const FString Status = Receipt->GetStringField(TEXT("status"));
		if (Status != TEXT("COMMITTED") || !Existing || !(*Existing)->IsValid() ||
			(*Existing)->Type != EJson::Object ||
			!JsonEqualIgnoringReplay(*Existing, MakeShared<FJsonValueObject>(Receipt)))
		{
			OutFailureReason = TEXT("Ammo receipt update conflicts with a journaled completion.");
			return false;
		}
	}
	Journal->SetObjectField(TEXT("receipt"), Receipt);
	if (!WriteJournal(Path, Journal))
	{
		OutFailureReason = TEXT("Ammo receipt could not be persisted; recover the same operation before retrying gameplay.");
		return false;
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::StoreAmmoProjectionAcknowledgement(
	const FString& Path, const TSharedPtr<FJsonObject>& AckRequest,
	const TSharedPtr<FJsonObject>& Acknowledgement, FString& OutFailureReason)
{
	TSharedPtr<FJsonObject> Journal;
	FString RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!ReadJournal(Path, Journal) || !Journal->TryGetStringField(TEXT("raid_id"), RaidId) ||
		!Journal->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceId) ||
		!Journal->TryGetStringField(TEXT("participant_id"), ParticipantId) ||
		!Journal->TryGetStringField(TEXT("account_id"), AccountId) ||
		!Journal->TryGetStringField(TEXT("character_id"), CharacterId) ||
		!Journal->TryGetObjectField(TEXT("request"), Request) || !Request)
	{
		OutFailureReason = TEXT("Ammo journal cannot be loaded for projection acknowledgement.");
		return false;
	}
	const TSharedPtr<FJsonValue>* ReceiptValue = Journal->Values.Find(TEXT("receipt"));
	const TSharedPtr<FJsonObject> Receipt = ReceiptValue && ReceiptValue->IsValid() &&
		(*ReceiptValue)->Type == EJson::Object ? (*ReceiptValue)->AsObject() : nullptr;
	FString OperationId, OperationRaid, OperationParticipant, PayloadDigest, AckDigest,
		ReceiptEffectStatus, AckEffectStatus;
	if (!Receipt.IsValid() || !Receipt->TryGetStringField(TEXT("operation_id"), OperationId) ||
		!Receipt->TryGetStringField(TEXT("raid_instance_id"), OperationRaid) ||
		!Receipt->TryGetStringField(TEXT("participant_id"), OperationParticipant) ||
		!Receipt->TryGetStringField(TEXT("payload_digest"), PayloadDigest) ||
		OperationRaid != RaidInstanceId || OperationParticipant != ParticipantId ||
		!ValidateAckRequest(AckRequest, OperationId, RaidInstanceId, ParticipantId) ||
		!ValidateAcknowledgement(Acknowledgement, AckRequest, RaidId, RaidInstanceId,
			ParticipantId, AccountId, CharacterId) ||
		!AckRequest->TryGetStringField(TEXT("payload_digest"), AckDigest) || AckDigest != PayloadDigest ||
		!Receipt->TryGetStringField(TEXT("effect_status"), ReceiptEffectStatus) ||
		!Acknowledgement->TryGetStringField(TEXT("effect_status"), AckEffectStatus) ||
		ReceiptEffectStatus != AckEffectStatus)
	{
		OutFailureReason = TEXT("Projection acknowledgement is malformed or mismatched.");
		return false;
	}
	const TSharedPtr<FJsonValue>* Existing = Journal->Values.Find(TEXT("acknowledgement"));
	if (Existing && (*Existing)->Type == EJson::Object &&
		!JsonEqualIgnoringReplay(*Existing, MakeShared<FJsonValueObject>(Acknowledgement)))
	{
		OutFailureReason = TEXT("Service returned a conflicting projection acknowledgement.");
		return false;
	}
	Journal->SetObjectField(TEXT("acknowledgement"), Acknowledgement);
	if (!WriteJournal(Path, Journal))
	{
		OutFailureReason = TEXT("Projection acknowledgement could not be persisted.");
		return false;
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::StoreAmmoEffectCompletion(
	const FString& Path, const TSharedPtr<FJsonObject>& Completion, FString& OutFailureReason)
{
	TSharedPtr<FJsonObject> Journal;
	FString RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	const TSharedPtr<FJsonValue>* ReceiptValue = nullptr;
	if (!ReadJournal(Path, Journal) || !Journal->TryGetStringField(TEXT("raid_id"), RaidId) ||
		!Journal->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceId) ||
		!Journal->TryGetStringField(TEXT("participant_id"), ParticipantId) ||
		!Journal->TryGetStringField(TEXT("account_id"), AccountId) ||
		!Journal->TryGetStringField(TEXT("character_id"), CharacterId) ||
		!Journal->TryGetObjectField(TEXT("request"), Request) || !Request ||
		!(ReceiptValue = Journal->Values.Find(TEXT("receipt"))) || !ReceiptValue ||
		!ReceiptValue->IsValid() || (*ReceiptValue)->Type != EJson::Object)
	{
		OutFailureReason = TEXT("A shot completion cannot be stored without the original authenticated ammo receipt.");
		return false;
	}
	FString OperationId, Kind, PayloadDigest, EffectId, ReceiptEffectStatus;
	const TSharedPtr<FJsonObject> Receipt = (*ReceiptValue)->AsObject();
	const TSharedPtr<FJsonValue>* ExistingCompletion = Journal->Values.Find(TEXT("effect_completion"));
	if (ExistingCompletion && (*ExistingCompletion)->IsValid() &&
		(*ExistingCompletion)->Type == EJson::Object &&
		!JsonEqualIgnoringReplay(*ExistingCompletion, MakeShared<FJsonValueObject>(Completion)))
	{
		OutFailureReason = TEXT("Service returned a conflicting shot completion for the operation.");
		return false;
	}
	const TSharedPtr<FJsonObject>* Effect = nullptr;
	int64 OriginalLease = 0;
	if (!(*Request)->TryGetStringField(TEXT("operation_id"), OperationId) ||
		!(*Request)->TryGetStringField(TEXT("kind"), Kind) || Kind != TEXT("FIRE") ||
		!(*Request)->TryGetObjectField(TEXT("effect"), Effect) || !Effect || !Effect->IsValid() ||
		!(*Effect)->TryGetStringField(TEXT("effect_id"), EffectId) ||
		!Receipt->TryGetStringField(TEXT("payload_digest"), PayloadDigest) ||
		!Receipt->TryGetStringField(TEXT("effect_status"), ReceiptEffectStatus) ||
		ReceiptEffectStatus != TEXT("PENDING") ||
		!ReadSafeInteger(*Request, TEXT("lease_epoch"), OriginalLease, 1) ||
		!ValidateEffectCompletion(Completion, OperationId, EffectId, PayloadDigest, OriginalLease))
	{
		OutFailureReason = TEXT("Shot completion is not an authoritative completion for the journaled FIRE operation.");
		return false;
	}
	Journal->SetObjectField(TEXT("effect_completion"), Completion);
	if (!WriteJournal(Path, Journal))
	{
		OutFailureReason = TEXT("Shot completion could not be persisted for recovery.");
		return false;
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::StoreAmmoOperationEnvelope(
	const FString& Path, const TSharedPtr<FJsonObject>& Recovery, FString& OutFailureReason)
{
	TSharedPtr<FJsonObject> Journal;
	TSharedPtr<FJsonObject> AckRequest;
	FString RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId, OperationId;
	const TSharedPtr<FJsonObject>* Request = nullptr;
	if (!ReadJournal(Path, Journal) || !Journal->TryGetStringField(TEXT("raid_id"), RaidId) ||
		!Journal->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceId) ||
		!Journal->TryGetStringField(TEXT("participant_id"), ParticipantId) ||
		!Journal->TryGetStringField(TEXT("account_id"), AccountId) ||
		!Journal->TryGetStringField(TEXT("character_id"), CharacterId) ||
		!Journal->TryGetObjectField(TEXT("request"), Request) || !Request ||
		!(*Request)->TryGetStringField(TEXT("operation_id"), OperationId) ||
		!HasExactNullOrObject(Journal, TEXT("ack_request"), AckRequest) ||
		!ValidateRecovery(Recovery, RaidId, RaidInstanceId, ParticipantId, AccountId,
			CharacterId, OperationId, *Request, AckRequest))
	{
		OutFailureReason = TEXT("Service ammo-operation recovery is malformed or conflicts with the exact native journal.");
		return false;
	}
	FString State;
	Recovery->TryGetStringField(TEXT("state"), State);
	if (State == TEXT("UNKNOWN"))
	{
		OutFailureReason = TEXT("Service has no durable record for the journaled operation; preserve its ID and recover before gameplay.");
		return false;
	}
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	TSharedPtr<FJsonObject> Ack, Completion;
	if (!Recovery->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt ||
		!HasExactNullOrObject(Recovery, TEXT("acknowledgement"), Ack) ||
		!HasExactNullOrObject(Recovery, TEXT("effect_completion"), Completion)) return false;
	const auto IsConflictingStoredObject = [&Journal](const TCHAR* Field,
		const TSharedPtr<FJsonObject>& Current) -> bool
	{
		const TSharedPtr<FJsonValue>* Previous = Journal->Values.Find(Field);
		return !Previous || !Previous->IsValid() ||
			((*Previous)->Type == EJson::Object &&
				(!Current.IsValid() || 				!JsonEqualIgnoringReplay(*Previous, MakeShared<FJsonValueObject>(Current))));
	};
	if (IsConflictingStoredObject(TEXT("acknowledgement"), Ack) ||
		IsConflictingStoredObject(TEXT("effect_completion"), Completion))
	{
		OutFailureReason = TEXT("Service recovery conflicts with a completion or acknowledgement already journaled.");
		return false;
	}
	const TSharedPtr<FJsonValue>* PreviousReceipt = Journal->Values.Find(TEXT("receipt"));
	if (PreviousReceipt && PreviousReceipt->IsValid() && (*PreviousReceipt)->Type == EJson::Object &&
		!JsonEqualIgnoringReplay(*PreviousReceipt, MakeShared<FJsonValueObject>(*Receipt)))
	{
		OutFailureReason = TEXT("Service operation recovery returned a conflicting original receipt.");
		return false;
	}
	Journal->SetObjectField(TEXT("receipt"), *Receipt);
	if (Ack.IsValid()) Journal->SetObjectField(TEXT("acknowledgement"), Ack);
	else Journal->SetField(TEXT("acknowledgement"), MakeShared<FJsonValueNull>());
	if (Completion.IsValid()) Journal->SetObjectField(TEXT("effect_completion"), Completion);
	else Journal->SetField(TEXT("effect_completion"), MakeShared<FJsonValueNull>());
	if (!WriteJournal(Path, Journal))
	{
		OutFailureReason = TEXT("Recovered ammo operation could not be persisted locally.");
		return false;
	}
	OutFailureReason.Reset();
	return true;
}

bool UProximaGameApiSubsystem::SubmitAmmoOperation(
	const FString& RaidId,
	const FProximaParticipantId& ParticipantId,
	const FString& ExpectedAccountId,
	const FString& ExpectedCharacterId,
	const TSharedPtr<FJsonObject>& Request,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	FString RaidInstanceText, OperationText, JournalPath;
	if (!IsLocalListenServerMode() || !IsValidServiceId(RaidId) || !ParticipantId.IsValid() ||
		!IsValidServiceId(ExpectedAccountId) || !IsValidServiceId(ExpectedCharacterId) ||
		!Request.IsValid() || !Request->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceText))
	{
		OutFailureReason = TEXT("Ammo operations require a valid local server, admission, and exact request.");
		return false;
	}
	FGuid RaidInstanceId;
	if (!FGuid::ParseExact(RaidInstanceText, EGuidFormats::DigitsLower, RaidInstanceId) ||
		!RaidInstanceId.IsValid() || !Request->TryGetStringField(TEXT("operation_id"), OperationText) ||
		!IsCanonicalGuid(OperationText) ||
		!PrepareAmmoOperationJournal(RaidId, RaidInstanceId, ParticipantId, ExpectedAccountId,
			ExpectedCharacterId, Request, JournalPath, OutFailureReason)) return false;

	const FString Path = FString::Printf(TEXT("/v1/raids/%s/participants/%s/ammo-operations"),
		*RaidId, *ParticipantId.Value);
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("POST"), Path, Request, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[WeakThis, JournalPath, RaidId, RaidInstanceText, ParticipantId, ExpectedAccountId,
				ExpectedCharacterId, Request, Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Response.bSucceeded)
				{
					bool bStored = false;
					if (ValidateOperationReceipt(Response.Body, Request, RaidId, RaidInstanceText,
						ParticipantId.Value, ExpectedAccountId, ExpectedCharacterId) && WeakThis.IsValid())
					{
						FString Failure;
						bStored = WeakThis->StoreAmmoOperationReceipt(JournalPath, Response.Body, Failure);
						if (!bStored) Validated = InvalidAmmoResponse(Failure, Response.HttpStatus);
					}
					else Validated = InvalidAmmoResponse(
						TEXT("Ammo operation receipt did not match the exact server-authenticated request."),
						Response.HttpStatus);
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::AcknowledgeAmmoProjection(
	const FString& RaidId,
	const FProximaParticipantId& ParticipantId,
	const FString& ExpectedAccountId,
	const FString& ExpectedCharacterId,
	const TSharedPtr<FJsonObject>& Request,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	FString RaidInstanceText, OperationText, JournalPath;
	FGuid RaidInstanceId, OperationId;
	TSharedPtr<FJsonObject> Journal;
	if (!IsLocalListenServerMode() || !IsValidServiceId(RaidId) || !ParticipantId.IsValid() ||
		!IsValidServiceId(ExpectedAccountId) || !IsValidServiceId(ExpectedCharacterId) ||
		!Request.IsValid() || !Request->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceText) ||
		!Request->TryGetStringField(TEXT("operation_id"), OperationText) ||
		!FGuid::ParseExact(RaidInstanceText, EGuidFormats::DigitsLower, RaidInstanceId) ||
		!FGuid::ParseExact(OperationText, EGuidFormats::DigitsLower, OperationId) ||
		!LoadAmmoOperationJournal(RaidId, RaidInstanceId, ParticipantId, ExpectedAccountId,
			ExpectedCharacterId, OperationId, Journal, JournalPath, OutFailureReason) ||
		!ValidateAckRequest(Request, OperationText, RaidInstanceText, ParticipantId.Value))
	{
		if (OutFailureReason.IsEmpty())
			OutFailureReason = TEXT("Ammo projection ACK requires an existing journaled operation and exact admission identity.");
		return false;
	}
	const TSharedPtr<FJsonValue>* ReceiptValue = Journal->Values.Find(TEXT("receipt"));
	const TSharedPtr<FJsonObject> Receipt = ReceiptValue && ReceiptValue->IsValid() &&
		(*ReceiptValue)->Type == EJson::Object ? (*ReceiptValue)->AsObject() : nullptr;
	FString ReceiptOperation, PayloadDigest;
	if (!Receipt.IsValid() || !Receipt->TryGetStringField(TEXT("operation_id"), ReceiptOperation) ||
		ReceiptOperation != OperationText || !Receipt->TryGetStringField(TEXT("payload_digest"), PayloadDigest))
	{
		OutFailureReason = TEXT("Cannot acknowledge a service operation without its strict persisted receipt.");
		return false;
	}
	FString RequestDigest;
	Request->TryGetStringField(TEXT("payload_digest"), RequestDigest);
	if (RequestDigest != PayloadDigest)
	{
		OutFailureReason = TEXT("Projection ACK digest does not match the persisted service receipt.");
		return false;
	}
	const TSharedPtr<FJsonValue>* PreviousAckRequest = Journal->Values.Find(TEXT("ack_request"));
	if (!PreviousAckRequest || !PreviousAckRequest->IsValid() ||
		((*PreviousAckRequest)->Type == EJson::Object &&
			!JsonEqual(*PreviousAckRequest, MakeShared<FJsonValueObject>(Request))) ||
		((*PreviousAckRequest)->Type != EJson::Null && (*PreviousAckRequest)->Type != EJson::Object))
	{
		OutFailureReason = TEXT("A different projection ACK request is already journaled for this operation.");
		return false;
	}
	Journal->SetObjectField(TEXT("ack_request"), Request);
	if (!WriteJournal(JournalPath, Journal))
	{
		OutFailureReason = TEXT("Projection ACK request could not be persisted before dispatch.");
		return false;
	}
	const FString Path = FString::Printf(
		TEXT("/v1/raids/%s/participants/%s/ammo-operations/%s/projection-ack"),
		*RaidId, *ParticipantId.Value, *OperationText);
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("POST"), Path, Request, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[WeakThis, JournalPath, RaidId, RaidInstanceText, ParticipantId, ExpectedAccountId,
				ExpectedCharacterId, Request, Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Response.bSucceeded)
				{
					FString Failure;
					if (!ValidateAcknowledgement(Response.Body, Request, RaidId, RaidInstanceText,
						ParticipantId.Value, ExpectedAccountId, ExpectedCharacterId))
						Validated = InvalidAmmoResponse(TEXT("Ammo projection ACK receipt did not match the exact request."),
							Response.HttpStatus);
					else if (!WeakThis.IsValid() ||
						!WeakThis->StoreAmmoProjectionAcknowledgement(JournalPath, Request, Response.Body, Failure))
						Validated = InvalidAmmoResponse(Failure.IsEmpty()
							? TEXT("Ammo projection ACK could not be journaled.") : Failure, Response.HttpStatus);
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::RecoverAmmoOperation(
	const FString& RaidId,
	const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId,
	const FString& ExpectedAccountId,
	const FString& ExpectedCharacterId,
	const FGuid& OperationId,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsLocalListenServerMode())
	{
		OutFailureReason = TEXT("Ammo operation recovery is available only to the configured local authoritative server.");
		return false;
	}
	TSharedPtr<FJsonObject> Journal;
	FString JournalPath;
	if (!LoadAmmoOperationJournal(RaidId, RaidInstanceId, ParticipantId, ExpectedAccountId,
		ExpectedCharacterId, OperationId, Journal, JournalPath, OutFailureReason)) return false;
	const FString InstanceText = RaidInstanceId.ToString(EGuidFormats::DigitsLower);
	const FString OperationText = OperationId.ToString(EGuidFormats::DigitsLower);
	const FString Path = FString::Printf(
		TEXT("/v1/raids/%s/participants/%s/ammo-operations/%s?raid_instance_id=%s"),
		*RaidId, *ParticipantId.Value, *OperationText, *InstanceText);
	const TSharedPtr<FJsonObject>* JournalRequestField = nullptr;
	if (!Journal->TryGetObjectField(TEXT("request"), JournalRequestField) ||
		!JournalRequestField || !JournalRequestField->IsValid())
	{
		OutFailureReason = TEXT("Ammo operation journal lost its exact request.");
		return false;
	}
	TSharedPtr<FJsonObject> JournalRequest = *JournalRequestField;
	TSharedPtr<FJsonObject> JournalAckRequest;
	if (!HasExactNullOrObject(Journal, TEXT("ack_request"), JournalAckRequest))
	{
		OutFailureReason = TEXT("Ammo operation journal has a malformed projection request.");
		return false;
	}
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("GET"), Path, nullptr, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[WeakThis, JournalPath, RaidId, InstanceText, ParticipantId, ExpectedAccountId,
				ExpectedCharacterId, OperationText, JournalRequest, JournalAckRequest,
				Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Response.bSucceeded)
				{
					FString Failure;
					if (!ValidateRecovery(Response.Body, RaidId, InstanceText, ParticipantId.Value,
						ExpectedAccountId, ExpectedCharacterId, OperationText, JournalRequest, JournalAckRequest))
						Validated = InvalidAmmoResponse(
							TEXT("Ammo operation recovery does not match the server response contract or local journal."),
							Response.HttpStatus);
					else if (Response.Body->HasField(TEXT("state")) &&
						Response.Body->GetStringField(TEXT("state")) == TEXT("UNKNOWN"))
					{
						Validated = FProximaGameApiResponse();
						Validated.Body = Response.Body;
						Validated.CorrelationId = Response.CorrelationId;
						Validated.HttpStatus = Response.HttpStatus;
						Validated.ErrorCode = FName(TEXT("AMMO_OPERATION_UNKNOWN"));
						Validated.ErrorMessage = TEXT("Service has no durable record for this native operation ID.");
						Validated.bRetryable = true;
					}
					else if (!WeakThis.IsValid() ||
						!WeakThis->StoreAmmoOperationEnvelope(JournalPath, Response.Body, Failure))
						Validated = InvalidAmmoResponse(Failure.IsEmpty()
							? TEXT("Recovered ammo operation could not be persisted.") : Failure, Response.HttpStatus);
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::CompleteAmmoShotEffect(
	const FString& RaidId,
	const FProximaParticipantId& ParticipantId,
	const FString& ExpectedAccountId,
	const FString& ExpectedCharacterId,
	const TSharedPtr<FJsonObject>& Request,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	FString RaidInstanceText, OperationText, EffectId, PayloadDigest, RequestParticipant, RequestOperation,
		RequestEffect, RequestDigest;
	FGuid RaidInstanceId, OperationId;
	TSharedPtr<FJsonObject> Journal;
	FString JournalPath;
	if (!IsLocalListenServerMode() || !IsValidServiceId(RaidId) || !ParticipantId.IsValid() ||
		!IsValidServiceId(ExpectedAccountId) || !IsValidServiceId(ExpectedCharacterId) ||
		!Request.IsValid() || !Request->TryGetStringField(TEXT("raid_instance_id"), RaidInstanceText) ||
		!Request->TryGetStringField(TEXT("operation_id"), OperationText) ||
		!Request->TryGetStringField(TEXT("effect_id"), EffectId) ||
		!Request->TryGetStringField(TEXT("participant_id"), RequestParticipant) ||
		!Request->TryGetStringField(TEXT("payload_digest"), PayloadDigest) ||
		!FGuid::ParseExact(RaidInstanceText, EGuidFormats::DigitsLower, RaidInstanceId) ||
		!FGuid::ParseExact(OperationText, EGuidFormats::DigitsLower, OperationId) ||
		!LoadAmmoOperationJournal(RaidId, RaidInstanceId, ParticipantId, ExpectedAccountId,
			ExpectedCharacterId, OperationId, Journal, JournalPath, OutFailureReason))
	{
		if (OutFailureReason.IsEmpty())
			OutFailureReason = TEXT("Shot effect completion requires an existing exact server ammo operation.");
		return false;
	}
	const TSharedPtr<FJsonObject>* RequestValue = Journal->Values.Find(TEXT("request"));
	const TSharedPtr<FJsonValue>* ReceiptValue = Journal->Values.Find(TEXT("receipt"));
	const TSharedPtr<FJsonObject> StoredRequest = RequestValue && RequestValue->IsValid() &&
		(*RequestValue)->Type == EJson::Object ? (*RequestValue)->AsObject() : nullptr;
	const TSharedPtr<FJsonObject> Receipt = ReceiptValue && ReceiptValue->IsValid() &&
		(*ReceiptValue)->Type == EJson::Object ? (*ReceiptValue)->AsObject() : nullptr;
	FString Kind, StoredDigest, StoredEffectId, ReceiptEffectStatus;
	const TSharedPtr<FJsonObject>* Effect = nullptr;
	int64 OriginalLease = 0;
	if (!StoredRequest.IsValid() || !Receipt.IsValid() ||
		!StoredRequest->TryGetStringField(TEXT("kind"), Kind) || Kind != TEXT("FIRE") ||
		!StoredRequest->TryGetObjectField(TEXT("effect"), Effect) || !Effect || !Effect->IsValid() ||
		!(*Effect)->TryGetStringField(TEXT("effect_id"), StoredEffectId) || StoredEffectId != EffectId ||
		!Receipt->TryGetStringField(TEXT("payload_digest"), StoredDigest) || StoredDigest != PayloadDigest ||
		!Receipt->TryGetStringField(TEXT("effect_status"), ReceiptEffectStatus) ||
		ReceiptEffectStatus != TEXT("PENDING") ||
		!ReadSafeInteger(StoredRequest, TEXT("lease_epoch"), OriginalLease, 1))
	{
		OutFailureReason = TEXT("Effect completion must reference the journaled committed FIRE request and payload digest.");
		return false;
	}
	const TArray<FString> Keys = { TEXT("schema_version"), TEXT("operation_id"), TEXT("effect_id"),
		TEXT("raid_instance_id"), TEXT("participant_id"), TEXT("lease_epoch"), TEXT("payload_digest") };
	double Version = 0.0;
	int64 Lease = 0;
	if (!HasExactKeys(Request, Keys) || !Request->HasTypedField<EJson::Number>(TEXT("schema_version")) ||
		!Request->TryGetNumberField(TEXT("schema_version"), Version) || Version != 1.0 ||
		!ReadSafeInteger(Request, TEXT("lease_epoch"), Lease, 1) || Lease < OriginalLease ||
		!IsCanonicalGuid(EffectId) || !IsLowerHexDigest(PayloadDigest) ||
		!ReadExactString(Request, TEXT("operation_id"), RequestOperation, true) ||
		RequestOperation != OperationText ||
		!ReadExactString(Request, TEXT("effect_id"), RequestEffect, true) || RequestEffect != EffectId ||
		!ReadExactString(Request, TEXT("raid_instance_id"), RequestDigest, true) ||
		RequestDigest != RaidInstanceText ||
		!ReadExactString(Request, TEXT("participant_id"), RequestParticipant) ||
		RequestParticipant != ParticipantId.Value ||
		!ReadExactString(Request, TEXT("payload_digest"), RequestDigest, false, true) ||
		RequestDigest != PayloadDigest)
	{
		OutFailureReason = TEXT("Effect completion request must use the exact confirmed v1 service schema.");
		return false;
	}
	const FString Path = FString::Printf(
		TEXT("/v1/raids/%s/participants/%s/ammo-operations/%s/effect-completion"),
		*RaidId, *ParticipantId.Value, *OperationText);
	TWeakObjectPtr<UProximaGameApiSubsystem> WeakThis(this);
	return QueueRequest(TEXT("POST"), Path, Request, ECredentialScope::Server,
		FProximaGameApiCompletion::CreateLambda(
			[WeakThis, JournalPath, OperationText, EffectId, PayloadDigest, OriginalLease,
				Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response)
			{
				FProximaGameApiResponse Validated = Response;
				if (Response.bSucceeded)
				{
					FString Failure;
					if (!ValidateEffectCompletion(Response.Body, OperationText, EffectId, PayloadDigest, OriginalLease))
						Validated = InvalidAmmoResponse(
							TEXT("Shot completion response is malformed or does not bind to the original ammo effect."),
							Response.HttpStatus);
					else if (!WeakThis.IsValid() ||
						!WeakThis->StoreAmmoEffectCompletion(JournalPath, Response.Body, Failure))
						Validated = InvalidAmmoResponse(Failure.IsEmpty()
							? TEXT("Shot effect completion could not be persisted.") : Failure, Response.HttpStatus);
				}
				Completion.ExecuteIfBound(Validated);
			}), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetAmmoOutboxOperationIds(
	const FString& RaidId,
	const FGuid& RaidInstanceId,
	const FProximaParticipantId& ParticipantId,
	TArray<FGuid>& OutOperationIds,
	FString& OutFailureReason) const
{
	OutOperationIds.Reset();
	OutFailureReason = TEXT("Ammo operation journal directory is not available.");
	if (!IsLocalListenServerMode() || !IsValidServiceId(RaidId) || !RaidInstanceId.IsValid() ||
		!ParticipantId.IsValid()) return false;
	const FString Directory = FPaths::Combine(GetLocalStateDirectory(), AmmoJournalDirectory);
	if (!IFileManager::Get().DirectoryExists(*Directory))
	{
		OutFailureReason.Reset();
		return true;
	}
	struct FAmmoJournalVisitor final : IPlatformFile::FDirectoryVisitor
	{
		TArray<FString> Paths;
		bool Visit(const TCHAR* FilenameOrDirectory, const bool bIsDirectory) override
		{
			if (!bIsDirectory && FString(FilenameOrDirectory).EndsWith(TEXT(".json"), ESearchCase::CaseSensitive))
				Paths.Add(FilenameOrDirectory);
			return true;
		}
	} Visitor;
	if (!FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*Directory, Visitor)) return false;

	for (const FString& Path : Visitor.Paths)
	{
		TSharedPtr<FJsonObject> Journal;
		if (IFileManager::Get().FileExists(*(Path + TEXT(".pending"))) || !ReadJournal(Path, Journal) ||
			!HasExactKeys(Journal, { TEXT("schema_version"), TEXT("raid_id"), TEXT("raid_instance_id"),
				TEXT("participant_id"), TEXT("account_id"), TEXT("character_id"), TEXT("request"), TEXT("ack_request"),
				TEXT("receipt"), TEXT("acknowledgement"), TEXT("effect_completion") }))
		{
			OutFailureReason = TEXT("Ammo recovery found an incomplete or corrupt operation journal.");
			OutOperationIds.Reset();
			return false;
		}
		FString SavedRaid, SavedInstance, SavedParticipant, OperationText;
		const TSharedPtr<FJsonObject>* Request = nullptr;
		if (!Journal->TryGetStringField(TEXT("raid_id"), SavedRaid) ||
			!Journal->TryGetStringField(TEXT("raid_instance_id"), SavedInstance) ||
			!Journal->TryGetStringField(TEXT("participant_id"), SavedParticipant) ||
			!Journal->TryGetObjectField(TEXT("request"), Request) || !Request ||
			!(*Request)->TryGetStringField(TEXT("operation_id"), OperationText) ||
			!IsCanonicalGuid(OperationText) ||
			!ValidateOperationRequest(*Request, SavedInstance, SavedParticipant, OperationText))
		{
			OutFailureReason = TEXT("Ammo recovery found a malformed journaled operation.");
			OutOperationIds.Reset();
			return false;
		}
		if (SavedRaid == RaidId && SavedInstance == RaidInstanceId.ToString(EGuidFormats::DigitsLower) &&
			SavedParticipant == ParticipantId.Value)
		{
			FGuid Parsed;
			if (!FGuid::ParseExact(OperationText, EGuidFormats::DigitsLower, Parsed) || !Parsed.IsValid())
			{
				OutOperationIds.Reset();
				return false;
			}
			OutOperationIds.Add(Parsed);
		}
	}
	OutOperationIds.Sort([](const FGuid& A, const FGuid& B)
	{
		return A.ToString(EGuidFormats::DigitsLower) < B.ToString(EGuidFormats::DigitsLower);
	});
	OutFailureReason.Reset();
	return true;
}
