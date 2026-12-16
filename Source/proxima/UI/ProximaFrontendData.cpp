#include "UI/ProximaFrontendData.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "UI/ProximaFrontendIcons.h"

namespace
{
	bool ReadItems(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<FProximaFrontendItem>& Out)
	{
		if (Values.Num() > 4096) { return false; }
		TSet<FString> Seen;
		for (const TSharedPtr<FJsonValue>& Value : Values)
		{
			const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
			FProximaFrontendItem Item;
			double Quantity = 0;
			if (!Object.IsValid() || !Object->TryGetStringField(TEXT("instance_id"), Item.InstanceId) ||
				Item.InstanceId.IsEmpty() || Item.InstanceId.Len() > 128 || Seen.Contains(Item.InstanceId) ||
				!Object->TryGetStringField(TEXT("definition_id"), Item.DefinitionId) || Item.DefinitionId.IsEmpty() || Item.DefinitionId.Len() > 128 ||
				!Object->TryGetNumberField(TEXT("quantity"), Quantity) ||
				!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity)
			{
				return false;
			}
			Item.Quantity = static_cast<int32>(Quantity);
			Seen.Add(Item.InstanceId);
			Out.Add(MoveTemp(Item));
		}
		return true;
	}

	bool IsOpaqueIconKey(const FString& Key)
	{
		if (!Key.StartsWith(TEXT("icon.shipboard."), ESearchCase::CaseSensitive) ||
			Key.Len() > 128 || Key.Len() <= 15)
		{
			return false;
		}
		for (const TCHAR Character : Key)
		{
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) ||
				(Character >= TEXT('0') && Character <= TEXT('9')) ||
				Character == TEXT('.') || Character == TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	void ReadIconProjection(const TSharedPtr<FJsonObject>& Body,
		const TArray<TSharedPtr<FJsonValue>>& Items, FProximaFrontendCatalog& Catalog)
	{
		FString ManifestId;
		FString ManifestVersion;
		if (!Body->TryGetStringField(TEXT("icon_manifest_id"), ManifestId) ||
			!Body->TryGetStringField(TEXT("icon_manifest_version"), ManifestVersion) ||
			!FProximaFrontendIconContract::Matches(Catalog.CatalogId, Catalog.CatalogVersion, ManifestId, ManifestVersion))
		{
			return;
		}
		TMap<FString, FString> Keys;
		TSet<FString> SeenKeys;
		for (const TSharedPtr<FJsonValue>& Value : Items)
		{
			const TSharedPtr<FJsonObject> Object = Value->AsObject();
			const TSharedPtr<FJsonValue>* Icon = Object->Values.Find(TEXT("icon_key"));
			if (!Icon || !Icon->IsValid())
			{
				return;
			}
			if ((*Icon)->Type == EJson::Null)
			{
				continue;
			}
			FString Key;
			FString DefinitionId;
			if ((*Icon)->Type != EJson::String || !Object->TryGetStringField(TEXT("icon_key"), Key) ||
				!IsOpaqueIconKey(Key) || SeenKeys.Contains(Key) ||
				!Object->TryGetStringField(TEXT("definition_id"), DefinitionId))
			{
				return;
			}
			SeenKeys.Add(Key);
			Keys.Add(MoveTemp(DefinitionId), MoveTemp(Key));
		}
		Catalog.IconManifestId = MoveTemp(ManifestId);
		Catalog.IconManifestVersion = MoveTemp(ManifestVersion);
		Catalog.ItemIconKeys = MoveTemp(Keys);
	}
}

bool FProximaFrontendCatalog::Read(const TSharedPtr<FJsonObject>& Body)
{
	FProximaFrontendCatalog Parsed;
	bool bOk = false;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), Parsed.AccountId) || Parsed.AccountId.TrimStartAndEnd().IsEmpty() ||
		!Body->TryGetStringField(TEXT("catalog_id"), Parsed.CatalogId) || Parsed.CatalogId.TrimStartAndEnd().IsEmpty() ||
		!Body->TryGetStringField(TEXT("catalog_version"), Parsed.CatalogVersion) || Parsed.CatalogVersion.TrimStartAndEnd().IsEmpty() ||
		Parsed.AccountId.Len() > 128 || Parsed.CatalogId.Len() > 128 || Parsed.CatalogVersion.Len() > 128 ||
		!Body->TryGetArrayField(TEXT("items"), Items) || !Items || Items->Num() > 4096)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Items)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Id;
		FString Name;
		FString Category;
		FString Description;
		if (!Object.IsValid() || !Object->TryGetStringField(TEXT("definition_id"), Id) ||
			Id.TrimStartAndEnd().IsEmpty() || Id.Len() > 128 || Parsed.ItemDisplayNames.Contains(Id) ||
			!Object->TryGetStringField(TEXT("display_name"), Name) || Name.TrimStartAndEnd().IsEmpty() || Name.Len() > 256)
		{
			return false;
		}
		if (Object->HasField(TEXT("category")) &&
			(!Object->HasTypedField<EJson::String>(TEXT("category")) ||
			 !Object->TryGetStringField(TEXT("category"), Category) ||
			 Category.TrimStartAndEnd().IsEmpty() || Category.Len() > 128))
		{
			return false;
		}
		if (!Category.IsEmpty()) { Parsed.ItemCategories.Add(Id, MoveTemp(Category)); }
		if (Object->HasField(TEXT("description")) &&
			(!Object->HasTypedField<EJson::String>(TEXT("description")) ||
			 !Object->TryGetStringField(TEXT("description"), Description) ||
			 Description.TrimStartAndEnd().IsEmpty() || Description.Len() > 512))
		{
			return false;
		}
		if (!Description.IsEmpty()) { Parsed.ItemDescriptions.Add(Id, MoveTemp(Description)); }
		Parsed.ItemDisplayNames.Add(MoveTemp(Id), MoveTemp(Name));
	}
	ReadIconProjection(Body, *Items, Parsed);
	*this = MoveTemp(Parsed);
	return true;
}

