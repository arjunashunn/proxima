#include "AI/ProximaNpcRecovery.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace
{
    constexpr uint64 MaxSafeJsonInteger = 9007199254740991ULL;

    bool StringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out)
    {
        return Object.IsValid() && Object->HasTypedField<EJson::String>(Key) &&
            Object->TryGetStringField(Key, Out);
    }

    bool CanonicalId(const FString& Value)
    {
        if (Value.IsEmpty() || Value.Len() > 128) return false;
        for (const TCHAR Char : Value)
            if (!((Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('A') && Char <= TEXT('Z')) ||
                (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('.') || Char == TEXT('_') ||
                Char == TEXT(':') || Char == TEXT('-'))) return false;
        return true;
    }

    bool GuidField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FGuid& Out)
    {
        FString Value;
        return StringField(Object, Key, Value) && FGuid::ParseExact(Value, EGuidFormats::DigitsLower, Out) &&
            Out.IsValid() && Out.ToString(EGuidFormats::DigitsLower).Equals(Value, ESearchCase::CaseSensitive);
    }

    bool OptionalGuidField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FGuid& Out)
    {
        if (Object->HasTypedField<EJson::Null>(Key))
        {
            Out.Invalidate();
            return true;
        }
        return GuidField(Object, Key, Out);
    }

    bool PositiveIntegerField(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, uint64 Limit, uint64& Out)
    {
        double Value = 0;
        if (!Object.IsValid() || !Object->HasTypedField<EJson::Number>(Key) ||
            !Object->TryGetNumberField(Key, Value) || !FMath::IsFinite(Value) || Value < 1 ||
            Value > static_cast<double>(Limit) || FMath::FloorToDouble(Value) != Value) return false;
        Out = static_cast<uint64>(Value);
        return true;
    }

    bool DecodeItem(const TSharedPtr<FJsonObject>& Item, const FGuid& RaidId,
        const TMap<FName, FString>& CanonicalItemIds, const TMap<FName, int32>& ItemLimits,
        FProximaInventoryItem& Out)
    {
        FString Definition, Source;
        uint64 Quantity = 0;
        const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
        if (!Item.IsValid() || Item->Values.Num() != 6 ||
            !GuidField(Item, TEXT("instance_id"), Out.InstanceId) ||
            !StringField(Item, TEXT("definition_id"), Definition) || !CanonicalId(Definition) ||
            !PositiveIntegerField(Item, TEXT("quantity"), MAX_int32, Quantity) ||
            !GuidField(Item, TEXT("raid_instance_id"), Out.RaidInstanceId) || Out.RaidInstanceId != RaidId ||
            !StringField(Item, TEXT("provenance_source"), Source) || !Source.Equals(TEXT("NpcEquipment"), ESearchCase::CaseSensitive) ||
            !Item->TryGetArrayField(TEXT("transfer_history"), History) || !History || !History->IsEmpty())
            return false;
        const FName DefinitionName(*Definition);
        const FString* Canonical = CanonicalItemIds.Find(DefinitionName);
        const int32* Limit = ItemLimits.Find(DefinitionName);
        if (!Canonical || !Canonical->Equals(Definition, ESearchCase::CaseSensitive) || !Limit || *Limit < 1 || Quantity > static_cast<uint64>(*Limit))
            return false;
        Out.DefinitionId = DefinitionName;
        Out.Quantity = static_cast<int32>(Quantity);
        Out.ProvenanceSource = FName(*Source);
        return true;
    }
}

