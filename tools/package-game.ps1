param(
    [ValidateSet("Development", "Shipping")]
    [string] $Configuration = "Shipping",
    [string] $ArchiveDirectory = "dist\windows",
    [int] $MaxParallelActions = 3,
    [switch] $SkipBuild,
    [switch] $SkipCook
)

$ErrorActionPreference = "Stop"
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$projectFile = Join-Path $repositoryRoot "proxima.uproject"
$engineRoot = if ($env:PROXIMA_UE_ROOT) { $env:PROXIMA_UE_ROOT } else { Join-Path $repositoryRoot "UnrealEngine" }
$runUat = Join-Path $engineRoot "Engine\Build\BatchFiles\RunUAT.bat"
$engineIni = Join-Path $repositoryRoot "Config\DefaultEngine.ini"
$gameIni = Join-Path $repositoryRoot "Config\DefaultGame.ini"
$contentRoot = Join-Path $repositoryRoot "Content"
$localServiceRoot = Join-Path $repositoryRoot "services\game-api"
$localRaidConfig = Join-Path $repositoryRoot "Config\local-raids.json"

$maps = @(
    [pscustomobject]@{
        Id = "ship_maintenance_bay"
        Package = "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_MaintenanceBayRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_maintenance_bay.json"
    },
    [pscustomobject]@{
        Id = "ship_transit_concourse"
        Package = "/Game/ShipLayouts/Maps/L_TransitConcourseRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_TransitConcourseRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_transit_concourse.json"
    },
    [pscustomobject]@{
        Id = "ship_reclamation_plant"
        Package = "/Game/ShipLayouts/Maps/L_ReclamationPlantRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_ReclamationPlantRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_reclamation_plant.json"
    },
    [pscustomobject]@{
        Id = "ship_hydroponics_ring"
        Package = "/Game/ShipLayouts/Maps/L_HydroponicsRingRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_HydroponicsRingRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_hydroponics_ring.json"
    },
    [pscustomobject]@{
        Id = "ship_cargo_spine"
        Package = "/Game/ShipLayouts/Maps/L_CargoSpineRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_CargoSpineRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_cargo_spine.json"
    },
    [pscustomobject]@{
        Id = "ship_hab_terrace"
        Package = "/Game/ShipLayouts/Maps/L_HabTerraceRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_HabTerraceRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_hab_terrace.json"
    },
    [pscustomobject]@{
        Id = "ship_medbay_quarantine"
        Package = "/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_MedbayQuarantineRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_medbay_quarantine.json"
    },
    [pscustomobject]@{
        Id = "ship_agronomy_vault"
        Package = "/Game/ShipLayouts/Maps/L_AgronomyVaultRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_AgronomyVaultRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_agronomy_vault.json"
    },
    [pscustomobject]@{
        Id = "ship_reactor_annulus"
        Package = "/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_ReactorAnnulusRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_reactor_annulus.json"
    },
    [pscustomobject]@{
        Id = "ship_security_citadel"
        Package = "/Game/ShipLayouts/Maps/L_SecurityCitadelRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_SecurityCitadelRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_security_citadel.json"
    },
    [pscustomobject]@{
        Id = "ship_cryo_vaults"
        Package = "/Game/ShipLayouts/Maps/L_CryoVaultsRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_CryoVaultsRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_cryo_vaults.json"
    },
    [pscustomobject]@{
        Id = "ship_command_deck"
        Package = "/Game/ShipLayouts/Maps/L_CommandDeckRaid"
        Asset = Join-Path $contentRoot "ShipLayouts\Maps\L_CommandDeckRaid.umap"
        Layout = Join-Path $repositoryRoot "content\ship-layouts\ship_command_deck.json"
    }
)

function Stop-WithError([string] $Message) {
    [Console]::Error.WriteLine("Packaging preflight failed: $Message")
    exit 1
}

if (-not (Test-Path -LiteralPath $projectFile -PathType Leaf)) {
    Stop-WithError "Project descriptor not found: $projectFile"
}
if (-not (Test-Path -LiteralPath $engineIni -PathType Leaf)) {
    Stop-WithError "Engine map configuration not found: $engineIni"
}
if (-not (Test-Path -LiteralPath $gameIni -PathType Leaf)) {
    Stop-WithError "Packaging cook-list configuration not found: $gameIni"
}
if (-not (Test-Path -LiteralPath $localServiceRoot -PathType Container) -or
    -not (Test-Path -LiteralPath (Join-Path $localServiceRoot "src\server.js") -PathType Leaf) -or
    -not (Test-Path -LiteralPath $localRaidConfig -PathType Leaf)) {
    Stop-WithError "Local durable game-service source or explicit raid allowlist is missing."
}

