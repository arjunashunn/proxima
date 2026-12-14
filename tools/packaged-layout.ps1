function Resolve-ProximaPackagedLayout {
    param([Parameter(Mandatory)][string] $ArchiveDirectory)

    $archive = (Get-Item -LiteralPath $ArchiveDirectory -ErrorAction Stop).FullName
    $roots = @((Get-Item -LiteralPath $archive))
    $roots += @(Get-ChildItem -LiteralPath $archive -Directory -Recurse -ErrorAction Stop |
        Where-Object { $_.Name -ieq "proxima" })
    $matches = @()
    foreach ($project in $roots) {
        $paks = Join-Path $project.FullName "Content\Paks"
        if (-not (Test-Path -LiteralPath $paks -PathType Container) -or
            @(Get-ChildItem -LiteralPath $paks -File -Filter "*.pak").Count -eq 0) { continue }
        $distribution = if ($project.FullName -eq $archive) { $project.FullName } else { $project.Parent.FullName }
        $bootstrap = Join-Path $distribution "proxima.exe"
        $binaries = Join-Path $project.FullName "Binaries\Win64"
        $executables = @()
        if (Test-Path -LiteralPath $bootstrap -PathType Leaf) { $executables += $bootstrap }
        foreach ($name in @("proxima-Win64-Shipping.exe", "proxima-Win64-Development.exe", "proxima.exe")) {
            $candidate = Join-Path $binaries $name
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { $executables += $candidate }
        }
        if ($executables.Count -eq 0) { continue }
        $nativeCatalog = Join-Path $project.FullName "Content\game\shipboard-catalog.json"
        if (-not (Test-Path -LiteralPath $nativeCatalog -PathType Leaf)) { continue }
        $matches += [pscustomobject]@{
            DistributionRoot = $distribution
            ProjectRoot = $project.FullName
            Executable = $executables[0]
            ExecutableRelative = $executables[0].Substring($distribution.Length).TrimStart('\')
            NativeCatalog = $nativeCatalog
            NativeCatalogRelative = $nativeCatalog.Substring($distribution.Length).TrimStart('\')
        }
    }
    if ($matches.Count -ne 1) {
        throw "Expected one complete packaged Proxima layout; found $($matches.Count)."
    }
    return $matches[0]
}
