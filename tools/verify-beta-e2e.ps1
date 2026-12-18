<#
.SYNOPSIS
    Automated packaged end-to-end verification harness for Proxima Beta (dist\windows).

.DESCRIPTION
    Verifies packaged executable, manifest, launcher scripts, and SHA-256 catalog parity,
    starts an isolated ephemeral instance of the bundled ProximaLocalRuntime\node.exe +
    services\game-api\src\server.js backed by a temporary SQLite database (never touching
    the user's real %LOCALAPPDATA%\Proxima\local-player.sqlite), exercises the complete
    beta HTTP journey end-to-end, and optionally performs a timed packaged game launch
    smoke test with log scanning.

.PARAMETER DistRoot
    Path to the packaged Windows distribution root. Defaults to <repo>\dist\windows.

.PARAMETER LaunchSmokeTest
    When specified, launches the packaged game via run-local-game.ps1 inside an isolated
    temporary LOCALAPPDATA directory for -SmokeTestSeconds, captures proxima.log and
    local-service.log, verifies zero Error:/Rejected/CaptureScene warnings, and stops the
    launched process tree cleanly.

.PARAMETER SmokeTestSeconds
    Duration in seconds to let the packaged game run during -LaunchSmokeTest. Default: 15.
#>
[CmdletBinding()]
param(
    [string] $DistRoot = "",
    [switch] $LaunchSmokeTest,
    [ValidateRange(5, 120)]
    [int] $SmokeTestSeconds = 15
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($DistRoot)) {
    $DistRoot = Join-Path $repoRoot "dist\windows"
}
$resolvedDistRoot = [IO.Path]::GetFullPath($DistRoot)

$script:PassedChecks = 0
$script:FailedChecks = [System.Collections.Generic.List[string]]::new()

function Write-Step([string] $Message) {
    Write-Host "[E2E] $Message" -ForegroundColor Cyan
}

function Assert-Condition([bool] $Condition, [string] $CheckName, [string] $Detail = "") {
    if ($Condition) {
        $script:PassedChecks++
        $suffix = if ($Detail) { " ($Detail)" } else { "" }
        Write-Host "  [PASS] $CheckName$suffix" -ForegroundColor Green
    } else {
        $failureText = if ($Detail) { "${CheckName}: $Detail" } else { $CheckName }
        $script:FailedChecks.Add($failureText)
        Write-Host "  [FAIL] $failureText" -ForegroundColor Red
        throw "Verification failed: $failureText"
    }
}

function New-EphemeralHexSecret([int] $ByteCount = 32) {
    $bytes = New-Object byte[] $ByteCount
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    try {
        $rng.GetBytes($bytes)
    } finally {
        $rng.Dispose()
    }
    return [BitConverter]::ToString($bytes).Replace("-", "").ToLowerInvariant()
}

function Get-FreeLoopbackPort {
    $tcp = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    try {
        $tcp.Start()
        return ([Net.IPEndPoint]$tcp.LocalEndpoint).Port
    } finally {
        $tcp.Stop()
    }
}

function Invoke-ApiJson {
    param(
        [Parameter(Mandatory)] [string] $Method,
        [Parameter(Mandatory)] [string] $Uri,
        [Parameter(Mandatory)] [string] $BearerToken,
        [object] $Body = $null,
        [int] $TimeoutSec = 10
    )
    $headers = @{
        Authorization = "Bearer $BearerToken"
    }
    $params = @{
        Method      = $Method
        Uri         = $Uri
        Headers     = $headers
        TimeoutSec  = $TimeoutSec
        ErrorAction = "Stop"
    }
    if ($null -ne $Body) {
        $params.ContentType = "application/json; charset=utf-8"
        $params.Body = ($Body | ConvertTo-Json -Depth 12 -Compress)
    }
    return Invoke-RestMethod @params
}

function Get-DescendantProcessIds([int] $RootPid) {
    $all = @(Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Select-Object ProcessId, ParentProcessId, Name)
    $byParent = @{}
    foreach ($proc in $all) {
        $parentId = [int]$proc.ParentProcessId
        if (-not $byParent.ContainsKey($parentId)) {
            $byParent[$parentId] = [System.Collections.Generic.List[object]]::new()
        }
        $byParent[$parentId].Add($proc)
    }
    $visited = [System.Collections.Generic.HashSet[int]]::new()
    $ordered = [System.Collections.Generic.List[object]]::new()
    $queue = [System.Collections.Generic.Queue[int]]::new()
    $queue.Enqueue($RootPid)
    while ($queue.Count -gt 0) {
        $current = $queue.Dequeue()
        if ($byParent.ContainsKey($current)) {
            foreach ($child in $byParent[$current]) {
                $childPid = [int]$child.ProcessId
                if ($visited.Add($childPid)) {
                    $ordered.Add($child)
                    $queue.Enqueue($childPid)
                }
            }
        }
    }
    return @($ordered)
}

function Stop-ProcessTreeByPid([int] $RootPid) {
    $descendants = Get-DescendantProcessIds -RootPid $RootPid
    # Terminate leaf-most descendants first, then the root PID.
    $descendants.Reverse()
    foreach ($child in $descendants) {
        Stop-Process -Id ([int]$child.ProcessId) -Force -ErrorAction SilentlyContinue
    }
    Stop-Process -Id $RootPid -Force -ErrorAction SilentlyContinue
}

# Expected 12 Helios Arc shipboard sectors
$expectedMapIds = @(
    "ship_maintenance_bay",
    "ship_transit_concourse",
    "ship_reclamation_plant",
    "ship_hydroponics_ring",
    "ship_cargo_spine",
    "ship_hab_terrace",
    "ship_medbay_quarantine",
    "ship_agronomy_vault",
    "ship_reactor_annulus",
    "ship_security_citadel",
    "ship_cryo_vaults",
    "ship_command_deck"
)

$expectedHeliosWeapons = @(
    "helios.weapon.ar7c",
    "helios.weapon.br47",
    "helios.weapon.kx9",
    "helios.weapon.mcs12",
    "helios.weapon.dm1_762",
    "helios.weapon.lr9s",
    "helios.weapon.hmg556",
    "helios.weapon.cp9",
    "helios.weapon.cp45"
)

try {
    # =========================================================================
    # Phase 1: Packaged build layout & catalog SHA-256 parity
    # =========================================================================
    Write-Step "Phase 1: Verifying packaged layout under $resolvedDistRoot"

    $exePath = Join-Path $resolvedDistRoot "proxima\Binaries\Win64\proxima.exe"
    $runtimeRoot = Join-Path $resolvedDistRoot "ProximaLocalRuntime"
    $manifestPath = Join-Path $runtimeRoot "manifest.json"
    $runCmdPath = Join-Path $resolvedDistRoot "run-local-game.cmd"
    $runPs1Path = Join-Path $resolvedDistRoot "run-local-game.ps1"
    $nodeExePath = Join-Path $runtimeRoot "node.exe"
    $serviceRoot = Join-Path $runtimeRoot "services\game-api"
    $serverEntryPath = Join-Path $serviceRoot "src\server.js"
    $issuerEntryPath = Join-Path $serviceRoot "src\local-session-issuer.js"
    $raidConfigPath = Join-Path $runtimeRoot "local-raids.json"
    $runtimeCatalogPath = Join-Path $runtimeRoot "content\game\shipboard-catalog.json"
    $nativeCatalogPath = Join-Path $resolvedDistRoot "proxima\Content\game\shipboard-catalog.json"

    Assert-Condition (Test-Path -LiteralPath $exePath -PathType Leaf) "Packaged executable exists" $exePath
    Assert-Condition (Test-Path -LiteralPath $manifestPath -PathType Leaf) "ProximaLocalRuntime\manifest.json exists" $manifestPath
    Assert-Condition (Test-Path -LiteralPath $runCmdPath -PathType Leaf) "run-local-game.cmd exists" $runCmdPath
    Assert-Condition (Test-Path -LiteralPath $runPs1Path -PathType Leaf) "run-local-game.ps1 exists" $runPs1Path
    Assert-Condition (Test-Path -LiteralPath $nodeExePath -PathType Leaf) "Bundled node.exe exists" $nodeExePath
    Assert-Condition (Test-Path -LiteralPath $serverEntryPath -PathType Leaf) "Bundled game-api server.js exists" $serverEntryPath
    Assert-Condition (Test-Path -LiteralPath $issuerEntryPath -PathType Leaf) "Bundled local-session-issuer.js exists" $issuerEntryPath
    Assert-Condition (Test-Path -LiteralPath $raidConfigPath -PathType Leaf) "Bundled local-raids.json exists" $raidConfigPath
    Assert-Condition (Test-Path -LiteralPath $runtimeCatalogPath -PathType Leaf) "Runtime shipboard-catalog.json exists" $runtimeCatalogPath
    Assert-Condition (Test-Path -LiteralPath $nativeCatalogPath -PathType Leaf) "Native shipboard-catalog.json exists" $nativeCatalogPath

    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    Assert-Condition ($manifest.schema_version -eq 1) "Manifest schema_version == 1" "actual=$($manifest.schema_version)"
    Assert-Condition ($manifest.node_major -ge 26) "Manifest node_major >= 26" "actual=$($manifest.node_major)"
    Assert-Condition (@($manifest.map_packages).Count -eq 12) "Manifest declares 12 map packages" "actual=$(@($manifest.map_packages).Count)"

    $nodeVersion = (& $nodeExePath --version).Trim()
    $nodeMajorOk = ($nodeVersion -match '^v(\d+)\.') -and ([int]$Matches[1] -ge 26)
    Assert-Condition $nodeMajorOk "Bundled node.exe version >= 26" $nodeVersion

    $runtimeCatalogHash = (Get-FileHash -LiteralPath $runtimeCatalogPath -Algorithm SHA256).Hash.ToUpperInvariant()
    $nativeCatalogHash = (Get-FileHash -LiteralPath $nativeCatalogPath -Algorithm SHA256).Hash.ToUpperInvariant()
    $manifestCatalogHash = [string]$manifest.catalog_sha256
    Assert-Condition ($runtimeCatalogHash -eq $nativeCatalogHash) "Runtime & native shipboard-catalog.json SHA-256 parity" $runtimeCatalogHash
    Assert-Condition ($runtimeCatalogHash -eq $manifestCatalogHash.ToUpperInvariant()) "Catalog SHA-256 matches manifest.json" $manifestCatalogHash

    # =========================================================================
    # Phase 2: Isolated ephemeral Node service & complete Beta HTTP E2E journey
    # =========================================================================
    Write-Step "Phase 2: Starting isolated bundled game-api service on ephemeral loopback port"

    $qaRunId = [guid]::NewGuid().ToString("N")
    $isolatedRoot = Join-Path $repoRoot "Saved\QA\beta-e2e-$qaRunId"
    New-Item -ItemType Directory -Path $isolatedRoot -Force | Out-Null

    $tempDbPath = Join-Path $isolatedRoot "local-player.sqlite"
    $serviceOutLog = Join-Path $isolatedRoot "service-stdout.log"
    $serviceErrLog = Join-Path $isolatedRoot "service-stderr.log"

    $servicePort = Get-FreeLoopbackPort
    $baseUrl = "http://127.0.0.1:$servicePort"
    $playerToken = New-EphemeralHexSecret 32
    $serverToken = New-EphemeralHexSecret 32
    $accountId = "qa_e2e_account_$($qaRunId.Substring(0, 12))"
    $characterId = "qa_e2e_char_$($qaRunId.Substring(0, 12))"

    $managedEnvNames = @(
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
    $savedEnv = @{}
    foreach ($name in $managedEnvNames) {
        $savedEnv[$name] = [Environment]::GetEnvironmentVariable($name, "Process")
    }

    $nodeProcess = $null
    $leaseIssued = $false

    try {
        $env:PROXIMA_SERVICE_MODE = "local-listen-server"
        $env:PROXIMA_SERVICE_BASE_URL = $baseUrl
        $env:PROXIMA_LOCAL_DATABASE_PATH = $tempDbPath
        $env:PROXIMA_LOCAL_HOST = "127.0.0.1"
        $env:PROXIMA_LOCAL_PORT = "$servicePort"
        $env:PROXIMA_LOCAL_PLAYER_TOKEN = $playerToken
        $env:PROXIMA_LOCAL_SERVER_TOKEN = $serverToken
        $env:PROXIMA_LOCAL_ACCOUNT_ID = $accountId
        $env:PROXIMA_LOCAL_CHARACTER_ID = $characterId
        $env:PROXIMA_LOCAL_RAID_CONFIG_PATH = $raidConfigPath
        $env:PROXIMA_LOCAL_STATE_DIRECTORY = $isolatedRoot
        $env:PROXIMA_LOG_HTTP_ERRORS = "1"

        # Issue ephemeral local session lease in isolated SQLite DB
        $env:PROXIMA_LOCAL_LEASE_ISSUER = "1"
        try {
            $epochRaw = (& $nodeExePath $issuerEntryPath "issue" 2>&1)
            if ($LASTEXITCODE -ne 0) {
                throw "local-session-issuer.js issue failed (exit=$LASTEXITCODE): $epochRaw"
            }
            $epoch = ($epochRaw | Out-String).Trim()
        } finally {
            [Environment]::SetEnvironmentVariable("PROXIMA_LOCAL_LEASE_ISSUER", $null, "Process")
        }
        Assert-Condition ($epoch -match '^[1-9][0-9]*$') "Issued ephemeral local lease epoch" "epoch=$epoch"
        $env:PROXIMA_LOCAL_LEASE_EPOCH = $epoch
        $leaseIssued = $true

        $nodeProcess = Start-Process `
            -FilePath $nodeExePath `
            -ArgumentList @("src\server.js") `
            -WorkingDirectory $serviceRoot `
            -NoNewWindow `
            -PassThru `
            -RedirectStandardOutput $serviceOutLog `
            -RedirectStandardError $serviceErrLog

        # Wait for HTTP readiness
        $readyResponse = $null
        for ($attempt = 0; $attempt -lt 60; $attempt++) {
            if ($nodeProcess.HasExited) {
                $stderrText = if (Test-Path -LiteralPath $serviceErrLog) { Get-Content -LiteralPath $serviceErrLog -Raw } else { "" }
                throw "Bundled node.exe exited prematurely (exit=$($nodeProcess.ExitCode)): $stderrText"
            }
            try {
                $probe = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/health/ready" -BearerToken $serverToken -TimeoutSec 2
                if ($probe.ok -eq $true) {
                    $readyResponse = $probe
                    break
                }
            } catch {
                Start-Sleep -Milliseconds 250
            }
        }
        Assert-Condition ($null -ne $readyResponse) "Bundled game-api became ready on $baseUrl" "pid=$($nodeProcess.Id)"

        # 1. GET /v1/health/ready
        Write-Step "Step 1: GET /v1/health/ready"
        $health = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/health/ready" -BearerToken $playerToken
        Assert-Condition ($health.ok -eq $true) "GET /v1/health/ready ok == true"
        Assert-Condition ($health.beta_systems -eq $true) "GET /v1/health/ready beta_systems == true"
        Assert-Condition ($health.capabilities.beta_systems -eq $true -and $health.capabilities.economy -eq $true -and $health.capabilities.marketplace -eq $true) "Beta capabilities enabled"

        # 2. GET /v1/profile/loadout -> AR-7C & 5.56x45mm FMJ starter kit
        Write-Step "Step 2: GET /v1/profile/loadout"
        $loadout = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/profile/loadout" -BearerToken $playerToken
        Assert-Condition ($loadout.ok -eq $true) "GET /v1/profile/loadout ok == true"
        $primaryWeapon = @($loadout.loadout_items | Where-Object { $_.slot_id -eq "weapon_primary" }) | Select-Object -First 1
        $ammoReserve = @($loadout.loadout_items | Where-Object { $_.slot_id -eq "ammo_reserve" }) | Select-Object -First 1
        Assert-Condition ($null -ne $primaryWeapon -and $primaryWeapon.definition_id -eq "helios.weapon.ar7c") `
            "Starter weapon_primary is helios.weapon.ar7c (AR-7C Assault Rifle)" `
            "actual=$($primaryWeapon.definition_id)"
        Assert-Condition ($null -ne $ammoReserve -and $ammoReserve.definition_id -eq "helios.ammo.556x45_fmj") `
            "Starter ammo_reserve is helios.ammo.556x45_fmj" `
            "actual=$($ammoReserve.definition_id)"

        # 3. GET /v1/catalog/raids -> all 12 Helios Arc shipboard sectors
        Write-Step "Step 3: GET /v1/catalog/raids"
        $raidsCatalog = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/catalog/raids" -BearerToken $playerToken
        Assert-Condition ($raidsCatalog.ok -eq $true) "GET /v1/catalog/raids ok == true"
        $actualMapIds = @($raidsCatalog.maps | ForEach-Object { $_.map_id })
        Assert-Condition ($actualMapIds.Count -eq 12) "Catalog serves all 12 raid sectors" "count=$($actualMapIds.Count)"
        $missingMaps = @($expectedMapIds | Where-Object { $_ -notin $actualMapIds })
        Assert-Condition ($missingMaps.Count -eq 0) "All 12 expected Helios Arc shipboard sectors present" "missing=$($missingMaps -join ',')"

        # 4. GET /v1/economy/traders & GET /v1/marketplace/listings -> Helios Arc featured
        Write-Step "Step 4: GET /v1/economy/traders & GET /v1/marketplace/listings"
        $traders = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/economy/traders?page=1&page_size=30" -BearerToken $playerToken
        Assert-Condition ($traders.ok -eq $true) "GET /v1/economy/traders ok == true"
        Assert-Condition (@($traders.items).Count -ge 1) "Traders catalog has items" "count=$(@($traders.items).Count)"
        $topTraderDef = $traders.items[0].definition_id
        Assert-Condition ($topTraderDef -eq "helios.weapon.ar7c") "Traders #1 featured item is helios.weapon.ar7c (not legacy pressure rivet carbine)" "actual=$topTraderDef"
        $traderDefSet = @($traders.items | ForEach-Object { $_.definition_id })
        $missingWeapons = @($expectedHeliosWeapons | Where-Object { $_ -notin $traderDefSet })
        Assert-Condition ($missingWeapons.Count -eq 0) "All 9 Helios Arc weapons appear on Traders page 1" "missing=$($missingWeapons -join ',')"

        $marketplace = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/marketplace/listings?page=1&page_size=30" -BearerToken $playerToken
        Assert-Condition ($marketplace.ok -eq $true) "GET /v1/marketplace/listings ok == true"
        Assert-Condition (@($marketplace.listings).Count -ge 1) "Marketplace has seeded listings" "count=$(@($marketplace.listings).Count)"
        $topMarketDef = $marketplace.listings[0].definition_id
        $hasLegacyRivetListing = @($marketplace.listings | Where-Object { $_.definition_id -eq "shipboard.weapon.pressure_rivet_carbine" }).Count -gt 0
        Assert-Condition ($topMarketDef -eq "helios.weapon.ar7c" -and -not $hasLegacyRivetListing) `
            "Marketplace features Helios Arc AR-7C #1 and excludes legacy pressure_rivet_carbine" `
            "top=$topMarketDef, legacyPresent=$hasLegacyRivetListing"

        # 5. Beta live-service subsystem endpoints
        Write-Step "Step 5: Verifying Hideout, Crafting, Factions, Quests, Insurance, and Voice endpoints"
        $hideout = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/hideout/state" -BearerToken $playerToken
        Assert-Condition ($hideout.ok -eq $true -and @($hideout.stations).Count -ge 1) "GET /v1/hideout/state" "stations=$(@($hideout.stations).Count)"

        $crafting = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/crafting/recipes?page=1&page_size=20" -BearerToken $playerToken
        Assert-Condition ($crafting.ok -eq $true -and $crafting.total_catalog_recipes -ge 1000) "GET /v1/crafting/recipes" "recipes=$($crafting.total_catalog_recipes)"

        $factions = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/factions/standing" -BearerToken $playerToken
        Assert-Condition ($factions.ok -eq $true -and @($factions.factions).Count -eq 12) "GET /v1/factions/standing" "factions=$(@($factions.factions).Count)"

        $quests = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/quests?page=1&page_size=20" -BearerToken $playerToken
        Assert-Condition ($quests.ok -eq $true -and $quests.total_quests -ge 500) "GET /v1/quests" "quests=$($quests.total_quests)"

        $insurance = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/insurance/policies" -BearerToken $playerToken
        Assert-Condition ($insurance.ok -eq $true) "GET /v1/insurance/policies"

        $voice = Invoke-ApiJson -Method "GET" -Uri "$baseUrl/v1/voice/session" -BearerToken $playerToken
        Assert-Condition ($voice.ok -eq $true) "GET /v1/voice/session"

        # 6. POST /v1/raids/ship_maintenance_bay/admission
        Write-Step "Step 6: POST /v1/raids/ship_maintenance_bay/admission"
        $admission = Invoke-ApiJson -Method "POST" `
            -Uri "$baseUrl/v1/raids/ship_maintenance_bay/admission" `
            -BearerToken $serverToken `
            -Body @{
                schema_version  = 1
                idempotency_key = "qa-e2e-admit-$qaRunId"
            }
        Assert-Condition ($admission.ok -eq $true) "Raid admission succeeded" "raid_instance_id=$($admission.raid_instance_id)"
        Assert-Condition ($admission.map_id -eq "ship_maintenance_bay") "Admission map_id == ship_maintenance_bay"
        Assert-Condition ($admission.weapon_state_verified -eq $true) "Admission verified weapon magazine state"

        $raidInstanceId = [string]$admission.raid_instance_id
        $participantId = [string]$admission.participant_id

        # 7. Open world loot source custody
        Write-Step "Step 7: POST /v1/raids/ship_maintenance_bay/loot-sources/shipboard.loot.maintenance_primary_parcel/open"
        $lootOpen = Invoke-ApiJson -Method "POST" `
            -Uri "$baseUrl/v1/raids/ship_maintenance_bay/loot-sources/shipboard.loot.maintenance_primary_parcel/open" `
            -BearerToken $serverToken `
            -Body @{
                schema_version  = 1
                idempotency_key = "qa-e2e-loot-open-$qaRunId"
            }
        Assert-Condition ($lootOpen.ok -eq $true) "World loot source opened cleanly" "custody_id=$($lootOpen.custody_id)"
        Assert-Condition ($lootOpen.state -eq "AVAILABLE" -and $lootOpen.claim_available -eq $true -and @($lootOpen.items).Count -ge 1) `
            "World loot custody has claimable items" "items=$(@($lootOpen.items).Count)"

        # 8. GET ammo-snapshot -> verify 30-round AR-7C magazine custody
        Write-Step "Step 8: GET ammo-snapshot for participant $participantId"
        $ammoSnapshotUri = "$baseUrl/v1/raids/ship_maintenance_bay/participants/$participantId/ammo-snapshot?raid_instance_id=$raidInstanceId"
        $ammoSnapshot = Invoke-ApiJson -Method "GET" -Uri $ammoSnapshotUri -BearerToken $serverToken
        Assert-Condition ($ammoSnapshot.ok -eq $true -and $null -ne $ammoSnapshot.snapshot) "GET ammo-snapshot ok == true"
        $ar7cMag = @($ammoSnapshot.snapshot.magazines | Where-Object { $_.weapon_instance_id -eq $primaryWeapon.instance_id }) | Select-Object -First 1
        Assert-Condition (
            $null -ne $ar7cMag -and
            $ar7cMag.capacity -eq 30 -and
            $ar7cMag.loaded_rounds -eq 30 -and
            $ar7cMag.ammo_definition_id -eq "helios.ammo.556x45_fmj"
        ) "AR-7C 30-round 5.56x45mm magazine custody verified" "cap=$($ar7cMag.capacity), loaded=$($ar7cMag.loaded_rounds), ammo=$($ar7cMag.ammo_definition_id)"

        # 9. POST /v1/raids/ship_maintenance_bay/extractions
        Write-Step "Step 9: POST /v1/raids/ship_maintenance_bay/extractions"
        $carriedInventory = Invoke-ApiJson -Method "GET" `
            -Uri "$baseUrl/v1/raids/ship_maintenance_bay/inventory" `
            -BearerToken $serverToken
        Assert-Condition ($carriedInventory.ok -eq $true -and @($carriedInventory.items).Count -ge 1) "Fetched carried raid inventory" "items=$(@($carriedInventory.items).Count)"

        $snapshotRef = "qa-e2e-extract-snap-$qaRunId"
        $extraction = Invoke-ApiJson -Method "POST" `
            -Uri "$baseUrl/v1/raids/ship_maintenance_bay/extractions" `
            -BearerToken $serverToken `
            -Body @{
                schema_version = 1
                result = @{
                    schemaVersion     = 1
                    resultVersion     = 1
                    raidInstanceId    = $raidInstanceId
                    participantId     = $participantId
                    outcome           = "Extracted"
                    reason            = $null
                    lootSnapshotRef   = $snapshotRef
                    finalizedSequence = 1
                    idempotencyKey    = "qa-e2e-extract-$qaRunId"
                }
                snapshot = @{
                    schemaVersion     = 1
                    snapshotVersion   = 1
                    reference         = $snapshotRef
                    raidInstanceId    = $raidInstanceId
                    participantId     = $participantId
                    finalizedSequence = 1
                    items             = @($carriedInventory.items)
                }
            }
        Assert-Condition ($extraction.ok -eq $true -and -not [string]::IsNullOrWhiteSpace($extraction.settlement_id)) `
            "Raid extraction committed cleanly" "settlement_id=$($extraction.settlement_id)"
        Assert-Condition (@($extraction.retained_item_ids) -contains $primaryWeapon.instance_id) `
            "Extracted settlement retained AR-7C weapon" "instance_id=$($primaryWeapon.instance_id)"
    } finally {
        # 10. Cleanly shut down temp Node service and delete temp SQLite DB
        Write-Step "Step 10: Shutting down temporary Node service and cleaning up isolated DB"
        if ($null -ne $nodeProcess -and -not $nodeProcess.HasExited) {
            Stop-Process -Id $nodeProcess.Id -Force -ErrorAction SilentlyContinue
            try { $nodeProcess.WaitForExit(10000) | Out-Null } catch {}
        }
        if ($leaseIssued -and (Test-Path -LiteralPath $tempDbPath -PathType Leaf)) {
            $env:PROXIMA_LOCAL_LEASE_ISSUER = "1"
            try {
                & $nodeExePath $issuerEntryPath "revoke" *> $null
            } catch {
                # Best-effort revoke before temp DB deletion.
            } finally {
                [Environment]::SetEnvironmentVariable("PROXIMA_LOCAL_LEASE_ISSUER", $null, "Process")
            }
        }
        foreach ($name in $managedEnvNames) {
            [Environment]::SetEnvironmentVariable($name, $savedEnv[$name], "Process")
        }
        if (Test-Path -LiteralPath $isolatedRoot) {
            Remove-Item -LiteralPath $isolatedRoot -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    # =========================================================================
    # Phase 3 (Optional): Packaged Game Launch Smoke Test (-LaunchSmokeTest)
    # =========================================================================
    if ($LaunchSmokeTest) {
        Write-Step "Phase 3: Running packaged game launch smoke test (${SmokeTestSeconds}s, isolated state dir)"

        $smokeId = [guid]::NewGuid().ToString("N")
        $smokeRoot = Join-Path $repoRoot "Saved\QA\smoke-$smokeId"
        $smokeLocalAppData = Join-Path $smokeRoot "LocalAppData"
        $launcherOutLog = Join-Path $smokeRoot "launcher-stdout.log"
        $launcherErrLog = Join-Path $smokeRoot "launcher-stderr.log"
        New-Item -ItemType Directory -Path $smokeLocalAppData -Force | Out-Null

        $distGameLogPath = Join-Path $resolvedDistRoot "proxima\Saved\Logs\proxima.log"
        $smokeGameLogPath = Join-Path $smokeLocalAppData "proxima\Saved\Logs\proxima.log"
        $preRunGameLogStamp = if (Test-Path -LiteralPath $distGameLogPath -PathType Leaf) {
            (Get-Item -LiteralPath $distGameLogPath).LastWriteTimeUtc
        } else {
            [DateTime]::MinValue
        }

        $previousLocalAppData = [Environment]::GetEnvironmentVariable("LOCALAPPDATA", "Process")
        $launcherProc = $null

        try {
            $env:LOCALAPPDATA = $smokeLocalAppData
            $launcherProc = Start-Process `
                -FilePath "powershell.exe" `
                -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $runPs1Path) `
                -WorkingDirectory $resolvedDistRoot `
                -NoNewWindow `
                -PassThru `
                -RedirectStandardOutput $launcherOutLog `
                -RedirectStandardError $launcherErrLog

            $stopwatch = [Diagnostics.Stopwatch]::StartNew()
            while ($stopwatch.Elapsed.TotalSeconds -lt $SmokeTestSeconds) {
                if ($launcherProc.HasExited) {
                    $errText = if (Test-Path -LiteralPath $launcherErrLog) { Get-Content -LiteralPath $launcherErrLog -Raw } else { "" }
                    throw "run-local-game.ps1 exited prematurely during smoke test (exit=$($launcherProc.ExitCode)): $errText"
                }
                Start-Sleep -Milliseconds 500
            }

            # Stop the game child process first so run-local-game.ps1 can cleanly tear down the Node companion and revoke its lease.
            $descendants = Get-DescendantProcessIds -RootPid $launcherProc.Id
            $gameChildren = @($descendants | Where-Object { $_.Name -match '^proxima.*\.exe$' })
            foreach ($proc in $gameChildren) {
                Stop-Process -Id ([int]$proc.ProcessId) -Force -ErrorAction SilentlyContinue
            }
            if (-not $launcherProc.WaitForExit(10000)) {
                Stop-ProcessTreeByPid -RootPid $launcherProc.Id
                try { $launcherProc.WaitForExit(5000) | Out-Null } catch {}
            }

            # Inspect captured logs
            $serviceLogPath = Join-Path $smokeLocalAppData "Proxima\local-service.log"
            $serviceErrLogPath = Join-Path $smokeLocalAppData "Proxima\local-service-error.log"
            Assert-Condition (Test-Path -LiteralPath $serviceLogPath -PathType Leaf) "Smoke test captured local-service.log" $serviceLogPath

            $capturedGameLog = $null
            if (Test-Path -LiteralPath $smokeGameLogPath -PathType Leaf) {
                $capturedGameLog = $smokeGameLogPath
            } elseif ((Test-Path -LiteralPath $distGameLogPath -PathType Leaf) -and
                (Get-Item -LiteralPath $distGameLogPath).LastWriteTimeUtc -gt $preRunGameLogStamp) {
                $capturedGameLog = $distGameLogPath
            }
            Assert-Condition ($null -ne $capturedGameLog) "Smoke test captured proxima.log" "$capturedGameLog"

            $forbiddenPattern = '(Error:|Rejected|CaptureScene)'
            $logFilesToScan = @($capturedGameLog, $serviceLogPath)
            if (Test-Path -LiteralPath $serviceErrLogPath -PathType Leaf) {
                $logFilesToScan += $serviceErrLogPath
            }

            $violations = [System.Collections.Generic.List[string]]::new()
            foreach ($logFile in $logFilesToScan) {
                $matches = Select-String -LiteralPath $logFile -Pattern $forbiddenPattern -CaseSensitive -ErrorAction SilentlyContinue
                foreach ($m in $matches) {
                    $violations.Add("$(Split-Path -Leaf $logFile):$($m.LineNumber): $($m.Line.Trim())")
                }
            }
            if ($violations.Count -gt 0) {
                foreach ($v in ($violations | Select-Object -First 20)) {
                    Write-Host "    [LOG VIOLATION] $v" -ForegroundColor Yellow
                }
            }
            Assert-Condition ($violations.Count -eq 0) "Zero Error:/Rejected/CaptureScene warnings in smoke logs" "violations=$($violations.Count)"
        } finally {
            if ($null -ne $launcherProc -and -not $launcherProc.HasExited) {
                Stop-ProcessTreeByPid -RootPid $launcherProc.Id
            }
            [Environment]::SetEnvironmentVariable("LOCALAPPDATA", $previousLocalAppData, "Process")
            if (Test-Path -LiteralPath $smokeRoot) {
                Remove-Item -LiteralPath $smokeRoot -Recurse -Force -ErrorAction SilentlyContinue
            }
        }
    }

    Write-Host ""
    Write-Host "PROXIMA BETA E2E VERIFICATION PASSED ($($script:PassedChecks) checks passed)." -ForegroundColor Green
    exit 0
} catch {
    Write-Host ""
    [Console]::Error.WriteLine("PROXIMA BETA E2E VERIFICATION FAILED: $($_.Exception.Message)")
    exit 1
}
