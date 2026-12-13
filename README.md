# proxima

Unreal Engine 5.8 C++ project with engine-independent service and raid-rule
prototypes. A baseline editor build is available locally, but the project is
not yet a playable or beta-ready game.

## Setup

The `UnrealEngine` submodule uses `arjunashunn/UnrealEngine` and is pinned to
a specific commit. After cloning,
initialize it with (access requires an Epic-linked GitHub account with
permission to read the fork and acceptance of the Unreal Engine license):

```powershell
git submodule update --init --recursive
```

Submodule updates use the recorded commit, not the latest release.
Follow the engine's setup and build instructions in `UnrealEngine/README.md`,
including its required C++ toolchain, before building this project. The
submodule contains engine source; engine binaries are not included.

The project descriptor uses the `5.8` engine association. If using a source
build, register or select that build using UnrealVersionSelector, or invoke
its build tools and editor directly with the project path.

### Local Windows build caveat

The successful incremental baseline editor build used a shortened drive path.
The pinned engine commit includes the UnrealBuildTool nested-engine
include-path fix used for that build. A clean checkout and the integrated
gameplay changes have not yet been verified to build.

After preparing the engine, the following was used from the project root.
Choose an unused drive letter if `R:` is already in use; do not remove a
mapping used by another process. Increase `-MaxParallelActions` as appropriate
for the available memory.

```powershell
subst R: (Get-Location).Path
& 'R:\UnrealEngine\Engine\Build\BatchFiles\Build.bat' proximaEditor Win64 Development '-Project=R:\proxima.uproject' -NoHotReloadFromIDE -NoUBA -MaxParallelActions=2 -WaitMutex -NoUBTMakefiles
```

This verifies only the baseline editor target, not a clean build, dedicated
server, multiplayer raid, or the separate gameplay draft.
