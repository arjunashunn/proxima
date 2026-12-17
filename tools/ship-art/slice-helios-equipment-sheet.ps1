<#
.SYNOPSIS
    Slices the 1152x768 Helios Arc Player & Equipment Asset Sheet into 47 clean,
    crisp individual PNG sprites and writes equipment-manifest.json.
.DESCRIPTION
    Reads content/ship-art/reference/helios_arc_equipment_sheet.png and crops:
      - 4 Operator turnaround & portrait sprites
      - 9 Signature Weapons
      - 9 Weapon Attachments
      - 8 Magazines
      - 7 Ammunition Calibers
      - 3 Armor Plate Carriers & Rigs
      - 3 Helmets
      - 4 Hearing Protection / Comms Headsets
    Uses .NET System.Drawing (Bitmap, Graphics, HighQualityBicubic) to produce
    consistent power-of-two UI PNGs in content/game/ui/equipment/ plus
    content/game/ui/equipment/equipment-manifest.json.
#>
[CmdletBinding()]
param(
    [switch]$EmitVerifySheet
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$SourceSheet = Join-Path $RepoRoot 'content\ship-art\reference\helios_arc_equipment_sheet.png'
$OutDir = Join-Path $RepoRoot 'content\game\ui\equipment'

if (-not (Test-Path -LiteralPath $SourceSheet)) {
    throw "Reference sheet not found: $SourceSheet"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# Exact verified source crop rectangles on the 1152x768 reference sheet
# (divider lines at y=74..75, 146..147, 222, 297..298, 374..375, 388..390, 479..480, 613..615 excluded;
#  text labels completely outside every crop box).
$Sprites = @(
    # --- Operator Turnaround & Portrait (4) ---
    @{
        stem = 'T_Gear_Operator_Front'; def_id = 'helios.operator.front'; name = 'Helios Arc Operator (Front)'
        category = 'operator'; slot = 'character_turnaround'; sx = 18; sy = 76; sw = 118; sh = 288; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'front'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Side'; def_id = 'helios.operator.side'; name = 'Helios Arc Operator (Side)'
        category = 'operator'; slot = 'character_turnaround'; sx = 140; sy = 76; sw = 82; sh = 288; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'side'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Back'; def_id = 'helios.operator.back'; name = 'Helios Arc Operator (Back)'
        category = 'operator'; slot = 'character_turnaround'; sx = 230; sy = 76; sw = 114; sh = 288; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'back'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Portrait'; def_id = 'helios.operator.portrait'; name = 'Helios Arc Operator Turnaround Portrait'
        category = 'operator'; slot = 'character_portrait'; sx = 16; sy = 76; sw = 328; sh = 288; ow = 512; oh = 512; pad = 16
        stats = @{ view = 'turnaround'; role = 'operator_portrait' }
    },

    # --- 9 Signature Weapons ---
    @{
        stem = 'T_Gear_Weapon_AR7C'; def_id = 'helios.weapon.ar7c'; name = 'AR-7C Assault Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 514; sy = 76; sw = 278; sh = 69; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'caseless_carbine'; caliber = '5.56x45mm'; fire_rate_rpm = 750; base_damage = 42; armor_penetration = 38; magazine_capacity = 30; weight_kg = 3.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C' }
    },
    @{
        stem = 'T_Gear_Weapon_KX9'; def_id = 'helios.weapon.kx9'; name = 'KX-9 Submachine Gun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 882; sy = 76; sw = 182; sh = 69; ow = 512; oh = 256; pad = 22
        stats = @{ weapon_class = 'coil_smg'; caliber = '9x19mm'; fire_rate_rpm = 920; base_damage = 28; armor_penetration = 24; magazine_capacity = 30; weight_kg = 2.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_KX9.SM_Weapon_KX9' }
    },
    @{
        stem = 'T_Gear_Weapon_BR47'; def_id = 'helios.weapon.br47'; name = 'BR-47 Battle Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 502; sy = 149; sw = 278; sh = 72; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'caseless_carbine'; caliber = '7.62x39mm'; fire_rate_rpm = 620; base_damage = 54; armor_penetration = 46; magazine_capacity = 30; weight_kg = 3.9; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_BR47.SM_Weapon_BR47' }
    },
    @{
        stem = 'T_Gear_Weapon_DM1_762'; def_id = 'helios.weapon.dm1_762'; name = 'DM1-762 Designated Marksman Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 862; sy = 149; sw = 274; sh = 69; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'gauss_marksman'; caliber = '7.62x51mm'; fire_rate_rpm = 240; base_damage = 74; armor_penetration = 62; magazine_capacity = 20; weight_kg = 4.6; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_DM1_762.SM_Weapon_DM1_762' }
    },
    @{
        stem = 'T_Gear_Weapon_MCS12'; def_id = 'helios.weapon.mcs12'; name = 'MCS-12 Combat Shotgun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 502; sy = 228; sw = 266; sh = 64; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'flechette_shotgun'; caliber = '12 Gauge'; fire_rate_rpm = 135; base_damage = 88; armor_penetration = 32; magazine_capacity = 8; weight_kg = 3.6; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_MCS12.SM_Weapon_MCS12' }
    },
    @{
        stem = 'T_Gear_Weapon_LR9S'; def_id = 'helios.weapon.lr9s'; name = 'LR-9S Precision Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 862; sy = 224; sw = 276; sh = 70; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'gauss_marksman'; caliber = '.338 LM'; fire_rate_rpm = 92; base_damage = 114; armor_penetration = 86; magazine_capacity = 5; weight_kg = 6.2; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_LR9S.SM_Weapon_LR9S' }
    },
    @{
        stem = 'T_Gear_Weapon_HMG556'; def_id = 'helios.weapon.hmg556'; name = 'HMG-556 Light Machine Gun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 532; sy = 299; sw = 296; sh = 74; ow = 512; oh = 256; pad = 16
        stats = @{ weapon_class = 'bulkhead_lmg'; caliber = '5.56x45mm'; fire_rate_rpm = 720; base_damage = 44; armor_penetration = 42; magazine_capacity = 100; weight_kg = 7.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_HMG556.SM_Weapon_HMG556' }
    },
    @{
        stem = 'T_Gear_Weapon_CP9'; def_id = 'helios.weapon.cp9'; name = 'CP-9 Service Pistol'
        category = 'weapon'; slot = 'sidearm'; sx = 883; sy = 307; sw = 74; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ weapon_class = 'zero_g_sidearm'; caliber = '9x19mm'; fire_rate_rpm = 460; base_damage = 30; armor_penetration = 22; magazine_capacity = 17; weight_kg = 0.88; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_CP9.SM_Weapon_CP9' }
    },
    @{
        stem = 'T_Gear_Weapon_CP45'; def_id = 'helios.weapon.cp45'; name = 'CP-45 Tactical Pistol'
        category = 'weapon'; slot = 'sidearm'; sx = 1037; sy = 303; sw = 74; sh = 61; ow = 256; oh = 256; pad = 22
        stats = @{ weapon_class = 'zero_g_sidearm'; caliber = '.45 ACP'; fire_rate_rpm = 390; base_damage = 38; armor_penetration = 26; magazine_capacity = 10; weight_kg = 1.05; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_CP45.SM_Weapon_CP45' }
    },

    # --- 9 Weapon Attachments ---
    @{
        stem = 'T_Gear_Attach_RedDot'; def_id = 'helios.attachment.red_dot'; name = 'Helios Reflex Red Dot'
        category = 'attachment'; slot = 'optic'; sx = 454; sy = 394; sw = 49; sh = 38; ow = 256; oh = 256; pad = 26
        stats = @{ zoom_level = 1.0; ergonomics_delta = 3; accuracy_moa_delta = -0.15 }
    },
    @{
        stem = 'T_Gear_Attach_Holographic'; def_id = 'helios.attachment.holographic'; name = 'Helios Holographic Sight'
        category = 'attachment'; slot = 'optic'; sx = 529; sy = 393; sw = 50; sh = 39; ow = 256; oh = 256; pad = 26
        stats = @{ zoom_level = 1.25; ergonomics_delta = 2; accuracy_moa_delta = -0.22 }
    },
    @{
        stem = 'T_Gear_Attach_MagnifiedOptic'; def_id = 'helios.attachment.magnified_optic'; name = 'Helios 1-6x Magnified Optic'
        category = 'attachment'; slot = 'optic'; sx = 603; sy = 394; sw = 73; sh = 38; ow = 256; oh = 256; pad = 22
        stats = @{ zoom_level = 6.0; ergonomics_delta = -3; accuracy_moa_delta = -0.45 }
    },
    @{
        stem = 'T_Gear_Attach_Suppressor'; def_id = 'helios.attachment.suppressor'; name = 'Helios Baffled Suppressor'
        category = 'attachment'; slot = 'muzzle'; sx = 697; sy = 396; sw = 65; sh = 36; ow = 256; oh = 256; pad = 22
        stats = @{ recoil_vertical_pct = -8.5; recoil_horizontal_pct = -6.0; ergonomics_delta = -4; muzzle_velocity_pct = 3.5 }
    },
    @{
        stem = 'T_Gear_Attach_MuzzleBrake'; def_id = 'helios.attachment.muzzle_brake'; name = 'Helios Ported Muzzle Brake'
        category = 'attachment'; slot = 'muzzle'; sx = 782; sy = 396; sw = 47; sh = 34; ow = 256; oh = 256; pad = 26
        stats = @{ recoil_vertical_pct = -11.5; recoil_horizontal_pct = -9.0; ergonomics_delta = -1; muzzle_velocity_pct = 1.5 }
    },
    @{
        stem = 'T_Gear_Attach_VerticalGrip'; def_id = 'helios.attachment.vertical_grip'; name = 'Helios Vertical Foregrip'
        category = 'attachment'; slot = 'underbarrel'; sx = 860; sy = 391; sw = 33; sh = 41; ow = 256; oh = 256; pad = 26
        stats = @{ recoil_vertical_pct = -7.5; recoil_horizontal_pct = -5.5; ergonomics_delta = 5 }
    },
    @{
        stem = 'T_Gear_Attach_AngledGrip'; def_id = 'helios.attachment.angled_grip'; name = 'Helios Angled Foregrip'
        category = 'attachment'; slot = 'underbarrel'; sx = 922; sy = 394; sw = 55; sh = 36; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -4.5; recoil_horizontal_pct = -4.0; ergonomics_delta = 9 }
    },
    @{
        stem = 'T_Gear_Attach_WeaponLight'; def_id = 'helios.attachment.weapon_light'; name = 'Helios Tactical Weapon Light'
        category = 'attachment'; slot = 'rail'; sx = 1001; sy = 394; sw = 59; sh = 36; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -1.5; recoil_horizontal_pct = -1.5; ergonomics_delta = 2 }
    },
    @{
        stem = 'T_Gear_Attach_IRLaser'; def_id = 'helios.attachment.ir_laser'; name = 'Helios IR Laser Module'
        category = 'attachment'; slot = 'rail'; sx = 1082; sy = 395; sw = 52; sh = 35; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -2.5; recoil_horizontal_pct = -2.5; ergonomics_delta = 4; accuracy_moa_delta = -0.25 }
    },

    # --- 8 Magazines ---
    @{
        stem = 'T_Gear_Mag_STANAG'; def_id = 'helios.magazine.stanag_30'; name = 'STANAG 5.56mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 32; sy = 481; sw = 42; sh = 67; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '5.56x45mm'; capacity = 30; reload_speed_pct = 5.0 }
    },
    @{
        stem = 'T_Gear_Mag_AK'; def_id = 'helios.magazine.ak_30'; name = 'AK 7.62x39mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 102; sy = 481; sw = 49; sh = 67; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '7.62x39mm'; capacity = 30; reload_speed_pct = 3.5 }
    },
    @{
        stem = 'T_Gear_Mag_SR25'; def_id = 'helios.magazine.sr25_20'; name = 'SR-25 7.62x51mm 20-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 181; sy = 481; sw = 48; sh = 67; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '7.62x51mm'; capacity = 20; reload_speed_pct = 4.0 }
    },
    @{
        stem = 'T_Gear_Mag_SMG'; def_id = 'helios.magazine.smg_30'; name = 'KX-9 9x19mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 251; sy = 481; sw = 37; sh = 67; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '9x19mm'; capacity = 30; reload_speed_pct = 6.5 }
    },
    @{
        stem = 'T_Gear_Mag_Pistol9mm'; def_id = 'helios.magazine.pistol_9mm_17'; name = 'CP-9 9x19mm 17-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 307; sy = 488; sw = 34; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '9x19mm'; capacity = 17; reload_speed_pct = 8.0 }
    },
    @{
        stem = 'T_Gear_Mag_Pistol45'; def_id = 'helios.magazine.pistol_45_10'; name = 'CP-45 .45 ACP 10-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 362; sy = 488; sw = 35; sh = 60; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '.45 ACP'; capacity = 10; reload_speed_pct = 7.0 }
    },
    @{
        stem = 'T_Gear_Mag_Shotgun'; def_id = 'helios.magazine.shotgun_8'; name = 'MCS-12 8-Shell Tube & Carrier'
        category = 'attachment'; slot = 'magazine'; sx = 426; sy = 483; sw = 60; sh = 63; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '12 Gauge'; capacity = 8; reload_speed_pct = 4.5 }
    },
    @{
        stem = 'T_Gear_Mag_LMGBox'; def_id = 'helios.magazine.lmg_box_100'; name = 'HMG-556 100-Round Belt Box'
        category = 'attachment'; slot = 'magazine'; sx = 507; sy = 481; sw = 77; sh = 67; ow = 256; oh = 256; pad = 18
        stats = @{ caliber = '5.56x45mm'; capacity = 100; reload_speed_pct = -3.0 }
    },

    # --- 7 Ammunition Calibers ---
    @{
        stem = 'T_Gear_Ammo_556x45'; def_id = 'helios.ammo.556x45_fmj'; name = '5.56x45mm FMJ/AP/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 626; sy = 481; sw = 54; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '5.56x45mm'; variants = @('FMJ', 'AP', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_762x39'; def_id = 'helios.ammo.762x39_fmj'; name = '7.62x39mm FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 709; sy = 481; sw = 48; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '7.62x39mm'; variants = @('FMJ', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_762x51'; def_id = 'helios.ammo.762x51_fmj'; name = '7.62x51mm FMJ/AP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 790; sy = 481; sw = 48; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '7.62x51mm'; variants = @('FMJ', 'AP'); max_stack = 40 }
    },
    @{
        stem = 'T_Gear_Ammo_9x19'; def_id = 'helios.ammo.9x19_fmj'; name = '9x19mm FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 865; sy = 481; sw = 44; sh = 59; ow = 256; oh = 256; pad = 24
        stats = @{ caliber = '9x19mm'; variants = @('FMJ', 'HP'); max_stack = 80 }
    },
    @{
        stem = 'T_Gear_Ammo_45ACP'; def_id = 'helios.ammo.45acp_fmj'; name = '.45 ACP FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 934; sy = 481; sw = 44; sh = 59; ow = 256; oh = 256; pad = 24
        stats = @{ caliber = '.45 ACP'; variants = @('FMJ', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_338LM'; def_id = 'helios.ammo.338lm_match'; name = '.338 Lapua Magnum Match Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 1007; sy = 480; sw = 35; sh = 60; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '.338 LM'; variants = @('Match'); max_stack = 20 }
    },
    @{
        stem = 'T_Gear_Ammo_12Ga'; def_id = 'helios.ammo.12ga_buck'; name = '12 Gauge Buckshot/Slug Shells'
        category = 'ammunition'; slot = 'ammo'; sx = 1077; sy = 481; sw = 49; sh = 59; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '12 Gauge'; variants = @('Buck', 'Slug'); max_stack = 40 }
    },

    # --- 3 Armor Plate Carriers & Rigs ---
    @{
        stem = 'T_Gear_Armor_LightRig'; def_id = 'helios.armor.light_rig'; name = 'Helios Light Chest Rig'
        category = 'armor'; slot = 'plate_rig'; sx = 29; sy = 623; sw = 102; sh = 91; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 2; max_durability = 65; mobility = 'high'; weight_kg = 3.2 }
    },
    @{
        stem = 'T_Gear_Armor_MediumCarrier'; def_id = 'helios.armor.medium_carrier'; name = 'Helios Medium Plate Carrier'
        category = 'armor'; slot = 'plate_rig'; sx = 150; sy = 620; sw = 112; sh = 94; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 4; max_durability = 105; mobility = 'balanced'; weight_kg = 6.4 }
    },
    @{
        stem = 'T_Gear_Armor_HeavyCarrier'; def_id = 'helios.armor.heavy_carrier'; name = 'Helios Heavy Reinforced Carrier'
        category = 'armor'; slot = 'plate_rig'; sx = 272; sy = 616; sw = 154; sh = 98; ow = 256; oh = 256; pad = 12
        stats = @{ protection_class = 6; max_durability = 155; mobility = 'low'; weight_kg = 10.2 }
    },

    # --- 3 Helmets ---
    @{
        stem = 'T_Gear_Helmet_Base'; def_id = 'helios.helmet.base_bump'; name = 'Helios Base Bump Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 453; sy = 623; sw = 88; sh = 83; ow = 256; oh = 256; pad = 18
        stats = @{ protection_class = 2; max_durability = 42; weight_kg = 1.1 }
    },
    @{
        stem = 'T_Gear_Helmet_Tactical'; def_id = 'helios.helmet.tactical_ballistic'; name = 'Helios Tactical Ballistic Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 559; sy = 617; sw = 97; sh = 90; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 4; max_durability = 68; weight_kg = 1.65 }
    },
    @{
        stem = 'T_Gear_Helmet_Heavy'; def_id = 'helios.helmet.heavy_enforcer'; name = 'Helios Heavy Enhanced Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 669; sy = 616; sw = 98; sh = 91; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 6; max_durability = 96; weight_kg = 2.35 }
    },

    # --- 4 Hearing Protection / Comms Headsets ---
    @{
        stem = 'T_Gear_Headset_EarPlugs'; def_id = 'helios.headset.ear_plugs'; name = 'Passive Foam Ear Plugs'
        category = 'headset'; slot = 'hearing_protection'; sx = 797; sy = 638; sw = 64; sh = 55; ow = 256; oh = 256; pad = 26
        stats = @{ noise_reduction_db = 22; active_amplification = $false; comms_enabled = $false; tier = 1 }
    },
    @{
        stem = 'T_Gear_Headset_PassiveEarmuff'; def_id = 'helios.headset.passive_earmuff'; name = 'Passive Range Earmuff'
        category = 'headset'; slot = 'hearing_protection'; sx = 880; sy = 619; sw = 67; sh = 84; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 28; active_amplification = $false; comms_enabled = $false; tier = 2 }
    },
    @{
        stem = 'T_Gear_Headset_ElectronicEarmuff'; def_id = 'helios.headset.electronic_earmuff'; name = 'Electronic Active Earmuff'
        category = 'headset'; slot = 'hearing_protection'; sx = 966; sy = 616; sw = 75; sh = 86; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 31; active_amplification = $true; comms_enabled = $false; tier = 3 }
    },
    @{
        stem = 'T_Gear_Headset_CommsHeadset'; def_id = 'helios.headset.comms_headset'; name = 'Active Tactical Comms Headset'
        category = 'headset'; slot = 'hearing_protection'; sx = 1058; sy = 616; sw = 74; sh = 86; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 34; active_amplification = $true; comms_enabled = $true; tier = 4 }
    }
)