bool FProximaFrontendProfile::Read(const TSharedPtr<FJsonObject>& Body)
{
	FProximaFrontendProfile Parsed;
	bool bOk = false;
	double RevisionValue = 0;
	const TArray<TSharedPtr<FJsonValue>>* StashValues = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* SlotValues = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LoadoutValues = nullptr;
	if (!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), Parsed.AccountId) || Parsed.AccountId.IsEmpty() ||
		!Body->TryGetNumberField(TEXT("revision"), RevisionValue) || !FMath::IsFinite(RevisionValue) ||
		RevisionValue < 0 || RevisionValue > 9007199254740991.0 || FMath::FloorToDouble(RevisionValue) != RevisionValue ||
		!Body->TryGetArrayField(TEXT("stash"), StashValues) || !StashValues ||
		!Body->TryGetArrayField(TEXT("slots"), SlotValues) || !SlotValues || SlotValues->Num() > 128 ||
		!Body->TryGetArrayField(TEXT("loadout_items"), LoadoutValues) || !LoadoutValues ||
		!ReadItems(*StashValues, Parsed.Stash) || !ReadItems(*LoadoutValues, Parsed.LoadoutItems))
	{
		return false;
	}
	if (Body->HasField(TEXT("catalog_version")) &&
		(!Body->TryGetStringField(TEXT("catalog_version"), Parsed.CatalogVersion) ||
			Parsed.CatalogVersion.TrimStartAndEnd().IsEmpty() || Parsed.CatalogVersion.Len() > 128))
	{
		return false;
	}
	if (Body->HasField(TEXT("catalog_id")) &&
		(!Body->TryGetStringField(TEXT("catalog_id"), Parsed.CatalogId) ||
			Parsed.CatalogId.TrimStartAndEnd().IsEmpty() || Parsed.CatalogId.Len() > 128))
	{
		return false;
	}
	double StashCapacity = 0;
	if (Body->HasField(TEXT("stash_capacity_slots")))
	{
		if (!Body->TryGetNumberField(TEXT("stash_capacity_slots"), StashCapacity) ||
			!FMath::IsFinite(StashCapacity) || StashCapacity < 0 || StashCapacity > MAX_int32 ||
			FMath::FloorToDouble(StashCapacity) != StashCapacity)
		{
			return false;
		}
		Parsed.bHasStashCapacity = true;
		Parsed.StashCapacitySlots = static_cast<int32>(StashCapacity);
	}
	Parsed.Revision = static_cast<int64>(RevisionValue);
	TSet<FString> SlotIds;
	TSet<FString> ItemIds;
	for (const TSharedPtr<FJsonValue>& Value : *SlotValues)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FProximaFrontendSlot Slot;
		if (!Object.IsValid() || !Object->TryGetStringField(TEXT("slot_id"), Slot.SlotId) || Slot.SlotId.IsEmpty() || Slot.SlotId.Len() > 128 ||
			!Object->TryGetStringField(TEXT("instance_id"), Slot.InstanceId) || Slot.InstanceId.IsEmpty() || Slot.InstanceId.Len() > 128 ||
			SlotIds.Contains(Slot.SlotId) || ItemIds.Contains(Slot.InstanceId))
		{
			return false;
		}
		SlotIds.Add(Slot.SlotId);
		ItemIds.Add(Slot.InstanceId);
		Parsed.Slots.Add(MoveTemp(Slot));
	}
	const TArray<TSharedPtr<FJsonValue>>* SupportedValues = nullptr;
	if (Body->TryGetArrayField(TEXT("supported_slots"), SupportedValues) && SupportedValues)
	{
		if (SupportedValues->Num() > 128) { return false; }
		TSet<FString> SupportedIds;
		for (const TSharedPtr<FJsonValue>& Value : *SupportedValues)
		{
			const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
			FProximaFrontendSupportedSlot Slot;
			const TArray<TSharedPtr<FJsonValue>>* Allowed = nullptr;
			if (!Object.IsValid() || !Object->TryGetStringField(TEXT("slot_id"), Slot.SlotId) || Slot.SlotId.IsEmpty() || Slot.SlotId.Len() > 128 ||
				!Object->TryGetStringField(TEXT("display_name"), Slot.DisplayName) || Slot.DisplayName.IsEmpty() ||
				!Object->TryGetArrayField(TEXT("allowed_definition_ids"), Allowed) || !Allowed || Allowed->Num() > 4096 ||
				SupportedIds.Contains(Slot.SlotId))
			{
				return false;
			}
			for (const TSharedPtr<FJsonValue>& Definition : *Allowed)
			{
				FString Id;
				if (!Definition.IsValid() || !Definition->TryGetString(Id) || Id.IsEmpty() || Id.Len() > 128)
				{
					return false;
				}
				Slot.AllowedDefinitionIds.Add(MoveTemp(Id));
			}
			SupportedIds.Add(Slot.SlotId);
			Parsed.SupportedSlots.Add(MoveTemp(Slot));
		}
	}
	*this = MoveTemp(Parsed);
	return true;
}