$nodeCommand = Get-Command node -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $nodeCommand) {
    Stop-WithError "Packaging the local companion requires a Node.js 26+ runtime to bundle."
}
$nodeVersion = (& $nodeCommand.Source --version).Trim()
if ($nodeVersion -notmatch '^v(\d+)\.' -or [int]$Matches[1] -lt 26) {
    Stop-WithError "Node.js 26+ is required for the durable local SQLite service; found '$nodeVersion'."
}
$nodeLicense = Join-Path (Split-Path -Parent $nodeCommand.Source) "LICENSE"
if (-not (Test-Path -LiteralPath $nodeLicense -PathType Leaf)) {
    $nodeLicense = Join-Path (Split-Path -Parent $nodeCommand.Source) "LICENSE.txt"
}

$engineConfig = Get-Content -LiteralPath $engineIni -Raw
$expectedStartup = "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid.L_MaintenanceBayRaid"
$preflightErrors = [System.Collections.Generic.List[string]]::new()
foreach ($requiredFile in @(
    "content\game\shipboard-catalog.json",
    "content\game\player-health-policy.json",
    "content\game\security-probation-policy.json",
    "content\game\icons\icon-manifest.json",
    "services\settlement\src\index.js",
    "services\settlement\package.json",
    "services\progression\src\index.js",
    "services\progression\package.json",
    "services\matchmaking\src\index.js",
    "services\matchmaking\package.json",
    "libs\quest-progression\src\index.js",
    "libs\quest-progression\package.json",
    "services\game-api\src\local-session-issuer.js",
    "tools\content-validator\package.json",
    "tools\content-validator\src\shipboard-catalog-validator.js",
    "tools\content-validator\src\player-health-policy-validator.js",
    "tools\content-validator\src\schema-validator.js",
    "tools\content-validator\schemas\shipboard-catalog.schema.json",
    "tools\content-validator\schemas\player-health-policy.schema.json",
    "tools\content-validator\bin\validate-shipboard-catalog.js"
)) {
    if (-not (Test-Path -LiteralPath (Join-Path $repositoryRoot $requiredFile) -PathType Leaf)) {
        $preflightErrors.Add("Local companion dependency is missing: $requiredFile")
    }
}
foreach ($key in @("GameDefaultMap", "ServerDefaultMap")) {
    $match = [regex]::Match($engineConfig, "(?m)^$key=([^\r\n]+)\r?$")
    if (-not $match.Success -or $match.Groups[1].Value.Trim() -ne $expectedStartup) {
        $preflightErrors.Add("$key must explicitly point to the approved ship startup map '$expectedStartup'; engine fallback maps are not accepted.")
    }
}
$recastConfig = [regex]::Match(
    $engineConfig,
    "(?ms)^\[/Script/NavigationSystem\.RecastNavMesh\]\s*(.*?)(?=^\[|\z)")
if (-not $recastConfig.Success -or
    -not [regex]::IsMatch($recastConfig.Groups[1].Value, "(?m)^RuntimeGeneration=Dynamic\s*\r?$")) {
    $preflightErrors.Add("RecastNavMesh RuntimeGeneration must be Dynamic for door modifier updates in packaged/server navigation.")
}

