<#
.SYNOPSIS
    Slices the Helios Arc Vendors & Quest Givers reference sheet into 5 vendor
    portraits and 5 shop location backdrops, and writes vendors-manifest.json
    plus the canonical content/game/vendors.json registry.

.DESCRIPTION
    Idempotent asset-slicing pipeline using .NET System.Drawing.
    Source sheet: content/ship-art/reference/helios_arc_vendors_sheet.png (1152x768)
    Outputs:
      - content/game/ui/vendors/T_Vendor_<id>_Portrait.png (512x352, mult-of-4)
      - content/game/ui/vendors/T_Vendor_<id>_Location.png (512x224, mult-of-4)
      - content/game/ui/vendors/vendors-manifest.json
      - content/game/vendors.json
#>
[CmdletBinding()]
param(
    [string]$SourceSheet = "",
    [string]$OutputDir = "",
    [string]$CanonicalRegistryPath = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Resolve-Path (Join-Path $ScriptDir "..\..")

if ([string]::IsNullOrWhiteSpace($SourceSheet)) {
    $SourceSheet = Join-Path $RepoRoot "content\ship-art\reference\helios_arc_vendors_sheet.png"
}
if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    $OutputDir = Join-Path $RepoRoot "content\game\ui\vendors"
}
if ([string]::IsNullOrWhiteSpace($CanonicalRegistryPath)) {
    $CanonicalRegistryPath = Join-Path $RepoRoot "content\game\vendors.json"
}

if (-not (Test-Path -LiteralPath $SourceSheet)) {
    throw "Source vendor sheet not found: $SourceSheet"
}

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $CanonicalRegistryPath) | Out-Null

function Save-HighQualityCrop {
    param(
        [System.Drawing.Bitmap]$SourceBitmap,
        [int]$SrcX,
        [int]$SrcY,
        [int]$SrcW,
        [int]$SrcH,
        [int]$OutW,
        [int]$OutH,
        [string]$DestPath
    )

    if ($SrcX -lt 0 -or $SrcY -lt 0 -or ($SrcX + $SrcW) -gt $SourceBitmap.Width -or ($SrcY + $SrcH) -gt $SourceBitmap.Height) {
        throw "Crop rect ($SrcX,$SrcY,$SrcW,$SrcH) exceeds source image bounds ($($SourceBitmap.Width)x$($SourceBitmap.Height))"
    }

    $destBmp = New-Object System.Drawing.Bitmap($OutW, $OutH, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $g = [System.Drawing.Graphics]::FromImage($destBmp)
        try {
            $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
            $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
            $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality

            $wrapMode = New-Object System.Drawing.Imaging.ImageAttributes
            try {
                $wrapMode.SetWrapMode([System.Drawing.Drawing2D.WrapMode]::TileFlipXY)
                $destRect = New-Object System.Drawing.Rectangle(0, 0, $OutW, $OutH)
                $g.DrawImage($SourceBitmap, $destRect, $SrcX, $SrcY, $SrcW, $SrcH, [System.Drawing.GraphicsUnit]::Pixel, $wrapMode)
            }
            finally {
                $wrapMode.Dispose()
            }
        }
        finally {
            $g.Dispose()
        }

        $destBmp.Save($DestPath, [System.Drawing.Imaging.ImageFormat]::Png)
    }
    finally {
        $destBmp.Dispose()
    }
}

