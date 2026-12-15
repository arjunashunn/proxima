#include "ProximaWeaponAmmoAuthority.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	constexpr int64 MaxSafeJsonInteger = 9007199254740991LL;
	constexpr int32 MaxSnapshotEntries = 128;

	bool HasExactKeys(const TSharedPtr<FJsonObject>& Object, const TArray<FString>& Keys)
	{
		if (!Object.IsValid() || Object->Values.Num() != Keys.Num())
		{
			return false;
		}
		for (const FString& Key : Keys)
		{
			if (!Object->HasField(Key))
			{
				return false;
			}
		}
		return true;
	}

	bool IsServiceId(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 128)
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) ||
				(Character >= TEXT('A') && Character <= TEXT('Z')) ||
				(Character >= TEXT('0') && Character <= TEXT('9')) ||
				Character == TEXT('_') || Character == TEXT('.') ||
				Character == TEXT(':') || Character == TEXT('-')))
			{
				return false;
			}
		}
		return true;
	}

	bool IsCanonicalGuid(const FString& Value)
	{
		FGuid Parsed;
		return FGuid::ParseExact(Value, EGuidFormats::DigitsLower, Parsed) &&
			Parsed.IsValid() && Parsed.ToString(EGuidFormats::DigitsLower) == Value;
	}

	bool IsLowerHexDigest(const FString& Value)
	{
		if (Value.Len() != 64)
		{
			return false;
		}
		for (const TCHAR Character : Value)
		{
			if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
				(Character >= TEXT('a') && Character <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}

	bool HasValidSnapshotIdentity(const ProximaWeaponAmmoAuthority::FSnapshot& Snapshot)
	{
		return IsServiceId(Snapshot.RaidId) && IsCanonicalGuid(Snapshot.RaidInstanceId) &&
			IsServiceId(Snapshot.ParticipantId) && IsServiceId(Snapshot.AccountId) &&
			IsServiceId(Snapshot.CharacterId) && Snapshot.LeaseEpoch >= 1 &&
			Snapshot.LeaseEpoch <= MaxSafeJsonInteger && Snapshot.CustodyRevision >= 0 &&
			Snapshot.CustodyRevision <= MaxSafeJsonInteger && IsLowerHexDigest(Snapshot.Digest);
	}

	bool ReadSafeInteger(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int64& OutValue)
	{
		double Number = 0.0;
		if (!Object.IsValid() || !Object->TryGetNumberField(Field, Number) ||
			!FMath::IsFinite(Number) || Number < 0.0 || Number > static_cast<double>(MaxSafeJsonInteger) ||
			FMath::FloorToDouble(Number) != Number)
		{
			return false;
		}
		OutValue = static_cast<int64>(Number);
		return true;
	}

	bool ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FString& OutValue)
	{
		return Object.IsValid() && Object->TryGetStringField(Field, OutValue) && IsServiceId(OutValue);
	}

	bool ParseIdArray(
		const TArray<TSharedPtr<FJsonValue>>& Values,
		TArray<FString>& OutIds)
	{
		if (Values.Num() > MaxSnapshotEntries)
		{
			return false;
		}
		TSet<FString> Seen;
		OutIds.Reset();
		for (const TSharedPtr<FJsonValue>& Value : Values)
		{
			FString Id;
			if (!Value.IsValid() || !Value->TryGetString(Id) || !IsCanonicalGuid(Id) || Seen.Contains(Id))
			{
				return false;
			}
			Seen.Add(Id);
			OutIds.Add(MoveTemp(Id));
		}
		return true;
	}

	bool ParseSnapshotPayload(
		const TSharedPtr<FJsonObject>& Payload,
		const FString& Digest,
		const FString& ExpectedRaidId,
		const FString& ExpectedRaidInstanceId,
		const FString& ExpectedParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const FString& ExpectedWeaponInstanceId,
		const FString& ExpectedWeaponDefinitionId,
		const FString& ExpectedAmmoDefinitionId,
		int32 ExpectedCapacity,
		ProximaWeaponAmmoAuthority::FSnapshot& OutSnapshot)
	{
		using namespace ProximaWeaponAmmoAuthority;
		const TArray<FString> SnapshotKeys = {
			TEXT("raid_id"), TEXT("raid_instance_id"), TEXT("participant_id"), TEXT("account_id"),
			TEXT("character_id"), TEXT("lease_epoch"), TEXT("custody_revision"), TEXT("items"),
			TEXT("magazines"), TEXT("pending_effects"), TEXT("pending_loot_operations"),
			TEXT("pending_ammo_projections")
		};
		FString RaidId, RaidInstanceId, ParticipantId, AccountId, CharacterId;
		int64 LeaseEpoch = 0, CustodyRevision = 0;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Magazines = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* PendingEffects = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* PendingLoot = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* PendingProjections = nullptr;
		if (!HasExactKeys(Payload, SnapshotKeys) || !IsLowerHexDigest(Digest) ||
			!ReadString(Payload, TEXT("raid_id"), RaidId) ||
			!ReadString(Payload, TEXT("raid_instance_id"), RaidInstanceId) || !IsCanonicalGuid(RaidInstanceId) ||
			!ReadString(Payload, TEXT("participant_id"), ParticipantId) ||
			!ReadString(Payload, TEXT("account_id"), AccountId) ||
			!ReadString(Payload, TEXT("character_id"), CharacterId) ||
			!ReadSafeInteger(Payload, TEXT("lease_epoch"), LeaseEpoch) || LeaseEpoch < 1 ||
			!ReadSafeInteger(Payload, TEXT("custody_revision"), CustodyRevision) ||
			!Payload->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() > MaxSnapshotEntries ||
			!Payload->TryGetArrayField(TEXT("magazines"), Magazines) || !Magazines || Magazines->Num() > MaxSnapshotEntries ||
			!Payload->TryGetArrayField(TEXT("pending_effects"), PendingEffects) || !PendingEffects ||
			PendingEffects->Num() > MaxSnapshotEntries ||
			!Payload->TryGetArrayField(TEXT("pending_loot_operations"), PendingLoot) || !PendingLoot ||
			!Payload->TryGetArrayField(TEXT("pending_ammo_projections"), PendingProjections) || !PendingProjections ||
			RaidId != ExpectedRaidId || RaidInstanceId != ExpectedRaidInstanceId ||
			ParticipantId != ExpectedParticipantId || AccountId != ExpectedAccountId ||
			CharacterId != ExpectedCharacterId || !IsCanonicalGuid(ExpectedWeaponInstanceId) ||
			!IsServiceId(ExpectedWeaponDefinitionId) || !IsServiceId(ExpectedAmmoDefinitionId) ||
			ExpectedCapacity <= 0)
		{
			return false;
		}

		FSnapshot Parsed;
		Parsed.RaidId = MoveTemp(RaidId);
		Parsed.RaidInstanceId = MoveTemp(RaidInstanceId);
		Parsed.ParticipantId = MoveTemp(ParticipantId);
		Parsed.AccountId = MoveTemp(AccountId);
		Parsed.CharacterId = MoveTemp(CharacterId);
		Parsed.LeaseEpoch = LeaseEpoch;
		Parsed.CustodyRevision = CustodyRevision;
		Parsed.Digest = Digest;

		TSet<FString> SeenItems;
		for (const TSharedPtr<FJsonValue>& ItemValue : *Items)
		{
			const TSharedPtr<FJsonObject> Item = ItemValue.IsValid() && ItemValue->Type == EJson::Object
				? ItemValue->AsObject() : nullptr;
			const TArray<FString> ItemKeys = {
				TEXT("instance_id"), TEXT("definition_id"), TEXT("quantity"),
				TEXT("raid_instance_id"), TEXT("provenance")
			};
			FString InstanceId, DefinitionId, ItemRaidInstanceId;
			int64 Quantity = 0;
			const TSharedPtr<FJsonObject>* Provenance = nullptr;
			if (!HasExactKeys(Item, ItemKeys) ||
				!ReadString(Item, TEXT("instance_id"), InstanceId) || !IsCanonicalGuid(InstanceId) ||
				!ReadString(Item, TEXT("definition_id"), DefinitionId) ||
				!ReadSafeInteger(Item, TEXT("quantity"), Quantity) || Quantity < 1 ||
				!ReadString(Item, TEXT("raid_instance_id"), ItemRaidInstanceId) ||
				!IsCanonicalGuid(ItemRaidInstanceId) ||
				!Item->TryGetObjectField(TEXT("provenance"), Provenance) ||
				!Provenance || !Provenance->IsValid() || SeenItems.Contains(InstanceId))
			{
				return false;
			}
			SeenItems.Add(InstanceId);
			Parsed.Items.Add({ MoveTemp(InstanceId), MoveTemp(DefinitionId), Quantity });
		}
		Parsed.Items.Sort([](const FAmmoItem& Left, const FAmmoItem& Right)
		{
			return Left.InstanceId < Right.InstanceId;
		});

		TSet<FString> SeenMagazines;
		for (const TSharedPtr<FJsonValue>& MagazineValue : *Magazines)
		{
			const TSharedPtr<FJsonObject> Magazine = MagazineValue.IsValid() && MagazineValue->Type == EJson::Object
				? MagazineValue->AsObject() : nullptr;
			const TArray<FString> MagazineKeys = {
				TEXT("weapon_instance_id"), TEXT("ammo_definition_id"), TEXT("capacity"),
				TEXT("loaded_rounds"), TEXT("revision")
			};
			FString WeaponId, AmmoDefinitionId;
			int64 Capacity = 0, LoadedRounds = 0, Revision = 0;
			if (!HasExactKeys(Magazine, MagazineKeys) ||
				!ReadString(Magazine, TEXT("weapon_instance_id"), WeaponId) || !IsCanonicalGuid(WeaponId) ||
				!ReadString(Magazine, TEXT("ammo_definition_id"), AmmoDefinitionId) ||
				!ReadSafeInteger(Magazine, TEXT("capacity"), Capacity) || Capacity < 1 || Capacity > MAX_int32 ||
				!ReadSafeInteger(Magazine, TEXT("loaded_rounds"), LoadedRounds) || LoadedRounds > Capacity ||
				!ReadSafeInteger(Magazine, TEXT("revision"), Revision) || Revision < 1 ||
				SeenMagazines.Contains(WeaponId))
			{
				return false;
			}
			const FAmmoItem* WeaponItem = Parsed.FindItem(WeaponId);
			if (!WeaponItem || WeaponItem->Quantity != 1)
			{
				return false;
			}
			SeenMagazines.Add(WeaponId);
			Parsed.Magazines.Add({ MoveTemp(WeaponId), MoveTemp(AmmoDefinitionId),
				static_cast<int32>(Capacity), static_cast<int32>(LoadedRounds), Revision });
		}

		TSet<FString> SeenEffectOperations;
		TSet<FString> SeenEffectIds;
		for (const TSharedPtr<FJsonValue>& EffectValue : *PendingEffects)
		{
			const TSharedPtr<FJsonObject> Effect = EffectValue.IsValid() && EffectValue->Type == EJson::Object
				? EffectValue->AsObject() : nullptr;
			const TArray<FString> EffectKeys = { TEXT("operation_id"), TEXT("effect_id") };
			FString OperationId, EffectId;
			if (!HasExactKeys(Effect, EffectKeys) ||
				!ReadString(Effect, TEXT("operation_id"), OperationId) || !IsCanonicalGuid(OperationId) ||
				!ReadString(Effect, TEXT("effect_id"), EffectId) || !IsCanonicalGuid(EffectId) ||
				SeenEffectOperations.Contains(OperationId) || SeenEffectIds.Contains(EffectId))
			{
				return false;
			}
			SeenEffectOperations.Add(OperationId);
			SeenEffectIds.Add(EffectId);
			Parsed.PendingEffectOperationIds.Add(MoveTemp(OperationId));
		}
		if (!ParseIdArray(*PendingLoot, Parsed.PendingLootOperationIds) ||
			!ParseIdArray(*PendingProjections, Parsed.PendingProjectionOperationIds))
		{
			return false;
		}

		const FAmmoItem* ExpectedWeapon = Parsed.FindItem(ExpectedWeaponInstanceId);
		const FMagazine* ExpectedMagazine = Parsed.FindMagazine(ExpectedWeaponInstanceId);
		if (!ExpectedWeapon || ExpectedWeapon->DefinitionId != ExpectedWeaponDefinitionId ||
			ExpectedWeapon->Quantity != 1 || !ExpectedMagazine ||
			ExpectedMagazine->AmmoDefinitionId != ExpectedAmmoDefinitionId ||
			ExpectedMagazine->Capacity != ExpectedCapacity)
		{
			return false;
		}
		OutSnapshot = MoveTemp(Parsed);
		return true;
	}

	TSharedPtr<FJsonObject> MakeOperationBase(
		const ProximaWeaponAmmoAuthority::FSnapshot& Snapshot,
		const FString& WeaponInstanceId,
		const FGuid& OperationId,
		const ProximaWeaponAmmoAuthority::FMagazine& Magazine)
	{
		TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetNumberField(TEXT("schema_version"), 1);
		Request->SetStringField(TEXT("operation_id"), OperationId.ToString(EGuidFormats::DigitsLower));
		Request->SetStringField(TEXT("raid_instance_id"), Snapshot.RaidInstanceId);
		Request->SetStringField(TEXT("participant_id"), Snapshot.ParticipantId);
		Request->SetStringField(TEXT("weapon_instance_id"), WeaponInstanceId);
		Request->SetNumberField(TEXT("lease_epoch"), static_cast<double>(Snapshot.LeaseEpoch));
		Request->SetNumberField(TEXT("expected_custody_revision"), static_cast<double>(Snapshot.CustodyRevision));
		Request->SetNumberField(TEXT("expected_magazine_revision"), static_cast<double>(Magazine.Revision));
		return Request;
	}
}