bool FProximaFrontendProfile::ApplyCatalog(const FProximaFrontendCatalog& Catalog)
{
	if (AccountId.IsEmpty() || CatalogId.IsEmpty() || CatalogVersion.IsEmpty() ||
		Catalog.AccountId != AccountId || Catalog.CatalogId != CatalogId || Catalog.CatalogVersion != CatalogVersion)
	{
		return false;
	}
	ItemDisplayNames = Catalog.ItemDisplayNames;
	ItemCategories = Catalog.ItemCategories;
	ItemDescriptions = Catalog.ItemDescriptions;
	IconManifestId = Catalog.IconManifestId;
	IconManifestVersion = Catalog.IconManifestVersion;
	ItemIconKeys = Catalog.ItemIconKeys;
	return true;
}

bool FProximaFrontendRaidMapChoices::Read(const TSharedPtr<FJsonObject>& Body, const FProximaFrontendProfile& Profile)
{
	FProximaFrontendRaidMapChoices Parsed;
	bool bOk = false;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	const TArray<FProximaRaidMapOption> NativeOptions = UProximaRaidMapCatalog::GetRaidMapOptions();
	if (!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), Parsed.AccountId) || Parsed.AccountId.IsEmpty() ||
		Parsed.AccountId != Profile.AccountId ||
		!Body->TryGetStringField(TEXT("catalog_id"), Parsed.CatalogId) ||
		Parsed.CatalogId != TEXT("proxima.shipboard.first_playable") || Parsed.CatalogId != Profile.CatalogId ||
		!Body->TryGetStringField(TEXT("catalog_version"), Parsed.CatalogVersion) ||
		Parsed.CatalogVersion != TEXT("1.0.0") || Parsed.CatalogVersion != Profile.CatalogVersion ||
		!Body->TryGetArrayField(TEXT("maps"), Values) || !Values || Values->Num() > NativeOptions.Num())
	{
		return false;
	}
	TSet<FName> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FString MapId;
		FString DisplayName;
		if (!Object.IsValid() || Object->Values.Num() != 2 ||
			!Object->TryGetStringField(TEXT("map_id"), MapId) || MapId.IsEmpty() || MapId.Len() > 128 ||
			!Object->TryGetStringField(TEXT("display_name"), DisplayName) ||
			DisplayName.TrimStartAndEnd().IsEmpty() || DisplayName.Len() > 256)
		{
			return false;
		}
		const FProximaRaidMapOption* Native = NativeOptions.FindByPredicate([&MapId](const FProximaRaidMapOption& Option)
		{
			return Option.MapId.ToString().Equals(MapId, ESearchCase::CaseSensitive);
		});
		if (!Native || Seen.Contains(Native->MapId))
		{
			return false;
		}
		Seen.Add(Native->MapId);
		FProximaFrontendRaidMapChoice Choice;
		Choice.MapId = Native->MapId;
		Choice.DisplayName = MoveTemp(DisplayName);
		Parsed.Maps.Add(MoveTemp(Choice));
	}
	*this = MoveTemp(Parsed);
	return true;
}

