<#
.SYNOPSIS
    Slices the 1152x768 Helios Arc Player & Equipment Asset Sheet into 47 clean,
    crisp RGBA transparent PNG sprites and writes equipment-manifest.json.
.DESCRIPTION
    Reads docs/art/helios_arc_player_equipment_asset_sheet.png (fallback:
    content/ship-art/reference/helios_arc_equipment_sheet.png) and extracts:
      - 4 Operator turnaround & portrait sprites
      - 9 Signature Weapons
      - 9 Weapon Attachments
      - 8 Magazines
      - 7 Ammunition Calibers
      - 3 Armor Plate Carriers & Rigs
      - 3 Helmets
      - 4 Hearing Protection / Comms Headsets
    Uses pixel-verified non-clipping crop rectangles, horizontal UI divider-line
    suppression (preserving overlapping optics, magazines, and cartridge tips),
    perimeter BFS flood-fill dark-teal background matting with enclosed-hole
    clearing, smooth anti-aliased edge feathering + background decontamination,
    and HighQualityBicubic scaling onto transparent power-of-two RGBA8 PNGs.
#>
[CmdletBinding()]
param(
    [switch]$EmitVerifySheet
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$PrimarySheet  = Join-Path $RepoRoot 'docs\art\helios_arc_player_equipment_asset_sheet.png'
$FallbackSheet = Join-Path $RepoRoot 'content\ship-art\reference\helios_arc_equipment_sheet.png'
if (Test-Path -LiteralPath $PrimarySheet) {
    $SourceSheet = $PrimarySheet
    $SourceSheetRel = 'docs/art/helios_arc_player_equipment_asset_sheet.png'
} elseif (Test-Path -LiteralPath $FallbackSheet) {
    $SourceSheet = $FallbackSheet
    $SourceSheetRel = 'content/ship-art/reference/helios_arc_equipment_sheet.png'
} else {
    throw "Reference sheet not found at $PrimarySheet or $FallbackSheet"
}
$OutDir = Join-Path $RepoRoot 'content\game\ui\equipment'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

# Inline C# matting & slicing engine (LockBits + BFS flood-fill + anti-aliased feathering)
if (-not ('HeliosEquipmentSlicer' -as [type])) {
    $refAssemblies = @(
        [System.Drawing.Bitmap].Assembly.Location
        [System.Drawing.Rectangle].Assembly.Location
        [System.Collections.Generic.List[int]].Assembly.Location
        [System.Collections.Generic.Queue[int]].Assembly.Location
    ) + ([AppDomain]::CurrentDomain.GetAssemblies() | Where-Object {
        -not $_.IsDynamic -and $_.Location -and ($_.GetName().Name -like 'System.Drawing*' -or $_.GetName().Name -like 'System.Private.Windows*')
    } | ForEach-Object { $_.Location }) | Select-Object -Unique
    Add-Type -ReferencedAssemblies $refAssemblies -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class HeliosEquipmentSlicer
{
    private const double BgR = 12.0;
    private const double BgG = 18.0;
    private const double BgB = 23.0;

    private static double BgDist(byte r, byte g, byte b)
    {
        double dr = r - BgR;
        double dg = g - BgG;
        double db = b - BgB;
        return Math.Sqrt(dr * dr + dg * dg + db * db);
    }

    private static bool IsBgLike(byte r, byte g, byte b, double maxDist)
    {
        double d = BgDist(r, g, b);
        if (d > maxDist) return false;
        // Preserve warm/saturated metallic/tan/orange highlights even if dark
        if (r > b + 6 && r > 18) return false;
        // Preserve neutral dark gunmetal / black polymer (sheet bg is distinctly cool slate-teal: B > R)
        if (d > 11.5 && (b - r) < 3) return false;
        return true;
    }

    public static Bitmap SliceAndMatte(
        Bitmap src,
        int sx, int sy, int sw, int sh,
        int ow, int oh, int pad,
        int[] dividerRows,
        int[] excludeRectsFlat)
    {
        Rectangle cropRect = new Rectangle(sx, sy, sw, sh);
        Bitmap cropBmp = new Bitmap(sw, sh, PixelFormat.Format32bppArgb);
        using (Graphics g = Graphics.FromImage(cropBmp))
        {
            g.CompositingMode = CompositingMode.SourceCopy;
            g.DrawImage(src, new Rectangle(0, 0, sw, sh), cropRect, GraphicsUnit.Pixel);
        }

        BitmapData bd = cropBmp.LockBits(new Rectangle(0, 0, sw, sh), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
        byte[] buf = new byte[Math.Abs(bd.Stride) * sh];
        int stride = bd.Stride;
        Marshal.Copy(bd.Scan0, buf, 0, buf.Length);

        Action<int, int> setBg = (x, y) =>
        {
            int idx = y * stride + x * 4;
            buf[idx + 0] = (byte)BgB;
            buf[idx + 1] = (byte)BgG;
            buf[idx + 2] = (byte)BgR;
            buf[idx + 3] = 255;
        };

        // 1. Apply explicit sheet-space exclusion rectangles (e.g. adjacent header slashes / labels)
        if (excludeRectsFlat != null && excludeRectsFlat.Length >= 4)
        {
            for (int i = 0; i + 3 < excludeRectsFlat.Length; i += 4)
            {
                int ex0 = Math.Max(0, excludeRectsFlat[i] - sx);
                int ey0 = Math.Max(0, excludeRectsFlat[i + 1] - sy);
                int ex1 = Math.Min(sw, excludeRectsFlat[i] + excludeRectsFlat[i + 2] - sx);
                int ey1 = Math.Min(sh, excludeRectsFlat[i + 1] + excludeRectsFlat[i + 3] - sy);
                for (int y = ey0; y < ey1; y++)
                    for (int x = ex0; x < ex1; x++)
                        setBg(x, y);
            }
        }

        // 2. Smart divider-line suppression: remove thin horizontal UI lines where pixels above & below are background
        if (dividerRows != null && dividerRows.Length > 0)
        {
            int[] sorted = (int[])dividerRows.Clone();
            Array.Sort(sorted);
            int idxBand = 0;
            while (idxBand < sorted.Length)
            {
                int bandStart = sorted[idxBand];
                int bandEnd = bandStart;
                while (idxBand + 1 < sorted.Length && sorted[idxBand + 1] <= bandEnd + 1)
                {
                    idxBand++;
                    bandEnd = sorted[idxBand];
                }
                idxBand++;

                int ly0 = bandStart - sy;
                int ly1 = bandEnd - sy;
                if (ly1 < 0 || ly0 >= sh) continue;

                for (int x = 0; x < sw; x++)
                {
                    bool aboveBg = true;
                    for (int dy = 1; dy <= 2; dy++)
                    {
                        int ay = ly0 - dy;
                        if (ay >= 0 && ay < sh)
                        {
                            int pi = ay * stride + x * 4;
                            if (!IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], 26.0)) { aboveBg = false; break; }
                        }
                    }
                    bool belowBg = true;
                    for (int dy = 1; dy <= 2; dy++)
                    {
                        int by = ly1 + dy;
                        if (by >= 0 && by < sh)
                        {
                            int pi = by * stride + x * 4;
                            if (!IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], 26.0)) { belowBg = false; break; }
                        }
                    }
                    if (aboveBg && belowBg)
                    {
                        for (int ly = Math.Max(0, ly0); ly <= Math.Min(sh - 1, ly1); ly++)
                            setBg(x, ly);
                    }
                }
            }
        }

        // 3. Perimeter BFS flood-fill to mark exterior background (preserves dark gunmetal inside silhouette!)
        int totalPx = sw * sh;
        bool[] isBg = new bool[totalPx];
        int[] bfs = new int[totalPx];
        int qHead = 0, qTail = 0;
        const double FloodThr = 19.0;

        Action<int, int> trySeed = (x, y) =>
        {
            int pos = y * sw + x;
            if (isBg[pos]) return;
            int pi = y * stride + x * 4;
            if (IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], FloodThr + 4.0))
            {
                isBg[pos] = true;
                bfs[qTail++] = pos;
            }
        };

        for (int x = 0; x < sw; x++) { trySeed(x, 0); trySeed(x, sh - 1); }
        for (int y = 0; y < sh; y++) { trySeed(0, y); trySeed(sw - 1, y); }

        int[] dx4 = { -1, 1, 0, 0 };
        int[] dy4 = { 0, 0, -1, 1 };
        while (qHead < qTail)
        {
            int cur = bfs[qHead++];
            int cx = cur % sw;
            int cy = cur / sw;
            for (int k = 0; k < 4; k++)
            {
                int nx = cx + dx4[k];
                int ny = cy + dy4[k];
                if (nx < 0 || nx >= sw || ny < 0 || ny >= sh) continue;
                int npos = ny * sw + nx;
                if (isBg[npos]) continue;
                int pi = ny * stride + nx * 4;
                if (IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], FloodThr))
                {
                    isBg[npos] = true;
                    bfs[qTail++] = npos;
                }
            }
        }

        // 3b. Enclosed sheet-background hole clearing (trigger guards, stock cutouts, headset arches, between legs)
        bool[] visitedHole = new bool[totalPx];
        for (int y = 1; y < sh - 1; y++)
        {
            for (int x = 1; x < sw - 1; x++)
            {
                int start = y * sw + x;
                if (isBg[start] || visitedHole[start]) continue;
                int spi = y * stride + x * 4;
                byte sr = buf[spi + 2], sg = buf[spi + 1], sb = buf[spi + 0];
                if (!(BgDist(sr, sg, sb) <= 13.5 && sb >= sr + 4 && sg >= sr + 2 && sr <= 18)) continue;

                int hHead = 0, hTail = 0;
                visitedHole[start] = true;
                bfs[hTail++] = start;
                while (hHead < hTail)
                {
                    int cur = bfs[hHead++];
                    int cx = cur % sw, cy = cur / sw;
                    for (int k = 0; k < 4; k++)
                    {
                        int nx = cx + dx4[k], ny = cy + dy4[k];
                        if (nx < 0 || nx >= sw || ny < 0 || ny >= sh) continue;
                        int npos = ny * sw + nx;
                        if (isBg[npos] || visitedHole[npos]) continue;
                        int pi = ny * stride + nx * 4;
                        byte pr = buf[pi + 2], pg = buf[pi + 1], pb = buf[pi + 0];
                        if (BgDist(pr, pg, pb) <= 16.5 && pb >= pr + 2 && pr <= 22)
                        {
                            visitedHole[npos] = true;
                            bfs[hTail++] = npos;
                        }
                    }
                }
                if (hTail >= 10)
                {
                    for (int i = 0; i < hTail; i++) isBg[bfs[i]] = true;
                }
            }
        }

        // 4. Remove isolated tiny noise specks (connected foreground components < 10 pixels)
        bool[] fgVisited = new bool[totalPx];
        for (int y = 0; y < sh; y++)
        {
            for (int x = 0; x < sw; x++)
            {
                int start = y * sw + x;
                if (isBg[start] || fgVisited[start]) continue;
                int cHead = 0, cTail = 0;
                fgVisited[start] = true;
                bfs[cTail++] = start;
                while (cHead < cTail)
                {
                    int cur = bfs[cHead++];
                    int cx = cur % sw, cy = cur / sw;
                    for (int dy = -1; dy <= 1; dy++)
                    {
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            if (dx == 0 && dy == 0) continue;
                            int nx = cx + dx, ny = cy + dy;
                            if (nx < 0 || nx >= sw || ny < 0 || ny >= sh) continue;
                            int npos = ny * sw + nx;
                            if (isBg[npos] || fgVisited[npos]) continue;
                            fgVisited[npos] = true;
                            bfs[cTail++] = npos;
                        }
                    }
                }
                if (cTail < 10)
                {
                    for (int i = 0; i < cTail; i++) isBg[bfs[i]] = true;
                }
            }
        }

        // 5. Compute smooth alpha & decontaminate dark-teal background fringe on 1px boundary
        int[] distFromBg = new int[totalPx];
        for (int i = 0; i < totalPx; i++) distFromBg[i] = isBg[i] ? 0 : 99;
        for (int y = 0; y < sh; y++)
        {
            for (int x = 0; x < sw; x++)
            {
                int pos = y * sw + x;
                if (isBg[pos]) continue;
                bool adjBg = false;
                for (int dy = -1; dy <= 1 && !adjBg; dy++)
                {
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        int nx = x + dx, ny = y + dy;
                        if (nx < 0 || nx >= sw || ny < 0 || ny >= sh || isBg[ny * sw + nx])
                        {
                            adjBg = true; break;
                        }
                    }
                }
                if (adjBg) distFromBg[pos] = 1;
            }
        }

        for (int y = 0; y < sh; y++)
        {
            for (int x = 0; x < sw; x++)
            {
                int pos = y * sw + x;
                int pi = y * stride + x * 4;
                if (isBg[pos])
                {
                    buf[pi + 0] = 0; buf[pi + 1] = 0; buf[pi + 2] = 0; buf[pi + 3] = 0;
                    continue;
                }
                if (distFromBg[pos] == 1)
                {
                    byte r = buf[pi + 2], g = buf[pi + 1], b = buf[pi + 0];
                    double d = BgDist(r, g, b);
                    // Soft feather only pixels whose color is blended with the dark-teal background
                    if (d < 42.0)
                    {
                        double a = Math.Max(0.0, Math.Min(1.0, (d - 15.0) / 27.0));
                        // Smoothstep
                        a = a * a * (3.0 - 2.0 * a);
                        if (a < 0.05)
                        {
                            buf[pi + 0] = 0; buf[pi + 1] = 0; buf[pi + 2] = 0; buf[pi + 3] = 0;
                        }
                        else
                        {
                            // Un-premultiply background color to eliminate dark-teal halo
                            double nr = (r - (1.0 - a) * BgR) / a;
                            double ng = (g - (1.0 - a) * BgG) / a;
                            double nb = (b - (1.0 - a) * BgB) / a;
                            buf[pi + 2] = (byte)Math.Max(0, Math.Min(255, Math.Round(nr)));
                            buf[pi + 1] = (byte)Math.Max(0, Math.Min(255, Math.Round(ng)));
                            buf[pi + 0] = (byte)Math.Max(0, Math.Min(255, Math.Round(nb)));
                            buf[pi + 3] = (byte)Math.Max(0, Math.Min(255, Math.Round(a * 255.0)));
                        }
                    }
                    else
                    {
                        buf[pi + 3] = 255;
                    }
                }
                else
                {
                    buf[pi + 3] = 255;
                }
            }
        }

        // Compute tight non-transparent bounding box inside the matted crop
        int minX = sw, minY = sh, maxX = -1, maxY = -1;
        for (int y = 0; y < sh; y++)
        {
            for (int x = 0; x < sw; x++)
            {
                if (buf[y * stride + x * 4 + 3] > 8)
                {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
            }
        }

        Marshal.Copy(buf, 0, bd.Scan0, buf.Length);
        cropBmp.UnlockBits(bd);

        if (maxX < minX || maxY < minY)
        {
            minX = 0; minY = 0; maxX = sw - 1; maxY = sh - 1;
        }
        // Keep 1px transparent safety border around tight silhouette if inside crop
        int tx0 = Math.Max(0, minX - 1);
        int ty0 = Math.Max(0, minY - 1);
        int tw = Math.Min(sw - tx0, (maxX - minX + 1) + 2);
        int th = Math.Min(sh - ty0, (maxY - minY + 1) + 2);

        Bitmap dstBmp = new Bitmap(ow, oh, PixelFormat.Format32bppArgb);
        using (Graphics g = Graphics.FromImage(dstBmp))
        {
            g.Clear(Color.FromArgb(0, 0, 0, 0));
            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
            g.SmoothingMode = SmoothingMode.HighQuality;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.CompositingQuality = CompositingQuality.HighQuality;

            double availW = ow - 2.0 * pad;
            double availH = oh - 2.0 * pad;
            double scale = Math.Min(availW / tw, availH / th);
            int dw = Math.Max(1, (int)Math.Round(tw * scale));
            int dh = Math.Max(1, (int)Math.Round(th * scale));
            int dx = (int)Math.Floor((ow - dw) / 2.0);
            int dy = (int)Math.Floor((oh - dh) / 2.0);

            using (ImageAttributes ia = new ImageAttributes())
            {
                ia.SetWrapMode(WrapMode.TileFlipXY);
                g.DrawImage(cropBmp, new Rectangle(dx, dy, dw, dh), tx0, ty0, tw, th, GraphicsUnit.Pixel, ia);
            }
        }
        cropBmp.Dispose();
        return dstBmp;
    }
}
'@
}

