param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('create', 'verify')]
    [string] $Mode,
    [int] $Attempt = 1,
    [ValidatePattern('^[A-Za-z0-9_-]+$')]
    [string] $ProbeName = 'safe-probe',
    [switch] $GeometryStudy,
    [switch] $ArtImport,
    [switch] $UseImportedKit,
    [switch] $VisualProbe,
    [switch] $IconImport,
    [switch] $ReflectionProbe
)

$ErrorActionPreference = 'Stop'
if (@($GeometryStudy, $ArtImport, $VisualProbe, $IconImport, $ReflectionProbe).Where({ $_ }).Count -gt 1) { throw 'Choose only one probe type' }
if ($UseImportedKit -and -not $GeometryStudy) { throw 'UseImportedKit requires GeometryStudy' }
if ($VisualProbe -and ($Mode -ne 'verify' -or $ProbeName -ne 'art-full-reflected')) { throw 'Visual probe requires the verified reflected-art sandbox' }
$probe = Join-Path $PSScriptRoot "editor-sandbox\$ProbeName"
if (-not (Test-Path $probe)) { New-Item -ItemType Directory -Path $probe | Out-Null }
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$editor = Join-Path $root 'UnrealEngine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$project = Join-Path $probe 'ShipProbe.uproject'
$script = if ($IconImport) { Join-Path $root 'tools\content-validator\editor\import_shipboard_icons.py' } else { Join-Path $PSScriptRoot $(if ($GeometryStudy) { 'geometry_study.py' } elseif ($ArtImport) { 'sandbox_art_import.py' } elseif ($VisualProbe) { 'visual_study.py' } elseif ($ReflectionProbe) { 'reflection_probe.py' } else { 'content_probe.py' }) }
if (-not (Test-Path $project)) {
    if ($Mode -ne 'create') { throw 'Probe project does not exist' }
    Copy-Item (Join-Path $PSScriptRoot 'ShipProbe.uproject.template') $project
}
$prefix = if ($GeometryStudy) { 'study-' } elseif ($ArtImport) { 'art-' } elseif ($VisualProbe) { 'visual-' } elseif ($IconImport) { 'icons-' } elseif ($ReflectionProbe) { 'reflection-' } else { '' }
$editorLog = Join-Path $probe "editor-$prefix$Mode-$Attempt.log"
$processLog = Join-Path $probe "processes-$prefix$Mode-$Attempt.log"
$stdout = Join-Path $probe "stdout-$prefix$Mode-$Attempt.log"
$stderr = Join-Path $probe "stderr-$prefix$Mode-$Attempt.log"
$result = if ($IconImport) { Join-Path $probe "result-icons-$Mode.json" } else { Join-Path $probe "result-$prefix$Mode-$Attempt.json" }
foreach ($file in @($editorLog, $processLog, $stdout, $stderr, $result)) {
    if (Test-Path $file) { throw "Refusing to overwrite evidence: $file" }
}
if ((Get-Content $project -Raw | ConvertFrom-Json).Modules) { throw 'Sandbox must not contain project modules' }
if (Test-Path (Join-Path $probe 'Binaries')) { throw 'Sandbox must not contain project binaries' }
$env:UE_SKIP_UBT_SDK_SETUP = '1'
$env:SHIP_PROBE_MODE = $Mode
$env:SHIP_PROBE_ATTEMPT = $Attempt.ToString()
if ($ArtImport) { $env:SHIP_ART_SANDBOX_DIR = $probe }
if ($IconImport) { $env:PROXIMA_ICON_SANDBOX_PROJECT = $probe; $env:PROXIMA_ICON_MODE = $Mode }
if ($UseImportedKit) { $env:SHIP_STUDY_IMPORTED_KIT = '1' } else { Remove-Item Env:\SHIP_STUDY_IMPORTED_KIT -ErrorAction SilentlyContinue }
$env:TEMP = $probe
$env:TMP = $probe
[Environment]::SetEnvironmentVariable('UE-LocalDataCachePath', (Join-Path (Split-Path $probe) 'ddc'), 'Process')
$scriptArguments = if ($VisualProbe) { @('-ExecutePythonScript="{0}"' -f $script) } else { @('-run=pythonscript', ('-script="{0}"' -f $script)) }
$arguments = @(
    ('"{0}"' -f $project)
) + $scriptArguments + @(
    '-unattended', '-nop4', '-nosplash', '-NoCompile', '-NoCompileEditor',
    '-NoShaderCompile', '-NoSound', '-NoAnalytics', '-NoCrashReports',
    '-DDC=(Local)', ('-abslog="{0}"' -f $editorLog)
)
if (-not $VisualProbe) { $arguments += '-NullRHI' }
$arguments = $arguments -join ' '
$line = "mode=$Mode UE_SKIP_UBT_SDK_SETUP=1`ncommand=`"$editor`" $arguments`n"
[IO.File]::WriteAllText($processLog, $line)
$process = Start-Process -FilePath $editor -ArgumentList $arguments -WorkingDirectory $root `
    -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru
$known = @{}; $known[[int]$process.Id] = $process.StartTime.ToUniversalTime()
$observed = @{}
$deadline = [DateTime]::UtcNow.AddMinutes($(if ($GeometryStudy -or $ArtImport -or $IconImport -or $VisualProbe) { 25 } else { 10 }))
$violation = $null
function Same-Start($left, $right) {
    return [Math]::Abs(($left.ToUniversalTime() - $right.ToUniversalTime()).TotalMilliseconds) -lt 2
}
try {
    while ($true) {
        $rows = @(Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name,CommandLine,CreationDate)
        $byId = @{}
        foreach ($row in $rows) { $byId[[int]$row.ProcessId] = $row }
        do {
            $changed = $false
            foreach ($row in $rows) {
                $parent = $byId[[int]$row.ParentProcessId]
                if ($parent -and $known.ContainsKey([int]$parent.ProcessId) -and
                    (Same-Start $known[[int]$parent.ProcessId] $parent.CreationDate) -and
                    -not $known.ContainsKey([int]$row.ProcessId)) {
                    $known[[int]$row.ProcessId] = $row.CreationDate.ToUniversalTime()
                    $changed = $true
                }
            }
        } while ($changed)
        foreach ($row in $rows) {
            $id = [int]$row.ProcessId
            if (-not $known.ContainsKey($id) -or -not (Same-Start $known[$id] $row.CreationDate)) { continue }
            if (-not $observed.ContainsKey($id)) {
                $observed[$id] = $true
                [IO.File]::AppendAllText($processLog, "$(Get-Date -Format o) pid=$id parent=$($row.ParentProcessId) name=$($row.Name) command=$($row.CommandLine)`n")
            }
            $name = $row.Name.ToLowerInvariant()
            $cmd = [string]$row.CommandLine
            if ($name -in @('cl.exe', 'link.exe', 'shadercompileworker.exe', 'automationtool.exe') -or
                ($cmd -match '(?i)\b(?:dotnet(?:\.exe)?\s+(?:build|publish)|msbuild(?:\.exe)?.*(?:/t:|-t:)(?:build|compile|rebuild))\b') -or
                ($cmd -match '(?i)UnrealBuildTool(?:\.dll|\.exe)') -or
                ($cmd -match '(?i)\bBuild\.bat\b')) {
                $violation = "Prohibited build/compile child observed: pid=$id name=$name command=$cmd"
                break
            }
        }
        if ($violation -or [DateTime]::UtcNow -gt $deadline) {
            if (-not $violation) { $violation = 'Timed out before normal editor exit' }
            [IO.File]::AppendAllText($processLog, "$(Get-Date -Format o) STOP $violation`n")
            foreach ($row in $rows) {
                $id = [int]$row.ProcessId
                if ($known.ContainsKey($id) -and (Same-Start $known[$id] $row.CreationDate)) {
                    Stop-Process -Id $id -Force -ErrorAction SilentlyContinue
                }
            }
            throw $violation
        }
        $process.Refresh()
        if ($process.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }
    [IO.File]::AppendAllText($processLog, "$(Get-Date -Format o) editor_exit=$($process.ExitCode)`n")
    if ($process.ExitCode -ne 0) { throw "Editor returned $($process.ExitCode)" }
    if (-not (Test-Path $result)) { throw 'Editor exited without success evidence' }
    if ($VisualProbe -and (Get-Content $result -Raw | ConvertFrom-Json).status -ne 'captured') { throw "Visual capture failed; inspect $result" }
    Write-Output "Editor $Mode completed with exit 0. Evidence: $processLog"
} catch {
    [IO.File]::AppendAllText($processLog, "$(Get-Date -Format o) ERROR $($_.Exception.Message)`n")
    $process.Refresh()
    if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    throw
}
