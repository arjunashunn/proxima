#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaFrontendData.h"
#include "UI/ProximaFrontendHeliosMap.h"
#include "UI/ProximaFrontendIcons.h"
#include "UI/ProximaFrontendViewModel.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	TSharedPtr<FJsonObject> ParseFrontendTestJson(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		return Object;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendIconTest, "Proxima.UI.FrontendIconProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendIconTest::RunTest(const FString& Parameters)
{
	const FString Definition(TEXT("shipboard.equipment.handlamp"));
	const FString Key(TEXT("icon.shipboard.handlamp.v1"));
	TSharedPtr<FJsonObject> Body = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"proxima.shipboard.first_playable\",")
		TEXT("\"catalog_version\":\"1.0.0\",\"icon_manifest_id\":\"proxima.shipboard.item_icons\",")
		TEXT("\"icon_manifest_version\":\"1.2.0\",\"items\":[")
		TEXT("{\"definition_id\":\"shipboard.equipment.handlamp\",\"display_name\":\"Handlamp\",\"icon_key\":\"icon.shipboard.handlamp.v1\"},")
		TEXT("{\"definition_id\":\"other\",\"display_name\":\"Other\",\"icon_key\":null}]}"));
	if (!TestTrue(TEXT("Icon test response is parsed"), Body.IsValid()))
	{
		return false;
	}
	FProximaFrontendCatalog Catalog;
	TestTrue(TEXT("Bound catalog and nullable icon projection parse"), Catalog.Read(Body));
	TestTrue(TEXT("Opaque key is retained for its item"),
		Catalog.ItemIconKeys.Num() == 1 && Catalog.ItemIconKeys.FindRef(Definition) == Key);
	FProximaFrontendProfile Profile;
	Profile.AccountId = TEXT("account");
	Profile.CatalogId = TEXT("proxima.shipboard.first_playable");
	Profile.CatalogVersion = TEXT("1.0.0");
	TestTrue(TEXT("Matching account and catalog bind icon metadata"), Profile.ApplyCatalog(Catalog));
	UProximaFrontendIconRegistry* Registry = NewObject<UProximaFrontendIconRegistry>();
	UTexture2D* Texture = NewObject<UTexture2D>();
	if (!TestNotNull(TEXT("Icon registry exists"), Registry) || !TestNotNull(TEXT("Test texture exists"), Texture))
	{
		return false;
	}
	TestEqual(TEXT("Native icon allowlist covers all 27 catalog items"), Registry->GetAllowlistCount(), 27);
	TestTrue(TEXT("Handlamp allowlist entry is registered with native Helios Arc UI path"),
		Registry->HasAllowlistEntry(Definition, Key) &&
		Registry->GetPrimaryAssetPath(Definition).StartsWith(TEXT("/Game/UI/")));
	TestTrue(TEXT("Helios AR-7C primary weapon allowlist entry is registered"),
		Registry->HasAllowlistEntry(TEXT("helios.weapon.ar7c"),
			TEXT("icon.helios.weapon.ar7c.v1")));
	TestTrue(TEXT("Primary weapon allowlist entry is registered"),
		Registry->HasAllowlistEntry(TEXT("shipboard.weapon.pressure_rivet_carbine"),
			TEXT("icon.shipboard.pressure_rivet_carbine.v1")));
	TestTrue(TEXT("Recovered lithium cell allowlist entry is registered"),
		Registry->HasAllowlistEntry(TEXT("shipboard.salvage.recovered_lithium_cell"),
			TEXT("icon.shipboard.recovered_lithium_cell.v1")));
	TestNull(TEXT("Unapproved definition has no texture"), Registry->Resolve(Profile, TEXT("shipboard.unapproved.item")));
	Registry->RegisterApprovedIcon(Definition, Key, TEXT("1.1.0"), Texture);
	Profile.IconManifestVersion = TEXT("1.1.0");
	TestNull(TEXT("An older approved texture cannot cross manifest versions even when its key is unchanged"),
		Registry->Resolve(Profile, Definition));
	Profile.IconManifestVersion = TEXT("1.2.0");
	Registry->RegisterApprovedIcon(Definition, Key, TEXT("1.2.0"), Texture);
	TestTrue(TEXT("Exact native allowlist entry resolves"), Registry->Resolve(Profile, Definition) == Texture);
	Profile.CatalogVersion = TEXT("other");
	TestNull(TEXT("Texture cannot cross catalog versions"), Registry->Resolve(Profile, Definition));
	Profile.CatalogVersion = TEXT("1.0.0");
	Profile.ItemIconKeys.Add(Definition, TEXT("icon.shipboard.other.v1"));
	TestNull(TEXT("A different service key cannot select the texture"), Registry->Resolve(Profile, Definition));
	Profile.ItemIconKeys.Add(Definition, Key);
	Profile.ItemIconKeys.Add(TEXT("other"), Key);
	TestNull(TEXT("A different definition cannot select the texture"), Registry->Resolve(Profile, TEXT("other")));
	Profile.ItemIconKeys.Remove(Definition);
	TestNull(TEXT("A missing item key cannot resolve a texture"), Registry->Resolve(Profile, Definition));
	Profile.ItemIconKeys.Add(Definition, Key);
	Profile.IconManifestVersion = TEXT("1.3.0");
	TestNull(TEXT("A different manifest version cannot resolve a texture"), Registry->Resolve(Profile, Definition));
	Profile.IconManifestVersion = TEXT("1.2.0");
	Catalog.AccountId = TEXT("another-account");
	Catalog.ItemIconKeys.Reset();
	TestFalse(TEXT("Another account cannot replace the bound projection"), Profile.ApplyCatalog(Catalog));
	TestTrue(TEXT("Rejected catalog leaves existing projection untouched"), Registry->Resolve(Profile, Definition) == Texture);

	TSharedPtr<FJsonObject> FirstItem = Body->GetArrayField(TEXT("items"))[0]->AsObject();
	TSharedPtr<FJsonObject> SecondItem = Body->GetArrayField(TEXT("items"))[1]->AsObject();
	Body->SetStringField(TEXT("icon_manifest_version"), TEXT("1.1.0"));
	TestTrue(TEXT("An unsupported older manifest retains the text catalog"), Catalog.Read(Body));
	TestTrue(TEXT("An unsupported manifest does not supply icon metadata"),
		Catalog.IconManifestId.IsEmpty() && Catalog.ItemIconKeys.IsEmpty());
	TestTrue(TEXT("A matching catalog replaces stale icon metadata"), Profile.ApplyCatalog(Catalog));
	TestNull(TEXT("Unsupported manifest metadata cannot resolve a texture"),
		Registry->Resolve(Profile, Definition));
	TestEqual(TEXT("An unsupported manifest preserves the item label"),
		Profile.ItemDisplayName(Definition), FString(TEXT("Handlamp")));
	Body->SetStringField(TEXT("icon_manifest_version"), TEXT("9.0.0"));
	TestTrue(TEXT("Unsupported manifest keeps text catalog usable"), Catalog.Read(Body));
	TestTrue(TEXT("Unsupported manifest has no icon metadata"), Catalog.ItemIconKeys.IsEmpty() && Catalog.IconManifestId.IsEmpty());
	Body->SetStringField(TEXT("icon_manifest_version"), TEXT("1.2.0"));
	Body->SetField(TEXT("icon_manifest_id"), MakeShared<FJsonValueNull>());
	TestTrue(TEXT("Null manifest keeps text catalog usable"), Catalog.Read(Body));
	TestTrue(TEXT("Partial null manifest has no icon metadata"), Catalog.ItemIconKeys.IsEmpty() && Catalog.IconManifestId.IsEmpty());
	Body->SetField(TEXT("icon_manifest_version"), MakeShared<FJsonValueNull>());
	TestTrue(TEXT("Unavailable manifest keeps text catalog usable"), Catalog.Read(Body));
	TestTrue(TEXT("Null manifest pair falls back to text"), Catalog.ItemIconKeys.IsEmpty() && Catalog.IconManifestId.IsEmpty());
	Body->SetStringField(TEXT("icon_manifest_id"), TEXT("proxima.shipboard.item_icons"));
	Body->SetStringField(TEXT("icon_manifest_version"), TEXT("1.2.0"));
	Body->SetStringField(TEXT("catalog_id"), TEXT("other-catalog"));
	TestTrue(TEXT("Different catalog still supplies text"), Catalog.Read(Body));
	TestTrue(TEXT("Manifest bound to another catalog cannot provide icons"), Catalog.ItemIconKeys.IsEmpty());
	Body->SetStringField(TEXT("catalog_id"), TEXT("proxima.shipboard.first_playable"));
	FirstItem->SetStringField(TEXT("icon_key"), TEXT("/Game/Untrusted/Texture"));
	TestTrue(TEXT("Invalid icon key does not discard labels"), Catalog.Read(Body));
	TestTrue(TEXT("Asset paths never become icon keys"), Catalog.ItemIconKeys.IsEmpty());
	FirstItem->SetStringField(TEXT("icon_key"), Key);
	SecondItem->SetStringField(TEXT("icon_key"), Key);
	TestTrue(TEXT("Duplicate keys do not discard labels"), Catalog.Read(Body));
	TestTrue(TEXT("Duplicate keys invalidate the complete projection"), Catalog.ItemIconKeys.IsEmpty());
	SecondItem->RemoveField(TEXT("icon_key"));
	TestTrue(TEXT("Partial projection still supplies labels"), Catalog.Read(Body));
	TestTrue(TEXT("Partial projection cannot resolve icons"), Catalog.ItemIconKeys.IsEmpty());
	TestTrue(TEXT("New invalid projection replaces prior icon metadata"), Profile.ApplyCatalog(Catalog));
	TestNull(TEXT("Prior approved icon is cleared after fallback"), Registry->Resolve(Profile, Definition));
	TestEqual(TEXT("Fallback retains text label"), Profile.ItemDisplayName(Definition), FString(TEXT("Handlamp")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendRaidMapsTest, "Proxima.UI.AuthenticatedRaidMaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendRaidMapsTest::RunTest(const FString& Parameters)
{
	FProximaFrontendProfile Profile;
	Profile.AccountId = TEXT("account");
	Profile.CatalogId = TEXT("proxima.shipboard.first_playable");
	Profile.CatalogVersion = TEXT("1.0.0");
	TSharedPtr<FJsonObject> Body = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"proxima.shipboard.first_playable\",")
		TEXT("\"catalog_version\":\"1.0.0\",\"maps\":[")
		TEXT("{\"map_id\":\"ship_maintenance_bay\",\"display_name\":\"Maintenance\"},")
		TEXT("{\"map_id\":\"ship_transit_concourse\",\"display_name\":\"Transit\"},")
		TEXT("{\"map_id\":\"ship_reclamation_plant\",\"display_name\":\"Reclamation\"}]}"));
	if (!TestTrue(TEXT("Raid catalog fixture parses"), Body.IsValid())) { return false; }
	FProximaFrontendRaidMapChoices Choices;
	TestTrue(TEXT("Authenticated matching catalog maps to native ship IDs"), Choices.Read(Body, Profile));
	TestEqual(TEXT("Only authenticated choices are listed"), Choices.Maps.Num(), 3);
	if (Choices.Maps.Num() == 3)
	{
		TestEqual(TEXT("Selected transit ID is retained"), Choices.Maps[1].MapId, FName(TEXT("ship_transit_concourse")));
	}
	Body->SetStringField(TEXT("account_id"), TEXT("other"));
	TestFalse(TEXT("Another account cannot supply map choices"), Choices.Read(Body, Profile));
	Body->SetStringField(TEXT("account_id"), TEXT("account"));
	Body->SetStringField(TEXT("catalog_version"), TEXT("1.0.1"));
	TestFalse(TEXT("A catalog version mismatch fails closed"), Choices.Read(Body, Profile));
	Body->SetStringField(TEXT("catalog_version"), TEXT("1.0.0"));
	TSharedPtr<FJsonObject> First = Body->GetArrayField(TEXT("maps"))[0]->AsObject();
	TSharedPtr<FJsonObject> Second = Body->GetArrayField(TEXT("maps"))[1]->AsObject();
	First->SetStringField(TEXT("map_id"), TEXT("engine_default_planet"));
	TestFalse(TEXT("Unknown or planetary IDs cannot select native paths"), Choices.Read(Body, Profile));
	First->SetStringField(TEXT("map_id"), TEXT("SHIP_MAINTENANCE_BAY"));
	TestFalse(TEXT("Map IDs require exact case"), Choices.Read(Body, Profile));
	First->SetStringField(TEXT("map_id"), TEXT("ship_maintenance_bay"));
	First->SetStringField(TEXT("map_package"), TEXT("/Engine/Maps/Entry"));
	TestFalse(TEXT("Service-provided package paths are rejected"), Choices.Read(Body, Profile));
	First->RemoveField(TEXT("map_package"));
	Second->SetStringField(TEXT("map_id"), TEXT("ship_maintenance_bay"));
	TestFalse(TEXT("Duplicate map IDs fail closed"), Choices.Read(Body, Profile));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaMissionReceiptTest, "Proxima.UI.MissionReceipt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaMissionReceiptTest::RunTest(const FString& Parameters)
{
	TSharedPtr<FJsonObject> Body = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"mission_id\":\"mission\",\"replayed\":false,")
		TEXT("\"receipt\":{\"accepted\":true,\"reason\":null,\"goalId\":\"goal\"}}"));
	if (!TestTrue(TEXT("Receipt fixture parses"), Body.IsValid())) { return false; }
	FProximaMissionReceipt Receipt;
	TestTrue(TEXT("Accepted receipt is confirmed"), Receipt.Read(Body, TEXT("account"), TEXT("mission")) &&
		Receipt.Outcome == EProximaMissionReceiptOutcome::Accepted && !Receipt.bReplayed);
	Body->SetBoolField(TEXT("replayed"), true);
	TestTrue(TEXT("Idempotent replay confirms the prior acceptance"), Receipt.Read(Body, TEXT("account"), TEXT("mission")) &&
		Receipt.Outcome == EProximaMissionReceiptOutcome::Accepted && Receipt.bReplayed &&
		FProximaFrontendViewModel::MissionReceiptText(Receipt).Contains(TEXT("replay")));
	const TSharedPtr<FJsonObject>* Detail = nullptr;
	if (!Body->TryGetObjectField(TEXT("receipt"), Detail) || !Detail || !Detail->IsValid()) { return false; }
	(*Detail)->SetBoolField(TEXT("accepted"), false);
	(*Detail)->SetStringField(TEXT("reason"), TEXT("PrerequisitesNotMet"));
	TestTrue(TEXT("A 200 domain denial remains a denial even on replay"),
		Receipt.Read(Body, TEXT("account"), TEXT("mission")) &&
		Receipt.Outcome == EProximaMissionReceiptOutcome::Denied && Receipt.bReplayed &&
		FProximaFrontendViewModel::MissionReceiptText(Receipt).Contains(TEXT("not accepted")));
	TestFalse(TEXT("Wrong account cannot confirm a receipt"), Receipt.Read(Body, TEXT("other"), TEXT("mission")));
	TestTrue(TEXT("Wrong account clears prior receipt outcome"), Receipt.Outcome == EProximaMissionReceiptOutcome::Unconfirmed);
	TestFalse(TEXT("Wrong mission cannot confirm a receipt"), Receipt.Read(Body, TEXT("account"), TEXT("other")));
	Body->RemoveField(TEXT("replayed"));
	TestFalse(TEXT("Missing replay metadata remains unconfirmed"), Receipt.Read(Body, TEXT("account"), TEXT("mission")));
	Body->SetBoolField(TEXT("replayed"), false);
	(*Detail)->RemoveField(TEXT("accepted"));
	TestFalse(TEXT("Missing domain outcome remains unconfirmed"), Receipt.Read(Body, TEXT("account"), TEXT("mission")));
	FProximaGameApiResponse Timeout;
	TestTrue(TEXT("Timeout does not claim denial or acceptance"),
		FProximaFrontendViewModel::MissionAcceptanceFailure(Timeout).Contains(TEXT("unconfirmed")));
	Timeout.ErrorCode = FName(TEXT("ACCOUNT_IDENTITY_MISMATCH"));
	TestTrue(TEXT("Identity mismatch requires refresh while prior outcome stays unknown"),
		FProximaFrontendViewModel::MissionAcceptanceFailure(Timeout).Contains(TEXT("Refresh")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendDataTest, "Proxima.UI.FrontendServiceData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendDataTest::RunTest(const FString& Parameters)
{
	const FString InstanceId(TEXT("1234567890abcdef1234567890abcdef"));
	const TSharedPtr<FJsonObject> Profile = ParseFrontendTestJson(FString::Printf(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"revision\":4,\"catalog_id\":\"ship\",")
		TEXT("\"catalog_version\":\"ship-v1\",\"stash_capacity_slots\":24,")
		TEXT("\"stash\":[{\"instance_id\":\"%s\",\"definition_id\":\"item\",\"quantity\":2}],")
		TEXT("\"slots\":[{\"slot_id\":\"slot\",\"instance_id\":\"%s\"}],")
		TEXT("\"loadout_items\":[{\"instance_id\":\"%s\",\"definition_id\":\"item\",\"quantity\":2}],")
		TEXT("\"supported_slots\":[{\"slot_id\":\"slot\",\"display_name\":\"Slot\",")
		TEXT("\"allowed_definition_ids\":[\"item\"]},{\"slot_id\":\"empty\",\"display_name\":\"Empty\",")
		TEXT("\"allowed_definition_ids\":[\"item\"]}]}"),
		*InstanceId, *InstanceId, *InstanceId));
	FProximaFrontendProfile Data;
	TestTrue(TEXT("Complete service profile is read"), Data.Read(Profile));
	TestEqual(TEXT("Authenticated profile account is retained"), Data.AccountId, FString(TEXT("account")));
	TestEqual(TEXT("Service catalog version is retained exactly"), Data.CatalogVersion, FString(TEXT("ship-v1")));
	TestEqual(TEXT("Service catalog identity is retained exactly"), Data.CatalogId, FString(TEXT("ship")));
	TestTrue(TEXT("Authoritative stash capacity is retained"), Data.bHasStashCapacity && Data.StashCapacitySlots == 24);
	const TArray<FString> IdOnlyStaging = Data.StagingSummaryLines();
	TestTrue(TEXT("Staging shows item definition IDs rather than inventing labels"),
		IdOnlyStaging.Contains(TEXT("Slot: ID: item")));
	TestTrue(TEXT("Staging distinguishes an unassigned saved slot"),
		IdOnlyStaging.Contains(TEXT("Empty: no item assigned in profile")));
	TestTrue(TEXT("Staging reports profile stash count and capacity"),
		IdOnlyStaging.Contains(TEXT("Stash: 1 instances / 24 slots")));
	TestTrue(TEXT("Staging bounds slot rows and reports hidden slots"),
		Data.StagingSummaryLines(1).Contains(TEXT("1 additional slot(s) not shown")));
	FProximaFrontendProfile UnknownCapacity = Data;
	UnknownCapacity.bHasStashCapacity = false;
	TestTrue(TEXT("Staging preserves unavailable stash capacity"),
		UnknownCapacity.StagingSummaryLines().Contains(TEXT("Stash: 1 instances; capacity unavailable")));
	FProximaFrontendProfile MissingItemDetails = Data;
	MissingItemDetails.Stash.Reset();
	MissingItemDetails.LoadoutItems.Reset();
	TestTrue(TEXT("Staging does not invent details for an assigned item"),
		MissingItemDetails.StagingSummaryLines().Contains(TEXT("Slot: assigned item details unavailable")));
	Profile->RemoveField(TEXT("catalog_version"));
	FProximaFrontendProfile Unversioned;
	TestTrue(TEXT("Older unversioned profiles can still be displayed"), Unversioned.Read(Profile));
	TArray<FProximaGameApiLoadoutSlot> UnversionedSlots;
	FString UnversionedError;
	TestFalse(TEXT("Older unversioned profiles cannot be saved"), Unversioned.BuildSaveRequest(UnversionedSlots, UnversionedError));
	Profile->SetStringField(TEXT("catalog_version"), TEXT("ship-v1"));
	Profile->SetNumberField(TEXT("stash_capacity_slots"), -1);
	TestFalse(TEXT("Invalid capacity is rejected rather than displayed"), Unversioned.Read(Profile));
	Profile->SetNumberField(TEXT("stash_capacity_slots"), 24);
	FProximaFrontendCatalog Catalog;
	TestTrue(TEXT("Authenticated catalog labels are parsed"), Catalog.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"ship\",\"catalog_version\":\"ship-v1\",")
		TEXT("\"items\":[{\"definition_id\":\"item\",\"display_name\":\"Service Item\",\"category\":\"utility\",")
		TEXT("\"description\":\"A single-use adhesive patch for a small suit or glove seal tear.\"}]}"))));
	TestTrue(TEXT("Matching catalog supplies presentation names"), Data.ApplyCatalog(Catalog));
	TestEqual(TEXT("Catalog display name is shown"), Data.ItemDisplayName(TEXT("item")), FString(TEXT("Service Item")));
	TestTrue(TEXT("Staging uses an authenticated catalog label when available"),
		Data.StagingSummaryLines().Contains(TEXT("Slot: Service Item")));
	TestTrue(TEXT("Matching authenticated catalog supplies the item category"),
		Data.ItemCategories.Contains(TEXT("item")) && Data.ItemCategories[TEXT("item")] == TEXT("utility"));
	TestEqual(TEXT("Authored description is retained without inventing a use effect"),
		Data.ItemDescriptions.FindRef(TEXT("item")),
		FString(TEXT("A single-use adhesive patch for a small suit or glove seal tear.")));
	TestEqual(TEXT("Unknown definition remains an ID"), Data.ItemDisplayName(TEXT("unknown")), FString(TEXT("unknown")));
	Catalog.AccountId = TEXT("other-account");
	Catalog.ItemDisplayNames.Add(TEXT("item"), TEXT("Wrong Account"));
	Catalog.ItemDescriptions.Add(TEXT("item"), TEXT("Wrong account description"));
	TestFalse(TEXT("Another account's catalog is rejected"), Data.ApplyCatalog(Catalog));
	TestEqual(TEXT("Rejected catalog cannot overwrite labels"), Data.ItemDisplayName(TEXT("item")), FString(TEXT("Service Item")));
	TestEqual(TEXT("Rejected catalog cannot overwrite descriptions"), Data.ItemDescriptions.FindRef(TEXT("item")),
		FString(TEXT("A single-use adhesive patch for a small suit or glove seal tear.")));
	Catalog.AccountId = TEXT("account");
	Catalog.CatalogVersion = TEXT("other-version");
	TestFalse(TEXT("Another catalog version is rejected"), Data.ApplyCatalog(Catalog));
	TestTrue(TEXT("Rejected catalog cannot overwrite category"), Data.ItemCategories[TEXT("item")] == TEXT("utility"));
	Catalog.CatalogVersion = TEXT("ship-v1");
	Catalog.CatalogId = TEXT("other-catalog");
	TestFalse(TEXT("Another catalog identity is rejected"), Data.ApplyCatalog(Catalog));
	TestFalse(TEXT("Duplicate item definitions make catalog invalid"), Catalog.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"ship\",\"catalog_version\":\"ship-v1\",")
		TEXT("\"items\":[{\"definition_id\":\"item\",\"display_name\":\"One\"},")
		TEXT("{\"definition_id\":\"item\",\"display_name\":\"Two\"}]}"))));
	TestFalse(TEXT("Malformed catalog category is rejected"), Catalog.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"ship\",\"catalog_version\":\"ship-v1\",")
		TEXT("\"items\":[{\"definition_id\":\"item\",\"display_name\":\"Item\",\"category\":3}]}"))));
	TestFalse(TEXT("Malformed catalog description is rejected"), Catalog.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"ship\",\"catalog_version\":\"ship-v1\",")
		TEXT("\"items\":[{\"definition_id\":\"item\",\"display_name\":\"Item\",\"description\":3}]}"))));
	FProximaFrontendCatalog ExtendedCatalog;
	TestTrue(TEXT("Unused icon projection fields do not break text catalog decoding"), ExtendedCatalog.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"catalog_id\":\"ship\",\"catalog_version\":\"ship-v1\",")
		TEXT("\"icon_manifest_id\":\"proxima.shipboard.item_icons\",\"icon_manifest_version\":\"1.2.0\",")
		TEXT("\"items\":[{\"definition_id\":\"item\",\"display_name\":\"Item\",\"icon_key\":\"icon.shipboard.item.v1\"},")
		TEXT("{\"definition_id\":\"other\",\"display_name\":\"Other\",\"icon_key\":null}]}"))));
	TestTrue(TEXT("Extended catalog still supplies authenticated text labels"), Data.ApplyCatalog(ExtendedCatalog));
	TestTrue(TEXT("A matching catalog with no description clears stale descriptions"), Data.ItemDescriptions.IsEmpty());
	TestEqual(TEXT("Icon metadata does not replace item labels"), Data.ItemDisplayName(TEXT("item")), FString(TEXT("Item")));
	TestEqual(TEXT("Service revision is retained"), Data.Revision, int64(4));
	TestEqual(TEXT("Stash is read"), Data.Stash.Num(), 1);
	TestEqual(TEXT("Equipped items are read"), Data.LoadoutItems.Num(), 1);
	TestEqual(TEXT("An empty supported slot can be offered without inventing a name"), Data.EditableSlotIds().Num(), 2);
	TestTrue(TEXT("Equipped item is identified in its current slot"),
		Data.ItemAvailability(0, 0) == EProximaFrontendItemAvailability::EquippedHere);
	TestTrue(TEXT("An item assigned elsewhere cannot be assigned twice"),
		Data.ItemAvailability(1, 0) == EProximaFrontendItemAvailability::AssignedElsewhere);
	TestTrue(TEXT("An invalid slot does not offer assignment"),
		Data.ItemAvailability(4, 0) == EProximaFrontendItemAvailability::NoSlot);
	if (Data.SupportedSlots.IsValidIndex(1) && Data.Slots.IsValidIndex(0))
	{
		const FProximaFrontendSlot OriginalSlot = Data.Slots[0];
		Data.Slots.Reset();
		Data.SupportedSlots[1].AllowedDefinitionIds.Reset();
		TestTrue(TEXT("An item is incompatible without service approval"),
			Data.ItemAvailability(1, 0) == EProximaFrontendItemAvailability::Incompatible);
		Data.SupportedSlots[1].AllowedDefinitionIds.Add(TEXT("item"));
		TestTrue(TEXT("A compatible unassigned item can be equipped"),
			Data.ItemAvailability(1, 0) == EProximaFrontendItemAvailability::Compatible);
		Data.Slots.Add(OriginalSlot);
	}
	TArray<FProximaGameApiLoadoutSlot> Request;
	FString Error;
	TestTrue(TEXT("GUID-based service loadout can be saved"), Data.BuildSaveRequest(Request, Error));
	TestEqual(TEXT("One service slot is included"), Request.Num(), 1);
	FProximaFrontendProfile Submitted = Data;
	FProximaFrontendProfile Returned = Data;
	Returned.Revision++;
	TestTrue(TEXT("A newer matching response confirms the submitted loadout"), Returned.ConfirmsSavedLoadout(Submitted));
	Returned.Revision = Submitted.Revision;
	TestFalse(TEXT("An unchanged revision cannot confirm a save"), Returned.ConfirmsSavedLoadout(Submitted));
	Returned.Revision++;
	Returned.Slots.Reset();
	TestFalse(TEXT("A different returned loadout cannot confirm a save"), Returned.ConfirmsSavedLoadout(Submitted));
	Returned = Data;
	Returned.Revision++;
	Returned.AccountId = TEXT("another-account");
	TestFalse(TEXT("Another account cannot confirm a save"), Returned.ConfirmsSavedLoadout(Submitted));
	Data.CatalogVersion.Reset();
	TestFalse(TEXT("Unversioned profiles cannot submit a loadout"), Data.BuildSaveRequest(Request, Error));
	TestTrue(TEXT("An unversioned save explains the missing catalog"), Error.Contains(TEXT("catalog version")));
	Data.CatalogVersion = TEXT("ship-v1");
	if (Data.Slots.Num() == 1)
	{
		Data.Slots[0].InstanceId = TEXT("1234567890ABCDEF1234567890ABCDEF");
		TestFalse(TEXT("Case-sensitive service IDs are not silently changed"), Data.BuildSaveRequest(Request, Error));
		Data.Slots[0].InstanceId = TEXT("service-non-guid-id");
		TestFalse(TEXT("Unsupported service IDs are not silently changed"), Data.BuildSaveRequest(Request, Error));
		TestTrue(TEXT("Invalid request is cleared"), Request.IsEmpty());
	}
	TestFalse(TEXT("Incomplete success response is rejected"), Data.Read(ParseFrontendTestJson(TEXT("{\"ok\":true}"))));
	TestEqual(TEXT("Invalid response does not partially replace profile"), Data.Revision, int64(4));

	FProximaFrontendMissions Missions;
	TestTrue(TEXT("Provider mission response is read"), Missions.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
		TEXT("{\"mission_id\":\"mission\",\"provider_id\":\"provider\",\"title\":\"Survey\",")
		TEXT("\"status\":\"available\",\"available\":true,\"objectives\":[\"Inspect\",{\"description\":\"Report\"}]}]}"))));
	TestEqual(TEXT("Provider is retained"), Missions.ProviderId, FString(TEXT("provider")));
	TestEqual(TEXT("Provider view account is retained for acceptance precondition"), Missions.AccountId, FString(TEXT("account")));
	TestEqual(TEXT("Mission count is retained"), Missions.Missions.Num(), 1);
	TestTrue(TEXT("A provider view matches the authenticated account and actor provider"), Missions.MatchesProvider(TEXT("provider")));
	TestFalse(TEXT("Another provider's response is rejected"), Missions.MatchesProvider(TEXT("other")));
	Missions.AccountId.Reset();
	TestFalse(TEXT("A provider response without account identity is rejected"), Missions.MatchesProvider(TEXT("provider")));
	Missions.AccountId = TEXT("account");
	if (Missions.Missions.Num() == 1)
	{
		TestEqual(TEXT("Objective text is read from provider"), Missions.Missions[0].Objectives.Num(), 2);
		TestTrue(TEXT("An available provider mission can be accepted"),
			Missions.Missions[0].Availability == EProximaMissionAvailability::Available);
		Missions.Missions[0].ProviderId = TEXT("other");
		TestFalse(TEXT("A mission from another provider is rejected"), Missions.MatchesProvider(TEXT("provider")));
	}
	TestTrue(TEXT("Unavailable missions without a reason remain safely unavailable"), Missions.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
		TEXT("{\"mission_id\":\"mission\",\"provider_id\":\"provider\",\"title\":\"Survey\",")
		TEXT("\"status\":\"Unavailable\",\"available\":false,\"unavailable_reason\":null,\"objectives\":[]}]}"))) &&
		Missions.Missions.Num() == 1 &&
		Missions.Missions[0].Availability == EProximaMissionAvailability::Unavailable &&
		Missions.Missions[0].UnavailableReason == TEXT("PROVIDER_UNAVAILABLE_REASON_UNSPECIFIED"));
	TestTrue(TEXT("Available missions accept a null unavailable reason"), Missions.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
		TEXT("{\"mission_id\":\"mission\",\"provider_id\":\"provider\",\"title\":\"Survey\",")
		TEXT("\"status\":\"available\",\"available\":true,\"unavailable_reason\":null,\"objectives\":[]}]}"))) &&
		Missions.Missions.Num() == 1 &&
		Missions.Missions[0].Availability == EProximaMissionAvailability::Available &&
		Missions.Missions[0].UnavailableReason.IsEmpty());
	TestTrue(TEXT("Probation-gated missions retain the authoritative reason"), Missions.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",")
		TEXT("\"security_probation\":{\"active\":true,\"consequence_id\":\"conseq-1\",")
		TEXT("\"effect\":\"MISSION_ACCEPTANCE_SUSPENDED\",")
		TEXT("\"recovery_requirement\":\"SUCCESSFUL_EXTRACTION_IN_LATER_RAID\"},\"missions\":[")
		TEXT("{\"mission_id\":\"mission\",\"provider_id\":\"provider\",\"title\":\"Survey\",")
		TEXT("\"status\":\"Unavailable\",\"available\":false,\"unavailable_reason\":\"SECURITY_PROBATION_ACTIVE\",")
		TEXT("\"objectives\":[]}]}"))) &&
		Missions.Missions.Num() == 1 &&
		Missions.Missions[0].Availability == EProximaMissionAvailability::Unavailable &&
		Missions.Missions[0].UnavailableReason == TEXT("SECURITY_PROBATION_ACTIVE") &&
		Missions.bHasSecurityProbation &&
		Missions.EmbeddedSecurityStatus.Probation == EProximaFrontendProbation::Active &&
		Missions.EmbeddedSecurityStatus.ConsequenceId == TEXT("conseq-1") &&
		Missions.EmbeddedSecurityStatus.Effect == TEXT("MISSION_ACCEPTANCE_SUSPENDED") &&
		Missions.EmbeddedSecurityStatus.RecoveryRequirement == TEXT("SUCCESSFUL_EXTRACTION_IN_LATER_RAID"));
	TestTrue(TEXT("External missions without availability remain visible as unknown"),
		Missions.Read(ParseFrontendTestJson(
			TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
			TEXT("{\"mission_id\":\"legacy\",\"provider_id\":\"provider\",\"title\":\"Legacy Survey\",")
			TEXT("\"status\":\"available\",\"objectives\":[]}]}"))) &&
		Missions.Missions.Num() == 1 &&
		Missions.Missions[0].Availability == EProximaMissionAvailability::Unknown &&
		Missions.Missions[0].UnavailableReason == TEXT("AVAILABILITY_UNKNOWN"));
	TestTrue(TEXT("Unknown availability remains unknown when the reason is null"),
		Missions.Read(ParseFrontendTestJson(
			TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
			TEXT("{\"mission_id\":\"legacy\",\"provider_id\":\"provider\",\"title\":\"Legacy Survey\",")
			TEXT("\"status\":\"available\",\"unavailable_reason\":null,\"objectives\":[]}]}"))) &&
		Missions.Missions.Num() == 1 &&
		Missions.Missions[0].Availability == EProximaMissionAvailability::Unknown &&
		Missions.Missions[0].UnavailableReason == TEXT("AVAILABILITY_UNKNOWN"));
	TestFalse(TEXT("Malformed supplied availability is rejected"),
		Missions.Read(ParseFrontendTestJson(
			TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
			TEXT("{\"mission_id\":\"bad\",\"provider_id\":\"provider\",\"title\":\"Bad\",")
			TEXT("\"status\":\"available\",\"available\":\"yes\",\"objectives\":[]}]}"))));
	TestFalse(TEXT("Malformed supplied unavailable reason is rejected"),
		Missions.Read(ParseFrontendTestJson(
			TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
			TEXT("{\"mission_id\":\"bad\",\"provider_id\":\"provider\",\"title\":\"Bad\",")
			TEXT("\"status\":\"Unavailable\",\"available\":false,\"unavailable_reason\":42,")
			TEXT("\"objectives\":[]}]}"))));
	TestFalse(TEXT("Missing provider result is not presented as an empty mission list"),
		Missions.Read(ParseFrontendTestJson(TEXT("{\"ok\":true,\"missions\":[]}"))));
	TestFalse(TEXT("Provider views without authenticated account are rejected"),
		Missions.Read(ParseFrontendTestJson(TEXT("{\"ok\":true,\"provider_id\":\"provider\",\"missions\":[]}"))));
	TestFalse(TEXT("Mixed provider identities cannot populate a view"), Missions.Read(ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"provider_id\":\"provider\",\"missions\":[")
		TEXT("{\"mission_id\":\"mission\",\"provider_id\":\"other\",\"title\":\"Survey\",\"status\":\"available\",\"available\":true,\"objectives\":[]}]}"))));

	FProximaFrontendSecurityStatus Security;
	const TSharedPtr<FJsonObject> Active = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"incidents\":[],\"probation\":{")
		TEXT("\"status\":\"ACTIVE\",\"effect\":\"MISSION_ACCEPTANCE_SUSPENDED\",")
		TEXT("\"recovery_condition\":\"SUCCESSFUL_EXTRACTION_IN_LATER_RAID\",")
		TEXT("\"consequence_id\":\"consequence\",\"source_event_id\":\"event\",\"source_raid_id\":\"raid\",")
		TEXT("\"source_raid_instance_id\":\"1234567890abcdef1234567890abcdef\",\"started_at\":\"2026-01-01T00:00:00.000Z\",")
		TEXT("\"cleared_in_raid_instance_id\":null,\"cleared_at\":null}}"));
	TestTrue(TEXT("Authenticated active probation is read"), Security.Read(Active, TEXT("account")) &&
		Security.Probation == EProximaFrontendProbation::Active);
	FProximaFrontendViewModel SecurityModel;
	SecurityModel.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	SecurityModel.bFrontendDataAvailable = true;
	SecurityModel.FrontendMissions.AccountId = TEXT("account");
	SecurityModel.FrontendRequestGeneration = 2;
	FProximaGameApiResponse SecurityResponse;
	SecurityResponse.bSucceeded = true;
	SecurityResponse.Body = Active;
	TestFalse(TEXT("Stale security replies cannot update the current view"),
		SecurityModel.ApplySecurityResponse(SecurityResponse, 1, TEXT("account"), true));
	TestFalse(TEXT("A hidden menu cannot accept security replies"),
		SecurityModel.ApplySecurityResponse(SecurityResponse, 2, TEXT("account"), false));
	TestFalse(TEXT("A different account's request cannot update the current view"),
		SecurityModel.ApplySecurityResponse(SecurityResponse, 2, TEXT("another"), true));
	TestTrue(TEXT("Current matching security reply updates the view"),
		SecurityModel.ApplySecurityResponse(SecurityResponse, 2, TEXT("account"), true) &&
		SecurityModel.SecurityStatus.Probation == EProximaFrontendProbation::Active);
	SecurityResponse.bSucceeded = false;
	TestTrue(TEXT("Failed security refresh does not retain prior active or cleared state"),
		SecurityModel.ApplySecurityResponse(SecurityResponse, 2, TEXT("account"), true) &&
		SecurityModel.SecurityStatus.Probation == EProximaFrontendProbation::Unknown);
	TestFalse(TEXT("A different account cannot supply probation"), Security.Read(Active, TEXT("another")));
	TestTrue(TEXT("Mismatched account resets probation to unknown"), Security.Probation == EProximaFrontendProbation::Unknown);
	const TSharedPtr<FJsonObject> Empty = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"incidents\":[],\"probation\":{")
		TEXT("\"status\":\"CLEARED\",\"effect\":\"NONE\",\"recovery_condition\":\"SUCCESSFUL_EXTRACTION_IN_LATER_RAID\",")
		TEXT("\"consequence_id\":null,\"source_event_id\":null,\"source_raid_id\":null,")
		TEXT("\"source_raid_instance_id\":null,\"started_at\":null,\"cleared_in_raid_instance_id\":null,\"cleared_at\":null}}"));
	TestTrue(TEXT("Service-confirmed absence of probation is read"), Security.Read(Empty, TEXT("account")) &&
		Security.Probation == EProximaFrontendProbation::Cleared);
	const TSharedPtr<FJsonObject>* Details = nullptr;
	if (Active->TryGetObjectField(TEXT("probation"), Details) && Details && Details->IsValid())
	{
		(*Details)->SetStringField(TEXT("status"), TEXT("CLEARED"));
		(*Details)->SetStringField(TEXT("effect"), TEXT("NONE"));
		(*Details)->SetStringField(TEXT("cleared_in_raid_instance_id"), TEXT("1234567890abcdef1234567890abcdef"));
		(*Details)->SetStringField(TEXT("cleared_at"), TEXT("2026-01-02T00:00:00.000Z"));
		TestFalse(TEXT("A same-raid clearance is not displayed as recovered"), Security.Read(Active, TEXT("account")));
		(*Details)->SetStringField(TEXT("cleared_in_raid_instance_id"), TEXT("abcdef1234567890abcdef1234567890"));
		TestTrue(TEXT("A later-raid clearance can be displayed"), Security.Read(Active, TEXT("account")) &&
			Security.Probation == EProximaFrontendProbation::Cleared);
		(*Details)->SetStringField(TEXT("effect"), TEXT("unexpected"));
		TestFalse(TEXT("Unknown effects fail closed"), Security.Read(Active, TEXT("account")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendViewModelTest, "Proxima.UI.FrontendViewModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendViewModelTest::RunTest(const FString& Parameters)
{
	FProximaFrontendViewModel Travel;
	Travel.PrimaryMenuState.Page = EProximaPrimaryMenuPage::Loading;
	Travel.FinishRaidTravelDispatch(true);
	TestTrue(TEXT("Accepted travel remains pending, not loaded"), Travel.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading);
	Travel.FinishRaidTravelDispatch(false);
	TestTrue(TEXT("A false travel dispatch remains unconfirmed and cannot unlock another request"),
		Travel.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading &&
		Travel.PrimaryMenuFeedback.Contains(TEXT("unconfirmed")));
	Travel.bFrontendReturnTravelPending = true;
	Travel.FinishReturnTravelDispatch(false);
	TestTrue(TEXT("A false return dispatch remains unconfirmed"), Travel.bFrontendReturnTravelPending &&
		Travel.PrimaryMenuFeedback.Contains(TEXT("unconfirmed")));
	FProximaFrontendViewModel RaidRequest;
	RaidRequest.BeginRequest(TEXT("profile"));
	const uint64 ProfileGeneration = RaidRequest.FrontendRequestGeneration;
	RaidRequest.BeginRequest(TEXT("raid catalog"));
	const uint64 MapGeneration = RaidRequest.FrontendRequestGeneration;
	RaidRequest.HandleDispatchFailure(false, ProfileGeneration, TEXT("stale profile failure"));
	TestTrue(TEXT("A stale profile dispatch cannot cancel the map-list stage"),
		RaidRequest.IsCurrentRequest(MapGeneration, true));
	RaidRequest.ClearData();
	TestFalse(TEXT("Leaving invalidates a delayed authenticated map response"), RaidRequest.IsCurrentRequest(MapGeneration, true));
	FProximaFrontendViewModel Acceptance;
	Acceptance.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	Acceptance.bFrontendDataAvailable = true;
	FProximaFrontendMission AvailableMission;
	AvailableMission.Availability = EProximaMissionAvailability::Available;
	Acceptance.FrontendMissions.Missions.Add(AvailableMission);
	TestTrue(TEXT("A confirmed available mission can be accepted"), Acceptance.CanAcceptSelectedMission());
	Acceptance.SecurityStatus.Probation = EProximaFrontendProbation::Active;
	TestFalse(TEXT("Confirmed active probation disables mission acceptance"), Acceptance.CanAcceptSelectedMission());
	Acceptance.SecurityStatus.Probation = EProximaFrontendProbation::Cleared;
	Acceptance.FrontendMissions.Missions[0].Availability = EProximaMissionAvailability::Unavailable;
	Acceptance.FrontendMissions.Missions[0].UnavailableReason = TEXT("SECURITY_PROBATION_ACTIVE");
	TestFalse(TEXT("A provider-gated unavailable mission is not accepted"), Acceptance.CanAcceptSelectedMission());
	Acceptance.SecurityStatus.Probation = EProximaFrontendProbation::Unknown;
	Acceptance.FrontendMissions.Missions[0].Availability = EProximaMissionAvailability::Unknown;
	Acceptance.FrontendMissions.Missions[0].UnavailableReason = TEXT("AVAILABILITY_UNKNOWN");
	TestFalse(TEXT("Unknown mission availability does not permit acceptance"), Acceptance.CanAcceptSelectedMission());
	FProximaFrontendViewModel Model;
	Model.PrimaryMenuState.Page = EProximaPrimaryMenuPage::CharacterLoadout;
	Model.BeginRequest(TEXT("waiting"));
	const uint64 ActiveGeneration = Model.FrontendRequestGeneration;
	TestTrue(TEXT("A current visible request can update the view"), Model.IsCurrentRequest(ActiveGeneration, true));
	TestFalse(TEXT("Hidden frontend cannot accept a response"), Model.IsCurrentRequest(ActiveGeneration, false));
	Model.bFrontendDataAvailable = true;
	Model.bFrontendProfileEdited = true;
	Model.FrontendProfile.AccountId = TEXT("account");
	FProximaGameApiResponse Failure;
	Failure.HttpStatus = 409;
	Failure.ErrorCode = FName(TEXT("SECURITY_PROBATION_ACTIVE"));
	TestTrue(TEXT("A probation denial is presented as a denial, not acceptance"),
		FProximaFrontendViewModel::MissionAcceptanceFailure(Failure).Contains(TEXT("probation active")));
	Failure.HttpStatus = 503;
	Failure.ErrorCode = FName(TEXT("SECURITY_PROBATION_UNAVAILABLE"));
	TestTrue(TEXT("Unavailable security state is not presented as cleared"),
		FProximaFrontendViewModel::MissionAcceptanceFailure(Failure).Contains(TEXT("could not be verified")));
	Failure.HttpStatus = 0;
	Failure.ErrorCode = NAME_None;
	Failure.ErrorMessage = TEXT("revision conflict");
	Failure.CorrelationId = TEXT("ref-1");
	Model.ApplyDataResponse(Failure, true, true);
	TestFalse(TEXT("Failure ends the pending request"), Model.bFrontendRequestPending);
	TestFalse(TEXT("A completed request cannot be applied twice"), Model.IsCurrentRequest(ActiveGeneration, true));
	TestTrue(TEXT("A failed save preserves editable profile"), Model.bFrontendDataAvailable && Model.bFrontendProfileEdited);
	TestEqual(TEXT("A failed save retains its account"), Model.FrontendProfile.AccountId, FString(TEXT("account")));
	TestTrue(TEXT("The failure and correlation ID are visible"),
		Model.PrimaryMenuFeedback.Contains(TEXT("revision conflict")) && Model.PrimaryMenuFeedback.Contains(TEXT("ref-1")));
	Model.ApplyDataResponse(Failure, true);
	TestFalse(TEXT("A failed initial load is not presented as available"), Model.bFrontendDataAvailable);
	Model.bFrontendDataAvailable = true;
	FProximaGameApiResponse Invalid;
	Invalid.bSucceeded = true;
	Model.ApplyDataResponse(Invalid, true);
	TestFalse(TEXT("Malformed success does not claim data is available"), Model.bFrontendDataAvailable);
	TestTrue(TEXT("Malformed success reports an error"), Model.PrimaryMenuFeedback.Contains(TEXT("invalid")));
	const uint64 PreviousGeneration = Model.FrontendRequestGeneration;
	Model.ClearData();
	TestTrue(TEXT("Clearing invalidates outstanding callbacks"), Model.FrontendRequestGeneration != PreviousGeneration);
	TestFalse(TEXT("The prior response cannot update the new view"), Model.IsCurrentRequest(ActiveGeneration, true));
	Model.BeginRequest(TEXT("waiting"));
	Model.HandleDispatchFailure(false, ActiveGeneration, TEXT("stale dispatch"));
	TestTrue(TEXT("Stale dispatch failure cannot cancel a newer request"), Model.bFrontendRequestPending);
	Model.HandleDispatchFailure(false, Model.FrontendRequestGeneration, TEXT("not sent"));
	TestTrue(TEXT("Dispatch failure clears pending state and reports the error"),
		!Model.bFrontendRequestPending && Model.PrimaryMenuFeedback == TEXT("not sent"));
	Model.bFrontendDataAvailable = true;
	FProximaFrontendItem Item;
	Item.InstanceId = TEXT("1234567890abcdef1234567890abcdef");
	Item.DefinitionId = TEXT("item");
	Item.Quantity = 1;
	Model.FrontendProfile.Stash.Add(Item);
	FProximaFrontendSupportedSlot Slot;
	Slot.SlotId = TEXT("slot");
	Slot.DisplayName = TEXT("Slot");
	Model.FrontendProfile.SupportedSlots.Add(Slot);
	Model.AdjustSlot(1);
	TestTrue(TEXT("Keyboard stash selection never edits the loadout"),
		Model.SelectedStashItem == 0 && Model.FrontendProfile.Slots.IsEmpty() && !Model.bFrontendProfileEdited);
	Model.AssignStashItem(0);
	TestTrue(TEXT("Unapproved assignment leaves loadout unchanged"),
		Model.FrontendProfile.Slots.IsEmpty() && !Model.bFrontendProfileEdited);
	Model.FrontendProfile.SupportedSlots[0].AllowedDefinitionIds.Add(TEXT("item"));
	Model.AssignStashItem(0);
	TestTrue(TEXT("Approved assignment creates an unsaved edit"),
		Model.FrontendProfile.Slots.Num() == 1 && Model.bFrontendProfileEdited);
	Model.ConfirmedSlots = Model.FrontendProfile.Slots;
	Model.UpdateLoadoutEdited();
	Model.ClearSelectedSlot();
	TestTrue(TEXT("Clearing a confirmed slot creates an unsaved edit"),
		Model.FrontendProfile.Slots.IsEmpty() && Model.bFrontendProfileEdited);
	Model.AssignStashItem(0);
	TestTrue(TEXT("Restoring a confirmed slot clears the dirty state"),
		Model.FrontendProfile.Slots.Num() == 1 && !Model.bFrontendProfileEdited);
	Model.bFrontendRequestPending = true;
	Model.ClearSelectedSlot();
	TestTrue(TEXT("Pending requests prevent clear"), Model.FrontendProfile.Slots.Num() == 1);
	Model.bFrontendRequestPending = false;
	for (int32 Index = 0; Index < 7; ++Index) { Model.FrontendProfile.Stash.Add(Item); }
	Model.PrimaryMenuState.SelectedOption = Model.FrontendProfile.EditableSlotIds().Num();
	Model.SelectedStashItem = INDEX_NONE;
	for (int32 Index = 0; Index < 8; ++Index) { Model.AdjustSlot(1); }
	TestEqual(TEXT("Controller stash scrolling stops at the last full page"), Model.FrontendItemOffset, 2);
	for (int32 Index = 0; Index < 8; ++Index) { Model.AdjustSlot(-1); }
	TestEqual(TEXT("Controller stash scrolling returns to the first page"), Model.FrontendItemOffset, 0);
	Model.PrimaryMenuState.SelectedOption = 0;
	Model.SelectedStashItem = 0;
	FProximaGameApiResponse Saved;
	Saved.bSucceeded = true;
	Saved.Body = ParseFrontendTestJson(
		TEXT("{\"ok\":true,\"account_id\":\"account\",\"revision\":2,")
		TEXT("\"stash\":[{\"instance_id\":\"1234567890abcdef1234567890abcdef\",\"definition_id\":\"item\",\"quantity\":1}],")
		TEXT("\"slots\":[{\"slot_id\":\"slot\",\"instance_id\":\"1234567890abcdef1234567890abcdef\"}],")
		TEXT("\"loadout_items\":[],\"supported_slots\":[{\"slot_id\":\"slot\",\"display_name\":\"Slot\",")
		TEXT("\"allowed_definition_ids\":[\"item\"]}]}"));
	Model.ApplyDataResponse(Saved, true, true);
	TestTrue(TEXT("Confirmed save preserves slot and stash focus by identity"),
		Model.PrimaryMenuState.SelectedOption == 0 && Model.SelectedStashItem == 0 && !Model.bFrontendProfileEdited);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaHeliosVisualAssetRegistryTest, "Proxima.UI.HeliosVendorsAndGearIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaHeliosVisualAssetRegistryTest::RunTest(const FString& Parameters)
{
	// 1. Canonical 5 Helios Arc Vendors
	const TArray<FProximaHeliosVendorInfo>& Vendors = FProximaHeliosMapRegistry::GetAllVendors();
	TestEqual(TEXT("Exactly 5 canonical Helios Arc vendors are registered"), Vendors.Num(), 5);
	for (const FProximaHeliosVendorInfo& Vendor : Vendors)
	{
		const FString PortraitPath(Vendor.PortraitAssetPath);
		const FString LocationPath(Vendor.LocationAssetPath);
		TestTrue(FString::Printf(TEXT("Vendor %s has valid /Game/UI/Vendors portrait path"), Vendor.VendorId),
			PortraitPath.StartsWith(TEXT("/Game/UI/Vendors/T_Vendor_")) && PortraitPath.Contains(TEXT("_Portrait")));
		TestTrue(FString::Printf(TEXT("Vendor %s has valid /Game/UI/Vendors location path"), Vendor.VendorId),
			LocationPath.StartsWith(TEXT("/Game/UI/Vendors/T_Vendor_")) && LocationPath.Contains(TEXT("_Location")));
		TestTrue(FString::Printf(TEXT("Vendor %s has non-empty bio and services"), Vendor.VendorId),
			FCString::Strlen(Vendor.Bio) > 10 && FCString::Strlen(Vendor.ServicesSummary) > 5);
	}
	TestNotNull(TEXT("Dr. Elara Vey resolves by vendor_id"), FProximaHeliosMapRegistry::FindVendorById(TEXT("elara_vey")));
	TestNotNull(TEXT("Tamsin Reyes resolves by vendor_id"), FProximaHeliosMapRegistry::FindVendorById(TEXT("tamsin_reyes")));

	// 2. Canonical 43 Helios Arc Equipment Gear Icons + Category Fallbacks
	struct FGearMappingExpectation
	{
		const TCHAR* DefinitionId;
		const TCHAR* AssetStem;
	};
	const FGearMappingExpectation CanonicalGear[] = {
		{ TEXT("helios.weapon.ar7c"),                  TEXT("T_Gear_Weapon_AR7C") },
		{ TEXT("helios.weapon.kx9"),                   TEXT("T_Gear_Weapon_KX9") },
		{ TEXT("helios.weapon.br47"),                  TEXT("T_Gear_Weapon_BR47") },
		{ TEXT("helios.weapon.dm1_762"),               TEXT("T_Gear_Weapon_DM1_762") },
		{ TEXT("helios.weapon.mcs12"),                 TEXT("T_Gear_Weapon_MCS12") },
		{ TEXT("helios.weapon.lr9s"),                  TEXT("T_Gear_Weapon_LR9S") },
		{ TEXT("helios.weapon.hmg556"),                TEXT("T_Gear_Weapon_HMG556") },
		{ TEXT("helios.weapon.cp9"),                   TEXT("T_Gear_Weapon_CP9") },
		{ TEXT("helios.weapon.cp45"),                  TEXT("T_Gear_Weapon_CP45") },
		{ TEXT("helios.attachment.red_dot"),           TEXT("T_Gear_Attach_RedDot") },
		{ TEXT("helios.attachment.holographic"),       TEXT("T_Gear_Attach_Holographic") },
		{ TEXT("helios.attachment.magnified_optic"),   TEXT("T_Gear_Attach_MagnifiedOptic") },
		{ TEXT("helios.attachment.suppressor"),        TEXT("T_Gear_Attach_Suppressor") },
		{ TEXT("helios.attachment.muzzle_brake"),      TEXT("T_Gear_Attach_MuzzleBrake") },
		{ TEXT("helios.attachment.vertical_grip"),     TEXT("T_Gear_Attach_VerticalGrip") },
		{ TEXT("helios.attachment.angled_grip"),       TEXT("T_Gear_Attach_AngledGrip") },
		{ TEXT("helios.attachment.weapon_light"),      TEXT("T_Gear_Attach_WeaponLight") },
		{ TEXT("helios.attachment.ir_laser"),          TEXT("T_Gear_Attach_IRLaser") },
		{ TEXT("helios.magazine.stanag_30"),           TEXT("T_Gear_Mag_STANAG") },
		{ TEXT("helios.magazine.ak_30"),               TEXT("T_Gear_Mag_AK") },
		{ TEXT("helios.magazine.sr25_20"),             TEXT("T_Gear_Mag_SR25") },
		{ TEXT("helios.magazine.smg_30"),              TEXT("T_Gear_Mag_SMG") },
		{ TEXT("helios.magazine.pistol_9mm_17"),       TEXT("T_Gear_Mag_Pistol9mm") },
		{ TEXT("helios.magazine.pistol_45_10"),        TEXT("T_Gear_Mag_Pistol45") },
		{ TEXT("helios.magazine.shotgun_8"),           TEXT("T_Gear_Mag_Shotgun") },
		{ TEXT("helios.magazine.lmg_box_100"),         TEXT("T_Gear_Mag_LMGBox") },
		{ TEXT("helios.ammo.556x45_fmj"),              TEXT("T_Gear_Ammo_556x45") },
		{ TEXT("helios.ammo.762x39_fmj"),              TEXT("T_Gear_Ammo_762x39") },
		{ TEXT("helios.ammo.762x51_fmj"),              TEXT("T_Gear_Ammo_762x51") },
		{ TEXT("helios.ammo.9x19_fmj"),                TEXT("T_Gear_Ammo_9x19") },
		{ TEXT("helios.ammo.45acp_fmj"),               TEXT("T_Gear_Ammo_45ACP") },
		{ TEXT("helios.ammo.338lm_match"),             TEXT("T_Gear_Ammo_338LM") },
		{ TEXT("helios.ammo.12ga_buck"),               TEXT("T_Gear_Ammo_12Ga") },
		{ TEXT("helios.armor.light_rig"),              TEXT("T_Gear_Armor_LightRig") },
		{ TEXT("helios.armor.medium_carrier"),         TEXT("T_Gear_Armor_MediumCarrier") },
		{ TEXT("helios.armor.heavy_carrier"),          TEXT("T_Gear_Armor_HeavyCarrier") },
		{ TEXT("helios.helmet.base_bump"),             TEXT("T_Gear_Helmet_Base") },
		{ TEXT("helios.helmet.tactical_ballistic"),    TEXT("T_Gear_Helmet_Tactical") },
		{ TEXT("helios.helmet.heavy_enforcer"),        TEXT("T_Gear_Helmet_Heavy") },
		{ TEXT("helios.headset.ear_plugs"),            TEXT("T_Gear_Headset_EarPlugs") },
		{ TEXT("helios.headset.passive_earmuff"),      TEXT("T_Gear_Headset_PassiveEarmuff") },
		{ TEXT("helios.headset.electronic_earmuff"),   TEXT("T_Gear_Headset_ElectronicEarmuff") },
		{ TEXT("helios.headset.comms_headset"),        TEXT("T_Gear_Headset_CommsHeadset") }
	};
	TestEqual(TEXT("All 43 canonical Helios equipment entries are tested"), static_cast<int32>(UE_ARRAY_COUNT(CanonicalGear)), 43);
	for (const FGearMappingExpectation& Pair : CanonicalGear)
	{
		const FString Resolved = UProximaFrontendIconRegistry::ResolveHeliosGearAssetPath(Pair.DefinitionId);
		const FString Expected = FString::Printf(TEXT("/Game/UI/Equipment/%s.%s"), Pair.AssetStem, Pair.AssetStem);
		TestEqual(FString::Printf(TEXT("Gear icon mapping for %s"), Pair.DefinitionId), Resolved, Expected);
	}
	TestEqual(TEXT("Weapon category fallback maps to AR-7C"),
		UProximaFrontendIconRegistry::ResolveHeliosGearAssetPath(TEXT("custom.item"), TEXT("weapon")),
		FString(TEXT("/Game/UI/Equipment/T_Gear_Weapon_AR7C.T_Gear_Weapon_AR7C")));
	TestEqual(TEXT("Armor category fallback maps to Medium Carrier"),
		UProximaFrontendIconRegistry::ResolveHeliosGearAssetPath(TEXT("custom.item"), TEXT("armor")),
		FString(TEXT("/Game/UI/Equipment/T_Gear_Armor_MediumCarrier.T_Gear_Armor_MediumCarrier")));
	TestEqual(TEXT("Operator studio fallback maps to T_Gear_Operator_Front"),
		FProximaHeliosMapRegistry::GetOperatorFallbackPortraitPath(),
		FString(TEXT("/Game/UI/Equipment/T_Gear_Operator_Front.T_Gear_Operator_Front")));

	// 3. Quest Giver & Faction Card Portrait Resolution
	FString GiverName;
	const TArray<FString> IvenPaths = FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
		TEXT("proxima.shipboard-operations"), FString(), TEXT("ship_maintenance_bay"), GiverName);
	TestTrue(TEXT("Iven Daro resolves to Civilian Maintenance portrait"),
		GiverName == TEXT("Iven Daro") && IvenPaths.Num() > 0 && IvenPaths[0].Contains(TEXT("T_NPC_Civilian_Maintenance")));
	const TArray<FString> ElaraPaths = FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
		TEXT("faction.medical_corps"), TEXT("Medical Corps"), TEXT("ship_medbay_quarantine"), GiverName);
	TestTrue(TEXT("Medical Corps resolves to Dr. Elara Vey portrait"),
		GiverName == TEXT("Dr. Elara Vey") && ElaraPaths.Num() > 0 && ElaraPaths[0].Contains(TEXT("T_Vendor_elara_vey_Portrait")));
	const TArray<FString> SecFactionPaths = FProximaHeliosMapRegistry::ResolveFactionCardPaths(
		TEXT("faction.hull_security_directorate"), TEXT("Hull Security Directorate"));
	TestTrue(TEXT("Hull Security Directorate resolves to Security faction card"),
		SecFactionPaths.Num() > 0 && SecFactionPaths[0].Contains(TEXT("T_NPC_Faction_Security")));
	return true;
}

#endif