bool ProximaNpcRecovery::DecodeLocalIdentitySnapshot(const TSharedPtr<FJsonObject>& Body,
    const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
    const FString& ExpectedManifestId, uint64 ExpectedLeaseEpoch, uint64 MinimumRevision,
    const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters,
    const TMap<FName, FString>& CanonicalItemIds, const TMap<FName, int32>& ItemLimits,
    FProximaNpcRecoveryIdentitySnapshot& OutSnapshot)
{
    bool bOk = false;
    const TSharedPtr<FJsonObject>* Snapshot = nullptr;
    if (!Body.IsValid() || Body->Values.Num() != 2 || !Body->HasTypedField<EJson::Boolean>(TEXT("ok")) ||
        !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
        !Body->TryGetObjectField(TEXT("snapshot"), Snapshot) || !Snapshot || !Snapshot->IsValid() ||
        (*Snapshot)->Values.Num() != 7 || !CanonicalId(ExpectedManifestId) ||
        ExpectedLeaseEpoch == 0 || ExpectedLeaseEpoch > MaxSafeJsonInteger ||
        MinimumRevision > MaxSafeJsonInteger) return false;

    FString ManifestId;
    FProximaNpcRecoveryIdentitySnapshot Parsed;
    uint64 Schema = 0, Lease = 0;
    const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
    if (!PositiveIntegerField(*Snapshot, TEXT("schema_version"), MaxSafeJsonInteger, Schema) || Schema != 1 ||
        !GuidField(*Snapshot, TEXT("raid_instance_id"), Parsed.RaidInstanceId) ||
        !StringField(*Snapshot, TEXT("catalog_digest"), Parsed.CatalogDigest) ||
        !StringField(*Snapshot, TEXT("manifest_id"), ManifestId) || !ManifestId.Equals(ExpectedManifestId, ESearchCase::CaseSensitive) ||
        !PositiveIntegerField(*Snapshot, TEXT("revision"), MaxSafeJsonInteger, Parsed.Revision) ||
        Parsed.Revision < MinimumRevision ||
        !PositiveIntegerField(*Snapshot, TEXT("lease_epoch"), MaxSafeJsonInteger, Lease) || Lease != ExpectedLeaseEpoch ||
        !(*Snapshot)->TryGetArrayField(TEXT("encounters"), Records) || !Records || Records->Num() > 4096)
        return false;

    for (const TSharedPtr<FJsonValue>& Value : *Records)
    {
        const TSharedPtr<FJsonObject> Record = Value.IsValid() && Value->Type == EJson::Object
            ? Value->AsObject() : nullptr;
        FString Role, Lifecycle;
        const TArray<TSharedPtr<FJsonValue>>* Equipment = nullptr;
        FProximaNpcRecoveryIdentity Identity;
        Identity.RaidInstanceId = Parsed.RaidInstanceId;
        if (!Record.IsValid() || Record->Values.Num() != 7 ||
            !StringField(Record, TEXT("encounter_key"), Identity.EncounterKey) ||
            !GuidField(Record, TEXT("npc_entity_id"), Identity.NpcEntityId) ||
            !StringField(Record, TEXT("role"), Role) ||
            !OptionalGuidField(Record, TEXT("weapon_instance_id"), Identity.WeaponInstanceId) ||
            !Record->TryGetArrayField(TEXT("original_equipment"), Equipment) || !Equipment || Equipment->Num() > 64 ||
            !StringField(Record, TEXT("lifecycle"), Lifecycle) ||
            !OptionalGuidField(Record, TEXT("death_event_id"), Identity.DeathEventId)) return false;
        if (Role.Equals(TEXT("GUARD"), ESearchCase::CaseSensitive)) Identity.Role = EProximaNpcRole::Combatant;
        else if (Role.Equals(TEXT("CIVILIAN"), ESearchCase::CaseSensitive)) Identity.Role = EProximaNpcRole::Civilian;
        else return false;
        if (Lifecycle.Equals(TEXT("ALIVE"), ESearchCase::CaseSensitive)) Identity.Lifecycle = EProximaNpcRecoveryLifecycle::Alive;
        else if (Lifecycle.Equals(TEXT("DEATH_PENDING"), ESearchCase::CaseSensitive)) Identity.Lifecycle = EProximaNpcRecoveryLifecycle::DeathPending;
        else return false;

        for (const TSharedPtr<FJsonValue>& ItemValue : *Equipment)
        {
            const TSharedPtr<FJsonObject> Item = ItemValue.IsValid() && ItemValue->Type == EJson::Object
                ? ItemValue->AsObject() : nullptr;
            FProximaInventoryItem ParsedItem;
            if (!DecodeItem(Item, Parsed.RaidInstanceId, CanonicalItemIds, ItemLimits, ParsedItem)) return false;
            Identity.OriginalEquipment.Add(MoveTemp(ParsedItem));
        }
        Parsed.Encounters.Add(MoveTemp(Identity));
    }
    if (!ValidateIdentitySnapshot(Parsed, ExpectedRaidId, ExpectedCatalogDigest, ExpectedEncounters)) return false;
    OutSnapshot = MoveTemp(Parsed);
    return true;
}
