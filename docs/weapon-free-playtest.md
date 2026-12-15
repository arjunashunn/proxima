# Weapon-free standalone playtest

This is an isolated, development-only prototype, not a raid or a packaged-game
launch path. It uses the engine's empty Entry map and generates a colliding
floor, perimeter, four colliding interior landmarks, lights, spawn and four
labeled walkers at runtime. Landmarks remain outside all NPC route areas. Walkers
follow fixed rectangular routes without navmesh, combat, weapons or raid AI.
NPCs have no collision and can be walked through.

After building the project's Development Editor target, run from the repository:

```powershell
.\tools\run-weapon-free-playtest.ps1
```

The first graphical launch may spend time compiling shaders. If ShaderCompileWorker
is unavailable, the launcher explicitly selects Unreal's in-process shader compiler.

The script launches `UnrealEditor.exe` in standalone game mode with URL
`/Engine/Maps/Entry?game=/Script/proxima.ProximaPlaytestGameMode` and the
required `-ProximaPlaytest` command-line flag. The mode refuses non-Development
builds, networked worlds, other maps and launches without the flag. It changes
no default map, production admission or packaging configuration.
Rejected launches log an error, return it through `InitGame`, disable player
spawning and skip composition; they never request process exit, including in
Editor/PIE.

WASD moves relative to the camera, mouse looks, and Space jumps. Click the
viewport if mouse input is not captured. The third-person camera shows the
player. Blue labels identify civilians and red labels identify enemies.
The engine's standalone `?restart` travel reloads `LastURL`, including the
`game` option; the process command line retains the opt-in flag.
Press backtick to open the console, then enter `raid restart` to reload the
standalone prototype or `raid end` to exit the playtest process. These commands
are available only in the Development standalone prototype, not in real raids.

## Default rigs

The default playtest now loads the imported rigs directly; no subclasses or
manual asset assignment are required. The player loads its mesh and looping
single-node walk on BeginPlay. NPC `SetRoute` selects the civilian or enemy mesh
and matching looping animation:

| Role | Skeletal mesh | Single-node animation |
| --- | --- | --- |
| Player | `/Game/PrototypeCharacters/SK_Player.SK_Player` | `/Game/PrototypeCharacters/SK_Player_Anim.SK_Player_Anim` |
| Civilian | `/Game/PrototypeCharacters/SK_Civilian.SK_Civilian` | `/Game/PrototypeCharacters/SK_Civilian_Anim.SK_Civilian_Anim` |
| Enemy | `/Game/PrototypeCharacters/SK_Enemy.SK_Enemy` | `/Game/PrototypeCharacters/SK_Enemy_Anim.SK_Enemy_Anim` |

Each has its own matching skeleton. Code applies yaw -90 degrees to face +X,
offsets the player's mesh down by its capsule half-height, and leaves NPC meshes
at their floor-level roots with zero Z offset. The player's walk pauses when
stationary or falling; NPC walks loop continuously along their routes. There is
no idle animation, animation blueprint, or speed-matched locomotion yet.

Missing mesh and animation assets are explicitly logged with their paths. A
missing mesh retains the visible geometric fallback; a missing animation leaves
the rig unanimated. Rig material colors are unverified; cyan civilian and red
enemy labels identify roles. Future locomotion should replace the player's
single-node setup and the NPC `SetRoute` animation setup in these isolated files.
