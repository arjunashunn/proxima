#include "Raid/ProximaRaidInventorySnapshot.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"

namespace
{
	bool SameProvenance(const TSharedPtr<FJsonObject>& Left, const TSharedPtr<FJsonObject>& Right)
	{
		FString LeftRaid, RightRaid, LeftSource, RightSource;
		const TArray<TSharedPtr<FJsonValue>> *LeftHistory = nullptr, *RightHistory = nullptr;
		if (!Left.IsValid() || !Right.IsValid() || Left->Values.Num() != 3 || Right->Values.Num() != 3 ||
			!Left->TryGetStringField(TEXT("raidInstanceId"), LeftRaid) ||
			!Right->TryGetStringField(TEXT("raidInstanceId"), RightRaid) ||
			!LeftRaid.Equals(RightRaid, ESearchCase::CaseSensitive) ||
			!Left->TryGetStringField(TEXT("source"), LeftSource) ||
			!Right->TryGetStringField(TEXT("source"), RightSource) ||
			!LeftSource.Equals(RightSource, ESearchCase::CaseSensitive) ||
			!Left->TryGetArrayField(TEXT("transferHistory"), LeftHistory) || !LeftHistory ||
			!Right->TryGetArrayField(TEXT("transferHistory"), RightHistory) || !RightHistory ||
			LeftHistory->Num() != RightHistory->Num()) return false;
		for (int32 Index = 0; Index < LeftHistory->Num(); ++Index)
		{
			FString LeftOperation, RightOperation;
			if (!(*LeftHistory)[Index].IsValid() || !(*RightHistory)[Index].IsValid() ||
				!(*LeftHistory)[Index]->TryGetString(LeftOperation) ||
				!(*RightHistory)[Index]->TryGetString(RightOperation) ||
				!LeftOperation.Equals(RightOperation, ESearchCase::CaseSensitive)) return false;
		}
		return true;
	}
}

bool ProximaRaidServices::ValidateLiveLootSnapshotProvenance(const TArray<FProximaInventoryItem>& Items,
	const TMap<FGuid, TSharedPtr<FJsonObject>>& Current,
	const TMap<FGuid, TSharedPtr<FJsonObject>>& Previous,
	const FProximaInventoryDurableTransferRequest& Request)
{
	TSharedPtr<FJsonObject> Claim = MakeShared<FJsonObject>();
	Claim->SetStringField(TEXT("raidInstanceId"), Request.Item.RaidInstanceId.ToString(EGuidFormats::DigitsLower));
	Claim->SetStringField(TEXT("source"), Request.Item.ProvenanceSource.ToString());
	TArray<TSharedPtr<FJsonValue>> History;
	for (const FGuid& Operation : Request.Item.TransferHistory)
		History.Add(MakeShared<FJsonValueString>(Operation.ToString(EGuidFormats::DigitsLower)));
	Claim->SetArrayField(TEXT("transferHistory"), History);
	bool bFoundClaim = false;
	for (const FProximaInventoryItem& Item : Items)
	{
		const TSharedPtr<FJsonObject>* Actual = Current.Find(Item.InstanceId);
		const TSharedPtr<FJsonObject>* Prior = Previous.Find(Item.InstanceId);
		const TSharedPtr<FJsonObject> Expected = Item.InstanceId == Request.Item.InstanceId
			? Claim : (Prior ? *Prior : TSharedPtr<FJsonObject>());
		if (!Actual || !SameProvenance(*Actual, Expected)) return false;
		if (Item.InstanceId == Request.Item.InstanceId) bFoundClaim = true;
	}
	return bFoundClaim;
}