$VendorSpecs = @(
    [ordered]@{
        vendor_id = "elara_vey"
        display_name = "Dr. Elara Vey"
        role = "Medical Supplier / Quest Giver"
        location = "Medbay - Clinic"
        bio = "Chief Medical Officer for the remaining colonists. Supplies medical gear and pharmaceuticals, and coordinates critical recovery efforts."
        accent_color_hex = "#E05252"
        specialty_categories = @("medical", "utility")
        trader_category_filter = 4
        services = @(
            "Medical Supplies",
            "Medical & Recovery Quests",
            "Healing / Treatment Services"
        )
        portrait_rect = [ordered]@{ x = 14; y = 60; w = 182; h = 125 }
        location_rect = [ordered]@{ x = 906; y = 81; w = 230; h = 98 }
    },
    [ordered]@{
        vendor_id = "marek_dray"
        display_name = "Marek Dray"
        role = "Equipment Specialist / Quest Giver"
        location = "Equipment Depot"
        bio = "Logistics and field equipment lead. Sources and outfits operators with essential gear, and contracts specialists for high-risk procurement jobs."
        accent_color_hex = "#E5A93C"
        specialty_categories = @("armor", "utility", "ammunition")
        trader_category_filter = 3
        services = @(
            "Tactical Gear & Field Equipment",
            "Procurement & Logistics Quests",
            "Upgrades & Gear Modding"
        )
        portrait_rect = [ordered]@{ x = 14; y = 199; w = 182; h = 125 }
        location_rect = [ordered]@{ x = 906; y = 219; w = 230; h = 99 }
    },
    [ordered]@{
        vendor_id = "iris_kade"
        display_name = "Iris Kade"
        role = "AI Core Interface / Quest Giver"
        location = "AI Core Node"
        bio = "Liaison to the ship's central AI core. Manages data access, system licenses, and AI-assisted operations, and tasks operators with sensitive system objectives."
        accent_color_hex = "#A56EFF"
        specialty_categories = @("utility", "headset", "attachment")
        trader_category_filter = 5
        services = @(
            "AI Modules & System Licenses",
            "Core & Data Quests",
            "Access & Reputation (AI)"
        )
        portrait_rect = [ordered]@{ x = 14; y = 338; w = 182; h = 125 }
        location_rect = [ordered]@{ x = 906; y = 358; w = 230; h = 99 }
    },
    [ordered]@{
        vendor_id = "rook_halden"
        display_name = 'Rook "Patch" Halden'
        role = "Scavenger / Black Market Supplier / Quest Giver"
        location = "The Underdeck (Black Market)"
        bio = "A long-time scavenger and fixer with connections across the ship's underbelly. Trades in hard-to-find goods, black market tech, and takes on jobs others won't touch."
        accent_color_hex = "#65C466"
        specialty_categories = @("salvage", "ammunition", "weapon")
        trader_category_filter = 6
        services = @(
            "Black Market Goods (Rare / Illicit)",
            "Salvage & Extraction Quests",
            "Special Trades (Barter / Reputation)"
        )
        portrait_rect = [ordered]@{ x = 14; y = 476; w = 182; h = 125 }
        location_rect = [ordered]@{ x = 906; y = 497; w = 230; h = 97 }
    },
    [ordered]@{
        vendor_id = "tamsin_reyes"
        display_name = "Tamsin Reyes"
        role = "Technician / Gunsmith / Quest Giver"
        location = "Maintenance Bay - Gunsmith"
        bio = "The ship's most capable (and opinionated) tech. Maintains, modifies, and builds firearms and weapon systems, and takes on technical jobs and custom requests."
        accent_color_hex = "#52C7A2"
        specialty_categories = @("weapon", "attachment", "ammunition")
        trader_category_filter = 1
        services = @(
            "Weapons & Parts",
            "Technical & Modification Quests",
            "Weapon Modding & Maintenance"
        )
        portrait_rect = [ordered]@{ x = 14; y = 614; w = 182; h = 129 }
        location_rect = [ordered]@{ x = 906; y = 635; w = 230; h = 101 }
    }
)

$PortraitOutW = 512
$PortraitOutH = 352
$LocationOutW = 512
$LocationOutH = 224

