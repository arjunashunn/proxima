# Helios Arc Character Rigging Standard (UE 5.8)

**Authority:** Technical rigging, socket, animation, and faction kit contract for Proxima (*Helios Arc*).  
**Machine-Readable Manifest:** [`content/ship-art/characters/rig-manifest.json`](../../content/ship-art/characters/rig-manifest.json)  
**Editor Automation Script:** [`tools/ship-art/rig_helios_characters.py`](../../tools/ship-art/rig_helios_characters.py)  
**Offline Validator:** [`tools/ship-art/test_rig_manifest.py`](../../tools/ship-art/test_rig_manifest.py)

---

## 1. Canonical Character Rig & Coordinate Contract

All production playable and humanoid NPC characters share Unreal Engine 5.8's Mannequin hierarchy so every locomotion clip, weapon montage, physics ragdoll, and equipment socket works uniformly across all 6 Helios Arc factions.

| Component | Canonical Asset Package | Notes |
|---|---|---|
| Skeleton | `/Game/Characters/Mannequins/Meshes/SK_Mannequin` | Master skeleton; owns the 6 canonical Helios Arc tactical sockets |
| Masculine Mesh | `/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple` | Inherits sockets from `SK_Mannequin`; 2 material slots (`MI_Manny_01_New`, `MI_Manny_02_New`) |
| Feminine Mesh | `/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple` | Inherits sockets from `SK_Mannequin`; 2 material slots (`MI_Quinn_01`, `MI_Quinn_02`) |
| Physics Asset | `/Game/Characters/Mannequins/Rigs/PA_Mannequin` | Shared collision/ragdoll body setup verified compatible on both Manny & Quinn |
| Control Rigs | `CR_Mannequin_Body`, `CR_Mannequin_FootIK`, `CR_Mannequin_Procedural` | Located under `/Game/Characters/Mannequins/Rigs/` |
| Parent Material | `/Game/Characters/Mannequins/Materials/M_Mannequin` | Parent of all 7 `/Game/Characters/ShipCrew/MI_Crew_*` faction instances |

### Coordinate & Scale Rules
- **Units:** Centimetres (`1 UU = 1 cm`), `+X` forward, `+Y` right, `+Z` up, floor contact at `Z = 0.0`.
- **Player Capsule Reference:** `34 cm` radius, `88 cm` half-height (`176 cm` upright height).
- **Weapon Mesh Contract (`SM_Weapon_AR7C`..`SM_Weapon_CP45`):** Authored by `tools/ship-art/generate-helios-weapons.js` with pistol grip origin near `(0, 0, 0)`, barrel/muzzle along `+X`, optic/top rail along `+Z`, ejection port on `+Y`.

### Core Bone Hierarchy Contract (`SK_Mannequin`)
```text
root
├── pelvis
│   ├── spine_01 → spine_02 → spine_03 → spine_04 → spine_05
│   │   ├── neck_01 → neck_02 → head
│   │   ├── clavicle_l → upperarm_l → lowerarm_l → hand_l → weapon_l
│   │   └── clavicle_r → upperarm_r → lowerarm_r → hand_r → weapon_r
│   ├── thigh_l → calf_l → foot_l → ball_l
│   └── thigh_r → calf_r → foot_r → ball_r
├── ik_foot_root
└── ik_hand_root → ik_hand_gun → {ik_hand_l, ik_hand_r}
```

---

## 2. Canonical Tactical Sockets (`SK_Mannequin`)

Sockets are authored on `SK_Mannequin` (`USkeleton::Sockets`) so both `SKM_Manny_Simple` and `SKM_Quinn_Simple` inherit them automatically with `bForceAlwaysAnimated = true`. Built-in Epic sockets (`HandGrip_R`, `HandGrip_L`, `foot_l_Socket`, `foot_r_Socket`, `weapon_r_muzzle`) are preserved untouched.

