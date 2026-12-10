# proxima

Minimal Unreal Engine 5.8 C++ project. It contains a runtime module and game
and editor targets; no game content or gameplay systems have been added.

## Setup

Use a built Unreal Engine 5.8 installation with the C++ toolchain required by
that engine. For a source checkout, follow its setup and build instructions
before building this project. Engine binaries are not included in this repository.

The project descriptor uses the `5.8` engine association. If using a source
build, register or select that build using UnrealVersionSelector, or invoke
its build tools and editor directly with the project path. For example, on
Windows after building the engine, replace the paths below with your own:

```powershell
& '<EngineRoot>\Engine\Build\BatchFiles\Build.bat' proximaEditor Win64 Development '-Project=<ProjectRoot>\proxima.uproject' -WaitMutex
& '<EngineRoot>\Engine\Binaries\Win64\UnrealEditor.exe' '<ProjectRoot>\proxima.uproject'
```

The engine is not included or configured as a submodule in this folder.