$SrcBmp = [System.Drawing.Bitmap]::FromFile($SourceSheet)
$BgColor = [System.Drawing.Color]::FromArgb(255, 14, 22, 26)
$ManifestItems = @()

try {
    if ($SrcBmp.Width -ne 1152 -or $SrcBmp.Height -ne 768) {
        throw "Unexpected reference sheet dimensions $($SrcBmp.Width)x$($SrcBmp.Height) (expected 1152x768)"
    }

    foreach ($sp in $Sprites) {
        $sx = [int]$sp.sx; $sy = [int]$sp.sy; $sw = [int]$sp.sw; $sh = [int]$sp.sh
        $ow = [int]$sp.ow; $oh = [int]$sp.oh; $pad = [int]$sp.pad

        if ($sx -lt 0 -or $sy -lt 0 -or ($sx + $sw) -gt $SrcBmp.Width -or ($sy + $sh) -gt $SrcBmp.Height) {
            throw "Crop rect out of bounds for $($sp.stem): ($sx,$sy,${sw}x${sh})"
        }

        $DstBmp = New-Object System.Drawing.Bitmap($ow, $oh, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $G = [System.Drawing.Graphics]::FromImage($DstBmp)
        try {
            $G.Clear($BgColor)
            $G.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $G.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $G.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $G.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality

            $availW = $ow - 2 * $pad
            $availH = $oh - 2 * $pad
            $scale = [Math]::Min($availW / [double]$sw, $availH / [double]$sh)
            $dw = [int][Math]::Round($sw * $scale)
            $dh = [int][Math]::Round($sh * $scale)
            $dx = [int][Math]::Floor(($ow - $dw) / 2.0)
            $dy = [int][Math]::Floor(($oh - $dh) / 2.0)

            $srcRect = New-Object System.Drawing.Rectangle($sx, $sy, $sw, $sh)
            $dstRect = New-Object System.Drawing.Rectangle($dx, $dy, $dw, $dh)
            $G.DrawImage($SrcBmp, $dstRect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)
        } finally {
            $G.Dispose()
        }

        $outPath = Join-Path $OutDir "$($sp.stem).png"
        $DstBmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $DstBmp.Dispose()

        $ManifestItems += [ordered]@{
            definition_id = $sp.def_id
            stem          = $sp.stem
            display_name  = $sp.name
            category      = $sp.category
            slot          = $sp.slot
            texture_asset = "/Game/UI/Equipment/$($sp.stem).$($sp.stem)"
            source_file   = "content/game/ui/equipment/$($sp.stem).png"
            source_rect   = [ordered]@{ x = $sx; y = $sy; w = $sw; h = $sh }
            output_size   = [ordered]@{ w = $ow; h = $oh }
            stats         = $sp.stats
        }
    }

    if ($EmitVerifySheet) {
        $cols = 8
        $rows = [int][Math]::Ceiling($Sprites.Count / [double]$cols)
        $cellW = 192; $cellH = 144
        $SheetBmp = New-Object System.Drawing.Bitmap(($cols * $cellW), ($rows * $cellH), [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $SG = [System.Drawing.Graphics]::FromImage($SheetBmp)
        $Font = New-Object System.Drawing.Font('Consolas', 8)
        $Brush = [System.Drawing.Brushes]::White
        $Pen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 58, 82, 92), 1)
        try {
            $SG.Clear([System.Drawing.Color]::FromArgb(255, 10, 14, 18))
            $SG.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            for ($i = 0; $i -lt $Sprites.Count; $i++) {
                $col = $i % $cols
                $row = [int][Math]::Floor($i / $cols)
                $cx = $col * $cellW
                $cy = $row * $cellH
                $imgPath = Join-Path $OutDir "$($Sprites[$i].stem).png"
                $tile = [System.Drawing.Bitmap]::FromFile($imgPath)
                try {
                    $scale = [Math]::Min(($cellW - 8) / [double]$tile.Width, ($cellH - 22) / [double]$tile.Height)
                    $tw = [int][Math]::Round($tile.Width * $scale)
                    $th = [int][Math]::Round($tile.Height * $scale)
                    $tx = $cx + [int][Math]::Floor(($cellW - $tw) / 2.0)
                    $ty = $cy + 4 + [int][Math]::Floor(($cellH - 22 - $th) / 2.0)
                    $SG.DrawImage($tile, $tx, $ty, $tw, $th)
                } finally {
                    $tile.Dispose()
                }
                $SG.DrawRectangle($Pen, $cx, $cy, $cellW - 1, $cellH - 1)
                $shortLabel = $Sprites[$i].stem -replace '^T_Gear_', ''
                $SG.DrawString($shortLabel, $Font, $Brush, ($cx + 4), ($cy + $cellH - 16))
            }
            $verifyPath = Join-Path $OutDir '_verify_contact_sheet.png'
            $SheetBmp.Save($verifyPath, [System.Drawing.Imaging.ImageFormat]::Png)
            Write-Host "Wrote verification contact sheet: $verifyPath"
        } finally {
            $Pen.Dispose(); $Font.Dispose(); $SG.Dispose(); $SheetBmp.Dispose()
        }
    }
} finally {
    $SrcBmp.Dispose()
}

$Manifest = [ordered]@{
    schema_version = 1
    catalog_id     = 'proxima.helios_arc.equipment_manifest'
    source_sheet   = 'content/ship-art/reference/helios_arc_equipment_sheet.png'
    sprite_count   = $ManifestItems.Count
    gear_count     = ($ManifestItems | Where-Object { $_.category -ne 'operator' }).Count
    operator_count = ($ManifestItems | Where-Object { $_.category -eq 'operator' }).Count
    items          = $ManifestItems
}

$ManifestPath = Join-Path $OutDir 'equipment-manifest.json'
$ManifestJson = ($Manifest | ConvertTo-Json -Depth 6) + "`n"
[System.IO.File]::WriteAllText($ManifestPath, $ManifestJson, (New-Object System.Text.UTF8Encoding($false)))

Write-Host "Sliced $($ManifestItems.Count) sprites ($($Manifest.gear_count) gear + $($Manifest.operator_count) operator) into $OutDir"
Write-Host "Wrote manifest: $ManifestPath"
