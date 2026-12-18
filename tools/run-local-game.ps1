param(
    [string] $ExecutablePath
)

$ErrorActionPreference = "Stop"
$distributionRoot = $PSScriptRoot
$runtimeBundle = Join-Path $distributionRoot "ProximaLocalRuntime"
$packagedMode = Test-Path -LiteralPath (Join-Path $runtimeBundle "manifest.json") -PathType Leaf
if ($packagedMode) {
    $repositoryRoot = $runtimeBundle
    $serviceRoot = Join-Path $runtimeBundle "services\game-api"
    $serviceEntry = Join-Path $serviceRoot "src\server.js"
    $raidConfig = Join-Path $runtimeBundle "local-raids.json"
    $nodeExecutable = Join-Path $runtimeBundle "node.exe"
    $runtimeManifestPath = Join-Path $runtimeBundle "manifest.json"
    try { $runtimeManifest = Get-Content -LiteralPath $runtimeManifestPath -Raw | ConvertFrom-Json }
    catch { [Console]::Error.WriteLine("Local game startup failed: invalid packaged manifest."); exit 1 }
    if ($runtimeManifest.project_directory -notin @("", "proxima") -or
        $runtimeManifest.native_catalog_file -ne (($runtimeManifest.project_directory + "\Content\game\shipboard-catalog.json").TrimStart('\')) -or
        $runtimeManifest.executable_file -notmatch '^(proxima\.exe|proxima\\Binaries\\Win64\\proxima(-Win64-(Shipping|Development))?\.exe|Binaries\\Win64\\proxima(-Win64-(Shipping|Development))?\.exe)$') {
        [Console]::Error.WriteLine("Local game startup failed: invalid packaged layout paths.")
        exit 1
    }
} else {
    $repositoryRoot = Split-Path -Parent $PSScriptRoot
    $serviceRoot = Join-Path $repositoryRoot "services\game-api"
    $serviceEntry = Join-Path $serviceRoot "src\server.js"
    $raidConfig = Join-Path $repositoryRoot "Config\local-raids.json"
    $nodeExecutable = $null
}
$projectRoot = if ($packagedMode -and $runtimeManifest.project_directory) {
    Join-Path $distributionRoot $runtimeManifest.project_directory
} else { $distributionRoot }
$contentRoot = Join-Path $projectRoot "Content"
if ([string]::IsNullOrWhiteSpace($ExecutablePath)) {
    if ($packagedMode) { $executable = Join-Path $distributionRoot $runtimeManifest.executable_file }
    else {
        $gameExecutable = Get-ChildItem -LiteralPath $distributionRoot -Recurse -File -Filter "proxima.exe" -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if (-not $gameExecutable) {
            [Console]::Error.WriteLine("Local game startup failed: packaged proxima.exe was not found under $distributionRoot.")
            exit 1
        }
        $executable = $gameExecutable.FullName
    }
} elseif ([IO.Path]::IsPathRooted($ExecutablePath)) {
    $executable = [IO.Path]::GetFullPath($ExecutablePath)
} else {
    $executable = [IO.Path]::GetFullPath((Join-Path (Get-Location).Path $ExecutablePath))
}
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
    [Console]::Error.WriteLine("Local game startup failed: $Message")
    exit 1
}

if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    Stop-WithError "Packaged game executable not found: $executable"
}
if (-not (Test-Path -LiteralPath $serviceEntry -PathType Leaf)) {
    Stop-WithError "Real local game API entrypoint is missing: $serviceEntry"
}
$issuerEntry = Join-Path $serviceRoot "src\local-session-issuer.js"
if (-not (Test-Path -LiteralPath $issuerEntry -PathType Leaf)) {
    Stop-WithError "Local session lease issuer is missing: $issuerEntry"
}
if (-not (Test-Path -LiteralPath $raidConfig -PathType Leaf)) {
    Stop-WithError "Explicit local raid/map allowlist is missing: $raidConfig"
}