# Horizontal UI divider lines across the 1152x768 sheet (suppressed outside foreground silhouettes)
$DividerRows = [int[]]@(74, 75, 146, 147, 222, 297, 298, 374, 388, 389, 479, 613, 614)

# Pixel-verified non-clipping source crop rectangles on the 1152x768 Helios Arc sheet.
# Every optic, stock, muzzle, magazine, cartridge tip, armor pauldron, helmet, and headset
# is completely inside its crop rect with zero text bleed.
$Sprites = @(
    # --- Operator Turnaround & Portrait (4) ---
    @{
        stem = 'T_Gear_Operator_Front'; def_id = 'helios.operator.front'; name = 'Helios Arc Operator (Front)'
        category = 'operator'; slot = 'character_turnaround'; sx = 19; sy = 77; sw = 118; sh = 289; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'front'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Side'; def_id = 'helios.operator.side'; name = 'Helios Arc Operator (Side)'
        category = 'operator'; slot = 'character_turnaround'; sx = 137; sy = 77; sw = 89; sh = 289; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'side'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Back'; def_id = 'helios.operator.back'; name = 'Helios Arc Operator (Back)'
        category = 'operator'; slot = 'character_turnaround'; sx = 225; sy = 77; sw = 120; sh = 289; ow = 256; oh = 512; pad = 12
        stats = @{ view = 'back'; role = 'operator_turnaround' }
    },
    @{
        stem = 'T_Gear_Operator_Portrait'; def_id = 'helios.operator.portrait'; name = 'Helios Arc Operator Turnaround Portrait'
        category = 'operator'; slot = 'character_portrait'; sx = 19; sy = 77; sw = 326; sh = 289; ow = 512; oh = 512; pad = 16
        stats = @{ view = 'turnaround'; role = 'operator_portrait' }
    },

    # --- 9 Signature Weapons ---
    @{
        stem = 'T_Gear_Weapon_AR7C'; def_id = 'helios.weapon.ar7c'; name = 'AR-7C Assault Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 512; sy = 67; sw = 273; sh = 84; ow = 512; oh = 256; pad = 18
        exclude = @(512, 67, 78, 8) # Exclude WEAPONS ///// header slashes top-left
        stats = @{ weapon_class = 'caseless_carbine'; caliber = '5.56x45mm'; fire_rate_rpm = 750; base_damage = 42; armor_penetration = 38; magazine_capacity = 30; weight_kg = 3.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C' }
    },
    @{
        stem = 'T_Gear_Weapon_KX9'; def_id = 'helios.weapon.kx9'; name = 'KX-9 Submachine Gun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 881; sy = 67; sw = 174; sh = 84; ow = 512; oh = 256; pad = 22
        exclude = @(908, 141, 74, 10) # Exclude DMR-762 scope turret & subtle glow below divider
        stats = @{ weapon_class = 'coil_smg'; caliber = '9x19mm'; fire_rate_rpm = 920; base_damage = 28; armor_penetration = 24; magazine_capacity = 30; weight_kg = 2.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_KX9.SM_Weapon_KX9' }
    },
    @{
        stem = 'T_Gear_Weapon_BR47'; def_id = 'helios.weapon.br47'; name = 'BR-47 Battle Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 501; sy = 148; sw = 284; sh = 79; ow = 512; oh = 256; pad = 18
        exclude = @(618, 148, 22, 2) # Exclude AR-7C magazine tip above divider
        stats = @{ weapon_class = 'caseless_carbine'; caliber = '7.62x39mm'; fire_rate_rpm = 620; base_damage = 54; armor_penetration = 46; magazine_capacity = 30; weight_kg = 3.9; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_BR47.SM_Weapon_BR47' }
    },
    @{
        stem = 'T_Gear_Weapon_DM1_762'; def_id = 'helios.weapon.dm1_762'; name = 'DM1-762 Designated Marksman Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 860; sy = 146; sw = 279; sh = 74; ow = 512; oh = 256; pad = 18
        exclude = @(982, 146, 26, 4) # Exclude KX-9 magazine tip above divider
        stats = @{ weapon_class = 'gauss_marksman'; caliber = '7.62x51mm'; fire_rate_rpm = 240; base_damage = 74; armor_penetration = 62; magazine_capacity = 20; weight_kg = 4.6; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_DM1_762.SM_Weapon_DM1_762' }
    },
    @{
        stem = 'T_Gear_Weapon_MCS12'; def_id = 'helios.weapon.mcs12'; name = 'MCS-12 Combat Shotgun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 501; sy = 224; sw = 280; sh = 71; ow = 512; oh = 256; pad = 18
        exclude = @(630, 224, 18, 2) # Exclude BR-47 magazine tip above
        stats = @{ weapon_class = 'flechette_shotgun'; caliber = '12 Gauge'; fire_rate_rpm = 135; base_damage = 88; armor_penetration = 32; magazine_capacity = 8; weight_kg = 3.6; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_MCS12.SM_Weapon_MCS12' }
    },
    @{
        stem = 'T_Gear_Weapon_LR9S'; def_id = 'helios.weapon.lr9s'; name = 'LR-9S Precision Rifle'
        category = 'weapon'; slot = 'primary_weapon'; sx = 861; sy = 221; sw = 280; sh = 76; ow = 512; oh = 256; pad = 18
        stats = @{ weapon_class = 'gauss_marksman'; caliber = '.338 LM'; fire_rate_rpm = 92; base_damage = 114; armor_penetration = 86; magazine_capacity = 5; weight_kg = 6.2; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_LR9S.SM_Weapon_LR9S' }
    },
    @{
        stem = 'T_Gear_Weapon_HMG556'; def_id = 'helios.weapon.hmg556'; name = 'HMG-556 Light Machine Gun'
        category = 'weapon'; slot = 'primary_weapon'; sx = 530; sy = 292; sw = 303; sh = 83; ow = 512; oh = 256; pad = 16
        stats = @{ weapon_class = 'bulkhead_lmg'; caliber = '5.56x45mm'; fire_rate_rpm = 720; base_damage = 44; armor_penetration = 42; magazine_capacity = 100; weight_kg = 7.4; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_HMG556.SM_Weapon_HMG556' }
    },
    @{
        stem = 'T_Gear_Weapon_CP9'; def_id = 'helios.weapon.cp9'; name = 'CP-9 Service Pistol'
        category = 'weapon'; slot = 'sidearm'; sx = 882; sy = 304; sw = 79; sh = 61; ow = 256; oh = 256; pad = 22
        stats = @{ weapon_class = 'zero_g_sidearm'; caliber = '9x19mm'; fire_rate_rpm = 460; base_damage = 30; armor_penetration = 22; magazine_capacity = 17; weight_kg = 0.88; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_CP9.SM_Weapon_CP9' }
    },
    @{
        stem = 'T_Gear_Weapon_CP45'; def_id = 'helios.weapon.cp45'; name = 'CP-45 Tactical Pistol'
        category = 'weapon'; slot = 'sidearm'; sx = 1036; sy = 301; sw = 80; sh = 64; ow = 256; oh = 256; pad = 22
        stats = @{ weapon_class = 'zero_g_sidearm'; caliber = '.45 ACP'; fire_rate_rpm = 390; base_damage = 38; armor_penetration = 26; magazine_capacity = 10; weight_kg = 1.05; mesh_asset = '/Game/ShipArt/Weapons/SM_Weapon_CP45.SM_Weapon_CP45' }
    },

    # --- 9 Weapon Attachments ---
    @{
        stem = 'T_Gear_Attach_RedDot'; def_id = 'helios.attachment.red_dot'; name = 'Helios Reflex Red Dot'
        category = 'attachment'; slot = 'optic'; sx = 453; sy = 390; sw = 51; sh = 43; ow = 256; oh = 256; pad = 26
        stats = @{ zoom_level = 1.0; ergonomics_delta = 3; accuracy_moa_delta = -0.15 }
    },
    @{
        stem = 'T_Gear_Attach_Holographic'; def_id = 'helios.attachment.holographic'; name = 'Helios Holographic Sight'
        category = 'attachment'; slot = 'optic'; sx = 528; sy = 390; sw = 53; sh = 43; ow = 256; oh = 256; pad = 26
        stats = @{ zoom_level = 1.25; ergonomics_delta = 2; accuracy_moa_delta = -0.22 }
    },
    @{
        stem = 'T_Gear_Attach_MagnifiedOptic'; def_id = 'helios.attachment.magnified_optic'; name = 'Helios 1-6x Magnified Optic'
        category = 'attachment'; slot = 'optic'; sx = 602; sy = 390; sw = 76; sh = 43; ow = 256; oh = 256; pad = 22
        stats = @{ zoom_level = 6.0; ergonomics_delta = -3; accuracy_moa_delta = -0.45 }
    },
    @{
        stem = 'T_Gear_Attach_Suppressor'; def_id = 'helios.attachment.suppressor'; name = 'Helios Baffled Suppressor'
        category = 'attachment'; slot = 'muzzle'; sx = 696; sy = 390; sw = 68; sh = 43; ow = 256; oh = 256; pad = 22
        stats = @{ recoil_vertical_pct = -8.5; recoil_horizontal_pct = -6.0; ergonomics_delta = -4; muzzle_velocity_pct = 3.5 }
    },
    @{
        stem = 'T_Gear_Attach_MuzzleBrake'; def_id = 'helios.attachment.muzzle_brake'; name = 'Helios Ported Muzzle Brake'
        category = 'attachment'; slot = 'muzzle'; sx = 782; sy = 390; sw = 49; sh = 43; ow = 256; oh = 256; pad = 26
        stats = @{ recoil_vertical_pct = -11.5; recoil_horizontal_pct = -9.0; ergonomics_delta = -1; muzzle_velocity_pct = 1.5 }
    },
    @{
        stem = 'T_Gear_Attach_VerticalGrip'; def_id = 'helios.attachment.vertical_grip'; name = 'Helios Vertical Foregrip'
        category = 'attachment'; slot = 'underbarrel'; sx = 859; sy = 390; sw = 35; sh = 43; ow = 256; oh = 256; pad = 26
        stats = @{ recoil_vertical_pct = -7.5; recoil_horizontal_pct = -5.5; ergonomics_delta = 5 }
    },
    @{
        stem = 'T_Gear_Attach_AngledGrip'; def_id = 'helios.attachment.angled_grip'; name = 'Helios Angled Foregrip'
        category = 'attachment'; slot = 'underbarrel'; sx = 921; sy = 390; sw = 57; sh = 43; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -4.5; recoil_horizontal_pct = -4.0; ergonomics_delta = 9 }
    },
    @{
        stem = 'T_Gear_Attach_WeaponLight'; def_id = 'helios.attachment.weapon_light'; name = 'Helios Tactical Weapon Light'
        category = 'attachment'; slot = 'rail'; sx = 1000; sy = 390; sw = 62; sh = 43; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -1.5; recoil_horizontal_pct = -1.5; ergonomics_delta = 2 }
    },
    @{
        stem = 'T_Gear_Attach_IRLaser'; def_id = 'helios.attachment.ir_laser'; name = 'Helios IR Laser Module'
        category = 'attachment'; slot = 'rail'; sx = 1081; sy = 390; sw = 55; sh = 43; ow = 256; oh = 256; pad = 24
        stats = @{ recoil_vertical_pct = -2.5; recoil_horizontal_pct = -2.5; ergonomics_delta = 4; accuracy_moa_delta = -0.25 }
    },

    # --- 8 Magazines ---
    @{
        stem = 'T_Gear_Mag_STANAG'; def_id = 'helios.magazine.stanag_30'; name = 'STANAG 5.56mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 32; sy = 478; sw = 43; sh = 72; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '5.56x45mm'; capacity = 30; reload_speed_pct = 5.0 }
    },
    @{
        stem = 'T_Gear_Mag_AK'; def_id = 'helios.magazine.ak_30'; name = 'AK 7.62x39mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 100; sy = 478; sw = 53; sh = 72; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '7.62x39mm'; capacity = 30; reload_speed_pct = 3.5 }
    },
    @{
        stem = 'T_Gear_Mag_SR25'; def_id = 'helios.magazine.sr25_20'; name = 'SR-25 7.62x51mm 20-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 180; sy = 478; sw = 50; sh = 72; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '7.62x51mm'; capacity = 20; reload_speed_pct = 4.0 }
    },
    @{
        stem = 'T_Gear_Mag_SMG'; def_id = 'helios.magazine.smg_30'; name = 'KX-9 9x19mm 30-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 250; sy = 478; sw = 39; sh = 72; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '9x19mm'; capacity = 30; reload_speed_pct = 6.5 }
    },
    @{
        stem = 'T_Gear_Mag_Pistol9mm'; def_id = 'helios.magazine.pistol_9mm_17'; name = 'CP-9 9x19mm 17-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 305; sy = 485; sw = 37; sh = 63; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '9x19mm'; capacity = 17; reload_speed_pct = 8.0 }
    },
    @{
        stem = 'T_Gear_Mag_Pistol45'; def_id = 'helios.magazine.pistol_45_10'; name = 'CP-45 .45 ACP 10-Round Magazine'
        category = 'attachment'; slot = 'magazine'; sx = 361; sy = 485; sw = 38; sh = 63; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '.45 ACP'; capacity = 10; reload_speed_pct = 7.0 }
    },
    @{
        stem = 'T_Gear_Mag_Shotgun'; def_id = 'helios.magazine.shotgun_8'; name = 'MCS-12 8-Shell Tube & Carrier'
        category = 'attachment'; slot = 'magazine'; sx = 425; sy = 480; sw = 63; sh = 68; ow = 256; oh = 256; pad = 20
        stats = @{ caliber = '12 Gauge'; capacity = 8; reload_speed_pct = 4.5 }
    },
    @{
        stem = 'T_Gear_Mag_LMGBox'; def_id = 'helios.magazine.lmg_box_100'; name = 'HMG-556 100-Round Belt Box'
        category = 'attachment'; slot = 'magazine'; sx = 506; sy = 478; sw = 80; sh = 72; ow = 256; oh = 256; pad = 18
        stats = @{ caliber = '5.56x45mm'; capacity = 100; reload_speed_pct = -3.0 }
    },

    # --- 7 Ammunition Calibers ---
    @{
        stem = 'T_Gear_Ammo_556x45'; def_id = 'helios.ammo.556x45_fmj'; name = '5.56x45mm FMJ/AP/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 630; sy = 478; sw = 49; sh = 62; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '5.56x45mm'; variants = @('FMJ', 'AP', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_762x39'; def_id = 'helios.ammo.762x39_fmj'; name = '7.62x39mm FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 708; sy = 478; sw = 51; sh = 62; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '7.62x39mm'; variants = @('FMJ', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_762x51'; def_id = 'helios.ammo.762x51_fmj'; name = '7.62x51mm FMJ/AP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 789; sy = 477; sw = 51; sh = 63; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '7.62x51mm'; variants = @('FMJ', 'AP'); max_stack = 40 }
    },
    @{
        stem = 'T_Gear_Ammo_9x19'; def_id = 'helios.ammo.9x19_fmj'; name = '9x19mm FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 863; sy = 485; sw = 47; sh = 55; ow = 256; oh = 256; pad = 24
        stats = @{ caliber = '9x19mm'; variants = @('FMJ', 'HP'); max_stack = 80 }
    },
    @{
        stem = 'T_Gear_Ammo_45ACP'; def_id = 'helios.ammo.45acp_fmj'; name = '.45 ACP FMJ/HP Cartridge Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 932; sy = 485; sw = 48; sh = 55; ow = 256; oh = 256; pad = 24
        stats = @{ caliber = '.45 ACP'; variants = @('FMJ', 'HP'); max_stack = 60 }
    },
    @{
        stem = 'T_Gear_Ammo_338LM'; def_id = 'helios.ammo.338lm_match'; name = '.338 Lapua Magnum Match Pack'
        category = 'ammunition'; slot = 'ammo'; sx = 1006; sy = 475; sw = 37; sh = 65; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '.338 LM'; variants = @('Match'); max_stack = 20 }
    },
    @{
        stem = 'T_Gear_Ammo_12Ga'; def_id = 'helios.ammo.12ga_buck'; name = '12 Gauge Buckshot/Slug Shells'
        category = 'ammunition'; slot = 'ammo'; sx = 1075; sy = 480; sw = 52; sh = 60; ow = 256; oh = 256; pad = 22
        stats = @{ caliber = '12 Gauge'; variants = @('Buck', 'Slug'); max_stack = 40 }
    },

    # --- 3 Armor Plate Carriers & Rigs ---
    @{
        stem = 'T_Gear_Armor_LightRig'; def_id = 'helios.armor.light_rig'; name = 'Helios Light Chest Rig'
        category = 'armor'; slot = 'plate_rig'; sx = 28; sy = 616; sw = 106; sh = 98; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 2; max_durability = 65; mobility = 'high'; weight_kg = 3.2 }
    },
    @{
        stem = 'T_Gear_Armor_MediumCarrier'; def_id = 'helios.armor.medium_carrier'; name = 'Helios Medium Plate Carrier'
        category = 'armor'; slot = 'plate_rig'; sx = 149; sy = 616; sw = 115; sh = 98; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 4; max_durability = 105; mobility = 'balanced'; weight_kg = 6.4 }
    },
    @{
        stem = 'T_Gear_Armor_HeavyCarrier'; def_id = 'helios.armor.heavy_carrier'; name = 'Helios Heavy Reinforced Carrier'
        category = 'armor'; slot = 'plate_rig'; sx = 271; sy = 614; sw = 158; sh = 107; ow = 256; oh = 256; pad = 12
        exclude = @(304, 714, 96, 8) # Exclude centered "Heavy Carrier" label between side arm guards
        stats = @{ protection_class = 6; max_durability = 155; mobility = 'low'; weight_kg = 10.2 }
    },

    # --- 3 Helmets ---
    @{
        stem = 'T_Gear_Helmet_Base'; def_id = 'helios.helmet.base_bump'; name = 'Helios Base Bump Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 452; sy = 615; sw = 91; sh = 96; ow = 256; oh = 256; pad = 18
        stats = @{ protection_class = 2; max_durability = 42; weight_kg = 1.1 }
    },
    @{
        stem = 'T_Gear_Helmet_Tactical'; def_id = 'helios.helmet.tactical_ballistic'; name = 'Helios Tactical Ballistic Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 557; sy = 615; sw = 101; sh = 97; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 4; max_durability = 68; weight_kg = 1.65 }
    },
    @{
        stem = 'T_Gear_Helmet_Heavy'; def_id = 'helios.helmet.heavy_enforcer'; name = 'Helios Heavy Enhanced Helmet'
        category = 'armor'; slot = 'eva_helmet'; sx = 668; sy = 614; sw = 101; sh = 98; ow = 256; oh = 256; pad = 16
        stats = @{ protection_class = 6; max_durability = 96; weight_kg = 2.35 }
    },

    # --- 4 Hearing Protection / Comms Headsets ---
    @{
        stem = 'T_Gear_Headset_EarPlugs'; def_id = 'helios.headset.ear_plugs'; name = 'Passive Foam Ear Plugs'
        category = 'headset'; slot = 'hearing_protection'; sx = 796; sy = 632; sw = 66; sh = 64; ow = 256; oh = 256; pad = 26
        stats = @{ noise_reduction_db = 22; active_amplification = $false; comms_enabled = $false; tier = 1 }
    },
    @{
        stem = 'T_Gear_Headset_PassiveEarmuff'; def_id = 'helios.headset.passive_earmuff'; name = 'Passive Range Earmuff'
        category = 'headset'; slot = 'hearing_protection'; sx = 879; sy = 616; sw = 70; sh = 88; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 28; active_amplification = $false; comms_enabled = $false; tier = 2 }
    },
    @{
        stem = 'T_Gear_Headset_ElectronicEarmuff'; def_id = 'helios.headset.electronic_earmuff'; name = 'Electronic Active Earmuff'
        category = 'headset'; slot = 'hearing_protection'; sx = 965; sy = 614; sw = 78; sh = 92; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 31; active_amplification = $true; comms_enabled = $false; tier = 3 }
    },
    @{
        stem = 'T_Gear_Headset_CommsHeadset'; def_id = 'helios.headset.comms_headset'; name = 'Active Tactical Comms Headset'
        category = 'headset'; slot = 'hearing_protection'; sx = 1057; sy = 615; sw = 77; sh = 91; ow = 256; oh = 256; pad = 18
        stats = @{ noise_reduction_db = 34; active_amplification = $true; comms_enabled = $true; tier = 4 }
    }
)