FString FProximaFrontendProfile::ItemDisplayName(const FString& DefinitionId) const
{
	const FString* Name = ItemDisplayNames.Find(DefinitionId);
	return Name ? *Name : DefinitionId;
}

bool FProximaFrontendProfile::HasAllItemDisplayNames() const
{
	for (const FProximaFrontendItem& Item : Stash)
	{
		if (!ItemDisplayNames.Contains(Item.DefinitionId)) { return false; }
	}
	for (const FProximaFrontendItem& Item : LoadoutItems)
	{
		if (!ItemDisplayNames.Contains(Item.DefinitionId)) { return false; }
	}
	return true;
}

TArray<FString> FProximaFrontendProfile::EditableSlotIds() const
{
	TArray<FString> Ids;
	for (const FProximaFrontendSupportedSlot& Slot : SupportedSlots)
	{
		Ids.AddUnique(Slot.SlotId);
	}
	for (const FProximaFrontendSlot& Slot : Slots)
	{
		Ids.AddUnique(Slot.SlotId);
	}
	return Ids;
}

TArray<FString> FProximaFrontendProfile::StagingSummaryLines(int32 MaxSlotLines) const
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Saved profile revision: %lld"), Revision));

	const TArray<FString> SlotIds = EditableSlotIds();
	if (SlotIds.IsEmpty())
	{
		Lines.Add(TEXT("No supported equipment slots returned."));
	}
	else
	{
		const int32 VisibleSlots = FMath::Min(SlotIds.Num(), FMath::Max(0, MaxSlotLines));
		for (int32 Index = 0; Index < VisibleSlots; ++Index)
		{
			const FString& SlotId = SlotIds[Index];
			const FProximaFrontendSupportedSlot* Supported = SupportedSlots.FindByPredicate(
				[&SlotId](const FProximaFrontendSupportedSlot& Candidate) { return Candidate.SlotId == SlotId; });
			const FString SlotName = Supported ? Supported->DisplayName : SlotId;
			const FProximaFrontendSlot* Binding = Slots.FindByPredicate(
				[&SlotId](const FProximaFrontendSlot& Candidate) { return Candidate.SlotId == SlotId; });
			if (!Binding)
			{
				Lines.Add(FString::Printf(TEXT("%s: no item assigned in profile"), *SlotName));
				continue;
			}

			const FProximaFrontendItem* Item = Stash.FindByPredicate(
				[Binding](const FProximaFrontendItem& Candidate) { return Candidate.InstanceId == Binding->InstanceId; });
			if (!Item)
			{
				Item = LoadoutItems.FindByPredicate(
					[Binding](const FProximaFrontendItem& Candidate) { return Candidate.InstanceId == Binding->InstanceId; });
			}
			if (!Item)
			{
				Lines.Add(FString::Printf(TEXT("%s: assigned item details unavailable"), *SlotName));
				continue;
			}

			const FString ItemName = ItemDisplayNames.Contains(Item->DefinitionId)
				? ItemDisplayName(Item->DefinitionId)
				: FString::Printf(TEXT("ID: %s"), *Item->DefinitionId);
			Lines.Add(FString::Printf(TEXT("%s: %s"), *SlotName, *ItemName));
		}
		if (VisibleSlots < SlotIds.Num())
		{
			Lines.Add(FString::Printf(TEXT("%d additional slot(s) not shown"), SlotIds.Num() - VisibleSlots));
		}
	}

	Lines.Add(bHasStashCapacity
		? FString::Printf(TEXT("Stash: %d instances / %d slots"), Stash.Num(), StashCapacitySlots)
		: FString::Printf(TEXT("Stash: %d instances; capacity unavailable"), Stash.Num()));
	return Lines;
}