$nodePath = $nodeExecutable
if (-not $packagedMode) {
    $nodeCommand = Get-Command node -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($nodeCommand) {
        $nodePath = $nodeCommand.Source
    }
}
if (-not $nodePath -or -not (Test-Path -LiteralPath $nodePath -PathType Leaf)) {
    Stop-WithError "Bundled Node.js 26+ runtime is missing; the durable local service cannot start."
}
$nodeVersion = (& $nodePath --version).Trim()
if ($nodeVersion -notmatch '^v(\d+)\.' -or [int]$Matches[1] -lt 26) {
    Stop-WithError "Node.js 26 or newer is required; bundled/found runtime is '$nodeVersion'."
}

$blockers = [System.Collections.Generic.List[string]]::new()
$config = $null
try {
    $config = Get-Content -LiteralPath $raidConfig -Raw | ConvertFrom-Json
} catch {
    Stop-WithError "Local raid allowlist is invalid JSON: $($_.Exception.Message)"
}
if ($packagedMode) {
    try {
        $runtimeManifest = Get-Content -LiteralPath $runtimeManifestPath -Raw | ConvertFrom-Json
    } catch {
        Stop-WithError "Packaged local runtime manifest is invalid: $($_.Exception.Message)"
    }
    $expectedPackages = @($maps | ForEach-Object { $_.Package } | Sort-Object)
    $manifestPackages = @($runtimeManifest.map_packages | Sort-Object)
    if ($runtimeManifest.schema_version -ne 1 -or $runtimeManifest.node_major -lt 26 -or
        $runtimeManifest.service_entry -ne "services\game-api\src\server.js" -or $runtimeManifest.raid_config -ne "local-raids.json" -or
        $runtimeManifest.catalog_file -ne "content\game\shipboard-catalog.json" -or
        $runtimeManifest.catalog_sha256 -notmatch '^[A-Fa-f0-9]{64}$' -or
        $runtimeManifest.health_policy_sha256 -notmatch '^[A-Fa-f0-9]{64}$' -or
        ($expectedPackages -join "|") -ne ($manifestPackages -join "|")) {
        $blockers.Add("Packaged service manifest does not declare the required runtime and all approved map packages.")
    }
    foreach ($catalogPath in @(
        (Join-Path $runtimeBundle "content\game\shipboard-catalog.json"),
        (Join-Path $distributionRoot $runtimeManifest.native_catalog_file)
    )) {
        if (-not (Test-Path -LiteralPath $catalogPath -PathType Leaf) -or
            (Get-FileHash -LiteralPath $catalogPath -Algorithm SHA256).Hash -ne $runtimeManifest.catalog_sha256) {
            $blockers.Add("Native/service catalog is missing or its bytes differ from the packaged catalog manifest: $catalogPath")
        }
    }
    foreach ($policyPath in @(
        (Join-Path $runtimeBundle "content\game\player-health-policy.json"),
        (Join-Path $contentRoot "game\player-health-policy.json")
    )) {
        if (-not (Test-Path -LiteralPath $policyPath -PathType Leaf) -or
            (Get-FileHash -LiteralPath $policyPath -Algorithm SHA256).Hash -ne $runtimeManifest.health_policy_sha256) {
            $blockers.Add("Native/service player-health policy is missing or differs from the packaged manifest: $policyPath")
        }
    }
    $pakDirectory = Join-Path $projectRoot "Content\Paks"
    if (-not (Test-Path -LiteralPath $pakDirectory -PathType Container) -or
        -not (Get-ChildItem -LiteralPath $pakDirectory -File -Filter "*.pak" -ErrorAction SilentlyContinue)) {
        $blockers.Add("Packaged Unreal content paks are missing.")
    }
} else {
    $repositoryRoot = Split-Path -Parent $PSScriptRoot
}
foreach ($map in $maps) {
    if (-not $packagedMode -and -not (Test-Path -LiteralPath $map.Asset -PathType Leaf)) {
        $blockers.Add("Missing actual cooked/source map asset: $($map.Asset)")
    }
    if (-not $packagedMode -and -not (Test-Path -LiteralPath $map.Layout -PathType Leaf)) {
        $blockers.Add("Missing approved layout contract: $($map.Layout)")
        continue
    }
    if (-not $packagedMode) {
        try {
            $layout = Get-Content -LiteralPath $map.Layout -Raw | ConvertFrom-Json
        } catch {
            $blockers.Add("Invalid layout JSON at $($map.Layout): $($_.Exception.Message)")
            continue
        }
        if ($layout.area_id -ne $map.Id -or $layout.map -ne $map.Package) {
            $blockers.Add("Layout identity/package mismatch for $($map.Id).")
        }
        foreach ($contractKey in @(
            "geometry_assets",
            "door_mesh_asset",
            "door_frame_asset",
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
                $blockers.Add("Layout $($map.Id) has unresolved runtime contract '$contractKey'.")
            }
        }
    }
}
if ($config.schema_version -ne 1 -or $config.raids.Count -ne 12) {
    $blockers.Add("Local raid allowlist must contain the twelve schema-version-1 approved map bindings.")
}
foreach ($map in $maps) {
    $binding = @($config.raids | Where-Object { $_.map_id -eq $map.Id })
    if ($binding.Count -ne 1 -or $binding[0].map_package -ne $map.Package) {
        $blockers.Add("Local raid allowlist does not bind $($map.Id) to $($map.Package).")
    }
}
if ($blockers.Count -gt 0) {
    [Console]::Error.WriteLine("Local game startup blocked by $($blockers.Count) missing dependency/data item(s):")
    foreach ($blocker in $blockers) {
        [Console]::Error.WriteLine(" - $blocker")
    }
    exit 1
}