$SrcBmp = [System.Drawing.Bitmap]::FromFile($SourceSheet)
$ManifestItems = @()

try {
    if ($SrcBmp.Width -ne 1152 -or $SrcBmp.Height -ne 768) {
        throw "Unexpected reference sheet dimensions $($SrcBmp.Width)x$($SrcBmp.Height) (expected 1152x768)"
    }

    foreach ($sp in $Sprites) {
        $sx = [int]$sp.sx; $sy = [int]$sp.sy; $sw = [int]$sp.sw; $sh = [int]$sp.sh
        $ow = [int]$sp.ow; $oh = [int]$sp.oh; $pad = [int]$sp.pad
        $excl = if ($sp.ContainsKey('exclude')) { [int[]]$sp.exclude } else { [int[]]@() }

        if ($sx -lt 0 -or $sy -lt 0 -or ($sx + $sw) -gt $SrcBmp.Width -or ($sy + $sh) -gt $SrcBmp.Height) {
            throw "Crop rect out of bounds for $($sp.stem): ($sx,$sy,${sw}x${sh})"
        }

        $DstBmp = [HeliosEquipmentSlicer]::SliceAndMatte($SrcBmp, $sx, $sy, $sw, $sh, $ow, $oh, $pad, $DividerRows, $excl)
        $outPath = Join-Path $OutDir "$($sp.stem).png"
        $DstBmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $DstBmp.Dispose()

        $ManifestItems += [ordered]@{
            definition_id = $sp.def_id
            stem          = $sp.stem
            display_name  = $sp.name
            category      = $sp.category
            slot          = $sp.slot
            texture_asset = "/Game/UI/Equipment/$($sp.stem).$($sp.stem)"
            source_file   = "content/game/ui/equipment/$($sp.stem).png"
            source_rect   = [ordered]@{ x = $sx; y = $sy; w = $sw; h = $sh }
            output_size   = [ordered]@{ w = $ow; h = $oh }
            stats         = $sp.stats
        }
    }

    if ($EmitVerifySheet) {
        $cols = 8
        $rows = [int][Math]::Ceiling($Sprites.Count / [double]$cols)
        $cellW = 192; $cellH = 144
        $SheetBmp = New-Object System.Drawing.Bitmap(($cols * $cellW), ($rows * $cellH), [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $SG = [System.Drawing.Graphics]::FromImage($SheetBmp)
        $Font = New-Object System.Drawing.Font('Consolas', 8)
        $Brush = [System.Drawing.Brushes]::White
        $Pen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 58, 82, 92), 1)
        $CheckerA = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 20, 28, 34))
        $CheckerB = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 28, 38, 46))
        try {
            $SG.Clear([System.Drawing.Color]::FromArgb(255, 10, 14, 18))
            $SG.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            for ($i = 0; $i -lt $Sprites.Count; $i++) {
                $col = $i % $cols
                $row = [int][Math]::Floor($i / $cols)
                $cx = $col * $cellW
                $cy = $row * $cellH
                # Draw subtle checkerboard behind sprite so alpha transparency is immediately visible
                for ($gy = 0; $gy -lt ($cellH - 18); $gy += 16) {
                    for ($gx = 0; $gx -lt $cellW; $gx += 16) {
                        $b = if (((($gx / 16) + ($gy / 16)) % 2) -eq 0) { $CheckerA } else { $CheckerB }
                        $SG.FillRectangle($b, $cx + $gx, $cy + $gy, [Math]::Min(16, $cellW - $gx), [Math]::Min(16, ($cellH - 18) - $gy))
                    }
                }
                $imgPath = Join-Path $OutDir "$($Sprites[$i].stem).png"
                $tile = [System.Drawing.Bitmap]::FromFile($imgPath)
                try {
                    $scale = [Math]::Min(($cellW - 8) / [double]$tile.Width, ($cellH - 22) / [double]$tile.Height)
                    $tw = [int][Math]::Round($tile.Width * $scale)
                    $th = [int][Math]::Round($tile.Height * $scale)
                    $tx = $cx + [int][Math]::Floor(($cellW - $tw) / 2.0)
                    $ty = $cy + 4 + [int][Math]::Floor(($cellH - 22 - $th) / 2.0)
                    $SG.DrawImage($tile, $tx, $ty, $tw, $th)
                } finally {
                    $tile.Dispose()
                }
                $SG.DrawRectangle($Pen, $cx, $cy, $cellW - 1, $cellH - 1)
                $shortLabel = $Sprites[$i].stem -replace '^T_Gear_', ''
                $SG.DrawString($shortLabel, $Font, $Brush, ($cx + 4), ($cy + $cellH - 16))
            }
            $verifyPath = Join-Path $OutDir '_verify_contact_sheet.png'
            $SheetBmp.Save($verifyPath, [System.Drawing.Imaging.ImageFormat]::Png)
            Write-Host "Wrote verification contact sheet: $verifyPath"
        } finally {
            $CheckerA.Dispose(); $CheckerB.Dispose(); $Pen.Dispose(); $Font.Dispose(); $SG.Dispose(); $SheetBmp.Dispose()
        }
    }
} finally {
    $SrcBmp.Dispose()
}

$Manifest = [ordered]@{
    schema_version = 1
    catalog_id     = 'proxima.helios_arc.equipment_manifest'
    source_sheet   = $SourceSheetRel
    sprite_count   = $ManifestItems.Count
    gear_count     = ($ManifestItems | Where-Object { $_.category -ne 'operator' }).Count
    operator_count = ($ManifestItems | Where-Object { $_.category -eq 'operator' }).Count
    items          = $ManifestItems
}

$ManifestPath = Join-Path $OutDir 'equipment-manifest.json'
$ManifestJson = ($Manifest | ConvertTo-Json -Depth 6) + "`n"
[System.IO.File]::WriteAllText($ManifestPath, $ManifestJson, (New-Object System.Text.UTF8Encoding($false)))

Write-Host "Sliced $($ManifestItems.Count) transparent RGBA sprites ($($Manifest.gear_count) gear + $($Manifest.operator_count) operator) from $SourceSheetRel into $OutDir"
Write-Host "Wrote manifest: $ManifestPath"