namespace ProximaWeaponAmmoAuthority
{
	bool FSnapshot::CanStartOperation() const
	{
		return PendingEffectOperationIds.IsEmpty() && PendingLootOperationIds.IsEmpty() &&
			PendingProjectionOperationIds.IsEmpty();
	}

	const FAmmoItem* FSnapshot::FindItem(const FString& InstanceId) const
	{
		return Items.FindByPredicate([&InstanceId](const FAmmoItem& Item)
		{
			return Item.InstanceId == InstanceId;
		});
	}

	const FMagazine* FSnapshot::FindMagazine(const FString& WeaponInstanceId) const
	{
		return Magazines.FindByPredicate([&WeaponInstanceId](const FMagazine& Magazine)
		{
			return Magazine.WeaponInstanceId == WeaponInstanceId;
		});
	}

	bool ParseSnapshotResponse(
		const TSharedPtr<FJsonObject>& Response,
		const FString& ExpectedRaidId,
		const FString& ExpectedRaidInstanceId,
		const FString& ExpectedParticipantId,
		const FString& ExpectedAccountId,
		const FString& ExpectedCharacterId,
		const FString& ExpectedWeaponInstanceId,
		const FString& ExpectedWeaponDefinitionId,
		const FString& ExpectedAmmoDefinitionId,
		const int32 ExpectedCapacity,
		FSnapshot& OutSnapshot,
		FString& OutFailure)
	{
		OutSnapshot = FSnapshot();
		OutFailure = TEXT("Ammo authority snapshot is malformed or does not match the admitted weapon.");
		const TArray<FString> ResponseKeys = { TEXT("ok"), TEXT("snapshot"), TEXT("snapshot_digest") };
		bool bOk = false;
		FString Digest;
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		if (!HasExactKeys(Response, ResponseKeys) || !Response->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Response->TryGetStringField(TEXT("snapshot_digest"), Digest) ||
			!Response->TryGetObjectField(TEXT("snapshot"), Payload) || !Payload || !Payload->IsValid() ||
			!ParseSnapshotPayload(*Payload, Digest, ExpectedRaidId, ExpectedRaidInstanceId,
				ExpectedParticipantId, ExpectedAccountId, ExpectedCharacterId, ExpectedWeaponInstanceId,
				ExpectedWeaponDefinitionId, ExpectedAmmoDefinitionId, ExpectedCapacity, OutSnapshot))
		{
			return false;
		}
		OutFailure.Reset();
		return true;
	}