$stateDirectory = Join-Path $env:LOCALAPPDATA "Proxima"
New-Item -ItemType Directory -Path $stateDirectory -Force | Out-Null
. (Join-Path $PSScriptRoot "local-session.ps1")
$localSession = $null
try {
try {
    $localSession = New-ProximaLocalSession $stateDirectory
} catch {
    Stop-WithError "Cannot acquire exclusive local session: $($_.Exception.Message)"
}
$identityPath = Join-Path $stateDirectory "local-identity.json"
if (Test-Path -LiteralPath $identityPath -PathType Leaf) {
    try {
        $identity = Get-Content -LiteralPath $identityPath -Raw | ConvertFrom-Json
    } catch {
        Stop-WithError "Persistent local account identity is corrupt; refusing to replace it: $identityPath"
    }
    if (-not $identity.account_id -or -not $identity.character_id) {
        Stop-WithError "Persistent local account identity is incomplete: $identityPath"
    }
} else {
    $identity = [pscustomobject]@{
        account_id = "local_account_$([guid]::NewGuid().ToString('N'))"
        character_id = "local_character_$([guid]::NewGuid().ToString('N'))"
    }
    $identity | ConvertTo-Json | Set-Content -LiteralPath $identityPath -Encoding utf8
}

function New-LocalCredential {
    $bytes = New-Object byte[] 32
    $generator = [Security.Cryptography.RandomNumberGenerator]::Create()
    try {
        $generator.GetBytes($bytes)
    } finally {
        $generator.Dispose()
    }
    return [BitConverter]::ToString($bytes).Replace("-", "").ToLowerInvariant()
}

$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
$listener.Start()
$servicePort = ([Net.IPEndPoint]$listener.LocalEndpoint).Port
$listener.Stop()
$databasePath = Join-Path $stateDirectory "local-player.sqlite"
$serviceLog = Join-Path $stateDirectory "local-service.log"
$serviceErrorLog = Join-Path $stateDirectory "local-service-error.log"
$environmentNames = @(
    "PROXIMA_SERVICE_MODE",
    "PROXIMA_SERVICE_BASE_URL",
    "PROXIMA_LOCAL_DATABASE_PATH",
    "PROXIMA_LOCAL_HOST",
    "PROXIMA_LOCAL_PORT",
    "PROXIMA_LOCAL_PLAYER_TOKEN",
    "PROXIMA_LOCAL_SERVER_TOKEN",
    "PROXIMA_LOCAL_LEASE_EPOCH",
    "PROXIMA_LOCAL_LEASE_ISSUER",
    "PROXIMA_LOCAL_ACCOUNT_ID",
    "PROXIMA_LOCAL_CHARACTER_ID",
    "PROXIMA_LOCAL_RAID_CONFIG_PATH",
    "PROXIMA_LOCAL_STATE_DIRECTORY",
    "PROXIMA_LOG_HTTP_ERRORS"
)
$previousEnvironment = @{}
foreach ($name in $environmentNames) {
    $previousEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, "Process")
}

