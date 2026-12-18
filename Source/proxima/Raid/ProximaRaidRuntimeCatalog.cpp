#include "Raid/ProximaRaidRuntimeCatalog.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FProximaRaidRuntimeCatalog::CanComposeEncounters(
	FName MapId, bool bResumedAdmission, FString& OutFailure) const
{
	OutFailure.Reset();
	if (!bResumedAdmission) return true;
	OutFailure = TEXT("Resumed encounters require deterministic NPC and equipment identity seeds.");
	if (!Document.IsValid()) return false;
	for (const TCHAR* Collection : {TEXT("encounters"), TEXT("npc_providers")})
	{
		const bool bIsEncounters = FCString::Strcmp(Collection, TEXT("encounters")) == 0;
		const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
		if (!Document->TryGetArrayField(Collection, Records) || !Records) return false;
		for (const TSharedPtr<FJsonValue>& Value : *Records)
		{
			const TSharedPtr<FJsonObject> Record = Value.IsValid() ? Value->AsObject() : nullptr;
			FString RecordMap;
			bool bEnabled = false;
			if (!Record.IsValid() ||
				!Record->TryGetStringField(bIsEncounters ? TEXT("map_id") : TEXT("area_id"), RecordMap) ||
				!Record->TryGetBoolField(TEXT("spawn_enabled"), bEnabled)) return false;
			if (RecordMap == MapId.ToString() && bEnabled)
			{
				if (IsRunningDedicatedServer())
				{
					OutFailure = TEXT("Resumed encounters on dedicated server require persistent NPC identity recovery.");
					return false;
				}
				FString PrimarySeed;
				FString SecondarySeed;
				const bool bHasDeterministicSeed = bIsEncounters
					? (Record->TryGetStringField(TEXT("encounter_id"), PrimarySeed) && !PrimarySeed.TrimStartAndEnd().IsEmpty() &&
						Record->TryGetStringField(TEXT("npc_entity_seed"), SecondarySeed) && !SecondarySeed.TrimStartAndEnd().IsEmpty())
					: (Record->TryGetStringField(TEXT("provider_id"), PrimarySeed) && !PrimarySeed.TrimStartAndEnd().IsEmpty() &&
						Record->TryGetStringField(TEXT("npc_provider_id"), SecondarySeed) && !SecondarySeed.TrimStartAndEnd().IsEmpty());
				if (!bHasDeterministicSeed)
				{
					return false;
				}
			}
		}
	}
	OutFailure.Reset();
	return true;
}

namespace
{
	bool Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Min, double Max,
		double& Out, bool bInteger = false)
	{
		return Object.IsValid() && Object->HasTypedField<EJson::Number>(Key) &&
			Object->TryGetNumberField(Key, Out) && FMath::IsFinite(Out) &&
			Out >= Min && Out <= Max && (!bInteger || FMath::FloorToDouble(Out) == Out);
	}

	bool Text(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out)
	{
		return Object.IsValid() && Object->TryGetStringField(Key, Out) &&
			!Out.IsEmpty() && Out.Len() <= 128 && Out == Out.TrimStartAndEnd();
	}
}

bool FProximaRaidRuntimeCatalog::Load(FProximaRaidRuntimeCatalog& OutCatalog, FString& OutFailure)
{
	FString Json;
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("game"), TEXT("shipboard-catalog.json"));
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		OutCatalog = FProximaRaidRuntimeCatalog();
		OutFailure = TEXT("Canonical shipboard catalog is missing.");
		return false;
	}
	if (!Parse(Json, OutCatalog, OutFailure)) return false;
	if (!FProximaPlayerHealthPolicy::Load(OutCatalog.CatalogId, OutCatalog.CatalogVersion,
		OutCatalog.PlayerHealthPolicy, OutFailure))
	{
		OutCatalog = FProximaRaidRuntimeCatalog();
		return false;
	}
	return true;
}