	bool BuildReloadRequest(
		const FSnapshot& Snapshot,
		const FString& WeaponInstanceId,
		const FString& AmmoDefinitionId,
		const int32 RequestedRounds,
		const FGuid& OperationId,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure)
	{
		OutRequest.Reset();
		OutFailure = TEXT("Reload cannot be created from the current authoritative ammo snapshot.");
		const FMagazine* Magazine = Snapshot.FindMagazine(WeaponInstanceId);
		if (!HasValidSnapshotIdentity(Snapshot) || !Snapshot.CanStartOperation() || !OperationId.IsValid() ||
			!IsCanonicalGuid(WeaponInstanceId) || !IsServiceId(AmmoDefinitionId) ||
			RequestedRounds <= 0 || !Magazine || Magazine->AmmoDefinitionId != AmmoDefinitionId ||
			Magazine->LoadedRounds >= Magazine->Capacity ||
			!Snapshot.FindItem(WeaponInstanceId) || Snapshot.FindItem(WeaponInstanceId)->Quantity != 1)
		{
			return false;
		}

		TArray<const FAmmoItem*> ReserveStacks;
		int64 AvailableRounds = 0;
		for (const FAmmoItem& Item : Snapshot.Items)
		{
			if (Item.DefinitionId == AmmoDefinitionId)
			{
				ReserveStacks.Add(&Item);
				AvailableRounds = FMath::Min<int64>(MaxSafeJsonInteger, AvailableRounds + Item.Quantity);
			}
		}
		const int64 Rounds = FMath::Min(
			FMath::Min(static_cast<int64>(RequestedRounds),
				static_cast<int64>(Magazine->Capacity - Magazine->LoadedRounds)),
			AvailableRounds);
		if (Rounds <= 0)
		{
			OutFailure = TEXT("No compatible reserve ammunition is available.");
			return false;
		}

		TSharedPtr<FJsonObject> Request = MakeOperationBase(Snapshot, WeaponInstanceId, OperationId, *Magazine);
		Request->SetStringField(TEXT("kind"), TEXT("RELOAD"));
		Request->SetNumberField(TEXT("rounds"), static_cast<double>(Rounds));
		TArray<TSharedPtr<FJsonValue>> Debits;
		int64 Remaining = Rounds;
		for (const FAmmoItem* Item : ReserveStacks)
		{
			if (Remaining <= 0)
			{
				break;
			}
			const int64 DebitQuantity = FMath::Min(Remaining, Item->Quantity);
			TSharedPtr<FJsonObject> Debit = MakeShared<FJsonObject>();
			Debit->SetStringField(TEXT("instance_id"), Item->InstanceId);
			Debit->SetStringField(TEXT("definition_id"), Item->DefinitionId);
			Debit->SetNumberField(TEXT("expected_quantity"), static_cast<double>(Item->Quantity));
			Debit->SetNumberField(TEXT("quantity"), static_cast<double>(DebitQuantity));
			Debits.Add(MakeShared<FJsonValueObject>(Debit));
			Remaining -= DebitQuantity;
		}
		if (Remaining != 0)
		{
			return false;
		}
		Request->SetArrayField(TEXT("debits"), Debits);
		Request->SetField(TEXT("effect"), MakeShared<FJsonValueNull>());
		OutRequest = MoveTemp(Request);
		OutFailure.Reset();
		return true;
	}