EProximaFrontendItemAvailability FProximaFrontendProfile::ItemAvailability(int32 SlotIndex, int32 ItemIndex) const
{
	const TArray<FString> Ids = EditableSlotIds();
	if (!Ids.IsValidIndex(SlotIndex) || !Stash.IsValidIndex(ItemIndex))
	{
		return EProximaFrontendItemAvailability::NoSlot;
	}
	const FString& SlotId = Ids[SlotIndex];
	const FProximaFrontendItem& Item = Stash[ItemIndex];
	for (const FProximaFrontendSlot& Slot : Slots)
	{
		if (Slot.InstanceId == Item.InstanceId)
		{
			return Slot.SlotId == SlotId ? EProximaFrontendItemAvailability::EquippedHere
				: EProximaFrontendItemAvailability::AssignedElsewhere;
		}
	}
	const FProximaFrontendSupportedSlot* Supported = SupportedSlots.FindByPredicate(
		[&SlotId](const FProximaFrontendSupportedSlot& Slot) { return Slot.SlotId == SlotId; });
	if (!Supported || !Supported->AllowedDefinitionIds.Contains(Item.DefinitionId))
	{
		return EProximaFrontendItemAvailability::Incompatible;
	}
	return EProximaFrontendItemAvailability::Compatible;
}

bool FProximaFrontendProfile::BuildSaveRequest(
	TArray<FProximaGameApiLoadoutSlot>& OutSlots, FString& OutError) const
{
	OutSlots.Reset();
	OutError.Reset();
	if (CatalogVersion.TrimStartAndEnd().IsEmpty() || CatalogVersion.Len() > 128)
	{
		OutError = TEXT("Loadout cannot be saved: the authenticated profile has no valid catalog version.");
		return false;
	}
	for (const FProximaFrontendSlot& Slot : Slots)
	{
		FGuid InstanceId;
		if (Slot.SlotId.IsEmpty() || !FGuid::Parse(Slot.InstanceId, InstanceId) || !InstanceId.IsValid())
		{
			OutSlots.Reset();
			OutError = TEXT("Loadout cannot be saved: the service item ID is not a GUID supported by this client.");
			return false;
		}
		if (!InstanceId.ToString(EGuidFormats::DigitsLower).Equals(Slot.InstanceId, ESearchCase::CaseSensitive))
		{
			OutSlots.Reset();
			OutError = TEXT("Loadout cannot be saved: service item ID does not round-trip through the current bridge.");
			return false;
		}
		FProximaGameApiLoadoutSlot RequestSlot;
		RequestSlot.SlotId = FName(*Slot.SlotId);
		RequestSlot.InstanceId = InstanceId;
		if (!RequestSlot.SlotId.ToString().Equals(Slot.SlotId, ESearchCase::CaseSensitive))
		{
			OutSlots.Reset();
			OutError = TEXT("Loadout cannot be saved: service slot ID does not round-trip through the current bridge.");
			return false;
		}
		OutSlots.Add(RequestSlot);
	}
	return true;
}

bool FProximaFrontendProfile::ConfirmsSavedLoadout(const FProximaFrontendProfile& Submitted) const
{
	if (AccountId.IsEmpty() || AccountId != Submitted.AccountId || CatalogId != Submitted.CatalogId ||
		CatalogVersion != Submitted.CatalogVersion || Revision <= Submitted.Revision || Slots.Num() != Submitted.Slots.Num())
	{
		return false;
	}
	for (const FProximaFrontendSlot& Slot : Submitted.Slots)
	{
		if (!Slots.ContainsByPredicate([&Slot](const FProximaFrontendSlot& Returned)
			{ return Returned.SlotId == Slot.SlotId && Returned.InstanceId == Slot.InstanceId; }))
		{
			return false;
		}
	}
	return true;
}