bool FProximaRaidRuntimeCatalog::Parse(const FString& Json, FProximaRaidRuntimeCatalog& OutCatalog, FString& OutFailure)
{
	OutCatalog = FProximaRaidRuntimeCatalog();
	OutFailure = TEXT("Canonical shipboard catalog is missing or invalid.");
	FProximaRaidRuntimeCatalog Parsed;
	double Version = 0;
	double Slots = 0;
	FString CatalogId;
	FString CatalogVersion;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Parsed.Document) ||
		!Number(Parsed.Document, TEXT("schema_version"), 1, 1, Version, true) ||
		!Text(Parsed.Document, TEXT("catalog_id"), CatalogId) ||
		!Text(Parsed.Document, TEXT("catalog_version"), CatalogVersion) ||
		!Number(Parsed.Document, TEXT("stash_capacity_slots"), 1, 100, Slots, true))
	{
		return false;
	}
	Parsed.InventorySlots = static_cast<int32>(Slots);
	Parsed.CatalogId = CatalogId;
	Parsed.CatalogVersion = CatalogVersion;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Parsed.Document->TryGetArrayField(TEXT("items"), Items) || !Items || Items->IsEmpty()) return false;
	for (const TSharedPtr<FJsonValue>& Value : *Items)
	{
		const TSharedPtr<FJsonObject> Item = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Id;
		double MaxStack = 0;
		if (!Text(Item, TEXT("definition_id"), Id) ||
			FName(*Id).IsNone() ||
			!Number(Item, TEXT("max_stack_quantity"), 1, MAX_int32, MaxStack, true) ||
			Parsed.ItemLimits.Contains(FName(*Id))) return false;
		Parsed.ItemLimits.Add(FName(*Id), static_cast<int32>(MaxStack));
		Parsed.CanonicalItemIds.Add(FName(*Id), Id);
		if (!Item->HasField(TEXT("weapon")) || Item->HasTypedField<EJson::Null>(TEXT("weapon"))) continue;
		const TSharedPtr<FJsonObject>* WeaponObject = nullptr;
		if (!Item->TryGetObjectField(TEXT("weapon"), WeaponObject) || !WeaponObject || !WeaponObject->IsValid())
		{
			OutFailure = FString::Printf(TEXT("Catalog item '%s' has a malformed weapon object."), *Id);
			return false;
		}
		const TSharedPtr<FJsonObject>& Weapon = *WeaponObject;
		FProximaCatalogWeapon Configuration;
		Configuration.DefinitionId = FName(*Id);
		FString AmmoId, Channel, Rewind;
		double Capacity = 0, Initial = 0, Interval = 0, Reload = 0, Range = 0, Damage = 0, Transactions = 0;
		bool bTrace = false, bNoMitigation = false;
		if (MaxStack != 1 || !Text(Weapon, TEXT("ammo_definition_id"), AmmoId) ||
			!Number(Weapon, TEXT("capacity"), 1, 1000, Capacity, true) ||
			!Number(Weapon, TEXT("initial_ammo"), 0, Capacity, Initial, true) ||
			!Number(Weapon, TEXT("fire_interval"), 0.01, 60, Interval) ||
			!Number(Weapon, TEXT("reload_duration"), 0.01, 60, Reload) ||
			!Number(Weapon, TEXT("range"), 1, 100000, Range) ||
			!Number(Weapon, TEXT("damage"), 0.01, 10000, Damage) ||
			!Number(Weapon, TEXT("max_shot_transactions"), 1, 100000, Transactions, true) ||
			!Text(Weapon, TEXT("channel"), Channel) || Channel != TEXT("ECC_Visibility") ||
			!Text(Weapon, TEXT("rewind_policy"), Rewind) || Rewind != TEXT("none") ||
			!Weapon->TryGetBoolField(TEXT("approved_trace_policy"), bTrace) || !bTrace ||
			!Weapon->TryGetBoolField(TEXT("no_mitigation"), bNoMitigation) || !bNoMitigation)
		{
			OutFailure = FString::Printf(TEXT("Catalog weapon '%s' failed parameter validation."), *Id);
			return false;
		}
		Configuration.AmmoDefinitionId = FName(*AmmoId);
		Configuration.Capacity = static_cast<int32>(Capacity);
		Configuration.InitialAmmo = static_cast<int32>(Initial);
		Configuration.MaxTransactions = static_cast<int32>(Transactions);
		Configuration.FireInterval = Interval;
		Configuration.ReloadDuration = Reload;
		Configuration.Range = Range;
		Configuration.Damage = Damage;
		Parsed.Weapons.Add(Configuration.DefinitionId, Configuration);
	}
	if (Parsed.Weapons.IsEmpty())
	{
		OutFailure = TEXT("Canonical shipboard catalog defines no approved weapons.");
		return false;
	}
	for (const auto& Weapon : Parsed.Weapons)
	{
		if (!Parsed.ItemLimits.Contains(Weapon.Value.AmmoDefinitionId))
		{
			OutFailure = FString::Printf(TEXT("Catalog weapon '%s' references unknown ammo definition '%s'."),
				*Weapon.Key.ToString(), *Weapon.Value.AmmoDefinitionId.ToString());
			return false;
		}
	}
	FString SelectedSlot;
	const TArray<TSharedPtr<FJsonValue>>* SlotsArray = nullptr;
	if (!Text(Parsed.Document, TEXT("selected_weapon_slot_id"), SelectedSlot) ||
		!Parsed.Document->TryGetArrayField(TEXT("equipment_slots"), SlotsArray) || !SlotsArray) return false;
	Parsed.SelectedWeaponSlotId = FName(*SelectedSlot);
	for (const TSharedPtr<FJsonValue>& Value : *SlotsArray)
	{
		const TSharedPtr<FJsonObject> Slot = Value.IsValid() ? Value->AsObject() : nullptr;
		FString SlotId;
		const TArray<TSharedPtr<FJsonValue>>* Definitions = nullptr;
		if (!Text(Slot, TEXT("slot_id"), SlotId) || Parsed.SlotDefinitions.Contains(FName(*SlotId)) ||
			!Slot->TryGetArrayField(TEXT("allowed_definition_ids"), Definitions) || !Definitions || Definitions->IsEmpty()) return false;
		TSet<FName> Allowed;
		for (const TSharedPtr<FJsonValue>& Definition : *Definitions)
		{
			FString Id;
			if (!Definition.IsValid() || !Definition->TryGetString(Id) ||
				!Parsed.ItemLimits.Contains(FName(*Id)) || Allowed.Contains(FName(*Id))) return false;
			Allowed.Add(FName(*Id));
		}
		Parsed.SlotDefinitions.Add(FName(*SlotId), MoveTemp(Allowed));
	}
	const TSet<FName>* PrimaryDefinitions = Parsed.SlotDefinitions.Find(Parsed.SelectedWeaponSlotId);
	if (!PrimaryDefinitions || PrimaryDefinitions->IsEmpty()) return false;
	for (const FName Definition : *PrimaryDefinitions)
	{
		if (!Parsed.Weapons.Contains(Definition)) return false;
	}
	const TSharedPtr<FJsonObject>* LootPolicy = nullptr;
	const TSharedPtr<FJsonObject>* Interaction = nullptr;
	double Range = 0, Burst = 0, Rate = 0;
	if (!Parsed.Document->TryGetObjectField(TEXT("loot_policy"), LootPolicy) || !LootPolicy || !LootPolicy->IsValid() ||
		!(*LootPolicy)->TryGetObjectField(TEXT("interaction"), Interaction) || !Interaction || !Interaction->IsValid() ||
		!Number(*Interaction, TEXT("max_range_cm"), 1, 1000, Range) ||
		!Number(*Interaction, TEXT("request_burst_capacity"), 1, 100, Burst) ||
		!Number(*Interaction, TEXT("requests_per_second"), 0.01, 100, Rate)) return false;
	Parsed.InteractionRange = Range;
	Parsed.RequestBurstCapacity = Burst;
	Parsed.RequestsPerSecond = Rate;

	const TArray<TSharedPtr<FJsonValue>>* Extractions = nullptr;
	if (!Parsed.Document->TryGetArrayField(TEXT("extractions"), Extractions) || !Extractions || Extractions->IsEmpty()) return false;
	TSet<FString> EndpointIds;
	TSet<FString> MarkerKeys;
	for (const TSharedPtr<FJsonValue>& Value : *Extractions)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Map, Marker, Endpoint, Policy;
		double Radius = 0, Hold = 0;
		FProximaRaidMapOption MapOption;
		if (!Text(Object, TEXT("map_id"), Map) || !Text(Object, TEXT("marker_id"), Marker) ||
			!Text(Object, TEXT("endpoint_id"), Endpoint) ||
			!Text(Object, TEXT("availability_policy"), Policy) || Policy != TEXT("server_validated") ||
			!Number(Object, TEXT("radius_cm"), 1, 1000, Radius) ||
			!Number(Object, TEXT("hold_seconds"), 0.1, 300, Hold) ||
			!UProximaRaidMapCatalog::TryGetRaidMapOption(FName(*Map), MapOption) ||
			EndpointIds.Contains(Endpoint) || MarkerKeys.Contains(Map + TEXT("|") + Marker)) return false;
		EndpointIds.Add(Endpoint);
		MarkerKeys.Add(Map + TEXT("|") + Marker);
		FProximaCatalogExtraction Entry;
		Entry.MapId = FName(*Map);
		Entry.MarkerId = FName(*Marker);
		Entry.EndpointId = Endpoint;
		Entry.Radius = Radius;
		Entry.HoldSeconds = Hold;
		Parsed.Extractions.Add(Entry);
	}
	OutCatalog = MoveTemp(Parsed);
	OutFailure.Reset();
	return true;
}