| Socket Name | Parent Bone | Location `(X, Y, Z)` cm | Rotation `(Pitch, Yaw, Roll)` deg | Scale | Purpose & Compatible Assets |
|---|---|---|---|---|---|
| `hand_r_weapon` | `hand_r` | `(-10.5, 3.8, -2.4)` | `(0.0, 180.0, -90.0)` | `(1, 1, 1)` | Primary rifle/SMG/shotgun/LMG grip (`SM_Weapon_AR7C`, `KX9`, `BR47`, `DM1_762`, `MCS12`, `LR9S`, `HMG556`, `SM_PressureRivetCarbine`). Aligns `+X` barrel axis forward along UE5 `hand_r` ADS aim line with `+Z` top rail upright. |
| `hand_r_pistol` | `hand_r` | `(-9.2, 3.2, -1.8)` | `(0.0, 180.0, -90.0)` | `(1, 1, 1)` | Sidearm grip (`SM_Weapon_CP9`, `SM_Weapon_CP45`) calibrated for shorter pistol grip depth and slide axis. |
| `spine_03_holster` | `spine_03` | `(-14.5, -16.5, 6.0)` | `(12.0, -165.0, -48.0)` | `(1, 1, 1)` | Diagonal back-sling mount for stowed primary weapon; keeps stock clear of right clavicle and muzzle angled down-left. |
| `head_helmet` | `head` | `(10.5, 0.0, 0.0)` | `(0.0, 0.0, 0.0)` | `(1, 1, 1)` | Crown mount for `helios.helmet.base`, `helios.helmet.tactical`, and `helios.helmet.heavy`. |
| `spine_03_armor` | `spine_03` | `(2.0, 0.0, 0.0)` | `(0.0, 0.0, 0.0)` | `(1, 1, 1)` | Upper thorax mount for `helios.armor.light_rig`, `helios.armor.medium_carrier`, and `helios.armor.heavy_carrier`. |
| `head_headset` | `head` | `(6.2, 0.0, -1.2)` | `(0.0, 0.0, 0.0)` | `(1, 1, 1)` | Ear-cup band mount for `helios.hearing.earmuff`, `helios.hearing.electronic`, and `helios.hearing.comms_headset`. |

> **Calibration Note:** Because `UnrealEditor-Cmd` runs headless during automated builds, perform one interactive Persona viewport preview pass with `SM_Weapon_AR7C` on `hand_r_weapon` during `MF_Rifle_Idle_ADS` and `SM_Weapon_CP9` on `hand_r_pistol` during `MF_Pistol_Idle_ADS` to confirm zero finger-guard clipping; update `rig-manifest.json` and re-run `rig_helios_characters.py` to propagate any millimeter adjustments deterministically.

---

## 3. Helios Arc Faction Visual Kits & Quadruped Drones

Derived from [`docs/art/helios_arc_npc_asset_sheet.png`](./helios_arc_npc_asset_sheet.png) and [`docs/art/helios_arc_player_equipment_asset_sheet.png`](./helios_arc_player_equipment_asset_sheet.png):

| Faction ID | Display Name | Role Profile | Skeletal Meshes | Material Instance(s) | Physics / LODs | Default Weapon |
|---|---|---|---|---|---|---|
| `player_operator` | Player Operator | `third_person_operator` | `SKM_Manny_Simple`, `SKM_Quinn_Simple` | `MI_Crew_Player` | `PA_Mannequin` / target 4 LODs | `SM_Weapon_AR7C` |
| `security` | Security (6 archetypes) | `guard` | `SKM_Manny_Simple`, `SKM_Quinn_Simple` | `MI_Crew_SecurityGuard` | `PA_Mannequin` / target 4 LODs | `SM_Weapon_AR7C` |
| `civilians` | Civilians (6 archetypes) | `civilian` | `SKM_Quinn_Simple`, `SKM_Manny_Simple` | `MI_Crew_Civilian`, `MI_Crew_Civilian_MedSci` | `PA_Mannequin` / target 4 LODs | None (unarmed) |
| `scavengers` | Scavengers (6 archetypes) | `guard` | `SKM_Manny_Simple`, `SKM_Quinn_Simple` | `MI_Crew_Scavenger` | `PA_Mannequin` / target 4 LODs | `SM_Weapon_BR47` |
| `rebels` | Rebels (6 archetypes) | `guard` | `SKM_Manny_Simple`, `SKM_Quinn_Simple` | `MI_Crew_Rebel` | `PA_Mannequin` / target 4 LODs | `SM_Weapon_AR7C` |
| `elite_units` | Elite Units (5 archetypes) | `boss` | `SKM_Manny_Simple`, `SKM_Quinn_Simple` | `MI_Crew_EliteBoss` | `PA_Mannequin` / target 4 LODs | `SM_Weapon_HMG556` |