bool FProximaFrontendMissions::Read(const TSharedPtr<FJsonObject>& Body)
{
	FProximaFrontendMissions Parsed;
	bool bOk = false;
	const TArray<TSharedPtr<FJsonValue>>* MissionValues = nullptr;
	if (!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), Parsed.AccountId) || Parsed.AccountId.TrimStartAndEnd().IsEmpty() || Parsed.AccountId.Len() > 128 ||
		!Body->TryGetStringField(TEXT("provider_id"), Parsed.ProviderId) || Parsed.ProviderId.TrimStartAndEnd().IsEmpty() || Parsed.ProviderId.Len() > 128 ||
		!Body->TryGetArrayField(TEXT("missions"), MissionValues) || !MissionValues || MissionValues->Num() > 4096)
	{
		return false;
	}
	TSet<FString> MissionIds;
	for (const TSharedPtr<FJsonValue>& Value : *MissionValues)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FProximaFrontendMission Mission;
		const TArray<TSharedPtr<FJsonValue>>* Objectives = nullptr;
		if (!Object.IsValid() || !Object->TryGetStringField(TEXT("mission_id"), Mission.MissionId) ||
			Mission.MissionId.TrimStartAndEnd().IsEmpty() || Mission.MissionId.Len() > 128 || MissionIds.Contains(Mission.MissionId) ||
			!Object->TryGetStringField(TEXT("provider_id"), Mission.ProviderId) || Mission.ProviderId != Parsed.ProviderId ||
			!Object->TryGetStringField(TEXT("title"), Mission.Title) || Mission.Title.IsEmpty() ||
			!Object->TryGetStringField(TEXT("status"), Mission.Status) ||
			!Object->TryGetArrayField(TEXT("objectives"), Objectives) || !Objectives || Objectives->Num() > 1024)
		{
			return false;
		}
		const TSharedPtr<FJsonValue>* AvailabilityValue = Object->Values.Find(TEXT("available"));
		if (AvailabilityValue)
		{
			bool bAvailable = false;
			if (!(*AvailabilityValue).IsValid() || (*AvailabilityValue)->Type != EJson::Boolean ||
				!(*AvailabilityValue)->TryGetBool(bAvailable))
			{
				return false;
			}
			Mission.Availability = bAvailable
				? EProximaMissionAvailability::Available
				: EProximaMissionAvailability::Unavailable;
		}
		const TSharedPtr<FJsonValue>* ReasonValue = Object->Values.Find(TEXT("unavailable_reason"));
		if (ReasonValue)
		{
			if (!(*ReasonValue).IsValid())
			{
				return false;
			}
			if ((*ReasonValue)->Type == EJson::Null)
			{
				Mission.UnavailableReason.Reset();
			}
			else if ((*ReasonValue)->Type != EJson::String ||
				!(*ReasonValue)->TryGetString(Mission.UnavailableReason) ||
				Mission.UnavailableReason.TrimStartAndEnd().IsEmpty() || Mission.UnavailableReason.Len() > 128)
			{
				return false;
			}
		}
		if (Mission.Availability == EProximaMissionAvailability::Unavailable &&
			Mission.UnavailableReason.IsEmpty())
		{
			Mission.UnavailableReason = TEXT("PROVIDER_UNAVAILABLE_REASON_UNSPECIFIED");
		}
		if (Mission.Availability == EProximaMissionAvailability::Unknown)
		{
			Mission.UnavailableReason = Mission.UnavailableReason.IsEmpty()
				? TEXT("AVAILABILITY_UNKNOWN") : Mission.UnavailableReason;
		}
		MissionIds.Add(Mission.MissionId);
		for (const TSharedPtr<FJsonValue>& Objective : *Objectives)
		{
			FString Description;
			if (!Objective.IsValid() || !Objective->TryGetString(Description))
			{
				const TSharedPtr<FJsonObject> Detail = Objective.IsValid() ? Objective->AsObject() : nullptr;
				if (!Detail.IsValid() || !Detail->TryGetStringField(TEXT("description"), Description))
				{
					Description = TEXT("Objective details unavailable in this client.");
				}
				else
				{
					double Committed = 0;
					double Required = 0;
					if (Detail->TryGetNumberField(TEXT("committed_count"), Committed) &&
						Detail->TryGetNumberField(TEXT("required_count"), Required) &&
						FMath::IsFinite(Committed) && FMath::IsFinite(Required) &&
						Committed >= 0 && Required > 0 && Committed <= MAX_int32 && Required <= MAX_int32 &&
						FMath::FloorToDouble(Committed) == Committed && FMath::FloorToDouble(Required) == Required)
					{
						Description += FString::Printf(TEXT(" (%d/%d)"), static_cast<int32>(Committed), static_cast<int32>(Required));
					}
				}
			}
			Mission.Objectives.Add(MoveTemp(Description));
		}
		Parsed.Missions.Add(MoveTemp(Mission));
	}
	const TSharedPtr<FJsonObject>* EmbeddedProbation = nullptr;
	if (Body->TryGetObjectField(TEXT("security_probation"), EmbeddedProbation) &&
		EmbeddedProbation && EmbeddedProbation->IsValid())
	{
		if (Parsed.EmbeddedSecurityStatus.ReadProbationObject(*EmbeddedProbation))
		{
			Parsed.bHasSecurityProbation = true;
		}
	}
	*this = MoveTemp(Parsed);
	return true;
}

bool FProximaFrontendMissions::MatchesProvider(const FString& ExpectedProviderId) const
{
	return !AccountId.TrimStartAndEnd().IsEmpty() && !ExpectedProviderId.TrimStartAndEnd().IsEmpty() &&
		ProviderId == ExpectedProviderId && !Missions.ContainsByPredicate([&ExpectedProviderId](const FProximaFrontendMission& Mission)
		{
			return Mission.ProviderId != ExpectedProviderId;
		});
}