$srcBmp = [System.Drawing.Bitmap]::FromFile($SourceSheet)
try {
    Write-Output "Loaded vendor reference sheet: $($srcBmp.Width)x$($srcBmp.Height) ($($srcBmp.PixelFormat))"
    if ($srcBmp.Width -ne 1152 -or $srcBmp.Height -ne 768) {
        throw "Unexpected vendor sheet dimensions: $($srcBmp.Width)x$($srcBmp.Height) (expected 1152x768)"
    }

    $manifestTextures = @()
    $canonicalVendors = @()

    foreach ($v in $VendorSpecs) {
        $id = $v.vendor_id
        $portraitStem = "T_Vendor_${id}_Portrait"
        $locationStem = "T_Vendor_${id}_Location"
        $portraitFile = "${portraitStem}.png"
        $locationFile = "${locationStem}.png"
        $portraitDest = Join-Path $OutputDir $portraitFile
        $locationDest = Join-Path $OutputDir $locationFile

        $pr = $v.portrait_rect
        $lr = $v.location_rect

        Save-HighQualityCrop -SourceBitmap $srcBmp `
            -SrcX $pr.x -SrcY $pr.y -SrcW $pr.w -SrcH $pr.h `
            -OutW $PortraitOutW -OutH $PortraitOutH -DestPath $portraitDest

        Save-HighQualityCrop -SourceBitmap $srcBmp `
            -SrcX $lr.x -SrcY $lr.y -SrcW $lr.w -SrcH $lr.h `
            -OutW $LocationOutW -OutH $LocationOutH -DestPath $locationDest

        $portraitPkg = "/Game/UI/Vendors/$portraitStem"
        $locationPkg = "/Game/UI/Vendors/$locationStem"
        $portraitObj = "${portraitPkg}.${portraitStem}"
        $locationObj = "${locationPkg}.${locationStem}"

        $manifestTextures += [ordered]@{
            stem = $portraitStem
            file = $portraitFile
            source_path = "content/game/ui/vendors/$portraitFile"
            vendor_id = $id
            kind = "portrait"
            crop_rect = $pr
            width = $PortraitOutW
            height = $PortraitOutH
            unreal_package = $portraitPkg
            unreal_object_path = $portraitObj
        }
        $manifestTextures += [ordered]@{
            stem = $locationStem
            file = $locationFile
            source_path = "content/game/ui/vendors/$locationFile"
            vendor_id = $id
            kind = "location"
            crop_rect = $lr
            width = $LocationOutW
            height = $LocationOutH
            unreal_package = $locationPkg
            unreal_object_path = $locationObj
        }

        $canonicalVendors += [ordered]@{
            vendor_id = $id
            display_name = $v.display_name
            role = $v.role
            location = $v.location
            bio = $v.bio
            accent_color_hex = $v.accent_color_hex
            specialty_categories = $v.specialty_categories
            services = $v.services
            portrait_asset = $portraitObj
            location_asset = $locationObj
        }

        Write-Output "  Sliced $id -> $portraitFile (${PortraitOutW}x${PortraitOutH}) & $locationFile (${LocationOutW}x${LocationOutH})"
    }

    $manifest = [ordered]@{
        schema_version = 1
        catalog_id = "proxima.helios_arc.vendors_ui"
        source_sheet = "content/ship-art/reference/helios_arc_vendors_sheet.png"
        source_width = $srcBmp.Width
        source_height = $srcBmp.Height
        vendor_count = $VendorSpecs.Count
        texture_count = $manifestTextures.Count
        portrait_count = $VendorSpecs.Count
        location_count = $VendorSpecs.Count
        textures = $manifestTextures
    }

    $manifestPath = Join-Path $OutputDir "vendors-manifest.json"
    $manifestJson = ($manifest | ConvertTo-Json -Depth 6) + "`n"
    [System.IO.File]::WriteAllText($manifestPath, $manifestJson, (New-Object System.Text.UTF8Encoding($false)))

    $registry = [ordered]@{
        schema_version = 1
        catalog_id = "proxima.helios_arc.vendors"
        vessel = "Helios Arc"
        vendor_count = $canonicalVendors.Count
        vendors = $canonicalVendors
    }
    $registryJson = ($registry | ConvertTo-Json -Depth 6) + "`n"
    [System.IO.File]::WriteAllText($CanonicalRegistryPath, $registryJson, (New-Object System.Text.UTF8Encoding($false)))

    Write-Output "Wrote manifest: $manifestPath"
    Write-Output "Wrote canonical vendor registry: $CanonicalRegistryPath"
}
finally {
    $srcBmp.Dispose()
}
