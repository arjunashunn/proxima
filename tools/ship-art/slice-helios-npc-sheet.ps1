<#
.SYNOPSIS
    Slices the canonical Helios Arc NPC Asset Sheet into 6 Faction Overview Cards
    and 20 individual Character & Drone Portraits under content/game/ui/npcs/,
    and writes content/game/ui/npcs/npc-manifest.json.
#>
[CmdletBinding()]
param(
    [string]$SourceSheet = "",
    [string]$OutputDir = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if (-not $SourceSheet) {
    $SourceSheet = Join-Path $RepoRoot "content\ship-art\reference\helios_arc_npc_sheet.png"
}
if (-not $OutputDir) {
    $OutputDir = Join-Path $RepoRoot "content\game\ui\npcs"
}

if (-not (Test-Path -LiteralPath $SourceSheet)) {
    throw "Source NPC sheet not found: $SourceSheet"
}

New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null

Add-Type -AssemblyName System.Drawing

$sourceImage = [System.Drawing.Image]::FromFile($SourceSheet)
try {
    $srcW = $sourceImage.Width
    $srcH = $sourceImage.Height
    Write-Output "Loaded NPC reference sheet: $SourceSheet (${srcW}x${srcH}, $($sourceImage.PixelFormat))"

    # Reference coordinates measured against the canonical 1152x768 sheet;
    # scaled proportionally if a higher-resolution master sheet is supplied.
    $refW = 1152.0
    $refH = 768.0
    $scaleX = $srcW / $refW
    $scaleY = $srcH / $refH

    $slices = @(
        # 6 Faction Overview Cards
        @{ stem = "T_NPC_Faction_Security";   kind = "faction_card";       faction = "security";         x = 6;   y = 55;  w = 570; h = 238 },
        @{ stem = "T_NPC_Faction_Civilians";  kind = "faction_card";       faction = "civilians";        x = 583; y = 55;  w = 562; h = 238 },
        @{ stem = "T_NPC_Faction_Scavengers"; kind = "faction_card";       faction = "scavengers";       x = 6;   y = 297; w = 570; h = 224 },
        @{ stem = "T_NPC_Faction_Rebels";     kind = "faction_card";       faction = "rebels";           x = 583; y = 297; w = 562; h = 224 },
        @{ stem = "T_NPC_Faction_Drones";     kind = "faction_card";       faction = "quadruped_drones"; x = 6;   y = 525; w = 570; h = 231 },
        @{ stem = "T_NPC_Faction_Elite";      kind = "faction_card";       faction = "elite_units";      x = 583; y = 525; w = 562; h = 231 },

        # Security Portraits (4)
        @{ stem = "T_NPC_Security_Patrol";    kind = "character_portrait"; faction = "security";         x = 20;  y = 88;  w = 86;  h = 174 },
        @{ stem = "T_NPC_Security_Operator";  kind = "character_portrait"; faction = "security";         x = 106; y = 88;  w = 74;  h = 174 },
        @{ stem = "T_NPC_Security_Riot";      kind = "character_portrait"; faction = "security";         x = 178; y = 88;  w = 90;  h = 174 },
        @{ stem = "T_NPC_Security_Admin";     kind = "character_portrait"; faction = "security";         x = 413; y = 88;  w = 74;  h = 174 },

        # Civilian Portraits (4)
        @{ stem = "T_NPC_Civilian_Researcher";  kind = "character_portrait"; faction = "civilians";      x = 600; y = 88;  w = 72;  h = 173 },
        @{ stem = "T_NPC_Civilian_Maintenance"; kind = "character_portrait"; faction = "civilians";      x = 672; y = 88;  w = 82;  h = 173 },
        @{ stem = "T_NPC_Civilian_Resident";    kind = "character_portrait"; faction = "civilians";      x = 753; y = 88;  w = 72;  h = 173 },
        @{ stem = "T_NPC_Civilian_Medical";     kind = "character_portrait"; faction = "civilians";      x = 908; y = 88;  w = 70;  h = 173 },

        # Scavenger Portraits (3)
        @{ stem = "T_NPC_Scavenger_Raider";   kind = "character_portrait"; faction = "scavengers";       x = 17;  y = 329; w = 86;  h = 161 },
        @{ stem = "T_NPC_Scavenger_Bruiser";  kind = "character_portrait"; faction = "scavengers";       x = 183; y = 329; w = 92;  h = 161 },
        @{ stem = "T_NPC_Scavenger_Trader";   kind = "character_portrait"; faction = "scavengers";       x = 414; y = 329; w = 74;  h = 161 },

        # Rebel Portraits (3)
        @{ stem = "T_NPC_Rebel_Rifleman";     kind = "character_portrait"; faction = "rebels";           x = 592; y = 329; w = 79;  h = 161 },
        @{ stem = "T_NPC_Rebel_Marksman";     kind = "character_portrait"; faction = "rebels";           x = 670; y = 329; w = 78;  h = 161 },
        @{ stem = "T_NPC_Rebel_Operative";    kind = "character_portrait"; faction = "rebels";           x = 835; y = 329; w = 76;  h = 161 },

        # Quadruped Drone Portraits (3)
        @{ stem = "T_NPC_Drone_QD1_Watcher";  kind = "drone_portrait";     faction = "quadruped_drones"; x = 14;  y = 559; w = 173; h = 160 },
        @{ stem = "T_NPC_Drone_QD2_Warden";   kind = "drone_portrait";     faction = "quadruped_drones"; x = 186; y = 559; w = 165; h = 160 },
        @{ stem = "T_NPC_Drone_QD3_Carrier";  kind = "drone_portrait";     faction = "quadruped_drones"; x = 351; y = 559; w = 146; h = 160 },

        # Elite Boss Portraits (3)
        @{ stem = "T_NPC_Elite_Vanguard";     kind = "character_portrait"; faction = "elite_units";      x = 773; y = 558; w = 107; h = 162 },
        @{ stem = "T_NPC_Elite_Infiltrator";  kind = "character_portrait"; faction = "elite_units";      x = 881; y = 558; w = 80;  h = 162 },
        @{ stem = "T_NPC_Elite_Commander";    kind = "character_portrait"; faction = "elite_units";      x = 965; y = 558; w = 95;  h = 162 }
    )

    $manifestEntries = [System.Collections.Generic.List[object]]::new()

    foreach ($s in $slices) {
        $rx = [int][Math]::Round($s.x * $scaleX)
        $ry = [int][Math]::Round($s.y * $scaleY)
        $rw = [int][Math]::Round($s.w * $scaleX)
        $rh = [int][Math]::Round($s.h * $scaleY)

        if ($rx -lt 0 -or $ry -lt 0 -or ($rx + $rw) -gt $srcW -or ($ry + $rh) -gt $srcH) {
            throw "Slice $($s.stem) out of bounds: ($rx,$ry,$rw,$rh) vs (${srcW}x${srcH})"
        }

        $outFile = Join-Path $OutputDir "$($s.stem).png"
        $destBmp = New-Object System.Drawing.Bitmap($rw, $rh, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            $g = [System.Drawing.Graphics]::FromImage($destBmp)
            try {
                $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
                $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor
                $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::Half
                $srcRect = New-Object System.Drawing.Rectangle($rx, $ry, $rw, $rh)
                $dstRect = New-Object System.Drawing.Rectangle(0, 0, $rw, $rh)
                $g.DrawImage($sourceImage, $dstRect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)
            } finally {
                $g.Dispose()
            }
            $destBmp.Save($outFile, [System.Drawing.Imaging.ImageFormat]::Png)
        } finally {
            $destBmp.Dispose()
        }

        $relPath = "content/game/ui/npcs/$($s.stem).png"
        $uePackage = "/Game/UI/NPCs/$($s.stem)"
        $ueObjectPath = "$uePackage.$($s.stem)"

        $manifestEntries.Add([ordered]@{
            stem               = $s.stem
            file               = "$($s.stem).png"
            source_path        = $relPath
            kind               = $s.kind
            faction            = $s.faction
            width              = $rw
            height             = $rh
            crop_rect          = [ordered]@{ x = $rx; y = $ry; w = $rw; h = $rh }
            unreal_package     = $uePackage
            unreal_object_path = $ueObjectPath
        })
    }

    $manifest = [ordered]@{
        schema_version = 1
        catalog_id     = "helios_arc.ui.npcs"
        source_sheet   = "content/ship-art/reference/helios_arc_npc_sheet.png"
        source_width   = $srcW
        source_height  = $srcH
        texture_count  = $manifestEntries.Count
        faction_cards  = ($manifestEntries | Where-Object { $_.kind -eq "faction_card" }).Count
        portraits      = ($manifestEntries | Where-Object { $_.kind -ne "faction_card" }).Count
        textures       = $manifestEntries
    }

    $manifestPath = Join-Path $OutputDir "npc-manifest.json"
    $manifestJson = $manifest | ConvertTo-Json -Depth 6
    [System.IO.File]::WriteAllText($manifestPath, $manifestJson + "`n", (New-Object System.Text.UTF8Encoding($false)))

    Write-Output "Sliced $($manifestEntries.Count) textures (6 faction cards + 20 portraits) -> $OutputDir"
    Write-Output "Wrote manifest: $manifestPath"
} finally {
    $sourceImage.Dispose()
}