bool FProximaMissionReceipt::Read(const TSharedPtr<FJsonObject>& Body,
	const FString& ExpectedAccountId, const FString& ExpectedMissionId)
{
	*this = FProximaMissionReceipt();
	bool bOk = false;
	bool bAccepted = false;
	bool bReplay = false;
	FString AccountId;
	FString MissionId;
	FString Reason;
	const TSharedPtr<FJsonObject>* Receipt = nullptr;
	if (!Body.IsValid() || ExpectedAccountId.IsEmpty() || ExpectedMissionId.IsEmpty() ||
		!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), AccountId) || AccountId != ExpectedAccountId ||
		!Body->TryGetStringField(TEXT("mission_id"), MissionId) || MissionId != ExpectedMissionId ||
		!Body->HasTypedField<EJson::Boolean>(TEXT("replayed")) ||
		!Body->TryGetBoolField(TEXT("replayed"), bReplay) ||
		!Body->TryGetObjectField(TEXT("receipt"), Receipt) || !Receipt || !Receipt->IsValid() ||
		!(*Receipt)->HasTypedField<EJson::Boolean>(TEXT("accepted")) ||
		!(*Receipt)->TryGetBoolField(TEXT("accepted"), bAccepted))
	{
		return false;
	}
	if (bAccepted)
	{
		FString GoalId;
		const TSharedPtr<FJsonValue>* ReasonValue = (*Receipt)->Values.Find(TEXT("reason"));
		if (!(*Receipt)->TryGetStringField(TEXT("goalId"), GoalId) || GoalId.TrimStartAndEnd().IsEmpty() || GoalId.Len() > 128)
		{
			return false;
		}
		if (!ReasonValue || !ReasonValue->IsValid() || (*ReasonValue)->Type != EJson::Null)
		{
			return false;
		}
		Outcome = EProximaMissionReceiptOutcome::Accepted;
	}
	else
	{
		if (!(*Receipt)->TryGetStringField(TEXT("reason"), Reason) ||
			Reason.TrimStartAndEnd().IsEmpty() || Reason.Len() > 128)
		{
			return false;
		}
		Outcome = EProximaMissionReceiptOutcome::Denied;
		DenialReason = MoveTemp(Reason);
	}
	bReplayed = bReplay;
	return true;
}