	bool BuildFireRequest(
		const FSnapshot& Snapshot,
		const FString& WeaponInstanceId,
		const FGuid& OperationId,
		const FGuid& EffectId,
		const TSharedPtr<FJsonObject>& EffectPayload,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure)
	{
		OutRequest.Reset();
		OutFailure = TEXT("Fire operation requires a current authoritative loaded round and a bounded effect payload.");
		const FMagazine* Magazine = Snapshot.FindMagazine(WeaponInstanceId);
		if (!HasValidSnapshotIdentity(Snapshot) || !Snapshot.CanStartOperation() ||
			!OperationId.IsValid() || !EffectId.IsValid() ||
			!IsCanonicalGuid(WeaponInstanceId) || !Magazine || Magazine->LoadedRounds < 1 ||
			!EffectPayload.IsValid() || !Snapshot.FindItem(WeaponInstanceId) ||
			Snapshot.FindItem(WeaponInstanceId)->Quantity != 1)
		{
			return false;
		}

		FString SerializedPayload;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&SerializedPayload);
		if (!FJsonSerializer::Serialize(EffectPayload.ToSharedRef(), Writer) || SerializedPayload.Len() > 8192)
		{
			return false;
		}

		TSharedPtr<FJsonObject> Request = MakeOperationBase(Snapshot, WeaponInstanceId, OperationId, *Magazine);
		Request->SetStringField(TEXT("kind"), TEXT("FIRE"));
		Request->SetNumberField(TEXT("rounds"), 1);
		Request->SetArrayField(TEXT("debits"), TArray<TSharedPtr<FJsonValue>>());
		TSharedPtr<FJsonObject> Effect = MakeShared<FJsonObject>();
		Effect->SetStringField(TEXT("effect_id"), EffectId.ToString(EGuidFormats::DigitsLower));
		Effect->SetObjectField(TEXT("payload"), EffectPayload);
		Request->SetObjectField(TEXT("effect"), Effect);
		OutRequest = MoveTemp(Request);
		OutFailure.Reset();
		return true;
	}

	bool BuildProjectionAcknowledgement(
		const FSnapshot& CurrentSnapshot,
		const FGuid& OperationId,
		const FString& PayloadDigest,
		TSharedPtr<FJsonObject>& OutRequest,
		FString& OutFailure)
	{
		OutRequest.Reset();
		OutFailure = TEXT("Ammo projection cannot be acknowledged until the operation is pending in the current authoritative snapshot.");
		const FString OperationIdText = OperationId.ToString(EGuidFormats::DigitsLower);
		if (!HasValidSnapshotIdentity(CurrentSnapshot) ||
			!OperationId.IsValid() || !IsLowerHexDigest(PayloadDigest) ||
			!IsLowerHexDigest(CurrentSnapshot.Digest) ||
			!CurrentSnapshot.PendingProjectionOperationIds.Contains(OperationIdText))
		{
			return false;
		}
		TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetNumberField(TEXT("schema_version"), 1);
		Request->SetStringField(TEXT("operation_id"), OperationIdText);
		Request->SetStringField(TEXT("raid_instance_id"), CurrentSnapshot.RaidInstanceId);
		Request->SetStringField(TEXT("participant_id"), CurrentSnapshot.ParticipantId);
		Request->SetNumberField(TEXT("lease_epoch"), static_cast<double>(CurrentSnapshot.LeaseEpoch));
		Request->SetStringField(TEXT("payload_digest"), PayloadDigest);
		Request->SetNumberField(TEXT("expected_custody_revision"), static_cast<double>(CurrentSnapshot.CustodyRevision));
		Request->SetStringField(TEXT("snapshot_digest"), CurrentSnapshot.Digest);
		OutRequest = MoveTemp(Request);
		OutFailure.Reset();
		return true;
	}
}
