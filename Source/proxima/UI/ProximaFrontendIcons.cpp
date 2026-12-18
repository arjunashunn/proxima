#include "UI/ProximaFrontendIcons.h"

#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "GameFramework/HUD.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "UI/ProximaFrontendData.h"

namespace
{
	FString SanitizeIconKeyForAssetName(const FString& IconKey)
	{
		return IconKey.Replace(TEXT("."), TEXT("_"));
	}

	FString HeliosGearPath(const TCHAR* AssetStem)
	{
		return FString::Printf(TEXT("/Game/UI/Equipment/%s.%s"), AssetStem, AssetStem);
	}

	FString HeliosLootPath(const TCHAR* AssetStem)
	{
		return FString::Printf(TEXT("/Game/UI/Lootables/%s.%s"), AssetStem, AssetStem);
	}

	FString HeliosContainerPath(const TCHAR* AssetStem)
	{
		return FString::Printf(TEXT("/Game/UI/Containers/%s.%s"), AssetStem, AssetStem);
	}

	FString HeliosNpcPath(const TCHAR* AssetStem)
	{
		return FString::Printf(TEXT("/Game/UI/NPCs/%s.%s"), AssetStem, AssetStem);
	}

	const TMap<FString, const TCHAR*>& GetCanonicalHeliosGearMap()
	{
		static const TMap<FString, const TCHAR*> ExactMap = []()
		{
			TMap<FString, const TCHAR*> Map;
			Map.Reserve(43);
			// Weapons (9)
			Map.Add(TEXT("helios.weapon.ar7c"),                  TEXT("T_Gear_Weapon_AR7C"));
			Map.Add(TEXT("helios.weapon.kx9"),                   TEXT("T_Gear_Weapon_KX9"));
			Map.Add(TEXT("helios.weapon.br47"),                  TEXT("T_Gear_Weapon_BR47"));
			Map.Add(TEXT("helios.weapon.dm1_762"),               TEXT("T_Gear_Weapon_DM1_762"));
			Map.Add(TEXT("helios.weapon.mcs12"),                 TEXT("T_Gear_Weapon_MCS12"));
			Map.Add(TEXT("helios.weapon.lr9s"),                  TEXT("T_Gear_Weapon_LR9S"));
			Map.Add(TEXT("helios.weapon.hmg556"),                TEXT("T_Gear_Weapon_HMG556"));
			Map.Add(TEXT("helios.weapon.cp9"),                   TEXT("T_Gear_Weapon_CP9"));
			Map.Add(TEXT("helios.weapon.cp45"),                  TEXT("T_Gear_Weapon_CP45"));
			// Attachments (9)
			Map.Add(TEXT("helios.attachment.red_dot"),           TEXT("T_Gear_Attach_RedDot"));
			Map.Add(TEXT("helios.attachment.holographic"),       TEXT("T_Gear_Attach_Holographic"));
			Map.Add(TEXT("helios.attachment.magnified_optic"),   TEXT("T_Gear_Attach_MagnifiedOptic"));
			Map.Add(TEXT("helios.attachment.suppressor"),        TEXT("T_Gear_Attach_Suppressor"));
			Map.Add(TEXT("helios.attachment.muzzle_brake"),      TEXT("T_Gear_Attach_MuzzleBrake"));
			Map.Add(TEXT("helios.attachment.vertical_grip"),     TEXT("T_Gear_Attach_VerticalGrip"));
			Map.Add(TEXT("helios.attachment.angled_grip"),       TEXT("T_Gear_Attach_AngledGrip"));
			Map.Add(TEXT("helios.attachment.weapon_light"),      TEXT("T_Gear_Attach_WeaponLight"));
			Map.Add(TEXT("helios.attachment.ir_laser"),          TEXT("T_Gear_Attach_IRLaser"));
			// Magazines (8)
			Map.Add(TEXT("helios.magazine.stanag_30"),           TEXT("T_Gear_Mag_STANAG"));
			Map.Add(TEXT("helios.magazine.ak_30"),               TEXT("T_Gear_Mag_AK"));
			Map.Add(TEXT("helios.magazine.sr25_20"),             TEXT("T_Gear_Mag_SR25"));
			Map.Add(TEXT("helios.magazine.smg_30"),              TEXT("T_Gear_Mag_SMG"));
			Map.Add(TEXT("helios.magazine.pistol_9mm_17"),       TEXT("T_Gear_Mag_Pistol9mm"));
			Map.Add(TEXT("helios.magazine.pistol_45_10"),        TEXT("T_Gear_Mag_Pistol45"));
			Map.Add(TEXT("helios.magazine.shotgun_8"),           TEXT("T_Gear_Mag_Shotgun"));
			Map.Add(TEXT("helios.magazine.lmg_box_100"),         TEXT("T_Gear_Mag_LMGBox"));
			// Ammunition (7)
			Map.Add(TEXT("helios.ammo.556x45_fmj"),              TEXT("T_Gear_Ammo_556x45"));
			Map.Add(TEXT("helios.ammo.762x39_fmj"),              TEXT("T_Gear_Ammo_762x39"));
			Map.Add(TEXT("helios.ammo.762x51_fmj"),              TEXT("T_Gear_Ammo_762x51"));
			Map.Add(TEXT("helios.ammo.9x19_fmj"),                TEXT("T_Gear_Ammo_9x19"));
			Map.Add(TEXT("helios.ammo.45acp_fmj"),               TEXT("T_Gear_Ammo_45ACP"));
			Map.Add(TEXT("helios.ammo.338lm_match"),             TEXT("T_Gear_Ammo_338LM"));
			Map.Add(TEXT("helios.ammo.12ga_buck"),               TEXT("T_Gear_Ammo_12Ga"));
			// Armor (3)
			Map.Add(TEXT("helios.armor.light_rig"),              TEXT("T_Gear_Armor_LightRig"));
			Map.Add(TEXT("helios.armor.medium_carrier"),         TEXT("T_Gear_Armor_MediumCarrier"));
			Map.Add(TEXT("helios.armor.heavy_carrier"),          TEXT("T_Gear_Armor_HeavyCarrier"));
			// Helmets (3)
			Map.Add(TEXT("helios.helmet.base_bump"),             TEXT("T_Gear_Helmet_Base"));
			Map.Add(TEXT("helios.helmet.tactical_ballistic"),    TEXT("T_Gear_Helmet_Tactical"));
			Map.Add(TEXT("helios.helmet.heavy_enforcer"),        TEXT("T_Gear_Helmet_Heavy"));
			// Headsets (4)
			Map.Add(TEXT("helios.headset.ear_plugs"),            TEXT("T_Gear_Headset_EarPlugs"));
			Map.Add(TEXT("helios.headset.passive_earmuff"),      TEXT("T_Gear_Headset_PassiveEarmuff"));
			Map.Add(TEXT("helios.headset.electronic_earmuff"),   TEXT("T_Gear_Headset_ElectronicEarmuff"));
			Map.Add(TEXT("helios.headset.comms_headset"),        TEXT("T_Gear_Headset_CommsHeadset"));
			return Map;
		}();
		return ExactMap;
	}