$gameConfig = Get-Content -LiteralPath $gameIni -Raw
if (-not $gameConfig.Contains('+DirectoriesToAlwaysStageAsNonUFS=(Path="game")')) {
    $preflightErrors.Add("The native server catalog must be staged as NonUFS Content\game.")
}
$catalogFile = Join-Path $repositoryRoot "content\game\shipboard-catalog.json"
$healthPolicyFile = Join-Path $repositoryRoot "content\game\player-health-policy.json"
$catalogValidator = Join-Path $repositoryRoot "tools\content-validator\bin\validate-shipboard-catalog.js"
if ((Test-Path -LiteralPath $catalogFile -PathType Leaf) -and (Test-Path -LiteralPath $catalogValidator -PathType Leaf)) {
    & $nodeCommand.Source $catalogValidator $catalogFile
    if ($LASTEXITCODE -ne 0) { $preflightErrors.Add("The shared server/native gameplay catalog failed semantic validation.") }
}
foreach ($map in $maps) {
    $layout = $null
    $cookEntry = '+MapsToCook=(FilePath="' + $map.Package + '")'
    if (-not $gameConfig.Contains($cookEntry)) {
        $preflightErrors.Add("Cook list does not include $($map.Package).")
    }
    if (-not (Test-Path -LiteralPath $map.Layout -PathType Leaf)) {
        $preflightErrors.Add("Approved layout/runtime contract is missing: $($map.Layout)")
    } else {
        try {
            $layout = Get-Content -LiteralPath $map.Layout -Raw | ConvertFrom-Json
        } catch {
            $preflightErrors.Add("Layout is not valid JSON: $($map.Layout) ($($_.Exception.Message))")
            $layout = $null
        }
    }
    if ($layout) {
        if ($layout.area_id -ne $map.Id -or $layout.map -ne $map.Package) {
            $preflightErrors.Add("Layout identity/package does not match the approved map contract for $($map.Id).")
        }
        if (-not $layout.runtime_contracts) {
            $preflightErrors.Add("Layout $($map.Id) has no runtime_contracts section.")
        } else {
            foreach ($contractKey in @(
                "geometry_assets",
                "door_actor",
                "door_mesh_asset",
                "door_frame_asset",
                "door_swing_clearance",
                "loot_target",
                "loot_interaction_policy",
                "extraction_endpoint_ids",
                "extraction_radius_cm",
                "extraction_hold_seconds",
                "guard_configuration",
                "civilian_configuration",
                "environmental_object_bindings",
                "approved_loot_catalog",
                "npc_corpse_drop_policy",
                "corpse_custody_consequence_provider",
                "playable_startup_contract",
                "dynamic_navigation"
            )) {
                $contractValue = $layout.runtime_contracts.$contractKey
                $isEmptyArray = $contractValue -is [array] -and $contractValue.Count -eq 0
                $isEmptyString = $contractValue -is [string] -and [string]::IsNullOrWhiteSpace($contractValue)
                if ($null -eq $contractValue -or $isEmptyArray -or $isEmptyString) {
                    $preflightErrors.Add("Layout $($map.Id) has unresolved runtime contract '$contractKey'; approved gameplay authoring is required before packaging.")
                } elseif ($contractValue -is [pscustomobject] -and $contractValue.status -eq "blocked") {
                    $preflightErrors.Add("Layout $($map.Id) has a blocked runtime contract '$contractKey'; draft data is not playable readiness.")
                }
            }
        }
    }
    if (-not (Test-Path -LiteralPath $map.Asset -PathType Leaf)) {
        $preflightErrors.Add("Required real Unreal map asset is missing: $($map.Asset). Generate and review the actual ship interior .umap in the approved content pipeline; no fallback or geometry-only map is packaged.")
    }
}

if (-not (Test-Path -LiteralPath $runUat -PathType Leaf)) {
    $preflightErrors.Add("Unreal Automation Tool was not found at '$runUat'. Set PROXIMA_UE_ROOT to an installed/configured Unreal Engine 5.8 source build.")
}
if ($preflightErrors.Count -gt 0) {
    [Console]::Error.WriteLine("Packaging preflight failed with $($preflightErrors.Count) blocker(s):")
    foreach ($errorMessage in $preflightErrors) {
        [Console]::Error.WriteLine(" - $errorMessage")
    }
    exit 1
}

$archivePath = if ([IO.Path]::IsPathRooted($ArchiveDirectory)) {
    $ArchiveDirectory
} else {
    Join-Path $repositoryRoot $ArchiveDirectory
}
$mapList = ($maps | ForEach-Object { $_.Package }) -join "+"
$buildFlag = if ($SkipBuild) { "-nobuild" } else { "-build" }
$cookFlag = if ($SkipCook) { "-skipcook" } else { "-cook" }
$arguments = @(
    "BuildCookRun",
    "-NoCompile",
    "-project=$projectFile",
    "-target=proxima",
    "-noP4",
    "-utf8output",
    "-platform=Win64",
    "-clientconfig=$Configuration",
    $buildFlag,
    $cookFlag,
    "-stage",
    "-pak",
    "-NoBootstrapExe",
    "-archive",
    "-archivedirectory=$archivePath",
    "-map=$mapList",
    "-ubtargs=-NoUBA -MaxParallelActions=$MaxParallelActions"
)

Write-Host "Packaging Proxima for Win64 ($Configuration)."
Write-Host "Archive: $archivePath"
& $runUat @arguments
if ($LASTEXITCODE -ne 0) {
    Stop-WithError "Unreal Automation Tool exited with code $LASTEXITCODE."
}

. (Join-Path $PSScriptRoot "packaged-layout.ps1")
try { $packagedLayout = Resolve-ProximaPackagedLayout -ArchiveDirectory $archivePath }
catch { Stop-WithError $_.Exception.Message }
$distributionRoot = $packagedLayout.DistributionRoot
Write-Host "Packaged game executable: $($packagedLayout.Executable)"