### Quadruped Drones (`Content/ShipArt/Drones/`)
Quadruped drones are **StaticMeshes** with single simple box collision (`CTF_USE_SIMPLE_AND_COMPLEX`), `+X` forward, and `Z = 0.0 cm` foot contact:

| Asset | Material | Bounds `(L × W × H)` cm | StaticMesh Attachment Sockets |
|---|---|---|---|
| `SM_Drone_QD1_Watcher` | `M_ShipClean` | `110.0 × 53.2 × 95.5` | `optic_sensor` `(38, 0, 86)` |
| `SM_Drone_QD2_Warden` | `M_ShipHull` | `115.5 × 58.8 × 99.0` | `turret_mount` `(12, 0, 88)`, `muzzle_fx` `(62, 0, 86)` |
| `SM_Drone_QD3_Carrier` | `M_ShipSafety` | `110.4 × 58.8 × 103.8` | `cargo_rack` `(-4, 0, 92)` |

---

## 4. Animation Compatibility & State Mapping

Offline binary inspection confirmed **102 / 102** animation assets under `/Game/Characters/Mannequins/Anims/` (`Unarmed`, `Rifle`, `Pistol`, `Death`, `HitReact`) reference `/Game/Characters/Mannequins/Meshes/SK_Mannequin`.

### Generated Armed Assets (`rig_helios_characters.py` Step 3)
- **`/Game/Characters/Mannequins/Anims/Rifle/BS_Rifle_Idle_Walk_Run`**: 2D BlendSpace (`Direction [-180..180]` × `Speed [0..600]`, 21 samples covering `MF_Rifle_Idle_ADS`, 8-way `MF_Rifle_Walk_*` at `220 cm/s`, and 8-way `MF_Rifle_Jog_*` at `520 cm/s`).
- **`/Game/Characters/Mannequins/Anims/Pistol/BS_Pistol_Idle_Walk_Run`**: 2D BlendSpace mirroring the Rifle grid using `MF_Pistol_Idle_ADS`, 8-way `MF_Pistol_Walk_*`, and 8-way `MF_Pistol_Jog_*`.
- **Rifle Action Montages**: `MM_Rifle_Fire_Montage`, `MM_Rifle_Reload_Montage`, `MM_Rifle_Equip_Montage` (`DefaultSlot`, mirroring the existing `MM_Pistol_Fire_Montage`).

### Required State Contract

