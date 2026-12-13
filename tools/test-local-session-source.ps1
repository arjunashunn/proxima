$ErrorActionPreference = "Stop"
$helper = Get-Content -LiteralPath (Join-Path $PSScriptRoot "local-session.ps1") -Raw
$launcher = Get-Content -LiteralPath (Join-Path $PSScriptRoot "run-local-game.ps1") -Raw
$package = Get-Content -LiteralPath (Join-Path $PSScriptRoot "package-game.ps1") -Raw

foreach ($file in @("local-session.ps1", "run-local-game.ps1", "package-game.ps1")) {
    $tokens = $null
    $errors = $null
    [Management.Automation.Language.Parser]::ParseFile(
        (Join-Path $PSScriptRoot $file), [ref]$tokens, [ref]$errors) | Out-Null
    if ($errors.Count) { throw "$file has PowerShell parse errors: $($errors -join '; ')" }
}

function Assert-Order([string] $Text, [string[]] $Parts) {
    $position = -1
    foreach ($part in $Parts) {
        $position = $Text.IndexOf($part, $position + 1, [StringComparison]::Ordinal)
        if ($position -lt 0) { throw "Missing or out-of-order local session invariant: $part" }
    }
}

Assert-Order $helper @(
    'CreateJobObject(IntPtr.Zero, @"Global\ProximaLocalGameSession")',
    'Marshal.GetLastWin32Error() == ErrorAlreadyExists',
    'limits.Basic.Flags = KillOnJobClose'
)
Assert-Order $helper @(
    'if (!CreateProcess(executable',
    'CreateSuspended | CreateUnicodeEnvironment',
    'AssignProcessToJobObject(job, info.Process)',
    'AssignProcessToJobObject(gameJob, info.Process)',
    'ResumeThread(info.Thread)'
)
Assert-Order $helper @(
    '[IO.FileShare]::None',
    '[ProximaLocalSession]::new()'
)
Assert-Order $launcher @(
    'New-ProximaLocalSession $stateDirectory',
    '$identityPath = Join-Path',
    '$localSession.Job.Start(',
    '$localSession.Job.Start(',
    '$localSession.Job.Dispose()',
    '$localSession.Lock.Dispose()'
)
Assert-Order $launcher @(
    '$epoch = Invoke-LocalLeaseIssuer "issue"',
    '$env:PROXIMA_LOCAL_LEASE_EPOCH = $epoch',
    '$serviceProcess = $localSession.Job.Start(',
    '$localSession.Job.TerminateChildren()',
    '$localSession.Job.ChildrenHaveProcesses()',
    '$revokeOutput = Invoke-LocalLeaseIssuer "revoke"'
)
Assert-Order $launcher @(
    'while ($localSession.Job.GameHasProcesses())',
    'if ($serviceProcess.HasExited)',
    '$gameProcess.WaitForExit()'
)
if ($package -notmatch 'Copy-Item[^\r\n]*"local-session\.ps1"') {
    throw "Packaged launcher is missing the local-session helper."
}
Write-Host "Local session source invariants passed (runtime and crash behavior not tested)."