	const TCHAR* MatchWeaponGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("lr9s")) || DefLower.Contains(TEXT("sniper")) || DefLower.Contains(TEXT("precision_rifle")) || DefLower.Contains(TEXT("338")))
		{
			return TEXT("T_Gear_Weapon_LR9S");
		}
		if (DefLower.Contains(TEXT("dm1")) || DefLower.Contains(TEXT("gauss_marksman")) || DefLower.Contains(TEXT("marksman")) || DefLower.Contains(TEXT("dmr")))
		{
			return TEXT("T_Gear_Weapon_DM1_762");
		}
		if (DefLower.Contains(TEXT("hmg556")) || DefLower.Contains(TEXT("bulkhead_lmg")) || DefLower.Contains(TEXT("lmg")) || DefLower.Contains(TEXT("machine_gun")))
		{
			return TEXT("T_Gear_Weapon_HMG556");
		}
		if (DefLower.Contains(TEXT("mcs12")) || DefLower.Contains(TEXT("flechette_shotgun")) || DefLower.Contains(TEXT("shotgun")) || DefLower.Contains(TEXT("flechette")))
		{
			return TEXT("T_Gear_Weapon_MCS12");
		}
		if (DefLower.Contains(TEXT("kx9")) || DefLower.Contains(TEXT("coil_smg")) || DefLower.Contains(TEXT("smg")) || DefLower.Contains(TEXT("submachine")))
		{
			return TEXT("T_Gear_Weapon_KX9");
		}
		if (DefLower.Contains(TEXT("br47")) || DefLower.Contains(TEXT("rail_rifle")) || DefLower.Contains(TEXT("plasma_cutter")) || DefLower.Contains(TEXT("battle_rifle")))
		{
			return TEXT("T_Gear_Weapon_BR47");
		}
		if (DefLower.Contains(TEXT("cp45")) || DefLower.Contains(TEXT("45_pistol")) || (DefLower.Contains(TEXT("sidearm")) && DefLower.Contains(TEXT("45"))))
		{
			return TEXT("T_Gear_Weapon_CP45");
		}
		if (DefLower.Contains(TEXT("cp9")) || DefLower.Contains(TEXT("zero_g_sidearm")) || DefLower.Contains(TEXT("pistol")) || DefLower.Contains(TEXT("sidearm")))
		{
			return TEXT("T_Gear_Weapon_CP9");
		}
		return TEXT("T_Gear_Weapon_AR7C");
	}

	const TCHAR* MatchAmmoGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("captive_bolt"))) { return TEXT("T_Gear_Ammo_556x45"); }
		if (DefLower.Contains(TEXT("762x39"))) { return TEXT("T_Gear_Ammo_762x39"); }
		if (DefLower.Contains(TEXT("762x51")) || DefLower.Contains(TEXT("bulkhead_762")) || DefLower.Contains(TEXT("rail_6mm")) || DefLower.Contains(TEXT("762"))) { return TEXT("T_Gear_Ammo_762x51"); }
		if (DefLower.Contains(TEXT("9x19")) || DefLower.Contains(TEXT("zerog_9mm")) || DefLower.Contains(TEXT("coil_47mm")) || DefLower.Contains(TEXT("9mm"))) { return TEXT("T_Gear_Ammo_9x19"); }
		if (DefLower.Contains(TEXT("45acp")) || DefLower.Contains(TEXT("45_acp")) || DefLower.Contains(TEXT("plasma_cell"))) { return TEXT("T_Gear_Ammo_45ACP"); }
		if (DefLower.Contains(TEXT("338")) || DefLower.Contains(TEXT("lapua")) || DefLower.Contains(TEXT("gauss_88mm"))) { return TEXT("T_Gear_Ammo_338LM"); }
		if (DefLower.Contains(TEXT("12ga")) || DefLower.Contains(TEXT("12g")) || DefLower.Contains(TEXT("flechette")) || DefLower.Contains(TEXT("buck")) || DefLower.Contains(TEXT("slug"))) { return TEXT("T_Gear_Ammo_12Ga"); }
		return TEXT("T_Gear_Ammo_556x45");
	}

	const TCHAR* MatchMagazineGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("ak")) || DefLower.Contains(TEXT("762x39"))) { return TEXT("T_Gear_Mag_AK"); }
		if (DefLower.Contains(TEXT("sr25")) || DefLower.Contains(TEXT("762x51")) || DefLower.Contains(TEXT("dmr")) || DefLower.Contains(TEXT("marksman"))) { return TEXT("T_Gear_Mag_SR25"); }
		if (DefLower.Contains(TEXT("smg")) || DefLower.Contains(TEXT("kx9")) || DefLower.Contains(TEXT("coil"))) { return TEXT("T_Gear_Mag_SMG"); }
		if (DefLower.Contains(TEXT("45")) || DefLower.Contains(TEXT("cp45"))) { return TEXT("T_Gear_Mag_Pistol45"); }
		if (DefLower.Contains(TEXT("9mm")) || DefLower.Contains(TEXT("pistol")) || DefLower.Contains(TEXT("cp9")) || DefLower.Contains(TEXT("sidearm"))) { return TEXT("T_Gear_Mag_Pistol9mm"); }
		if (DefLower.Contains(TEXT("shotgun")) || DefLower.Contains(TEXT("shell")) || DefLower.Contains(TEXT("12g"))) { return TEXT("T_Gear_Mag_Shotgun"); }
		if (DefLower.Contains(TEXT("lmg")) || DefLower.Contains(TEXT("box")) || DefLower.Contains(TEXT("belt")) || DefLower.Contains(TEXT("bulkhead"))) { return TEXT("T_Gear_Mag_LMGBox"); }
		return TEXT("T_Gear_Mag_STANAG");
	}

	const TCHAR* MatchAttachmentGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("magazine")) || DefLower.Contains(TEXT(".mag"))) { return MatchMagazineGearStem(DefLower); }
		if (DefLower.Contains(TEXT("thermal")) || DefLower.Contains(TEXT("magnified")) || DefLower.Contains(TEXT("scope")) || DefLower.Contains(TEXT("lco"))) { return TEXT("T_Gear_Attach_MagnifiedOptic"); }
		if (DefLower.Contains(TEXT("holo"))) { return TEXT("T_Gear_Attach_Holographic"); }
		if (DefLower.Contains(TEXT("red_dot")) || DefLower.Contains(TEXT("reflex")) || DefLower.Contains(TEXT("optic"))) { return TEXT("T_Gear_Attach_RedDot"); }
		if (DefLower.Contains(TEXT("suppressor")) || DefLower.Contains(TEXT("silencer")) || DefLower.Contains(TEXT("baffle")) || DefLower.Contains(TEXT("barrel"))) { return TEXT("T_Gear_Attach_Suppressor"); }
		if (DefLower.Contains(TEXT("muzzle")) || DefLower.Contains(TEXT("compensator")) || DefLower.Contains(TEXT("brake"))) { return TEXT("T_Gear_Attach_MuzzleBrake"); }
		if (DefLower.Contains(TEXT("angled")) || DefLower.Contains(TEXT("stock"))) { return TEXT("T_Gear_Attach_AngledGrip"); }
		if (DefLower.Contains(TEXT("vertical")) || DefLower.Contains(TEXT("underbarrel")) || DefLower.Contains(TEXT("foregrip")) || DefLower.Contains(TEXT("grip"))) { return TEXT("T_Gear_Attach_VerticalGrip"); }
		if (DefLower.Contains(TEXT("light")) || DefLower.Contains(TEXT("lamp"))) { return TEXT("T_Gear_Attach_WeaponLight"); }
		if (DefLower.Contains(TEXT("laser")) || DefLower.Contains(TEXT("rail"))) { return TEXT("T_Gear_Attach_IRLaser"); }
		return TEXT("T_Gear_Attach_RedDot");
	}

	const TCHAR* MatchHelmetGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("heavy")) || DefLower.Contains(TEXT("enforcer")) || DefLower.Contains(TEXT("citadel")) || DefLower.Contains(TEXT("class_6")) || DefLower.Contains(TEXT("class6")))
		{
			return TEXT("T_Gear_Helmet_Heavy");
		}
		if (DefLower.Contains(TEXT("base")) || DefLower.Contains(TEXT("bump")) || DefLower.Contains(TEXT("light")))
		{
			return TEXT("T_Gear_Helmet_Base");
		}
		return TEXT("T_Gear_Helmet_Tactical");
	}

	const TCHAR* MatchArmorGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("helmet")) || DefLower.Contains(TEXT("visor")))
		{
			return MatchHelmetGearStem(DefLower);
		}
		if (DefLower.Contains(TEXT("heavy")) || DefLower.Contains(TEXT("exo_brace")) || DefLower.Contains(TEXT("juggernaut")) || DefLower.Contains(TEXT("class6")) || DefLower.Contains(TEXT("class_6")))
		{
			return TEXT("T_Gear_Armor_HeavyCarrier");
		}
		if (DefLower.Contains(TEXT("light")) || DefLower.Contains(TEXT("scout")) || DefLower.Contains(TEXT("chest_rig")) || DefLower.Contains(TEXT("coverall")) || DefLower.Contains(TEXT("radiation_vest")))
		{
			return TEXT("T_Gear_Armor_LightRig");
		}
		return TEXT("T_Gear_Armor_MediumCarrier");
	}

	const TCHAR* MatchHeadsetGearStem(const FString& DefLower)
	{
		if (DefLower.Contains(TEXT("plug"))) { return TEXT("T_Gear_Headset_EarPlugs"); }
		if (DefLower.Contains(TEXT("passive"))) { return TEXT("T_Gear_Headset_PassiveEarmuff"); }
		if (DefLower.Contains(TEXT("electronic")) || DefLower.Contains(TEXT("active"))) { return TEXT("T_Gear_Headset_ElectronicEarmuff"); }
		return TEXT("T_Gear_Headset_CommsHeadset");
	}

	bool TryBuildLootableCandidates(const FString& DefLower, const FString& CatLower, TArray<FString>& OutPaths)
	{
		const auto Emit = [&OutPaths](const TCHAR* PrimaryPath, const TCHAR* SheetPath, const TCHAR* GearFallbackStem)
		{
			if (PrimaryPath && *PrimaryPath)
			{
				OutPaths.Add(PrimaryPath);
			}
			if (SheetPath && *SheetPath)
			{
				OutPaths.AddUnique(SheetPath);
			}
			OutPaths.AddUnique(HeliosGearPath(GearFallbackStem));
		};

		// Exact legacy shipboard.* non-weapon items -> exact Helios Arc art-sheet textures
		if (DefLower == TEXT("shipboard.equipment.handlamp"))
		{
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_WeaponLight")));
			return true;
		}
		if (DefLower == TEXT("shipboard.medical.seal_patch"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_MedkitIFAK")));
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_Medkit")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Armor_LightRig")));
			return true;
		}
		if (DefLower == TEXT("shipboard.salvage.filter_cartridge"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_FilterAirFluid")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Mag_LMGBox")));
			return true;
		}
		if (DefLower == TEXT("shipboard.salvage.cable_spool"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_CopperWire")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_WeaponLight")));
			return true;
		}
		if (DefLower == TEXT("shipboard.salvage.ceramic_rivet_cache"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_NutsBolts")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Mag_LMGBox")));
			return true;
		}
		if (DefLower == TEXT("shipboard.salvage.recovered_lithium_cell"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_BatteryIndustrial")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_IRLaser")));
			return true;
		}
		if (DefLower == TEXT("shipboard.mission.maintenance_manifest"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_MissionDocument")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_Holographic")));
			return true;
		}
		if (DefLower == TEXT("shipboard.mission.transit_manifest"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_CrewLog")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_Holographic")));
			return true;
		}
		if (DefLower == TEXT("shipboard.mission.reclamation_record"))
		{
			OutPaths.Add(HeliosLootPath(TEXT("T_Loot_ResearchFile")));
			OutPaths.Add(HeliosGearPath(TEXT("T_Gear_Attach_Holographic")));
			return true;
		}

		if (CatLower.Contains(TEXT("container")) || DefLower.Contains(TEXT("container")) || DefLower.Contains(TEXT("crate")) ||
			DefLower.Contains(TEXT("locker")) || DefLower.Contains(TEXT("cache")) || DefLower.Contains(TEXT("backpack")))
		{
			const TCHAR* ContainerStem = TEXT("T_Container_LargeStorageCrate");
			if (DefLower.Contains(TEXT("weapon"))) { ContainerStem = TEXT("T_Container_WeaponCrate"); }
			else if (DefLower.Contains(TEXT("med"))) { ContainerStem = TEXT("T_Container_MedicalStorage"); }
			else if (DefLower.Contains(TEXT("locker"))) { ContainerStem = TEXT("T_Container_LockerSingle"); }
			else if (DefLower.Contains(TEXT("tool"))) { ContainerStem = TEXT("T_Container_ToolChest"); }
			else if (DefLower.Contains(TEXT("secure")) || DefLower.Contains(TEXT("safe"))) { ContainerStem = TEXT("T_Container_SecureContainer"); }
			Emit(*HeliosLootPath(TEXT("T_Loot_Container")), *HeliosContainerPath(ContainerStem), TEXT("T_Gear_Mag_LMGBox"));
			return true;
		}
		if (CatLower.Contains(TEXT("medical")) || CatLower == TEXT("med") || DefLower.Contains(TEXT(".medical.")) ||
			DefLower.Contains(TEXT("medkit")) || DefLower.Contains(TEXT("seal_patch")) || DefLower.Contains(TEXT("stim")) || DefLower.Contains(TEXT("bandage")))
		{
			const TCHAR* MedStem = DefLower.Contains(TEXT("stim")) ? TEXT("T_Loot_StimInjector") : TEXT("T_Loot_MedkitIFAK");
			Emit(*HeliosLootPath(TEXT("T_Loot_Medical")), *HeliosLootPath(MedStem), TEXT("T_Gear_Armor_LightRig"));
			return true;
		}
		if (CatLower.Contains(TEXT("key")) || DefLower.Contains(TEXT("keys_keycards")) || DefLower.Contains(TEXT("keycard")) || DefLower.Contains(TEXT("access_card")))
		{
			Emit(*HeliosLootPath(TEXT("T_Loot_Keycard")), *HeliosLootPath(TEXT("T_Loot_AccessCard")), TEXT("T_Gear_Attach_RedDot"));
			return true;
		}
		if (CatLower.Contains(TEXT("electronic")) || DefLower.Contains(TEXT(".electronics.")) || DefLower.Contains(TEXT("lithium")) ||
			DefLower.Contains(TEXT("circuit")) || DefLower.Contains(TEXT("battery")) || DefLower.Contains(TEXT("sensor")))
		{
			const TCHAR* ElecStem = (DefLower.Contains(TEXT("lithium")) || DefLower.Contains(TEXT("battery")))
				? TEXT("T_Loot_BatteryIndustrial") : TEXT("T_Loot_CircuitBoard");
			Emit(*HeliosLootPath(TEXT("T_Loot_Electronics")), *HeliosLootPath(ElecStem), TEXT("T_Gear_Attach_IRLaser"));
			return true;
		}
		if (CatLower.Contains(TEXT("reactor")) || DefLower.Contains(TEXT("reactor_parts")) || DefLower.Contains(TEXT("fusion")) ||
			DefLower.Contains(TEXT("coolant")) || DefLower.Contains(TEXT("filter_cartridge")))
		{
			Emit(*HeliosLootPath(TEXT("T_Loot_ReactorParts")), *HeliosLootPath(TEXT("T_Loot_FilterAirFluid")), TEXT("T_Gear_Mag_LMGBox"));
			return true;
		}
		if (CatLower.Contains(TEXT("tool")) || CatLower.Contains(TEXT("utility")) || DefLower.Contains(TEXT(".tools.")) ||
			DefLower.Contains(TEXT("handlamp")) || DefLower.Contains(TEXT("wrench")) || DefLower.Contains(TEXT("cable_spool")))
		{
			const TCHAR* ToolStem = DefLower.Contains(TEXT("cable")) ? TEXT("T_Loot_CopperWire") : TEXT("T_Loot_MultiTool");
			Emit(*HeliosLootPath(TEXT("T_Loot_Tools")), *HeliosLootPath(ToolStem), TEXT("T_Gear_Attach_WeaponLight"));
			return true;
		}
		if (CatLower.Contains(TEXT("ration")) || CatLower.Contains(TEXT("hydroponic")) || DefLower.Contains(TEXT(".rations.")) ||
			DefLower.Contains(TEXT("hydroponics_specimens")) || DefLower.Contains(TEXT("food")) || DefLower.Contains(TEXT("water")))
		{
			const TCHAR* RationStem = DefLower.Contains(TEXT("water")) ? TEXT("T_Loot_WaterBottle") : TEXT("T_Loot_RationPack");
			Emit(*HeliosLootPath(TEXT("T_Loot_Rations")), *HeliosLootPath(RationStem), TEXT("T_Gear_Mag_Shotgun"));
			return true;
		}
		if (CatLower.Contains(TEXT("valuable")) || CatLower.Contains(TEXT("mission_record")) || DefLower.Contains(TEXT(".valuables.")) ||
			DefLower.Contains(TEXT(".mission.")) || DefLower.Contains(TEXT("manifest")) || DefLower.Contains(TEXT("record")) || DefLower.Contains(TEXT("relic")))
		{
			const TCHAR* DocStem = (DefLower.Contains(TEXT("manifest")) || DefLower.Contains(TEXT("record")) || DefLower.Contains(TEXT(".mission.")))
				? TEXT("T_Loot_MissionDocument") : TEXT("T_Loot_GoldBar");
			Emit(*HeliosLootPath(TEXT("T_Loot_Valuables")), *HeliosLootPath(DocStem), TEXT("T_Gear_Attach_Holographic"));
			return true;
		}
		if (CatLower.Contains(TEXT("salvage")) || CatLower.Contains(TEXT("barter")) || DefLower.Contains(TEXT("barter_salvage")) ||
			DefLower.Contains(TEXT(".salvage.")) || DefLower.Contains(TEXT("scrap")))
		{
			Emit(*HeliosLootPath(TEXT("T_Loot_Salvage")), *HeliosLootPath(TEXT("T_Loot_NutsBolts")), TEXT("T_Gear_Mag_LMGBox"));
			return true;
		}
		return false;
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
		if (Category.Equals(TEXT("ammunition"), ESearchCase::IgnoreCase) || Category.Equals(TEXT("ammo"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("AMO");
			OutFill = FLinearColor(0.16f, 0.14f, 0.06f, 1.0f);
			OutAccent = FLinearColor(0.92f, 0.78f, 0.30f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("armor"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("ARM");
			OutFill = FLinearColor(0.08f, 0.14f, 0.20f, 1.0f);
			OutAccent = FLinearColor(0.35f, 0.68f, 0.96f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("helmet"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("HLM");
			OutFill = FLinearColor(0.09f, 0.15f, 0.19f, 1.0f);
			OutAccent = FLinearColor(0.42f, 0.78f, 0.94f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("attachment"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("MOD");
			OutFill = FLinearColor(0.14f, 0.12f, 0.08f, 1.0f);
			OutAccent = FLinearColor(0.88f, 0.72f, 0.36f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("magazine"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("MAG");
			OutFill = FLinearColor(0.14f, 0.13f, 0.07f, 1.0f);
			OutAccent = FLinearColor(0.86f, 0.76f, 0.32f, 1.0f);
			return true;
		}
		if (Category.Equals(TEXT("headset"), ESearchCase::IgnoreCase))
		{
			OutCode = TEXT("COM");
			OutFill = FLinearColor(0.10f, 0.11f, 0.20f, 1.0f);
			OutAccent = FLinearColor(0.66f, 0.48f, 0.98f, 1.0f);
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

	// Vetted native allowlist covering all 27 items from content/game/icons/icon-manifest.json (v1.2.0):
	// 9 canonical Helios Arc weapons + 7 canonical Helios Arc ammo calibers + 11 legacy shipboard.* items.
	// Every entry routes to crisp Helios Arc art-sheet textures (/Game/UI/Equipment/T_Gear_* or
	// /Game/UI/Lootables/T_Loot_*) FIRST, with /Game/UI/Icons/ as fallback only.

	// --- 9 Canonical Helios Arc Weapons ---
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.ar7c"), TEXT("icon.shipboard.ar7c.v1"),
		TEXT("ar7c"), TEXT("AR7C"), { HeliosGearPath(TEXT("T_Gear_Weapon_AR7C")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.br47"), TEXT("icon.shipboard.br47.v1"),
		TEXT("br47"), TEXT("BR47"), { HeliosGearPath(TEXT("T_Gear_Weapon_BR47")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.kx9"), TEXT("icon.shipboard.kx9.v1"),
		TEXT("kx9"), TEXT("KX9"), { HeliosGearPath(TEXT("T_Gear_Weapon_KX9")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.mcs12"), TEXT("icon.shipboard.mcs12.v1"),
		TEXT("mcs12"), TEXT("MCS12"), { HeliosGearPath(TEXT("T_Gear_Weapon_MCS12")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.dm1_762"), TEXT("icon.shipboard.dm1_762.v1"),
		TEXT("dm1_762"), TEXT("DM1_762"), { HeliosGearPath(TEXT("T_Gear_Weapon_DM1_762")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.lr9s"), TEXT("icon.shipboard.lr9s.v1"),
		TEXT("lr9s"), TEXT("LR9S"), { HeliosGearPath(TEXT("T_Gear_Weapon_LR9S")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.hmg556"), TEXT("icon.shipboard.hmg556.v1"),
		TEXT("hmg556"), TEXT("HMG556"), { HeliosGearPath(TEXT("T_Gear_Weapon_HMG556")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.cp9"), TEXT("icon.shipboard.cp9.v1"),
		TEXT("cp9"), TEXT("CP9"), { HeliosGearPath(TEXT("T_Gear_Weapon_CP9")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.weapon.cp45"), TEXT("icon.shipboard.cp45.v1"),
		TEXT("cp45"), TEXT("CP45"), { HeliosGearPath(TEXT("T_Gear_Weapon_CP45")) });

	// --- 7 Canonical Helios Arc Ammunition Calibers ---
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.556x45_fmj"), TEXT("icon.shipboard.556x45_fmj.v1"),
		TEXT("556x45_fmj"), TEXT("Ammo556x45"), { HeliosGearPath(TEXT("T_Gear_Ammo_556x45")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.762x39_fmj"), TEXT("icon.shipboard.762x39_fmj.v1"),
		TEXT("762x39_fmj"), TEXT("Ammo762x39"), { HeliosGearPath(TEXT("T_Gear_Ammo_762x39")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.762x51_fmj"), TEXT("icon.shipboard.762x51_fmj.v1"),
		TEXT("762x51_fmj"), TEXT("Ammo762x51"), { HeliosGearPath(TEXT("T_Gear_Ammo_762x51")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.9x19_fmj"), TEXT("icon.shipboard.9x19_fmj.v1"),
		TEXT("9x19_fmj"), TEXT("Ammo9x19"), { HeliosGearPath(TEXT("T_Gear_Ammo_9x19")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.45acp_fmj"), TEXT("icon.shipboard.45acp_fmj.v1"),
		TEXT("45acp_fmj"), TEXT("Ammo45ACP"), { HeliosGearPath(TEXT("T_Gear_Ammo_45ACP")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.338lm_match"), TEXT("icon.shipboard.338lm_match.v1"),
		TEXT("338lm_match"), TEXT("Ammo338LM"), { HeliosGearPath(TEXT("T_Gear_Ammo_338LM")) });
	RegisterApprovedAllowlistAsset(TEXT("helios.ammo.12ga_buck"), TEXT("icon.shipboard.12ga_buck.v1"),
		TEXT("12ga_buck"), TEXT("Ammo12Ga"), { HeliosGearPath(TEXT("T_Gear_Ammo_12Ga")) });

	// --- 11 Legacy shipboard.* Items (routed to Helios Arc art-sheet textures first so no old placeholder shows) ---
	RegisterApprovedAllowlistAsset(TEXT("shipboard.weapon.pressure_rivet_carbine"),
		TEXT("icon.shipboard.pressure_rivet_carbine.v1"), TEXT("pressure_rivet_carbine"), TEXT("PressureRivetCarbine"),
		{ HeliosGearPath(TEXT("T_Gear_Weapon_AR7C")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.ammo.captive_bolt_round"),
		TEXT("icon.shipboard.captive_bolt_round.v1"), TEXT("captive_bolt_round"), TEXT("CaptiveBoltRound"),
		{ HeliosGearPath(TEXT("T_Gear_Ammo_556x45")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.equipment.handlamp"),
		TEXT("icon.shipboard.handlamp.v1"), TEXT("handlamp"), TEXT("Handlamp"),
		{ HeliosGearPath(TEXT("T_Gear_Attach_WeaponLight")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.medical.seal_patch"),
		TEXT("icon.shipboard.seal_patch.v1"), TEXT("seal_patch"), TEXT("SealPatch"),
		{ HeliosLootPath(TEXT("T_Loot_MedkitIFAK")), HeliosLootPath(TEXT("T_Loot_Medkit")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.filter_cartridge"),
		TEXT("icon.shipboard.filter_cartridge.v1"), TEXT("filter_cartridge"), TEXT("FilterCartridge"),
		{ HeliosLootPath(TEXT("T_Loot_FilterAirFluid")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.cable_spool"),
		TEXT("icon.shipboard.cable_spool.v1"), TEXT("cable_spool"), TEXT("CableSpool"),
		{ HeliosLootPath(TEXT("T_Loot_CopperWire")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.maintenance_manifest"),
		TEXT("icon.shipboard.maintenance_manifest.v1"), TEXT("maintenance_manifest"), TEXT("MaintenanceManifest"),
		{ HeliosLootPath(TEXT("T_Loot_MissionDocument")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.transit_manifest"),
		TEXT("icon.shipboard.transit_manifest.v1"), TEXT("transit_manifest"), TEXT("TransitManifest"),
		{ HeliosLootPath(TEXT("T_Loot_CrewLog")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.mission.reclamation_record"),
		TEXT("icon.shipboard.reclamation_record.v1"), TEXT("reclamation_record"), TEXT("ReclamationRecord"),
		{ HeliosLootPath(TEXT("T_Loot_ResearchFile")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.ceramic_rivet_cache"),
		TEXT("icon.shipboard.ceramic_rivet_cache.v1"), TEXT("ceramic_rivet_cache"), TEXT("CeramicRivetCache"),
		{ HeliosLootPath(TEXT("T_Loot_NutsBolts")) });
	RegisterApprovedAllowlistAsset(TEXT("shipboard.salvage.recovered_lithium_cell"),
		TEXT("icon.shipboard.recovered_lithium_cell.v1"), TEXT("recovered_lithium_cell"), TEXT("RecoveredLithiumCell"),
		{ HeliosLootPath(TEXT("T_Loot_BatteryIndustrial")) });
}

void UProximaFrontendIconRegistry::RegisterApprovedAllowlistAsset(const FString& DefinitionId,
	const FString& IconKey, const FString& ItemToken, const FString& PascalName,
	const TArray<FString>& PreferredArtSheetPaths)
{
	FProximaApprovedIconEntry Entry;
	Entry.DefinitionId = DefinitionId;
	Entry.IconKey = IconKey;
	Entry.ManifestVersion = TEXT("1.2.0");

	for (const FString& SheetPath : PreferredArtSheetPaths)
	{
		if (!SheetPath.IsEmpty())
		{
			Entry.CandidateAssetPaths.AddUnique(SheetPath);
		}
	}

	const FString SanitizedKey = SanitizeIconKeyForAssetName(IconKey);
	Entry.CandidateAssetPaths.AddUnique(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *SanitizedKey, *SanitizedKey));
	Entry.CandidateAssetPaths.AddUnique(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *ItemToken, *ItemToken));
	Entry.CandidateAssetPaths.AddUnique(FString::Printf(TEXT("/Game/UI/Icons/T_Icon_%s.T_Icon_%s"), *PascalName, *PascalName));
	Entry.CandidateAssetPaths.AddUnique(FString::Printf(TEXT("/Game/ShipArt/ItemIcons/Shipboard/T_Icon_%s.T_Icon_%s"), *PascalName, *PascalName));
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
			if (UTexture2D* Resolved = ResolveEntryTexture(Entry))
			{
				return Resolved;
			}
			break;
		}
	}
	return ResolveExtendedItemIcon(DefinitionText);
}

FString UProximaFrontendIconRegistry::ResolveHeliosGearAssetPath(const FString& DefinitionId, const FString& Category)
{
	const FString DefLower = DefinitionId.TrimStartAndEnd().ToLower();
	const FString CatLower = Category.TrimStartAndEnd().ToLower();

	// 1. Exact canonical 43 Helios Arc equipment definitions (content/game/ui/equipment/equipment-manifest.json)
	static const TMap<FString, const TCHAR*> ExactMap = []()
	{
		TMap<FString, const TCHAR*> Map;
		Map.Reserve(43);
		// Weapons (9)
		Map.Add(TEXT("helios.weapon.ar7c"),                  TEXT("T_Gear_Weapon_AR7C"));
		Map.Add(TEXT("helios.weapon.kx9"),                   TEXT("T_Gear_Weapon_KX9"));
		Map.Add(TEXT("helios.weapon.br47"),                  TEXT("T_Gear_Weapon_BR47"));
		Map.Add(TEXT("helios.weapon.dm1_762"),               TEXT("T_Gear_Weapon_DM1_762"));
		Map.Add(TEXT("helios.weapon.mcs12"),                 TEXT("T_Gear_Weapon_MCS12"));
		Map.Add(TEXT("helios.weapon.lr9s"),                  TEXT("T_Gear_Weapon_LR9S"));
		Map.Add(TEXT("helios.weapon.hmg556"),                TEXT("T_Gear_Weapon_HMG556"));
		Map.Add(TEXT("helios.weapon.cp9"),                   TEXT("T_Gear_Weapon_CP9"));
		Map.Add(TEXT("helios.weapon.cp45"),                  TEXT("T_Gear_Weapon_CP45"));
		// Attachments (9)
		Map.Add(TEXT("helios.attachment.red_dot"),           TEXT("T_Gear_Attach_RedDot"));
		Map.Add(TEXT("helios.attachment.holographic"),       TEXT("T_Gear_Attach_Holographic"));
		Map.Add(TEXT("helios.attachment.magnified_optic"),   TEXT("T_Gear_Attach_MagnifiedOptic"));
		Map.Add(TEXT("helios.attachment.suppressor"),        TEXT("T_Gear_Attach_Suppressor"));
		Map.Add(TEXT("helios.attachment.muzzle_brake"),      TEXT("T_Gear_Attach_MuzzleBrake"));
		Map.Add(TEXT("helios.attachment.vertical_grip"),     TEXT("T_Gear_Attach_VerticalGrip"));
		Map.Add(TEXT("helios.attachment.angled_grip"),       TEXT("T_Gear_Attach_AngledGrip"));
		Map.Add(TEXT("helios.attachment.weapon_light"),      TEXT("T_Gear_Attach_WeaponLight"));
		Map.Add(TEXT("helios.attachment.ir_laser"),          TEXT("T_Gear_Attach_IRLaser"));
		// Magazines (8)
		Map.Add(TEXT("helios.magazine.stanag_30"),           TEXT("T_Gear_Mag_STANAG"));
		Map.Add(TEXT("helios.magazine.ak_30"),               TEXT("T_Gear_Mag_AK"));
		Map.Add(TEXT("helios.magazine.sr25_20"),             TEXT("T_Gear_Mag_SR25"));
		Map.Add(TEXT("helios.magazine.smg_30"),              TEXT("T_Gear_Mag_SMG"));
		Map.Add(TEXT("helios.magazine.pistol_9mm_17"),       TEXT("T_Gear_Mag_Pistol9mm"));
		Map.Add(TEXT("helios.magazine.pistol_45_10"),        TEXT("T_Gear_Mag_Pistol45"));
		Map.Add(TEXT("helios.magazine.shotgun_8"),           TEXT("T_Gear_Mag_Shotgun"));
		Map.Add(TEXT("helios.magazine.lmg_box_100"),         TEXT("T_Gear_Mag_LMGBox"));
		// Ammunition (7)
		Map.Add(TEXT("helios.ammo.556x45_fmj"),              TEXT("T_Gear_Ammo_556x45"));
		Map.Add(TEXT("helios.ammo.762x39_fmj"),              TEXT("T_Gear_Ammo_762x39"));
		Map.Add(TEXT("helios.ammo.762x51_fmj"),              TEXT("T_Gear_Ammo_762x51"));
		Map.Add(TEXT("helios.ammo.9x19_fmj"),                TEXT("T_Gear_Ammo_9x19"));
		Map.Add(TEXT("helios.ammo.45acp_fmj"),               TEXT("T_Gear_Ammo_45ACP"));
		Map.Add(TEXT("helios.ammo.338lm_match"),             TEXT("T_Gear_Ammo_338LM"));
		Map.Add(TEXT("helios.ammo.12ga_buck"),               TEXT("T_Gear_Ammo_12Ga"));
		// Armor (3)
		Map.Add(TEXT("helios.armor.light_rig"),              TEXT("T_Gear_Armor_LightRig"));
		Map.Add(TEXT("helios.armor.medium_carrier"),         TEXT("T_Gear_Armor_MediumCarrier"));
		Map.Add(TEXT("helios.armor.heavy_carrier"),          TEXT("T_Gear_Armor_HeavyCarrier"));
		// Helmets (3)
		Map.Add(TEXT("helios.helmet.base_bump"),             TEXT("T_Gear_Helmet_Base"));
		Map.Add(TEXT("helios.helmet.tactical_ballistic"),    TEXT("T_Gear_Helmet_Tactical"));
		Map.Add(TEXT("helios.helmet.heavy_enforcer"),        TEXT("T_Gear_Helmet_Heavy"));
		// Headsets (4)
		Map.Add(TEXT("helios.headset.ear_plugs"),            TEXT("T_Gear_Headset_EarPlugs"));
		Map.Add(TEXT("helios.headset.passive_earmuff"),      TEXT("T_Gear_Headset_PassiveEarmuff"));
		Map.Add(TEXT("helios.headset.electronic_earmuff"),   TEXT("T_Gear_Headset_ElectronicEarmuff"));
		Map.Add(TEXT("helios.headset.comms_headset"),        TEXT("T_Gear_Headset_CommsHeadset"));
		return Map;
	}();

	if (const TCHAR* const* Exact = ExactMap.Find(DefLower))
	{
		return HeliosGearPath(*Exact);
	}

	// 2. Token-level matching for variants (e.g. AP/HP ammo, mod suffixes, or weapon archetypes)
	if (!DefLower.IsEmpty())
	{
		// Weapons
		if (DefLower.Contains(TEXT("ar7c")) || DefLower.Contains(TEXT("carbine")) || DefLower.Contains(TEXT("assault_rifle"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_AR7C")); }
		if (DefLower.Contains(TEXT("kx9")) || DefLower.Contains(TEXT("smg")) || DefLower.Contains(TEXT("submachine"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_KX9")); }
		if (DefLower.Contains(TEXT("br47")) || DefLower.Contains(TEXT("battle_rifle"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_BR47")); }
		if (DefLower.Contains(TEXT("dm1")) || DefLower.Contains(TEXT("marksman")) || DefLower.Contains(TEXT("dmr"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_DM1_762")); }
		if (DefLower.Contains(TEXT("mcs12")) || DefLower.Contains(TEXT("shotgun")) || DefLower.Contains(TEXT("flechette"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_MCS12")); }
		if (DefLower.Contains(TEXT("lr9s")) || DefLower.Contains(TEXT("sniper")) || DefLower.Contains(TEXT("precision_rifle"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_LR9S")); }
		if (DefLower.Contains(TEXT("hmg556")) || DefLower.Contains(TEXT("lmg")) || DefLower.Contains(TEXT("machine_gun"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_HMG556")); }
		if (DefLower.Contains(TEXT("cp45")) || DefLower.Contains(TEXT("45_pistol"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_CP45")); }
		if (DefLower.Contains(TEXT("cp9")) || DefLower.Contains(TEXT("pistol")) || DefLower.Contains(TEXT("sidearm"))) { return HeliosGearPath(TEXT("T_Gear_Weapon_CP9")); }

		// Attachments
		if (DefLower.Contains(TEXT("red_dot")) || DefLower.Contains(TEXT("reflex"))) { return HeliosGearPath(TEXT("T_Gear_Attach_RedDot")); }
		if (DefLower.Contains(TEXT("holo"))) { return HeliosGearPath(TEXT("T_Gear_Attach_Holographic")); }
		if (DefLower.Contains(TEXT("magnified")) || DefLower.Contains(TEXT("scope")) || DefLower.Contains(TEXT("optic"))) { return HeliosGearPath(TEXT("T_Gear_Attach_MagnifiedOptic")); }
		if (DefLower.Contains(TEXT("suppressor")) || DefLower.Contains(TEXT("silencer"))) { return HeliosGearPath(TEXT("T_Gear_Attach_Suppressor")); }
		if (DefLower.Contains(TEXT("muzzle")) || DefLower.Contains(TEXT("compensator")) || DefLower.Contains(TEXT("brake"))) { return HeliosGearPath(TEXT("T_Gear_Attach_MuzzleBrake")); }
		if (DefLower.Contains(TEXT("vertical_grip")) || DefLower.Contains(TEXT("foregrip"))) { return HeliosGearPath(TEXT("T_Gear_Attach_VerticalGrip")); }
		if (DefLower.Contains(TEXT("angled_grip"))) { return HeliosGearPath(TEXT("T_Gear_Attach_AngledGrip")); }
		if (DefLower.Contains(TEXT("weapon_light")) || DefLower.Contains(TEXT("flashlight")) || DefLower.Contains(TEXT("handlamp"))) { return HeliosGearPath(TEXT("T_Gear_Attach_WeaponLight")); }
		if (DefLower.Contains(TEXT("ir_laser")) || DefLower.Contains(TEXT("laser"))) { return HeliosGearPath(TEXT("T_Gear_Attach_IRLaser")); }

		// Magazines
		if (DefLower.Contains(TEXT("mag")) || DefLower.Contains(TEXT("magazine")))
		{
			if (DefLower.Contains(TEXT("ak")) || DefLower.Contains(TEXT("762x39"))) { return HeliosGearPath(TEXT("T_Gear_Mag_AK")); }
			if (DefLower.Contains(TEXT("sr25")) || DefLower.Contains(TEXT("762x51")) || DefLower.Contains(TEXT("dmr"))) { return HeliosGearPath(TEXT("T_Gear_Mag_SR25")); }
			if (DefLower.Contains(TEXT("smg")) || DefLower.Contains(TEXT("kx9"))) { return HeliosGearPath(TEXT("T_Gear_Mag_SMG")); }
			if (DefLower.Contains(TEXT("45")) || DefLower.Contains(TEXT("cp45"))) { return HeliosGearPath(TEXT("T_Gear_Mag_Pistol45")); }
			if (DefLower.Contains(TEXT("9mm")) || DefLower.Contains(TEXT("pistol")) || DefLower.Contains(TEXT("cp9"))) { return HeliosGearPath(TEXT("T_Gear_Mag_Pistol9mm")); }
			if (DefLower.Contains(TEXT("shotgun")) || DefLower.Contains(TEXT("shell"))) { return HeliosGearPath(TEXT("T_Gear_Mag_Shotgun")); }
			if (DefLower.Contains(TEXT("lmg")) || DefLower.Contains(TEXT("box")) || DefLower.Contains(TEXT("belt"))) { return HeliosGearPath(TEXT("T_Gear_Mag_LMGBox")); }
			return HeliosGearPath(TEXT("T_Gear_Mag_STANAG"));
		}

		// Ammunition calibers
		if (DefLower.Contains(TEXT("ammo")) || DefLower.Contains(TEXT("round")) || DefLower.Contains(TEXT("cartridge")) || DefLower.Contains(TEXT("shell")))
		{
			if (DefLower.Contains(TEXT("762x39"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_762x39")); }
			if (DefLower.Contains(TEXT("762x51")) || DefLower.Contains(TEXT("762"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_762x51")); }
			if (DefLower.Contains(TEXT("9x19")) || DefLower.Contains(TEXT("9mm"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_9x19")); }
			if (DefLower.Contains(TEXT("45acp")) || DefLower.Contains(TEXT("45_acp"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_45ACP")); }
			if (DefLower.Contains(TEXT("338")) || DefLower.Contains(TEXT("lapua"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_338LM")); }
			if (DefLower.Contains(TEXT("12ga")) || DefLower.Contains(TEXT("buck")) || DefLower.Contains(TEXT("slug"))) { return HeliosGearPath(TEXT("T_Gear_Ammo_12Ga")); }
			return HeliosGearPath(TEXT("T_Gear_Ammo_556x45"));
		}

		// Helmets
		if (DefLower.Contains(TEXT("helmet")) || DefLower.Contains(TEXT("visor")))
		{
			if (DefLower.Contains(TEXT("heavy")) || DefLower.Contains(TEXT("enforcer")) || DefLower.Contains(TEXT("citadel"))) { return HeliosGearPath(TEXT("T_Gear_Helmet_Heavy")); }
			if (DefLower.Contains(TEXT("base")) || DefLower.Contains(TEXT("bump")) || DefLower.Contains(TEXT("light"))) { return HeliosGearPath(TEXT("T_Gear_Helmet_Base")); }
			return HeliosGearPath(TEXT("T_Gear_Helmet_Tactical"));
		}

		// Armor / Rigs
		if (DefLower.Contains(TEXT("armor")) || DefLower.Contains(TEXT("carrier")) || DefLower.Contains(TEXT("rig")) || DefLower.Contains(TEXT("vest")) || DefLower.Contains(TEXT("plate")))
		{
			if (DefLower.Contains(TEXT("heavy")) || DefLower.Contains(TEXT("juggernaut")) || DefLower.Contains(TEXT("class6")) || DefLower.Contains(TEXT("class_6"))) { return HeliosGearPath(TEXT("T_Gear_Armor_HeavyCarrier")); }
			if (DefLower.Contains(TEXT("light")) || DefLower.Contains(TEXT("scout")) || DefLower.Contains(TEXT("chest_rig"))) { return HeliosGearPath(TEXT("T_Gear_Armor_LightRig")); }
			return HeliosGearPath(TEXT("T_Gear_Armor_MediumCarrier"));
		}

		// Headsets
		if (DefLower.Contains(TEXT("headset")) || DefLower.Contains(TEXT("earmuff")) || DefLower.Contains(TEXT("ear_plug")) || DefLower.Contains(TEXT("earplug")) || DefLower.Contains(TEXT("comms")))
		{
			if (DefLower.Contains(TEXT("plug"))) { return HeliosGearPath(TEXT("T_Gear_Headset_EarPlugs")); }
			if (DefLower.Contains(TEXT("passive"))) { return HeliosGearPath(TEXT("T_Gear_Headset_PassiveEarmuff")); }
			if (DefLower.Contains(TEXT("electronic")) || DefLower.Contains(TEXT("active"))) { return HeliosGearPath(TEXT("T_Gear_Headset_ElectronicEarmuff")); }
			return HeliosGearPath(TEXT("T_Gear_Headset_CommsHeadset"));
		}
	}

	// 3. Category fallbacks so every item row across Traders, Marketplace, Crafting, and Stash shows crisp Helios Arc gear art
	const FString ResolvedCat = CatLower.IsEmpty() ? FriendlyShipboardCategory(DefLower).ToLower() : CatLower;
	if (ResolvedCat.Contains(TEXT("weapon")) || ResolvedCat.Contains(TEXT("firearm")) || ResolvedCat.Contains(TEXT("rifle")))
	{
		return HeliosGearPath(TEXT("T_Gear_Weapon_AR7C"));
	}
	if (ResolvedCat.Contains(TEXT("helmet")) || ResolvedCat.Contains(TEXT("headgear")))
	{
		return HeliosGearPath(TEXT("T_Gear_Helmet_Tactical"));
	}
	if (ResolvedCat.Contains(TEXT("armor")) || ResolvedCat.Contains(TEXT("rig")) || ResolvedCat.Contains(TEXT("vest")))
	{
		return HeliosGearPath(TEXT("T_Gear_Armor_MediumCarrier"));
	}
	if (ResolvedCat.Contains(TEXT("headset")) || ResolvedCat.Contains(TEXT("comms")))
	{
		return HeliosGearPath(TEXT("T_Gear_Headset_CommsHeadset"));
	}
	if (ResolvedCat.Contains(TEXT("magazine")))
	{
		return HeliosGearPath(TEXT("T_Gear_Mag_STANAG"));
	}
	if (ResolvedCat.Contains(TEXT("attachment")) || ResolvedCat.Contains(TEXT("mod")) || ResolvedCat.Contains(TEXT("optic")))
	{
		return HeliosGearPath(TEXT("T_Gear_Attach_RedDot"));
	}
	if (ResolvedCat.Contains(TEXT("ammo")) || ResolvedCat.Contains(TEXT("ammunition")))
	{
		return HeliosGearPath(TEXT("T_Gear_Ammo_556x45"));
	}
	if (ResolvedCat.Contains(TEXT("utility")) || ResolvedCat.Contains(TEXT("equipment")) || ResolvedCat.Contains(TEXT("tool")))
	{
		return HeliosGearPath(TEXT("T_Gear_Attach_WeaponLight"));
	}
	if (ResolvedCat.Contains(TEXT("medical")) || ResolvedCat.Contains(TEXT("med")))
	{
		return HeliosGearPath(TEXT("T_Gear_Armor_LightRig"));
	}
	if (ResolvedCat.Contains(TEXT("salvage")) || ResolvedCat.Contains(TEXT("material")) || ResolvedCat.Contains(TEXT("craft")))
	{
		return HeliosGearPath(TEXT("T_Gear_Mag_LMGBox"));
	}
	return HeliosGearPath(TEXT("T_Gear_Attach_RedDot"));
}

UTexture2D* UProximaFrontendIconRegistry::ResolveHeliosGearTexture(const FString& DefinitionId, const FString& Category) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return nullptr;
	}
	const FString ObjectPath = ResolveHeliosGearAssetPath(DefinitionId, Category);
	if (ObjectPath.IsEmpty())
	{
		return nullptr;
	}
	const FName CacheKey(*ObjectPath);
	if (const TWeakObjectPtr<UTexture2D>* Existing = HeliosGearCache.Find(CacheKey))
	{
		if (Existing->IsValid())
		{
			return Existing->Get();
		}
	}
	if (HeliosGearAttempted.Contains(CacheKey))
	{
		return nullptr;
	}
	HeliosGearAttempted.Add(CacheKey);

	const FString PackagePath = FPackageName::ObjectPathToPackageName(ObjectPath);
	if (!FPackageName::IsValidLongPackageName(PackagePath) || !FPackageName::DoesPackageExist(PackagePath))
	{
		return nullptr;
	}
	if (UTexture2D* Loaded = LoadObject<UTexture2D>(nullptr, *ObjectPath))
	{
		HeldTextures.AddUnique(Loaded);
		HeliosGearCache.Add(CacheKey, Loaded);
		return Loaded;
	}
	return nullptr;
}

TArray<FString> UProximaFrontendIconRegistry::ResolveExtendedItemIconCandidatePaths(
	const FString& DefinitionId, const FString& Category)
{
	TArray<FString> Paths;
	const FString DefLower = DefinitionId.TrimStartAndEnd().ToLower();
	const FString CatLower = Category.TrimStartAndEnd().ToLower();
	if (DefLower.IsEmpty() && CatLower.IsEmpty())
	{
		return Paths;
	}

	// 1. Exact canonical 43 Helios Arc equipment definitions.
	if (const TCHAR* const* Exact = GetCanonicalHeliosGearMap().Find(DefLower))
	{
		Paths.Add(HeliosGearPath(*Exact));
		return Paths;
	}

	// 2. Prefix/category-aware matching for the 5,200+ Proxima database items.
	if (DefLower.Contains(TEXT(".ammo.")) || CatLower == TEXT("ammunition") || CatLower == TEXT("ammo"))
	{
		Paths.Add(HeliosGearPath(MatchAmmoGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".magazine.")) || DefLower.Contains(TEXT(".attachment.magazine")) || CatLower == TEXT("magazine"))
	{
		Paths.Add(HeliosGearPath(MatchMagazineGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".attachment.")) || CatLower == TEXT("attachment"))
	{
		Paths.Add(HeliosGearPath(MatchAttachmentGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".headset.")) || CatLower == TEXT("headset"))
	{
		Paths.Add(HeliosGearPath(MatchHeadsetGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".helmet.")) || DefLower.Contains(TEXT("eva_helmet")) || CatLower == TEXT("helmet"))
	{
		Paths.Add(HeliosGearPath(MatchHelmetGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".armor.")) || CatLower == TEXT("armor"))
	{
		Paths.Add(HeliosGearPath(MatchArmorGearStem(DefLower)));
		return Paths;
	}
	if (DefLower.Contains(TEXT(".weapon.")) || CatLower == TEXT("weapon") || CatLower == TEXT("firearm"))
	{
		Paths.Add(HeliosGearPath(MatchWeaponGearStem(DefLower)));
		return Paths;
	}

	// 3. Lootables & containers (/Game/UI/Lootables/T_Loot_* primary, /Game/UI/Equipment/T_Gear_* fallback).
	if (TryBuildLootableCandidates(DefLower, CatLower, Paths))
	{
		return Paths;
	}

	// 4. Fallback to Helios gear token/category resolver.
	const FString GearPath = ResolveHeliosGearAssetPath(DefinitionId, Category);
	if (!GearPath.IsEmpty())
	{
		Paths.Add(GearPath);
	}
	return Paths;
}

FString UProximaFrontendIconRegistry::ResolveExtendedItemIconPath(
	const FString& DefinitionId, const FString& Category)
{
	const TArray<FString> Candidates = ResolveExtendedItemIconCandidatePaths(DefinitionId, Category);
	return Candidates.IsEmpty() ? FString() : Candidates[0];
}

FString UProximaFrontendIconRegistry::ResolveNpcPortraitPath(const FString& FactionOrArchetypeKey)
{
	const FString Key = FactionOrArchetypeKey.TrimStartAndEnd().ToLower();
	if (Key.IsEmpty())
	{
		return FString();
	}

	// Specific character / boss / drone portraits (npc-manifest.json)
	if (Key.Contains(TEXT("iven")) || Key.Contains(TEXT("daro")) ||
		Key.Contains(TEXT("shipboard-operations")) || Key.Contains(TEXT("civilian_maintenance")) ||
		Key.Contains(TEXT("maintenance_dispatch")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Civilian_Maintenance"));
	}
	if (Key.Contains(TEXT("vanguard")) || Key.Contains(TEXT("juggernaut")) ||
		Key.Contains(TEXT("heavy_boss")) || Key.Contains(TEXT("enforcer")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Elite_Vanguard"));
	}
	if (Key.Contains(TEXT("infiltrator")) || Key.Contains(TEXT("assassin")) || Key.Contains(TEXT("phantom")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Elite_Infiltrator"));
	}
	if (Key.Contains(TEXT("boss")) || Key.Contains(TEXT("commander")) ||
		Key.Contains(TEXT("admiral")) || Key.Contains(TEXT("vance")) || Key.Contains(TEXT("warden_prime")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Elite_Commander"));
	}
	if (Key.Contains(TEXT("qd1")) || Key.Contains(TEXT("watcher"))) { return HeliosNpcPath(TEXT("T_NPC_Drone_QD1_Watcher")); }
	if (Key.Contains(TEXT("qd2")) || Key.Contains(TEXT("warden_drone"))) { return HeliosNpcPath(TEXT("T_NPC_Drone_QD2_Warden")); }
	if (Key.Contains(TEXT("qd3")) || Key.Contains(TEXT("carrier_drone"))) { return HeliosNpcPath(TEXT("T_NPC_Drone_QD3_Carrier")); }

	if (Key.Contains(TEXT("security_patrol"))) { return HeliosNpcPath(TEXT("T_NPC_Security_Patrol")); }
	if (Key.Contains(TEXT("security_operator"))) { return HeliosNpcPath(TEXT("T_NPC_Security_Operator")); }
	if (Key.Contains(TEXT("security_riot"))) { return HeliosNpcPath(TEXT("T_NPC_Security_Riot")); }
	if (Key.Contains(TEXT("security_admin"))) { return HeliosNpcPath(TEXT("T_NPC_Security_Admin")); }

	if (Key.Contains(TEXT("civilian_medical"))) { return HeliosNpcPath(TEXT("T_NPC_Civilian_Medical")); }
	if (Key.Contains(TEXT("civilian_researcher"))) { return HeliosNpcPath(TEXT("T_NPC_Civilian_Researcher")); }
	if (Key.Contains(TEXT("civilian_resident"))) { return HeliosNpcPath(TEXT("T_NPC_Civilian_Resident")); }

	if (Key.Contains(TEXT("scavenger_raider"))) { return HeliosNpcPath(TEXT("T_NPC_Scavenger_Raider")); }
	if (Key.Contains(TEXT("scavenger_bruiser"))) { return HeliosNpcPath(TEXT("T_NPC_Scavenger_Bruiser")); }
	if (Key.Contains(TEXT("scavenger_trader"))) { return HeliosNpcPath(TEXT("T_NPC_Scavenger_Trader")); }

	if (Key.Contains(TEXT("rebel_rifleman"))) { return HeliosNpcPath(TEXT("T_NPC_Rebel_Rifleman")); }
	if (Key.Contains(TEXT("rebel_marksman"))) { return HeliosNpcPath(TEXT("T_NPC_Rebel_Marksman")); }
	if (Key.Contains(TEXT("rebel_operative"))) { return HeliosNpcPath(TEXT("T_NPC_Rebel_Operative")); }

	// 6 Faction Cards (covering all 12 Helios Arc factions)
	if (Key.Contains(TEXT("security")) || Key.Contains(TEXT("hull_security")) ||
		Key.Contains(TEXT("transit_authority")) || Key.Contains(TEXT("watch")) || Key.Contains(TEXT("citadel")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Security"));
	}
	if (Key.Contains(TEXT("elite")) || Key.Contains(TEXT("command")) || Key.Contains(TEXT("astrogation")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Elite"));
	}
	if (Key.Contains(TEXT("scavenger")) || Key.Contains(TEXT("salvage")) ||
		Key.Contains(TEXT("deep_keel")) || Key.Contains(TEXT("quartermaster")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Scavengers"));
	}
	if (Key.Contains(TEXT("rebel")) || Key.Contains(TEXT("reclamation")) || Key.Contains(TEXT("insurgent")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Rebels"));
	}
	if (Key.Contains(TEXT("drone")) || Key.Contains(TEXT("quadruped")) ||
		Key.Contains(TEXT("ai_core")) || Key.Contains(TEXT("synthetic")) || Key.Contains(TEXT("cryo")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Drones"));
	}
	if (Key.Contains(TEXT("civilian")) || Key.Contains(TEXT("engineering")) ||
		Key.Contains(TEXT("medical")) || Key.Contains(TEXT("hydroponics")) ||
		Key.Contains(TEXT("agronomy")) || Key.Contains(TEXT("hab")))
	{
		return HeliosNpcPath(TEXT("T_NPC_Faction_Civilians"));
	}

	return HeliosNpcPath(TEXT("T_NPC_Faction_Civilians"));
}

FString UProximaFrontendIconRegistry::ResolveOperatorSheetPortraitPath()
{
	return HeliosGearPath(TEXT("T_Gear_Operator_Front"));
}

UTexture2D* UProximaFrontendIconRegistry::LoadAndCacheExtendedTexture(const TArray<FString>& CandidateObjectPaths) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer() || CandidateObjectPaths.IsEmpty())
	{
		return nullptr;
	}

	for (const FString& ObjectPath : CandidateObjectPaths)
	{
		if (ObjectPath.IsEmpty())
		{
			continue;
		}
		if (const TObjectPtr<UTexture2D>* Existing = ExtendedTextureCache.Find(ObjectPath))
		{
			if (IsValid(Existing->Get()))
			{
				return Existing->Get();
			}
		}
		if (ExtendedTextureAttempted.Contains(ObjectPath))
		{
			continue;
		}
		ExtendedTextureAttempted.Add(ObjectPath);

		const FString PackagePath = FPackageName::ObjectPathToPackageName(ObjectPath);
		if (!FPackageName::IsValidLongPackageName(PackagePath) || !FPackageName::DoesPackageExist(PackagePath))
		{
			continue;
		}
		if (UTexture2D* Loaded = LoadObject<UTexture2D>(nullptr, *ObjectPath))
		{
			HeldTextures.AddUnique(Loaded);
			ExtendedTextureCache.Add(ObjectPath, Loaded);
			return Loaded;
		}
	}
	return nullptr;
}

UTexture2D* UProximaFrontendIconRegistry::ResolveExtendedItemIcon(
	const FString& DefinitionId, const FString& Category) const
{
	return LoadAndCacheExtendedTexture(ResolveExtendedItemIconCandidatePaths(DefinitionId, Category));
}

UTexture2D* UProximaFrontendIconRegistry::ResolveNpcPortrait(const FString& FactionOrArchetypeKey) const
{
	const FString ObjectPath = ResolveNpcPortraitPath(FactionOrArchetypeKey);
	if (ObjectPath.IsEmpty())
	{
		return nullptr;
	}
	return LoadAndCacheExtendedTexture({ ObjectPath });
}

UTexture2D* UProximaFrontendIconRegistry::ResolveOperatorSheetPortrait() const
{
	return LoadAndCacheExtendedTexture({ ResolveOperatorSheetPortraitPath() });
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
	// 9 Canonical Helios Arc Weapons
	if (Id == TEXT("helios.weapon.ar7c")) return TEXT("AR-7C Assault Rifle");
	if (Id == TEXT("helios.weapon.br47")) return TEXT("BR-47 Battle Rifle");
	if (Id == TEXT("helios.weapon.kx9")) return TEXT("KX-9 Submachine Gun");
	if (Id == TEXT("helios.weapon.mcs12")) return TEXT("MCS-12 Combat Shotgun");
	if (Id == TEXT("helios.weapon.dm1_762")) return TEXT("DM1-762 Marksman Rifle");
	if (Id == TEXT("helios.weapon.lr9s")) return TEXT("LR-9S Precision Rifle");
	if (Id == TEXT("helios.weapon.hmg556")) return TEXT("HMG-556 Light Machine Gun");
	if (Id == TEXT("helios.weapon.cp9")) return TEXT("CP-9 Service Pistol");
	if (Id == TEXT("helios.weapon.cp45")) return TEXT("CP-45 Tactical Pistol");
	// 7 Canonical Helios Arc Ammunition Calibers
	if (Id == TEXT("helios.ammo.556x45_fmj")) return TEXT("5.56x45mm FMJ");
	if (Id == TEXT("helios.ammo.762x39_fmj")) return TEXT("7.62x39mm FMJ");
	if (Id == TEXT("helios.ammo.762x51_fmj")) return TEXT("7.62x51mm FMJ");
	if (Id == TEXT("helios.ammo.9x19_fmj")) return TEXT("9x19mm FMJ");
	if (Id == TEXT("helios.ammo.45acp_fmj")) return TEXT(".45 ACP FMJ");
	if (Id == TEXT("helios.ammo.338lm_match")) return TEXT(".338 Lapua Magnum Match");
	if (Id == TEXT("helios.ammo.12ga_buck")) return TEXT("12 Gauge Buckshot");
	// 11 Legacy Shipboard Items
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
	if (DefinitionId.Contains(TEXT(".weapon."), ESearchCase::IgnoreCase)) return TEXT("weapon");
	if (DefinitionId.Contains(TEXT(".ammo."), ESearchCase::IgnoreCase)) return TEXT("ammunition");
	if (DefinitionId.Contains(TEXT(".armor."), ESearchCase::IgnoreCase)) return TEXT("armor");
	if (DefinitionId.Contains(TEXT(".helmet."), ESearchCase::IgnoreCase)) return TEXT("helmet");
	if (DefinitionId.Contains(TEXT(".attachment."), ESearchCase::IgnoreCase)) return TEXT("attachment");
	if (DefinitionId.Contains(TEXT(".magazine."), ESearchCase::IgnoreCase)) return TEXT("magazine");
	if (DefinitionId.Contains(TEXT(".headset."), ESearchCase::IgnoreCase)) return TEXT("headset");
	if (DefinitionId.Contains(TEXT(".equipment."), ESearchCase::IgnoreCase)) return TEXT("utility");
	if (DefinitionId.Contains(TEXT(".medical."), ESearchCase::IgnoreCase)) return TEXT("medical");
	if (DefinitionId.Contains(TEXT(".mission."), ESearchCase::IgnoreCase)) return TEXT("mission_record");
	if (DefinitionId.Contains(TEXT(".salvage."), ESearchCase::IgnoreCase)) return TEXT("salvage");
	return FString();
}

void UProximaFrontendIconRegistry::DrawItemIconOrBadge(AHUD& HUD, UFont& Font, UTexture2D* Icon,
	const FString& DefinitionId, const FString& CategoryHint, float X, float Y, float Size)
{
	DrawItemIconOrBadgeRect(HUD, Font, Icon, DefinitionId, CategoryHint, X, Y, Size, Size);
}

void UProximaFrontendIconRegistry::DrawItemIconOrBadgeRect(AHUD& HUD, UFont& Font, UTexture2D* Icon,
	const FString& DefinitionId, const FString& CategoryHint, float X, float Y, float Width, float Height)
{
	const float MinDim = FMath::Min(Width, Height);
	if (MinDim <= 4.0f)
	{
		return;
	}
	const FString Category = FriendlyShipboardCategory(DefinitionId, CategoryHint);
	const TCHAR* Code = TEXT("ITM");
	FLinearColor Fill;
	FLinearColor Accent;
	TryGetBadgeStyle(Category, Code, Fill, Accent);

	HUD.DrawRect(FLinearColor(0.020f, 0.032f, 0.040f, 0.95f), X, Y, Width, Height);
	HUD.DrawRect(Accent, X, Y, Width, 2.0f);
	if (IsValid(Icon))
	{
		const float Pad = FMath::Max(2.0f, MinDim * 0.07f);
		const float InnerW = FMath::Max(2.0f, Width - Pad * 2.0f);
		const float InnerH = FMath::Max(2.0f, Height - Pad * 2.0f);
		float TexW = static_cast<float>(Icon->GetSizeX());
		float TexH = static_cast<float>(Icon->GetSizeY());
		if (TexW <= 0.0f || TexH <= 0.0f)
		{
			TexW = FMath::Max(1.0f, Icon->GetSurfaceWidth());
			TexH = FMath::Max(1.0f, Icon->GetSurfaceHeight());
		}
		// Uniform aspect-preserving fit inside (InnerW x InnerH), centered letterboxed/pillarboxed — never squished.
		const float FitScale = FMath::Min(InnerW / TexW, InnerH / TexH);
		const float DrawW = FMath::Max(1.0f, TexW * FitScale);
		const float DrawH = FMath::Max(1.0f, TexH * FitScale);
		const float DrawX = X + (Width - DrawW) * 0.5f;
		const float DrawY = Y + (Height - DrawH) * 0.5f;
		HUD.DrawTexture(Icon, DrawX, DrawY, DrawW, DrawH,
			0.0f, 0.0f, 1.0f, 1.0f, FLinearColor::White, BLEND_Translucent);
		return;
	}

	HUD.DrawRect(Fill, X + 1.0f, Y + 2.0f, Width - 2.0f, Height - 3.0f);
	HUD.DrawRect(FLinearColor(Accent.R, Accent.G, Accent.B, 0.35f), X, Y + Height - 2.0f, Width, 2.0f);
	const FString BadgeText(Code);
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	HUD.GetTextSize(BadgeText, TextWidth, TextHeight, &Font, 1.0f);
	const float FitScale = (TextWidth > 0.0f && TextHeight > 0.0f)
		? FMath::Min((Width - 6.0f) / TextWidth, (Height * 0.52f) / TextHeight)
		: 0.5f;
	const float DrawW = TextWidth * FitScale;
	const float DrawH = TextHeight * FitScale;
	HUD.DrawText(BadgeText, Accent, X + (Width - DrawW) * 0.5f, Y + (Height - DrawH) * 0.5f, &Font, FitScale);
}