bool FProximaFrontendSecurityStatus::ReadProbationObject(const TSharedPtr<FJsonObject>& Details)
{
	Probation = EProximaFrontendProbation::Unknown;
	ConsequenceId.Reset();
	Effect.Reset();
	RecoveryRequirement.Reset();
	if (!Details.IsValid())
	{
		return false;
	}

	auto HasText = [&Details](const TCHAR* Key, FString& Out)
	{
		return Details->TryGetStringField(Key, Out) && !Out.TrimStartAndEnd().IsEmpty() && Out.Len() <= 128;
	};
	auto IsNull = [&Details](const TCHAR* Key)
	{
		const TSharedPtr<FJsonValue>* Value = Details->Values.Find(Key);
		return Value && Value->IsValid() && (*Value)->Type == EJson::Null;
	};
	auto IsCanonicalRaid = [](const FString& Text)
	{
		FGuid Id;
		return FGuid::ParseExact(Text, EGuidFormats::DigitsLower, Id) && Id.IsValid() &&
			Id.ToString(EGuidFormats::DigitsLower).Equals(Text, ESearchCase::CaseSensitive);
	};
	auto IsTimestamp = [](const FString& Text)
	{
		FDateTime Timestamp;
		return FDateTime::ParseIso8601(*Text, Timestamp);
	};

	// Canonical game-api schema using status + recovery_condition.
	FString Status;
	FString ParsedEffect;
	FString Recovery;
	if (Details->TryGetStringField(TEXT("status"), Status))
	{
		const bool bHasRecovery = Details->TryGetStringField(TEXT("recovery_condition"), Recovery) ||
			Details->TryGetStringField(TEXT("recovery_requirement"), Recovery);
		if (!Details->TryGetStringField(TEXT("effect"), ParsedEffect) || !bHasRecovery ||
			Recovery != TEXT("SUCCESSFUL_EXTRACTION_IN_LATER_RAID"))
		{
			return false;
		}
		FString Consequence;
		FString SourceEvent;
		FString SourceRaid;
		FString SourceInstance;
		FString StartedAt;
		FString ClearedInstance;
		FString ClearedAt;
		const bool bHasSource = HasText(TEXT("consequence_id"), Consequence) &&
			HasText(TEXT("source_event_id"), SourceEvent) && HasText(TEXT("source_raid_id"), SourceRaid) &&
			HasText(TEXT("source_raid_instance_id"), SourceInstance) && IsCanonicalRaid(SourceInstance) &&
			HasText(TEXT("started_at"), StartedAt) && IsTimestamp(StartedAt);
		const bool bNoSource = IsNull(TEXT("consequence_id")) && IsNull(TEXT("source_event_id")) &&
			IsNull(TEXT("source_raid_id")) && IsNull(TEXT("source_raid_instance_id")) && IsNull(TEXT("started_at"));
		const bool bNoClearance = IsNull(TEXT("cleared_in_raid_instance_id")) && IsNull(TEXT("cleared_at"));
		const bool bClearedLater = HasText(TEXT("cleared_in_raid_instance_id"), ClearedInstance) &&
			IsCanonicalRaid(ClearedInstance) && HasText(TEXT("cleared_at"), ClearedAt) &&
			IsTimestamp(ClearedAt) && ClearedInstance != SourceInstance;
		if (Status == TEXT("ACTIVE") && ParsedEffect == TEXT("MISSION_ACCEPTANCE_SUSPENDED"))
		{
			if (bHasSource && bNoClearance)
			{
				Probation = EProximaFrontendProbation::Active;
				ConsequenceId = MoveTemp(Consequence);
				Effect = MoveTemp(ParsedEffect);
				RecoveryRequirement = MoveTemp(Recovery);
				return true;
			}
		}
		if (Status == TEXT("CLEARED") && ParsedEffect == TEXT("NONE"))
		{
			if ((bNoSource && bNoClearance) || (bHasSource && bClearedLater))
			{
				Probation = EProximaFrontendProbation::Cleared;
				ConsequenceId = MoveTemp(Consequence);
				Effect = MoveTemp(ParsedEffect);
				RecoveryRequirement = MoveTemp(Recovery);
				return true;
			}
		}
		return false;
	}

	// Alternate compact security_probation schema using boolean active + recovery_requirement.
	bool bActive = false;
	if (!Details->HasTypedField<EJson::Boolean>(TEXT("active")) ||
		!Details->TryGetBoolField(TEXT("active"), bActive))
	{
		return false;
	}
	FString Consequence;
	Details->TryGetStringField(TEXT("consequence_id"), Consequence);
	Details->TryGetStringField(TEXT("effect"), ParsedEffect);
	if (!Details->TryGetStringField(TEXT("recovery_requirement"), Recovery))
	{
		Details->TryGetStringField(TEXT("recovery_condition"), Recovery);
	}
	if (bActive)
	{
		if (!ParsedEffect.IsEmpty() && ParsedEffect != TEXT("MISSION_ACCEPTANCE_SUSPENDED"))
		{
			return false;
		}
		Probation = EProximaFrontendProbation::Active;
		ConsequenceId = MoveTemp(Consequence);
		Effect = ParsedEffect.IsEmpty() ? FString(TEXT("MISSION_ACCEPTANCE_SUSPENDED")) : MoveTemp(ParsedEffect);
		RecoveryRequirement = Recovery.IsEmpty() ? FString(TEXT("SUCCESSFUL_EXTRACTION_IN_LATER_RAID")) : MoveTemp(Recovery);
		return true;
	}
	if (!ParsedEffect.IsEmpty() && ParsedEffect != TEXT("NONE"))
	{
		return false;
	}
	Probation = EProximaFrontendProbation::Cleared;
	ConsequenceId = MoveTemp(Consequence);
	Effect = TEXT("NONE");
	RecoveryRequirement = MoveTemp(Recovery);
	return true;
}

bool FProximaFrontendSecurityStatus::Read(const TSharedPtr<FJsonObject>& Body, const FString& ExpectedAccountId)
{
	Probation = EProximaFrontendProbation::Unknown;
	ConsequenceId.Reset();
	Effect.Reset();
	RecoveryRequirement.Reset();
	IncidentCount = 0;

	bool bOk = false;
	FString AccountId;
	const TSharedPtr<FJsonObject>* Details = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Incidents = nullptr;
	if (!Body.IsValid() || ExpectedAccountId.TrimStartAndEnd().IsEmpty() ||
		!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetStringField(TEXT("account_id"), AccountId) || AccountId != ExpectedAccountId ||
		!Body->TryGetArrayField(TEXT("incidents"), Incidents) || !Incidents)
	{
		return false;
	}
	const bool bHasDetails =
		(Body->TryGetObjectField(TEXT("probation"), Details) && Details && Details->IsValid()) ||
		(Body->TryGetObjectField(TEXT("security_probation"), Details) && Details && Details->IsValid());
	if (!bHasDetails || !ReadProbationObject(*Details))
	{
		Probation = EProximaFrontendProbation::Unknown;
		return false;
	}
	IncidentCount = Incidents->Num();
	return true;
}