$serviceProcess = $null
$leaseIssued = $false
function Invoke-LocalLeaseIssuer([string] $Operation) {
    $stdout = Join-Path $stateDirectory "local-issuer-output.log"
    $stderr = Join-Path $stateDirectory "local-issuer-error.log"
    $env:PROXIMA_LOCAL_LEASE_ISSUER = "1"
    try {
        $issuer = $localSession.Job.Start(
            $nodePath, [string[]]@("src\local-session-issuer.js", $Operation),
            $serviceRoot, $stdout, $stderr, 0)
        if (-not $issuer.WaitForExit(15000)) {
            Stop-Process -Id $issuer.Id -ErrorAction SilentlyContinue
            if (-not $issuer.WaitForExit(15000)) {
                throw "Local lease issuer timed out and did not terminate; local session remains unverified."
            }
            throw "Local lease issuer timed out."
        }
        if ($issuer.ExitCode -ne 0) {
            throw "Local lease issuer failed; inspect $stderr."
        }
        $output = Get-Content -LiteralPath $stdout -Raw
        if ($null -eq $output) { return "" }
        return $output.Trim()
    } finally {
        [Environment]::SetEnvironmentVariable("PROXIMA_LOCAL_LEASE_ISSUER", $null, "Process")
    }
}
try {
    $env:PROXIMA_SERVICE_MODE = "local-listen-server"
    $env:PROXIMA_SERVICE_BASE_URL = "http://127.0.0.1:$servicePort"
    $env:PROXIMA_LOCAL_DATABASE_PATH = $databasePath
    $env:PROXIMA_LOCAL_HOST = "127.0.0.1"
    $env:PROXIMA_LOCAL_PORT = "$servicePort"
    $env:PROXIMA_LOCAL_PLAYER_TOKEN = New-LocalCredential
    $env:PROXIMA_LOCAL_SERVER_TOKEN = New-LocalCredential
    $env:PROXIMA_LOCAL_ACCOUNT_ID = $identity.account_id
    $env:PROXIMA_LOCAL_CHARACTER_ID = $identity.character_id
    $env:PROXIMA_LOCAL_RAID_CONFIG_PATH = $raidConfig
    $env:PROXIMA_LOCAL_STATE_DIRECTORY = $stateDirectory
    $env:PROXIMA_LOG_HTTP_ERRORS = "1"

    function Write-ServiceDiagnosticLog([string] $Message) {
        try {
            $stream = [IO.File]::Open(
                $serviceLog,
                [IO.FileMode]::Append,
                [IO.FileAccess]::Write,
                [IO.FileShare]::ReadWrite)
            try {
                $writer = [IO.StreamWriter]::new($stream, [Text.Encoding]::UTF8)
                try {
                    $writer.WriteLine("[$([DateTime]::UtcNow.ToString('o'))] [launcher] $Message")
                } finally {
                    $writer.Dispose()
                }
            } finally {
                $stream.Dispose()
            }
        } catch {
            # Best-effort diagnostic logging must never block local launch.
        }
    }

    $epoch = Invoke-LocalLeaseIssuer "issue"
    [long] $epochNumber = 0
    if ($epoch -notmatch '^[1-9][0-9]{0,15}$' -or
        -not [long]::TryParse($epoch, [ref]$epochNumber) -or $epochNumber -gt 9007199254740991) {
        throw "Local lease issuer returned an invalid epoch."
    }
    $env:PROXIMA_LOCAL_LEASE_EPOCH = $epoch
    $leaseIssued = $true

    $serviceProcess = $localSession.Job.Start(
        $nodePath, [string[]]@("src\server.js"), $serviceRoot, $serviceLog, $serviceErrorLog, 1)

    $ready = $false
    for ($attempt = 0; $attempt -lt 40; $attempt++) {
        if ($serviceProcess.HasExited) {
            Write-ServiceDiagnosticLog "Local service exited before readiness (exit=$($serviceProcess.ExitCode)) url=$($env:PROXIMA_SERVICE_BASE_URL) port=$servicePort"
            Stop-WithError "Local service exited before readiness; inspect $serviceErrorLog."
        }
        try {
            $readiness = Invoke-RestMethod -Uri "$($env:PROXIMA_SERVICE_BASE_URL)/v1/health/ready" -Headers @{ Authorization = "Bearer $($env:PROXIMA_LOCAL_SERVER_TOKEN)" } -TimeoutSec 2
            if ($readiness.ok -eq $true -and $readiness.mode -eq "local-listen-server") {
                $ready = $true
                break
            }
        } catch {
            $statusCode = $null
            if ($_.Exception.Response -and $_.Exception.Response.StatusCode) {
                $statusCode = [int]$_.Exception.Response.StatusCode
            }
            if ($statusCode -and $statusCode -ge 400) {
                Write-ServiceDiagnosticLog "Readiness probe HTTP $statusCode url=$($env:PROXIMA_SERVICE_BASE_URL)/v1/health/ready port=$servicePort"
            }
            Start-Sleep -Milliseconds 250
        }
    }
    if (-not $ready) {
        Write-ServiceDiagnosticLog "Local API failed readiness timeout url=$($env:PROXIMA_SERVICE_BASE_URL) port=$servicePort"
        Stop-WithError "Local API did not become ready; inspect $serviceErrorLog."
    }
    $connectionCommand = Get-Command Get-NetTCPConnection -ErrorAction SilentlyContinue
    if (-not $connectionCommand) {
        Stop-WithError "Cannot verify which process owns the local API listener; refusing to pass credentials to the game."
    }
    $listener = Get-NetTCPConnection -LocalPort $servicePort -State Listen -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (-not $listener -or $listener.OwningProcess -ne $serviceProcess.Id) {
        Stop-WithError "Local API listener ownership did not match the launched companion process."
    }
    Write-ServiceDiagnosticLog "Local service ready url=$($env:PROXIMA_SERVICE_BASE_URL) port=$servicePort pid=$($serviceProcess.Id) epoch=$epoch db=$databasePath"

    $gameProcess = $localSession.Job.Start(
        $executable, [string[]]@("-ProximaLocalRaid"),
        (Split-Path -Parent $executable), $null, $null, 2)
    while ($localSession.Job.GameHasProcesses()) {
        if ($serviceProcess.HasExited) {
            throw "Local service exited while the game was running; inspect $serviceErrorLog."
        }
        Start-Sleep -Milliseconds 500
    }
    $gameProcess.WaitForExit()
    if ($gameProcess.ExitCode -ne 0) {
        throw "Packaged game exited with code $($gameProcess.ExitCode)."
    }
} finally {
    $cleanupFailure = $null
    try {
        $localSession.Job.TerminateChildren()
        $deadline = [Diagnostics.Stopwatch]::StartNew()
        while ($localSession.Job.ChildrenHaveProcesses() -and $deadline.Elapsed.TotalSeconds -lt 15) {
            Start-Sleep -Milliseconds 100
        }
        if ($localSession.Job.ChildrenHaveProcesses()) {
            throw "Local child processes did not terminate; lease was not revoked."
        }
        if ($leaseIssued) {
            $revokeOutput = Invoke-LocalLeaseIssuer "revoke"
            if (-not [string]::IsNullOrWhiteSpace($revokeOutput)) {
                throw "Local lease revocation returned unexpected output."
            }
        }
    } catch {
        $cleanupFailure = $_.Exception.Message
    }
    foreach ($name in $environmentNames) {
        [Environment]::SetEnvironmentVariable($name, $previousEnvironment[$name], "Process")
    }
    if ($cleanupFailure) {
        throw "Local session cleanup failed: $cleanupFailure"
    }
}
} finally {
    if ($localSession) {
        $localSession.Job.Dispose()
        $localSession.Lock.Dispose()
    }
}
