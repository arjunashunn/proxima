$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "packaged-layout.ps1")
$fixture = Join-Path $PSScriptRoot ("layout-fixture-" + [guid]::NewGuid().ToString("N"))
function Add-File([string] $Path) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    [IO.File]::WriteAllText($Path, "fixture")
}
function Assert([bool] $Value, [string] $Message) {
    if (-not $Value) { throw $Message }
}
try {
    $dist = Join-Path $fixture "Windows"
    $project = Join-Path $dist "proxima"
    Add-File (Join-Path $dist "proxima.exe")
    Add-File (Join-Path $project "Binaries\Win64\proxima-Win64-Shipping.exe")
    Add-File (Join-Path $project "Content\Paks\proxima-Windows.pak")
    Add-File (Join-Path $project "Content\game\shipboard-catalog.json")
    $layout = Resolve-ProximaPackagedLayout $fixture
    Assert ($layout.DistributionRoot -eq $dist) "Expected root bootstrap distribution."
    Assert ($layout.ExecutableRelative -eq "proxima.exe") "Expected root launcher."
    Assert ($layout.NativeCatalogRelative -eq "proxima\Content\game\shipboard-catalog.json") "Expected nested catalog."
    Remove-Item -LiteralPath (Join-Path $dist "proxima.exe")
    $layout = Resolve-ProximaPackagedLayout $fixture
    Assert ($layout.ExecutableRelative -eq "proxima\Binaries\Win64\proxima-Win64-Shipping.exe") "Expected shipping binary fallback."
    Remove-Item -LiteralPath (Join-Path $project "Content\game\shipboard-catalog.json")
    $rejected = $false
    try { Resolve-ProximaPackagedLayout $fixture | Out-Null } catch { $rejected = $true }
    Assert $rejected "A missing staged catalog must fail closed."
    Add-File (Join-Path $project "Content\game\shipboard-catalog.json")
    Add-File (Join-Path $fixture "Other\proxima\Content\Paks\other.pak")
    Add-File (Join-Path $fixture "Other\proxima\Content\game\shipboard-catalog.json")
    Add-File (Join-Path $fixture "Other\proxima.exe")
    $rejected = $false
    try { Resolve-ProximaPackagedLayout $fixture | Out-Null } catch { $rejected = $true }
    Assert $rejected "Ambiguous complete distributions must fail closed."
    $flat = Join-Path $fixture "Flat"
    Add-File (Join-Path $flat "proxima.exe")
    Add-File (Join-Path $flat "Content\Paks\proxima.pak")
    Add-File (Join-Path $flat "Content\game\shipboard-catalog.json")
    $layout = Resolve-ProximaPackagedLayout $flat
    Assert ($layout.DistributionRoot -eq $flat -and $layout.NativeCatalogRelative -eq "Content\game\shipboard-catalog.json") "Expected flat layout."
    Write-Host "Packaged layout fixtures passed: bootstrap, shipping fallback, missing catalog, ambiguity, flat layout."
} finally {
    if (Test-Path -LiteralPath $fixture) { Remove-Item -LiteralPath $fixture -Recurse -Force }
}