bool ProximaRaidServices::ParseCurrentInventorySnapshot(const TSharedPtr<FJsonObject>& Body, FName MapId,
	const FGuid& RaidId, const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
	const FProximaRaidRuntimeCatalog& Catalog, TArray<FProximaInventoryItem>& OutItems,
	TMap<FGuid, TSharedPtr<FJsonObject>>& OutProvenance, FString& OutFailure)
{
	OutItems.Reset();
	OutProvenance.Reset();
	OutFailure = TEXT("Current inventory snapshot did not match the authenticated admission and catalog.");
	FString ReturnedMap, ReturnedRaid, ReturnedParticipant, ReturnedAdmission, CatalogId, CatalogVersion;
	bool bOk = false;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Body.IsValid() || Body->Values.Num() != 8 || !RaidId.IsValid() || !ParticipantId.IsValid() ||
		!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("raid_id"), ReturnedMap) || !ReturnedMap.Equals(MapId.ToString(), ESearchCase::CaseSensitive) ||
		!Body->TryGetStringField(TEXT("raid_instance_id"), ReturnedRaid) || !ReturnedRaid.Equals(RaidId.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
		!Body->TryGetStringField(TEXT("participant_id"), ReturnedParticipant) || !ReturnedParticipant.Equals(ParticipantId.Value, ESearchCase::CaseSensitive) ||
		!Body->TryGetStringField(TEXT("admission_id"), ReturnedAdmission) || !ReturnedAdmission.Equals(AdmissionId, ESearchCase::CaseSensitive) ||
		!Body->TryGetStringField(TEXT("catalog_id"), CatalogId) || !CatalogId.Equals(Catalog.CatalogId, ESearchCase::CaseSensitive) ||
		!Body->TryGetStringField(TEXT("catalog_version"), CatalogVersion) || !CatalogVersion.Equals(Catalog.CatalogVersion, ESearchCase::CaseSensitive) ||
		!Body->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() > Catalog.InventorySlots) return false;
	TArray<FProximaInventoryItem> Parsed;
	TMap<FGuid, TSharedPtr<FJsonObject>> ProvenanceById;
	for (const TSharedPtr<FJsonValue>& Value : *Items)
	{
		const TSharedPtr<FJsonObject> Item = Value.IsValid() ? Value->AsObject() : nullptr;
		double Version = 0, Quantity = 0;
		FString InstanceId, DefinitionId, OriginRaid, Source;
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
		FProximaInventoryItem Entry;
		if (!Item.IsValid() || Item->Values.Num() != 5 ||
			!Item->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
			!Item->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
			!Item->TryGetStringField(TEXT("instanceId"), InstanceId) ||
			!FGuid::ParseExact(InstanceId, EGuidFormats::DigitsLower, Entry.InstanceId) || !Entry.InstanceId.IsValid() ||
			!Entry.InstanceId.ToString(EGuidFormats::DigitsLower).Equals(InstanceId, ESearchCase::CaseSensitive) || ProvenanceById.Contains(Entry.InstanceId) ||
			!Item->TryGetStringField(TEXT("definitionId"), DefinitionId) ||
			!Item->HasTypedField<EJson::Number>(TEXT("quantity")) ||
			!Item->TryGetNumberField(TEXT("quantity"), Quantity) ||
			!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
			!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
			(*Provenance)->Values.Num() != 3 ||
			!(*Provenance)->TryGetStringField(TEXT("raidInstanceId"), OriginRaid) || OriginRaid.IsEmpty() || OriginRaid.Len() > 128 ||
			!(*Provenance)->TryGetStringField(TEXT("source"), Source) || Source.IsEmpty() || Source.Len() > 128 ||
			!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History || History->Num() > 128) return false;
		Entry.DefinitionId = FName(*DefinitionId);
		const int32* Limit = Catalog.ItemLimits.Find(Entry.DefinitionId);
		const FString* CanonicalId = Catalog.CanonicalItemIds.Find(Entry.DefinitionId);
		if (!Limit || !CanonicalId || !DefinitionId.Equals(*CanonicalId, ESearchCase::CaseSensitive) || Quantity > *Limit) return false;
		Entry.Quantity = static_cast<int32>(Quantity);
		Entry.RaidInstanceId = RaidId;
		Entry.ProvenanceSource = FName(*Source);
		TSet<FGuid> SeenOperations;
		for (const TSharedPtr<FJsonValue>& Operation : *History)
		{
			FString Text;
			FGuid OperationId;
			if (!Operation.IsValid() || !Operation->TryGetString(Text) ||
				!FGuid::ParseExact(Text, EGuidFormats::DigitsLower, OperationId) || !OperationId.IsValid() ||
				!OperationId.ToString(EGuidFormats::DigitsLower).Equals(Text, ESearchCase::CaseSensitive) || SeenOperations.Contains(OperationId)) return false;
			SeenOperations.Add(OperationId);
			Entry.TransferHistory.Add(OperationId);
		}
		Parsed.Add(Entry);
		ProvenanceById.Add(Entry.InstanceId, *Provenance);
	}
	OutItems = MoveTemp(Parsed);
	OutProvenance = MoveTemp(ProvenanceById);
	OutFailure.Reset();
	return true;
}