| State | Status | Unarmed Asset | Rifle Asset | Pistol Asset |
|---|---|---|---|---|
| `Idle` | Ready | `MM_Idle` | `MF_Rifle_Idle_ADS` | `MF_Pistol_Idle_ADS` |
| `Walk` | Ready | `MF_Unarmed_Walk_*` (8-way) | `MF_Rifle_Walk_*` (8-way) | `MF_Pistol_Walk_*` (8-way) |
| `Run` | Ready | `MF_Unarmed_Jog_*` (8-way) | `MF_Rifle_Jog_*` (8-way) | `MF_Pistol_Jog_*` (8-way) |
| `Crouch` | Procedural Fallback | `MM_Idle` + pelvis Z-offset | `MF_Rifle_Idle_ADS` + pelvis Z-offset | `MF_Pistol_Idle_ADS` + pelvis Z-offset |
| `Prone` | Procedural Fallback | `MM_Idle` + capsule stance | `MF_Rifle_Idle_ADS` + capsule stance | `MF_Pistol_Idle_ADS` + capsule stance |
| `Fire` | Ready | `MM_Attack_01` | `MM_Rifle_Fire` / `MM_Rifle_Fire_Montage` | `MM_Pistol_Fire` / `MM_Pistol_Fire_Montage` |
| `Reload` | Ready | N/A | `MM_Rifle_Reload` / `MM_Rifle_Reload_Montage` | `MM_Pistol_Reload` |
| `HitReact` | Ready | — | 8 directional/severity clips (`MM_HitReact_Front_Lgt_01..04`, `Med_01..02`, `Hvy_01`, `Back_Med_01`) | Shared `SK_Mannequin` clips |
| `Death` | Ready | — | 6 directional clips (`MM_Death_Front_01..03`, `Back_01`, `Left_01`, `Right_01`) | Shared `SK_Mannequin` clips |

> **Crouch & Prone Gap:** The `CharactersHigh` pack contains zero crouch or prone AnimSequences, and the offline `content/ship-art/characters/accad-crew-retarget-v2/` experiment targets a rejected 18-joint glTF rig (with face-up lying poses). Until dedicated `SK_Mannequin` crouch/prone clips are authored, gameplay uses procedural pelvis Z-offset (`-38 cm`) with `CR_Mannequin_FootIK` for Crouch and capsule stance shift for Prone.

---

## 5. `PrototypeCharacters` Audit & IK Retargeting Bridge

Inspection of `Content/PrototypeCharacters/` (`SK_Player`, `SK_Enemy`, `SK_Civilian`) established:

- Each prototype character has its **own separate 12-bone skeleton** (`SK_Player_Skeleton`, `SK_Enemy_Skeleton`, `SK_Civilian_Skeleton`):
  `root`, `pelvis`, `spine`, `head`, `upperarm_l`, `forearm_l`, `upperarm_r`, `forearm_r`, `thigh_l`, `shin_l`, `thigh_r`, `shin_r`.
- They are **NOT** retargeted to `SK_Mannequin` and lack `spine_01..05`, `neck_01..02`, `clavicle_l/r`, `hand_l/r`, `foot_l/r`, `ball_l/r`, and all IK/weapon bones.
- **Production Policy:** Do **not** use `PrototypeCharacters` for Helios Arc production actors; use `SKM_Manny_Simple` / `SKM_Quinn_Simple` on `SK_Mannequin`.
- **Optional IK Bridge (`IKR_PrototypeToMannequin`):** When UE 5.8's `IKRigEditor` Python API is active, `rig_helios_characters.py` creates:
  - `/Game/PrototypeCharacters/Rigs/IK_Prototype` (source `SK_Player`, root `pelvis`)
  - `/Game/Characters/Mannequins/Rigs/IK_Mannequin` (target `SKM_Manny_Simple`, root `pelvis`)
  - `/Game/PrototypeCharacters/Rigs/IKR_PrototypeToMannequin` mapping 6 retarget chains (`Spine`, `Head`, `LeftArm`, `RightArm`, `LeftLeg`, `RightLeg`).
  If `IKRigEditor` symbols are unavailable in headless builds, the script safely logs `skipped_api_unavailable` without failing.

---

## 6. Execution & Verification Commands

### Offline Unit & Manifest Validation (No Unreal Editor Required)
```powershell
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -m unittest tools\ship-art\test_rig_manifest.py -v
```

### Headless UE 5.8 Rigging & Verification Pass (Run After C++ Build Completes)
```powershell
& .\UnrealEngine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe `
    "C:\Users\arjunas\Documents\repos\proxima\proxima-swarm\proxima.uproject" `
    -ExecutePythonScript=tools/ship-art/rig_helios_characters.py `
    -unattended -nop4 -nosplash -NullRHI
```

Output report: `Saved\Logs\character_rigging_report.json` (must report `"status": "ok"` and `"error_count": 0`).
