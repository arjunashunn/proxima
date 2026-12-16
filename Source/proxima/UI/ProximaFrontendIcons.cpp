#include "UI/ProximaFrontendIcons.h"

#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "GameFramework/HUD.h"
#include "Misc/PackageName.h"
#include "UI/ProximaFrontendData.h"

namespace
{
	FString SanitizeIconKeyForAssetName(const FString& IconKey)
	{
		return IconKey.Replace(TEXT("."), TEXT("_"));
	}

	bool TryGetBadgeStyle(const FString& Category, const TCHAR*& OutCode, FLinearColor& OutFill, FLinearColor& OutAccent)
	{
		if (Category.Equals(TEXT("weapon"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("WPN");
			OutFill = FLinearColor(0.18f, 0.11f, 0.06f, 1.0f);
			OutAccent = FLinearColor(0.95f, 0.63f, 0.24f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("ammunition"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("AMO");
			OutFill = FLinearColor(0.16f, 0.14f, 0.06f, 1.0f);
			OutAccent = FLinearColor(0.92f, 0.78f, 0.30f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("utility"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("UTL");
			OutFill = FLinearColor(0.06f, 0.15f, 0.18f, 1.0f);
			OutAccent = FLinearColor(0.32f, 0.80f, 0.92f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("medical"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("MED");
			OutFill = FLinearColor(0.06f, 0.18f, 0.13f, 1.0f);
			OutAccent = FLinearColor(0.28f, 0.88f, 0.58f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("mission_record"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("DOC");
			OutFill = FLinearColor(0.14f, 0.11f, 0.18f, 1.0f);
			OutAccent = FLinearColor(0.76f, 0.62f, 0.96f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("salvage"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("SLV");
			OutFill = FLinearColor(0.10f, 0.13f, 0.15f, 1.0f);
			OutAccent = FLinearColor(0.60f, 0.74f, 0.80f, 1.0f);
			return true;
		}
		OutCode = TEXT("ITM");
		OutFill = FLinearColor(0.09f, 0.11f, 0.12f, 1.0f);
		OutAccent = FLinearColor(0.55f, 0.64f, 0.68f, 1.0f);
		return false;
	}
}

bool FProximaFrontendIconContract::Matches(const FString& CatalogId, const FString& CatalogVersion,
	const FString& ManifestId, const FString& ManifestVersion)
{
	return CatalogId.Equals(TEXT("proxima.shipboard.first_playable"), ESearchCase::CaseSensitive) &&
		CatalogVersion.Equals(TEXT("1.0.0"), ESearchCase::CaseSensitive) &&
		ManifestId.Equals(TEXT("proxima.shipboard.item_icons"), ESearchCase::CaseSensitive) &&
		ManifestVersion.Equals(TEXT("1.2.0"), ESearchCase::CaseSensitive);
}

UProximaFrontendIconRegistry::UProximaFrontendIconRegistry()
{
	PrimaryComponentTick.bCanEverTick = false;

	// Vetted native allowlist covering all 11 items from content/game/icons/icon-manifest.json (v1.2.0).
	RegisterApprovedAllowlistAsset(TEXT("shipboard.weapon.pressure_rivet_carbine"),
		TEXT("icon.shipboard.pressure_rivet_carbine.v1"), TEXT("pressure_rivet_carbine"), TEXT("PressureRivetCarbine"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.ammo.captive_bolt_round"),
		TEXT("icon.shipboard.captive_bolt_round.v1"), TEXT("captive_bolt_round"), TEXT("CaptiveBoltRound"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.equipment.handlamp"),
		TEXT("icon.shipboard.handlamp.v1"), TEXT("handlamp"), TEXT("Handlamp"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.medical.seal_patch"),
		TEXT("icon.shipboard.seal_patch.v1"), TEXT("seal_patch"), TEXT("SealPatch"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.filter_cartridge"),
		TEXT("icon.shipboard.filter_cartridge.v1"), TEXT("filter_cartridge"), TEXT("FilterCartridge"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.cable_spool"),
		TEXT("icon.shipboard.cable_spool.v1"), TEXT("cable_spool"), TEXT("CableSpool"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.maintenance_manifest"),
		TEXT("icon.shipboard.maintenance_manifest.v1"), TEXT("maintenance_manifest"), TEXT("MaintenanceManifest"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.transit_manifest"),
		TEXT("icon.shipboard.transit_manifest.v1"), TEXT("transit_manifest"), TEXT("TransitManifest"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.reclamation_record"),
		TEXT("icon.shipboard.reclamation_record.v1"), TEXT("reclamation_record"), TEXT("ReclamationRecord"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.ceramic_rivet_cache"),
		TEXT("icon.shipboard.ceramic_rivet_cache.v1"), TEXT("ceramic_rivet_cache"), TEXT("CeramicRivetCache"));
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.recovered_lithium_cell"),
		TEXT("icon.shipboard.recovered_lithium_cell.v1"), TEXT("recovered_lithium_cell"), TEXT("RecoveredLithiumCell"));
}

void UProximaFrontendIconRegistry::RegisterApprovedAllowlistAsset(const FString& DefinitionId,
	const FString& IconKey, const FString& ItemToken, const FString& PascalName)
{
	FProximaApprovedIconEntry Entry;
	Entry.DefinitionId = DefinitionId;
	Entry.IconKey = IconKey;
	Entry.ManifestVersion = TEXT("1.2.0");

	const FString SanitizedKey = SanitizeIconKeyForAssetName(IconKey);
	Entry.CandidateAssetPaths.Add(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *SanitizedKey, *SanitizedKey));
	Entry.CandidateAssetPaths.Add(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *ItemToken, *ItemToken));
	Entry.CandidateAssetPaths.Add(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *PascalName, *PascalName));
	Entry.CandidateAssetPaths.Add(FString::Printf(TEXT("/Game/ShipArt/ItemIcons/Shipboard/T_Icon_%s.T_Icon_%s"), *PascalName, *PascalName));
	Entries.Add(MoveTemp(Entry));
}

void UProximaFrontendIconRegistry::RegisterApprovedIcon(
	const FString& DefinitionId, const FString& IconKey, const FString& ManifestVersion, UTexture2D* Texture)
{
	if (!IsValid(Texture) || DefinitionId.IsEmpty() || IconKey.IsEmpty() || ManifestVersion.IsEmpty())
	{
		return;
	}
	HeldTextures.AddUnique(Texture);
	for (FProximaApprovedIconEntry& Existing : Entries)
	{
		if (Existing.DefinitionId.Equals(DefinitionId, ESearchCase::CaseSensitive) &&
			Existing.IconKey.Equals(IconKey, ESearchCase::CaseSensitive) &&
			Existing.ManifestVersion.Equals(ManifestVersion, ESearchCase::CaseSensitive))
		{
			Existing.Texture = Texture;
			Existing.bLoadAttempted = true;
			return;
		}
	}
	FProximaApprovedIconEntry Entry;
	Entry.DefinitionId = DefinitionId;
	Entry.IconKey = IconKey;
	Entry.ManifestVersion = ManifestVersion;
	Entry.Texture = Texture;
	Entry.bLoadAttempted = true;
	Entries.Add(MoveTemp(Entry));
}

UTexture2D* UProximaFrontendIconRegistry::ResolveEntryTexture(const FProximaApprovedIconEntry& Entry) const
{
	if (Entry.Texture.IsValid())
	{
		return Entry.Texture.Get();
	}
	if (Entry.bLoadAttempted)
	{
		return nullptr;
	}
	Entry.bLoadAttempted = true;
	for (const FString& ObjectPath : Entry.CandidateAssetPaths)
	{
		const FString PackagePath = FPackageName::ObjectPathToPackageName(ObjectPath);
		if (!FPackageName::IsValidLongPackageName(PackagePath) || !FPackageName::DoesPackageExist(PackagePath))
		{
			continue;
		}
		if (UTexture2D* Loaded = LoadObject<UTexture2D>(nullptr, *ObjectPath))
		{
			HeldTextures.AddUnique(Loaded);
			Entry.Texture = Loaded;
			return Loaded;
		}
	}
	return nullptr;
}

UTexture2D* UProximaFrontendIconRegistry::Resolve(
	const FProximaFrontendProfile& Profile, const FString& DefinitionId) const
{
	if (!FProximaFrontendIconContract::Matches(Profile.CatalogId, Profile.CatalogVersion,
		Profile.IconManifestId, Profile.IconManifestVersion))
	{
		return nullptr;
	}
	const FString* Key = Profile.ItemIconKeys.Find(DefinitionId);
	if (!Key)
	{
		return nullptr;
	}
	for (const FProximaApprovedIconEntry& Entry : Entries)
	{
		if (Entry.DefinitionId.Equals(DefinitionId, ESearchCase::CaseSensitive) &&
			Entry.IconKey.Equals(*Key, ESearchCase::CaseSensitive) &&
			Entry.ManifestVersion.Equals(Profile.IconManifestVersion, ESearchCase::CaseSensitive))
		{
			return ResolveEntryTexture(Entry);
		}
	}
	return nullptr;
}

UTexture2D* UProximaFrontendIconRegistry::ResolveForRaidDefinition(FName DefinitionId) const
{
	if (DefinitionId.IsNone())
	{
		return nullptr;
	}
	const FString DefinitionText = DefinitionId.ToString();
	for (const FProximaApprovedIconEntry& Entry : Entries)
	{
		if (Entry.DefinitionId.Equals(DefinitionText, ESearchCase::CaseSensitive) &&
			Entry.ManifestVersion.Equals(TEXT("1.2.0"), ESearchCase::CaseSensitive))
		{
			return ResolveEntryTexture(Entry);
		}
	}
	return nullptr;
}

bool UProximaFrontendIconRegistry::HasAllowlistEntry(const FString& DefinitionId, const FString& IconKey) const
{
	return Entries.ContainsByPredicate([&](const FProximaApprovedIconEntry& Entry)
	{
		return Entry.DefinitionId.Equals(DefinitionId, ESearchCase::CaseSensitive) &&
			Entry.IconKey.Equals(IconKey, ESearchCase::CaseSensitive) &&
			Entry.ManifestVersion.Equals(TEXT("1.2.0"), ESearchCase::CaseSensitive) &&
			!Entry.CandidateAssetPaths.IsEmpty();
	});
}

FString UProximaFrontendIconRegistry::GetPrimaryAssetPath(const FString& DefinitionId) const
{
	for (const FProximaApprovedIconEntry& Entry : Entries)
	{
		if (Entry.DefinitionId.Equals(DefinitionId, ESearchCase::CaseSensitive) &&
			!Entry.CandidateAssetPaths.IsEmpty())
		{
			return Entry.CandidateAssetPaths[0];
		}
	}
	return FString();
}

FString UProximaFrontendIconRegistry::FriendlyShipboardDisplayName(FName DefinitionId)
{
	const FString Id = DefinitionId.ToString();
	if (Id == TEXT("shipboard.weapon.pressure_rivet_carbine")) return TEXT("Pressure Rivet Carbine");
	if (Id == TEXT("shipboard.ammo.captive_bolt_round")) return TEXT("Captive Bolt Round");
	if (Id == TEXT("shipboard.equipment.handlamp")) return TEXT("Inspection Handlamp");
	if (Id == TEXT("shipboard.medical.seal_patch")) return TEXT("Pressure Seal Patch");
	if (Id == TEXT("shipboard.salvage.filter_cartridge")) return TEXT("Particulate Filter Cartridge");
	if (Id == TEXT("shipboard.salvage.cable_spool")) return TEXT("Insulated Service Cable");
	if (Id == TEXT("shipboard.mission.maintenance_manifest")) return TEXT("Maintenance Work Manifest");
	if (Id == TEXT("shipboard.mission.transit_manifest")) return TEXT("Transit Route Manifest");
	if (Id == TEXT("shipboard.mission.reclamation_record")) return TEXT("Reclamation Batch Record");
	if (Id == TEXT("shipboard.salvage.ceramic_rivet_cache")) return TEXT("Ceramic Rivet Cache");
	if (Id == TEXT("shipboard.salvage.recovered_lithium_cell")) return TEXT("Recovered Lithium Cell");
	return Id;
}

FString UProximaFrontendIconRegistry::FriendlyShipboardCategory(const FString& DefinitionId, const FString& CategoryHint)
{
	if (!CategoryHint.IsEmpty())
	{
		return CategoryHint;
	}
	if (DefinitionId.Contains(TEXT(".weapon."))) return TEXT("weapon");
	if (DefinitionId.Contains(TEXT(".ammo."))) return TEXT("ammunition");
	if (DefinitionId.Contains(TEXT(".equipment."))) return TEXT("utility");
	if (DefinitionId.Contains(TEXT(".medical."))) return TEXT("medical");
	if (DefinitionId.Contains(TEXT(".mission."))) return TEXT("mission_record");
	if (DefinitionId.Contains(TEXT(".salvage."))) return TEXT("salvage");
	return FString();
}

void UProximaFrontendIconRegistry::DrawItemIconOrBadge(AHUD& HUD, UFont& Font, UTexture2D* Icon,
	const FString& DefinitionId, const FString& CategoryHint, float X, float Y, float Size)
{
	if (Size <= 4.0f)
	{
		return;
	}
	const FString Category = FriendlyShipboardCategory(DefinitionId, CategoryHint);
	const TCHAR* Code = TEXT("ITM");
	FLinearColor Fill;
	FLinearColor Accent;
	TryGetBadgeStyle(Category, Code, Fill, Accent);

	HUD.DrawRect(FLinearColor(0.020f, 0.032f, 0.040f, 0.95f), X, Y, Size, Size);
	HUD.DrawRect(Accent, X, Y, Size, 2.0f);
	if (IsValid(Icon))
	{
		const float Pad = FMath::Max(2.0f, Size * 0.08f);
		HUD.DrawTexture(Icon, X + Pad, Y + Pad, Size - Pad * 2.0f, Size - Pad * 2.0f,
			0.0f, 0.0f, 1.0f, 1.0f);
		return;
	}

	HUD.DrawRect(Fill, X + 1.0f, Y + 2.0f, Size - 2.0f, Size - 3.0f);
	HUD.DrawRect(FLinearColor(Accent.R, Accent.G, Accent.B, 0.35f), X, Y + Size - 2.0f, Size, 2.0f);
	const FString BadgeText(Code);
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	HUD.GetTextSize(BadgeText, TextWidth, TextHeight, &Font, 1.0f);
	const float FitScale = (TextWidth > 0.0f && TextHeight > 0.0f)
		? FMath::Min((Size - 6.0f) / TextWidth, (Size * 0.52f) / TextHeight)
		: 0.5f;
	const float DrawW = TextWidth * FitScale;
	const float DrawH = TextHeight * FitScale;
	HUD.DrawText(BadgeText, Accent, X + (Size - DrawW) * 0.5f, Y + (Size - DrawH) * 0.5f, &Font, FitScale);
}
