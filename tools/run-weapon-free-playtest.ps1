$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$editor = Join-Path $root "UnrealEngine\Engine\Binaries\Win64\UnrealEditor.exe"
$shaderWorker = Join-Path $root "UnrealEngine\Engine\Binaries\Win64\ShaderCompileWorker.exe"
$gameModule = Join-Path $root "Binaries\Win64\UnrealEditor-proxima.dll"
$project = Join-Path $root "proxima.uproject"
if (-not (Test-Path -LiteralPath $editor -PathType Leaf)) {
    throw "UnrealEditor.exe not found at $editor"
}
if (-not (Test-Path -LiteralPath $project -PathType Leaf)) {
    throw "Project not found at $project"
}
if (-not (Test-Path -LiteralPath $gameModule -PathType Leaf)) {
    throw "The project editor module is missing. Build proximaEditor Win64 Development before launching."
}

$url = "/Engine/Maps/Entry?game=/Script/proxima.ProximaPlaytestGameMode"
$extraArguments = @()
if (-not (Test-Path -LiteralPath $shaderWorker -PathType Leaf)) {
    Write-Host "ShaderCompileWorker is unavailable; shaders will compile in-process and may take longer."
    $extraArguments += "-noshaderworker"
}
& $editor $project $url "-game" "-ProximaPlaytest" @extraArguments
exit $LASTEXITCODE