$runtimeBundle = Join-Path $distributionRoot "ProximaLocalRuntime"
$localizationSource = Join-Path $repositoryRoot "Localization"
if (Test-Path -LiteralPath $localizationSource -PathType Container) {
    Copy-Item -LiteralPath $localizationSource -Destination $packagedLayout.ProjectRoot -Recurse -Force
}
$nativeCatalog = $packagedLayout.NativeCatalog
if (-not (Test-Path -LiteralPath $nativeCatalog -PathType Leaf) -or
    (Get-FileHash -LiteralPath $nativeCatalog -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $catalogFile -Algorithm SHA256).Hash) {
    Stop-WithError "The staged native catalog is missing or differs from the validated service catalog."
}
$nativeHealthPolicy = Join-Path (Split-Path -Parent $nativeCatalog) "player-health-policy.json"
if (-not (Test-Path -LiteralPath $nativeHealthPolicy -PathType Leaf) -or
    (Get-FileHash -LiteralPath $nativeHealthPolicy -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $healthPolicyFile -Algorithm SHA256).Hash) {
    Stop-WithError "The staged native player-health policy is missing or differs from the approved policy."
}
New-Item -ItemType Directory -Path $runtimeBundle -Force | Out-Null
Copy-Item -LiteralPath $nodeCommand.Source -Destination (Join-Path $runtimeBundle "node.exe") -Force
if (Test-Path -LiteralPath $nodeLicense -PathType Leaf) {
    Copy-Item -LiteralPath $nodeLicense -Destination (Join-Path $runtimeBundle "LICENSE") -Force
}
foreach ($packagePath in @(
    "services\economy",
    "services\game-api",
    "services\identity",
    "services\insurance",
    "services\inventory",
    "services\marketplace",
    "services\matchmaking",
    "services\progression",
    "services\settlement",
    "services\social",
    "services\telemetry",
    "services\voice",
    "libs\armor",
    "libs\crafting",
    "libs\faction-standing",
    "libs\hideout",
    "libs\medical",
    "libs\quest-progression",
    "libs\raid-core",
    "libs\raid-events",
    "tools\content-validator"
)) {
	$sourcePackage = Join-Path $repositoryRoot $packagePath
	$destinationPackage = Join-Path $runtimeBundle $packagePath
	New-Item -ItemType Directory -Path $destinationPackage -Force | Out-Null
	Copy-Item -LiteralPath (Join-Path $sourcePackage "src") -Destination $destinationPackage -Recurse -Force
	Copy-Item -LiteralPath (Join-Path $sourcePackage "package.json") -Destination $destinationPackage -Force
}
$layoutContent = Join-Path $runtimeBundle "content"
New-Item -ItemType Directory -Path $layoutContent -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $repositoryRoot "content\ship-layouts") -Destination $layoutContent -Recurse -Force
Copy-Item -LiteralPath (Join-Path $repositoryRoot "content\game") -Destination $layoutContent -Recurse -Force
$validatorPackage = Join-Path $runtimeBundle "tools\content-validator"
Copy-Item -LiteralPath (Join-Path $repositoryRoot "tools\content-validator\schemas") -Destination $validatorPackage -Recurse -Force
Copy-Item -LiteralPath (Join-Path $repositoryRoot "tools\content-validator\bin") -Destination $validatorPackage -Recurse -Force
Copy-Item -LiteralPath $localRaidConfig -Destination (Join-Path $runtimeBundle "local-raids.json") -Force
$runtimeManifest = [ordered]@{
	schema_version = 1
	node_major = 26
	service_entry = "services\game-api\src\server.js"
	raid_config = "local-raids.json"
	catalog_file = "content\game\shipboard-catalog.json"
	native_catalog_file = $packagedLayout.NativeCatalogRelative
	executable_file = $packagedLayout.ExecutableRelative
	project_directory = $packagedLayout.ProjectRoot.Substring($distributionRoot.Length).TrimStart('\')
	catalog_sha256 = (Get-FileHash -LiteralPath $catalogFile -Algorithm SHA256).Hash
	health_policy_sha256 = (Get-FileHash -LiteralPath $healthPolicyFile -Algorithm SHA256).Hash
	map_packages = @($maps | ForEach-Object { $_.Package })
}
$runtimeManifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $runtimeBundle "manifest.json") -Encoding utf8
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "run-local-game.ps1") -Destination $distributionRoot -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "run-local-game.cmd") -Destination $distributionRoot -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot "local-session.ps1") -Destination $distributionRoot -Force
Write-Host "Local companion runtime bundled under: $runtimeBundle"
Write-Host "Run run-local-game.cmd to start the loopback-only service and packaged game together."
