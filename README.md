# proxima

Minimal Unreal Engine 5.8 C++ project. It contains a runtime module and game
and editor targets; no game content or gameplay systems have been added.

## Setup

The `UnrealEngine` submodule points to the `release` branch of
`arjunashunn/UnrealEngine` and is pinned to a specific commit. After cloning,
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
its build tools and editor directly with the project path. For example, from
the project root on Windows after building the engine:

```powershell
& '.\UnrealEngine\Engine\Build\BatchFiles\Build.bat' proximaEditor Win64 Development "-Project=$PWD\proxima.uproject" -WaitMutex
& '.\UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe' "$PWD\proxima.uproject"
```