bool FProximaRaidRuntimeCatalog::ConfigureExtractionEndpoints(UWorld* World, FName MapId, FString& OutFailure) const
{
	OutFailure = TEXT("Authored extraction endpoint markers do not match the canonical catalog.");
	if (!World || !World->GetAuthGameMode()) return false;
	if (const auto* Previous = ConfiguredExtractionZones.Find(MapId))
	{
		for (const TWeakObjectPtr<AProximaExtractionZone>& Zone : *Previous)
			if (Zone.IsValid()) Zone->SetAvailable(false);
	}
	ConfiguredExtractionZones.Remove(MapId);
	TArray<AProximaExtractionZone*> Validated;
	const FName AreaTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
	for (const FProximaCatalogExtraction& Entry : Extractions)
	{
		if (Entry.MapId != MapId) continue;
		const FName MarkerTag(*FString::Printf(TEXT("ShipMarker.%s"), *Entry.MarkerId.ToString()));
		AProximaExtractionZone* Match = nullptr;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (!It->ActorHasTag(AreaTag) || !It->ActorHasTag(MarkerTag)) continue;
			if (Match || !Cast<AProximaExtractionZone>(*It)) return false;
			Match = Cast<AProximaExtractionZone>(*It);
		}
		if (!IsValid(Match) || !Match->HasAuthority() || Match->EndpointId.Value != Entry.EndpointId ||
			!FMath::IsNearlyEqual(Match->ZoneRadius, Entry.Radius) ||
			!FMath::IsNearlyEqual(Match->HoldDurationSeconds, Entry.HoldSeconds) ||
			!IsValid(Match->TriggerVolume) || !Match->TriggerVolume->IsRegistered() ||
			Match->TriggerVolume->GetOwner() != Match ||
			(Match->TriggerVolume->GetCollisionEnabled() != ECollisionEnabled::QueryOnly &&
				Match->TriggerVolume->GetCollisionEnabled() != ECollisionEnabled::QueryAndPhysics) ||
			!FMath::IsNearlyEqual(Match->TriggerVolume->GetScaledSphereRadius(), Entry.Radius) ||
			!Match->TriggerVolume->GetGenerateOverlapEvents() ||
			Match->TriggerVolume->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Overlap) return false;
		Validated.Add(Match);
	}
	if (Validated.IsEmpty()) return false;
	for (AProximaExtractionZone* Zone : Validated)
	{
		Zone->SetAvailable(true);
		ConfiguredExtractionZones.FindOrAdd(MapId).Add(Zone);
	}
	OutFailure.Reset();
	return true;
}

bool FProximaRaidRuntimeCatalog::IsConfiguredExtractionZone(FName MapId, const AProximaExtractionZone* Zone) const
{
	const auto* Configured = ConfiguredExtractionZones.Find(MapId);
	return IsValid(Zone) && Configured && Configured->ContainsByPredicate(
		[Zone](const TWeakObjectPtr<AProximaExtractionZone>& Candidate) { return Candidate.Get() == Zone; });
}
