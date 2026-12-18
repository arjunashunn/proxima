<#
.SYNOPSIS
    Slices docs/art/containers.png (23 containers) and docs/art/lootables.png (82 items)
    into crisp transparent RGBA PNG icons and writes manifests for both domains.
.DESCRIPTION
    Reads the authoritative 1536x1024 Helios Arc reference sheets:
      - docs/art/containers.png -> 23 Closed/Open container icons (512x256 RGBA) in
        content/game/ui/containers/T_Container_<Name>.png + containers-manifest.json
      - docs/art/lootables.png  -> 82 lootable item icons (256x256 RGBA) in
        content/game/ui/lootables/T_Loot_<Name>.png + lootables-manifest.json
    Uses pixel-verified non-clipping crop rectangles, horizontal UI divider-line
    suppression, perimeter BFS flood-fill dark-teal background matting with
    enclosed-hole clearing, smooth anti-aliased edge feathering + background
    decontamination, and HighQualityBicubic scaling onto transparent power-of-two
    RGBA8 PNGs (matching tools/ship-art/slice-helios-equipment-sheet.ps1).
#>
[CmdletBinding()]
param(
    [switch]$EmitVerifySheet
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$ContainersSheet = Join-Path $RepoRoot 'docs\art\containers.png'
$LootablesSheet  = Join-Path $RepoRoot 'docs\art\lootables.png'
$ContainersOutDir = Join-Path $RepoRoot 'content\game\ui\containers'
$LootablesOutDir  = Join-Path $RepoRoot 'content\game\ui\lootables'

if (-not (Test-Path -LiteralPath $ContainersSheet)) { throw "Reference sheet not found: $ContainersSheet" }
if (-not (Test-Path -LiteralPath $LootablesSheet))  { throw "Reference sheet not found: $LootablesSheet" }

New-Item -ItemType Directory -Force -Path $ContainersOutDir | Out-Null
New-Item -ItemType Directory -Force -Path $LootablesOutDir  | Out-Null

# Inline C# matting & slicing engine (LockBits + BFS flood-fill + anti-aliased feathering + bg decontamination)
if (-not ('HeliosPropSlicer' -as [type])) {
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

public static class HeliosPropSlicer
{
    private static double BgDist(byte r, byte g, byte b, double bgR, double bgG, double bgB)
    {
        double dr = r - bgR;
        double dg = g - bgG;
        double db = b - bgB;
        return Math.Sqrt(dr * dr + dg * dg + db * db);
    }

    private static bool IsBgLike(byte r, byte g, byte b, double bgR, double bgG, double bgB, double maxDist)
    {
        double d = BgDist(r, g, b, bgR, bgG, bgB);
        if (d > maxDist) return false;
        // Preserve warm/saturated metallic/amber/brown/tan details even if dark
        if (r > b + 4 && r > 14) return false;
        // Sheet bg is distinctly cool dark slate-teal (B-R >= 7, G-R >= 5).
        // Preserve neutral dark gunmetal, black vinyl tape, and matte black polymer housings.
        int br = b - r;
        int gr = g - r;
        if (d > 6.5 && (br < 5 || gr < 3)) return false;
        // Also protect deep matte black shadows (e.g. electrical tape / jammer chassis) darker than sheet teal
        if (b <= 14 && g <= 13 && d > 4.5) return false;
        return true;
    }

    public static Bitmap SliceAndMatte(
        Bitmap src,
        int sx, int sy, int sw, int sh,
        int ow, int oh, int pad,
        double bgR, double bgG, double bgB,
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
            buf[idx + 0] = (byte)Math.Round(bgB);
            buf[idx + 1] = (byte)Math.Round(bgG);
            buf[idx + 2] = (byte)Math.Round(bgR);
            buf[idx + 3] = 255;
        };

        // 1. Apply explicit sheet-space exclusion rectangles (e.g. header frames, adjacent tips, label text)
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

        // 2. Smart divider-line suppression: remove thin horizontal UI lines where pixels above & below are bg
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
                            if (!IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], bgR, bgG, bgB, 28.0)) { aboveBg = false; break; }
                        }
                    }
                    bool belowBg = true;
                    for (int dy = 1; dy <= 2; dy++)
                    {
                        int by = ly1 + dy;
                        if (by >= 0 && by < sh)
                        {
                            int pi = by * stride + x * 4;
                            if (!IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], bgR, bgG, bgB, 28.0)) { belowBg = false; break; }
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

        // 3. Perimeter BFS flood-fill to mark exterior background (preserves dark polymer/foam inside silhouettes!)
        int totalPx = sw * sh;
        bool[] isBg = new bool[totalPx];
        int[] bfs = new int[totalPx];
        int qHead = 0, qTail = 0;
        const double FloodThr = 18.0;

        Action<int, int> trySeed = (x, y) =>
        {
            int pos = y * sw + x;
            if (isBg[pos]) return;
            int pi = y * stride + x * 4;
            if (IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], bgR, bgG, bgB, FloodThr + 4.5))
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
                if (IsBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], bgR, bgG, bgB, FloodThr))
                {
                    isBg[npos] = true;
                    bfs[qTail++] = npos;
                }
            }
        }

        // 3b. Enclosed sheet-background hole clearing (handles, ring interiors, wire spools, tape cores, headset arches)
        bool[] visitedHole = new bool[totalPx];
        for (int y = 1; y < sh - 1; y++)
        {
            for (int x = 1; x < sw - 1; x++)
            {
                int start = y * sw + x;
                if (isBg[start] || visitedHole[start]) continue;
                int spi = y * stride + x * 4;
                byte sr = buf[spi + 2], sg = buf[spi + 1], sb = buf[spi + 0];
                if (!(BgDist(sr, sg, sb, bgR, bgG, bgB) <= 13.5 && sb >= sr + 5 && sg >= sr + 3 && sr <= 15)) continue;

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
                        if (BgDist(pr, pg, pb, bgR, bgG, bgB) <= 16.5 && pb >= pr + 3 && pr <= 19)
                        {
                            visitedHole[npos] = true;
                            bfs[hTail++] = npos;
                        }
                    }
                }
                if (hTail >= 12)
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
                    double d = BgDist(r, g, b, bgR, bgG, bgB);
                    if (d < 44.0)
                    {
                        double a = Math.Max(0.0, Math.Min(1.0, (d - 15.0) / 29.0));
                        a = a * a * (3.0 - 2.0 * a);
                        if (a < 0.05)
                        {
                            buf[pi + 0] = 0; buf[pi + 1] = 0; buf[pi + 2] = 0; buf[pi + 3] = 0;
                        }
                        else
                        {
                            double nr = (r - (1.0 - a) * bgR) / a;
                            double ng = (g - (1.0 - a) * bgG) / a;
                            double nb = (b - (1.0 - a) * bgB) / a;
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

# Horizontal UI divider lines across each 1536x1024 sheet (suppressed outside foreground silhouettes)
$ContainerDividerRows = [int[]]@(108, 109, 110, 111, 300, 301, 521, 687, 688, 860)
$LootableDividerRows  = [int[]]@(108, 404, 405, 598, 599, 796, 797, 820, 821)

# =============================================================================
# 1. 23 LOOTABLE CONTAINERS (docs/art/containers.png, 1536x1024)
#    Pixel-verified non-clipping crops capturing Closed + Open pairs.
# =============================================================================
$ContainerSpecs = @(
    # Row 1 (4)
    @{ stem = 'T_Container_LargeStorageCrate';     id = 'container.large_storage_crate';     name = 'Large Storage Crate';             group = 'industrial_crate';  sx = 14;   sy = 96;  sw = 392; sh = 143; ow = 512; oh = 256; pad = 12; exclude = @(14, 96, 256, 16) },
    @{ stem = 'T_Container_SmallStorageCrate';     id = 'container.small_storage_crate';     name = 'Small Storage Crate';             group = 'industrial_crate';  sx = 426;  sy = 112; sw = 306; sh = 126; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_WeaponCrate';           id = 'container.weapon_crate';            name = 'Weapon Crate';                    group = 'armory_case';       sx = 748;  sy = 111; sw = 398; sh = 127; ow = 512; oh = 256; pad = 12; exclude = @(748, 111, 140, 4) },
    @{ stem = 'T_Container_FootLocker';            id = 'container.foot_locker';             name = 'Foot Locker';                     group = 'armory_case';       sx = 1158; sy = 112; sw = 364; sh = 126; ow = 512; oh = 256; pad = 12 },

    # Row 2 (5)
    @{ stem = 'T_Container_LockerSingle';          id = 'container.locker_single';           name = 'Locker (Single)';                 group = 'crew_locker';       sx = 16;   sy = 306; sw = 248; sh = 156; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_LockerMulti';           id = 'container.locker_multi';            name = 'Locker (Multi)';                  group = 'crew_locker';       sx = 302;  sy = 306; sw = 302; sh = 158; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_CabinetMetal';          id = 'container.cabinet_metal';           name = 'Cabinet (Metal)';                 group = 'utility_cabinet';   sx = 626;  sy = 306; sw = 272; sh = 155; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_CabinetGlass';          id = 'container.cabinet_glass';           name = 'Cabinet (Glass)';                 group = 'medical_cabinet';   sx = 919;  sy = 306; sw = 278; sh = 156; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_HutchShelfUnit';        id = 'container.hutch_shelf_unit';        name = 'Hutch / Shelf Unit';              group = 'habitat_storage';   sx = 1222; sy = 303; sw = 294; sh = 159; ow = 512; oh = 256; pad = 12 },

    # Row 3 (5)
    @{ stem = 'T_Container_CardboardBoxSmall';     id = 'container.cardboard_box_small';     name = 'Cardboard Box (Small)';           group = 'civilian_supply';   sx = 15;   sy = 524; sw = 275; sh = 105; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_CardboardBoxLarge';     id = 'container.cardboard_box_large';     name = 'Cardboard Box (Large)';           group = 'civilian_supply';   sx = 320;  sy = 524; sw = 286; sh = 106; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_PlasticBinTote';        id = 'container.plastic_bin_tote';        name = 'Plastic Bin / Tote';              group = 'utility_cabinet';   sx = 627;  sy = 524; sw = 275; sh = 105; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_UtilityContainer';      id = 'container.utility_container';       name = 'Utility Container';               group = 'industrial_crate';  sx = 934;  sy = 524; sw = 278; sh = 105; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_CoolerInsulated';       id = 'container.cooler_insulated';        name = 'Cooler (Insulated)';              group = 'medical_cabinet';   sx = 1232; sy = 524; sw = 286; sh = 105; ow = 512; oh = 256; pad = 12 },

    # Row 4 (4)
    @{ stem = 'T_Container_SmugglersCache';        id = 'container.smugglers_cache';         name = "Smuggler's Cache";                group = 'contraband_stash';  sx = 26;   sy = 691; sw = 350; sh = 113; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_SecureContainer';       id = 'container.secure_container';        name = 'Secure Container';                group = 'high_value_vault';  sx = 406;  sy = 688; sw = 362; sh = 116; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_Safe';                  id = 'container.safe';                    name = 'Safe';                            group = 'high_value_vault';  sx = 804;  sy = 684; sw = 324; sh = 122; ow = 512; oh = 256; pad = 12; exclude = @(804, 684, 8, 6, 870, 804, 210, 3) },
    @{ stem = 'T_Container_SecurityCaseBiometric'; id = 'container.security_case_biometric'; name = 'Security Case (Biometric)';       group = 'high_value_vault';  sx = 1168; sy = 688; sw = 350; sh = 116; ow = 512; oh = 256; pad = 12 },

    # Row 5 (5)
    @{ stem = 'T_Container_ComputerTerminal';      id = 'container.computer_terminal';       name = 'Computer Terminal (Desktop)';     group = 'tech_terminal';     sx = 18;   sy = 864; sw = 317; sh = 131; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_Laptop';                id = 'container.laptop';                  name = 'Laptop';                          group = 'tech_terminal';     sx = 350;  sy = 870; sw = 248; sh = 118; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_ServerRackDataNode';    id = 'container.server_rack_data_node';   name = 'Server Rack / Data Node';         group = 'tech_terminal';     sx = 638;  sy = 862; sw = 245; sh = 133; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_MedicalStorage';        id = 'container.medical_storage';         name = 'Medical Storage (Refrigerated)';  group = 'medical_cabinet';   sx = 934;  sy = 860; sw = 244; sh = 135; ow = 512; oh = 256; pad = 12 },
    @{ stem = 'T_Container_ToolChest';             id = 'container.tool_chest';              name = 'Tool Chest';                      group = 'industrial_crate';  sx = 1226; sy = 861; sw = 296; sh = 134; ow = 512; oh = 256; pad = 12 }
)

# =============================================================================
# 2. 82 LOOTABLE ITEMS (docs/art/lootables.png, 1536x1024)
#    Exact silhouette crops excluding all section headers and bottom text labels.
# =============================================================================
$LootableSpecs = @(
    # --- Generic Lootables Row 1 (9) ---
    @{ stem = 'T_Loot_NutsBolts';         def_id = 'helios.loot.nuts_bolts';         name = 'Nuts & Bolts (Hardware)';              group = 'generic';    sx = 20;   sy = 122; sw = 97;  sh = 72;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Screws';            def_id = 'helios.loot.screws';             name = 'Screws (Fasteners)';                   group = 'generic';    sx = 127;  sy = 126; sw = 74;  sh = 65;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_Washers';           def_id = 'helios.loot.washers';            name = 'Washers (Components)';                 group = 'generic';    sx = 217;  sy = 131; sw = 81;  sh = 60;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_CopperWire';        def_id = 'helios.loot.copper_wire';        name = 'Copper Wire (Spool)';                  group = 'generic';    sx = 309;  sy = 124; sw = 84;  sh = 70;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_WeldingEpoxy';      def_id = 'helios.loot.welding_epoxy';      name = 'Welding Epoxy (Two-Part)';             group = 'generic';    sx = 397;  sy = 122; sw = 98;  sh = 70;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Lubricant';         def_id = 'helios.loot.lubricant';          name = 'Lubricant (Industrial)';               group = 'generic';    sx = 512;  sy = 116; sw = 54;  sh = 78;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_TapeDuct';          def_id = 'helios.loot.tape_duct';          name = 'Tape (Duct)';                          group = 'generic';    sx = 590;  sy = 127; sw = 89;  sh = 67;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_TapeElectrical';    def_id = 'helios.loot.tape_electrical';    name = 'Tape (Electrical)';                    group = 'generic';    sx = 689;  sy = 132; sw = 81;  sh = 58;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_TapeKapton';        def_id = 'helios.loot.tape_kapton';        name = 'Tape (Kapton)';                        group = 'generic';    sx = 784;  sy = 131; sw = 75;  sh = 61;  ow = 256; oh = 256; pad = 20 },

    # --- Generic Lootables Row 2 (9) ---
    @{ stem = 'T_Loot_RopeParacord';      def_id = 'helios.loot.rope_paracord';      name = 'Rope / Paracord (Utility)';            group = 'generic';    sx = 17;   sy = 239; sw = 96;  sh = 76;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_ZipTies';           def_id = 'helios.loot.zip_ties';           name = 'Zip Ties (Cable Mgmt)';                group = 'generic';    sx = 122;  sy = 240; sw = 85;  sh = 73;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Adhesive';          def_id = 'helios.loot.adhesive';           name = 'Adhesive (Industrial)';                group = 'generic';    sx = 222;  sy = 232; sw = 45;  sh = 82;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Rags';              def_id = 'helios.loot.rags';               name = 'Rags (Cleaning)';                      group = 'generic';    sx = 286;  sy = 240; sw = 95;  sh = 75;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_FilterAirFluid';    def_id = 'helios.loot.filter_air_fluid';   name = 'Filter (Air/Fluid)';                   group = 'generic';    sx = 396;  sy = 246; sw = 67;  sh = 65;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_OxygenTank';        def_id = 'helios.loot.oxygen_tank';        name = 'Oxygen Tank (Portable)';               group = 'generic';    sx = 489;  sy = 232; sw = 56;  sh = 82;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_BatteryAA';         def_id = 'helios.loot.battery_aa';         name = 'Battery (AA Consumer)';                group = 'generic';    sx = 563;  sy = 246; sw = 85;  sh = 61;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_BatteryIndustrial'; def_id = 'helios.loot.battery_industrial'; name = 'Battery (Industrial Rechargeable)';    group = 'generic';    sx = 660;  sy = 240; sw = 93;  sh = 74;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_CircuitBoard';      def_id = 'helios.loot.circuit_board';      name = 'Circuit Board (Salvage)';              group = 'generic';    sx = 763;  sy = 239; sw = 100; sh = 74;  ow = 256; oh = 256; pad = 16 },

    # --- Food & Drink Row 1 (5) ---
    @{ stem = 'T_Loot_RationPack';        def_id = 'helios.loot.ration_pack';        name = 'Ration Pack (Standard)';               group = 'food_drink'; sx = 901;  sy = 115; sw = 111; sh = 82;  ow = 256; oh = 256; pad = 16; exclude = @(932, 195, 80, 4) },
    @{ stem = 'T_Loot_DehydratedMeal';    def_id = 'helios.loot.dehydrated_meal';    name = 'Dehydrated Meal (MRE)';                group = 'food_drink'; sx = 1040; sy = 118; sw = 95;  sh = 77;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_ProteinBar';        def_id = 'helios.loot.protein_bar';        name = 'Protein Bar (Nutrition)';              group = 'food_drink'; sx = 1155; sy = 127; sw = 118; sh = 66;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_CannedFood';        def_id = 'helios.loot.canned_food';        name = 'Canned Food (Assorted)';               group = 'food_drink'; sx = 1299; sy = 117; sw = 72;  sh = 78;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_FreshProduce';      def_id = 'helios.loot.fresh_produce';      name = 'Fresh Produce (Hydroponic)';           group = 'food_drink'; sx = 1393; sy = 116; sw = 125; sh = 78;  ow = 256; oh = 256; pad = 16 },

    # --- Food & Drink Row 2 (7) ---
    @{ stem = 'T_Loot_WaterPouch';        def_id = 'helios.loot.water_pouch';        name = 'Water Pouch (500 mL)';                 group = 'food_drink'; sx = 898;  sy = 230; sw = 65;  sh = 82;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_WaterBottle';       def_id = 'helios.loot.water_bottle';       name = 'Water Bottle (1 L)';                   group = 'food_drink'; sx = 998;  sy = 229; sw = 44;  sh = 86;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_SportsDrink';       def_id = 'helios.loot.sports_drink';       name = 'Sports Drink (Electrolytes)';          group = 'food_drink'; sx = 1084; sy = 229; sw = 44;  sh = 84;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_ColonyCoffee';      def_id = 'helios.loot.colony_coffee';      name = 'Colony Coffee (Brew Pack)';            group = 'food_drink'; sx = 1160; sy = 236; sw = 76;  sh = 76;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_TeaLoose';          def_id = 'helios.loot.tea_loose';          name = 'Tea (Loose)';                          group = 'food_drink'; sx = 1258; sy = 244; sw = 66;  sh = 67;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Soda';              def_id = 'helios.loot.soda';               name = 'Soda (Carbonated)';                    group = 'food_drink'; sx = 1358; sy = 236; sw = 54;  sh = 76;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_NutrientDrink';     def_id = 'helios.loot.nutrient_drink';     name = 'Nutrient Drink (Supplement)';          group = 'food_drink'; sx = 1446; sy = 236; sw = 54;  sh = 76;  ow = 256; oh = 256; pad = 18 },

    # --- Quest Lootables (11) ---
    @{ stem = 'T_Loot_MissionDocument';   def_id = 'helios.loot.mission_document';   name = 'Mission Document (Hardcopy)';          group = 'quest';      sx = 22;   sy = 414; sw = 100; sh = 99;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_ResearchFile';      def_id = 'helios.loot.research_file';      name = 'Research File (Technical)';            group = 'quest';      sx = 131;  sy = 415; sw = 91;  sh = 100; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_CrewLog';           def_id = 'helios.loot.crew_log';           name = 'Crew Log (Personal)';                  group = 'quest';      sx = 229;  sy = 416; sw = 86;  sh = 97;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_AccessCard';        def_id = 'helios.loot.access_card';        name = 'Access Card (Restricted)';             group = 'quest';      sx = 324;  sy = 412; sw = 68;  sh = 100; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_DataCartridge';     def_id = 'helios.loot.data_cartridge';     name = 'Data Cartridge (Optical)';             group = 'quest';      sx = 399;  sy = 415; sw = 81;  sh = 96;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_DataDisc';          def_id = 'helios.loot.data_disc';          name = 'Data Disc (Optical)';                  group = 'quest';      sx = 481;  sy = 431; sw = 77;  sh = 70;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_MemoryCrystal';     def_id = 'helios.loot.memory_crystal';     name = 'Memory Crystal (Crystalline Storage)'; group = 'quest';      sx = 578;  sy = 414; sw = 54;  sh = 99;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_DnaSample';         def_id = 'helios.loot.dna_sample';         name = 'DNA Sample (Sealed Vial)';             group = 'quest';      sx = 664;  sy = 414; sw = 41;  sh = 92;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_TissueSample';      def_id = 'helios.loot.tissue_sample';      name = 'Tissue Sample (Research)';             group = 'quest';      sx = 728;  sy = 414; sw = 41;  sh = 92;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_PathogenSample';    def_id = 'helios.loot.pathogen_sample';    name = 'Pathogen Sample (Biohazard)';          group = 'quest';      sx = 793;  sy = 414; sw = 41;  sh = 92;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_ExperimentData';    def_id = 'helios.loot.experiment_data';    name = 'Experiment Data (Encrypted)';          group = 'quest';      sx = 847;  sy = 418; sw = 88;  sh = 89;  ow = 256; oh = 256; pad = 16 },

    # --- Spendables (6) ---
    @{ stem = 'T_Loot_ScripStandard';     def_id = 'helios.loot.scrip_standard';     name = 'Scrip (Colony Chit)';                  group = 'spendables'; sx = 960;  sy = 423; sw = 98;  sh = 78;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_ScripHighValue';    def_id = 'helios.loot.scrip_high_value';   name = 'Scrip (High-Value Chit)';              group = 'spendables'; sx = 1061; sy = 423; sw = 98;  sh = 78;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_DigitalCredits';    def_id = 'helios.loot.digital_credits';    name = 'Digital Credits (Crypto Wallet)';      group = 'spendables'; sx = 1166; sy = 428; sw = 96;  sh = 67;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_FactionToken';      def_id = 'helios.loot.faction_token';      name = 'Faction Token (Reputation)';           group = 'spendables'; sx = 1272; sy = 423; sw = 68;  sh = 78;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_TradeVoucher';      def_id = 'helios.loot.trade_voucher';      name = 'Trade Voucher (Supplier)';             group = 'spendables'; sx = 1347; sy = 421; sw = 96;  sh = 82;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_AccessPermit';      def_id = 'helios.loot.access_permit';      name = 'Access Permit (Temporary)';            group = 'spendables'; sx = 1446; sy = 419; sw = 70;  sh = 86;  ow = 256; oh = 256; pad = 18 },

    # --- Valuable Lootables (16) ---
    @{ stem = 'T_Loot_Contraband';        def_id = 'helios.loot.contraband';         name = 'Contraband (Restricted Substance)';    group = 'valuables';  sx = 17;   sy = 602; sw = 128; sh = 113; ow = 256; oh = 256; pad = 14 },
    @{ stem = 'T_Loot_CounterfeitMeds';   def_id = 'helios.loot.counterfeit_meds';   name = 'Counterfeit Meds (Black Market)';      group = 'valuables';  sx = 152;  sy = 635; sw = 96;  sh = 70;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_UnregisteredTech';  def_id = 'helios.loot.unregistered_tech';  name = 'Unregistered Tech (Contraband)';       group = 'valuables';  sx = 251;  sy = 620; sw = 103; sh = 88;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_GoldBar';           def_id = 'helios.loot.gold_bar';           name = 'Gold Bar (1 oz)';                      group = 'valuables';  sx = 361;  sy = 613; sw = 79;  sh = 99;  ow = 256; oh = 256; pad = 16; exclude = @(434, 686, 8, 26) },
    @{ stem = 'T_Loot_SilverBar';         def_id = 'helios.loot.silver_bar';         name = 'Silver Bar (1 oz)';                    group = 'valuables';  sx = 434;  sy = 613; sw = 78;  sh = 99;  ow = 256; oh = 256; pad = 16; exclude = @(434, 613, 6, 44) },
    @{ stem = 'T_Loot_GoldRound';         def_id = 'helios.loot.gold_round';         name = 'Gold Round (1 oz)';                    group = 'valuables';  sx = 519;  sy = 630; sw = 75;  sh = 75;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_SilverRound';       def_id = 'helios.loot.silver_round';       name = 'Silver Round (1 oz)';                  group = 'valuables';  sx = 602;  sy = 631; sw = 74;  sh = 75;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Caviar';            def_id = 'helios.loot.caviar';             name = 'Caviar (Luxury Food)';                 group = 'valuables';  sx = 688;  sy = 617; sw = 84;  sh = 92;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_Truffles';          def_id = 'helios.loot.truffles';           name = 'Truffles (Luxury Food)';               group = 'valuables';  sx = 775;  sy = 629; sw = 89;  sh = 74;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_VintageWine';       def_id = 'helios.loot.vintage_wine';       name = 'Vintage Wine (Reserve)';               group = 'valuables';  sx = 877;  sy = 597; sw = 49;  sh = 115; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_AgedWhiskey';       def_id = 'helios.loot.aged_whiskey';       name = 'Aged Whiskey (Single Malt)';           group = 'valuables';  sx = 946;  sy = 601; sw = 70;  sh = 112; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_SmartWatch';        def_id = 'helios.loot.smart_watch';        name = 'Smart Watch (Luxury)';                 group = 'valuables';  sx = 1036; sy = 613; sw = 92;  sh = 98;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_ArtVase';           def_id = 'helios.loot.art_vase';           name = 'Art Vase (Antique)';                   group = 'valuables';  sx = 1137; sy = 603; sw = 73;  sh = 108; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_SignetRing';        def_id = 'helios.loot.signet_ring';        name = 'Signet Ring (Precious)';               group = 'valuables';  sx = 1225; sy = 629; sw = 80;  sh = 78;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_AiDatasystem';      def_id = 'helios.loot.ai_datasystem';      name = 'AI Datasystem (Advanced)';             group = 'valuables';  sx = 1317; sy = 604; sw = 113; sh = 107; ow = 256; oh = 256; pad = 14 },
    @{ stem = 'T_Loot_QuantumModule';     def_id = 'helios.loot.quantum_module';     name = 'Quantum Module (Experimental)';        group = 'valuables';  sx = 1436; sy = 614; sw = 83;  sh = 94;  ow = 256; oh = 256; pad = 16 },

    # --- Equipment: Armor & Protection (4) ---
    @{ stem = 'T_Loot_PlateCarrier';      def_id = 'helios.loot.plate_carrier';      name = 'Plate Carrier (Modular)';              group = 'equipment';  sx = 22;   sy = 828; sw = 124; sh = 122; ow = 256; oh = 256; pad = 14 },
    @{ stem = 'T_Loot_ArmorPlate';        def_id = 'helios.loot.armor_plate';        name = 'Armor Plate (Class IV)';               group = 'equipment';  sx = 151;  sy = 844; sw = 83;  sh = 105; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_TacticalHelmet';    def_id = 'helios.loot.tactical_helmet';    name = 'Tactical Helmet (Ballistic)';          group = 'equipment';  sx = 243;  sy = 836; sw = 93;  sh = 108; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_HeadsetComms';      def_id = 'helios.loot.headset_comms';      name = 'Headset (Comms)';                      group = 'equipment';  sx = 337;  sy = 834; sw = 73;  sh = 112; ow = 256; oh = 256; pad = 16 },

    # --- Equipment: Ammunition (5) ---
    @{ stem = 'T_Loot_Ammo556x45';        def_id = 'helios.loot.ammo_556x45';        name = '5.56x45 Ammunition (30 rd)';           group = 'equipment';  sx = 425;  sy = 844; sw = 49;  sh = 86;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Ammo762x51';        def_id = 'helios.loot.ammo_762x51';        name = '7.62x51 Ammunition (20 rd)';           group = 'equipment';  sx = 485;  sy = 832; sw = 49;  sh = 98;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Ammo9x19';          def_id = 'helios.loot.ammo_9x19';          name = '9x19 Ammunition (30 rd)';              group = 'equipment';  sx = 545;  sy = 856; sw = 45;  sh = 74;  ow = 256; oh = 256; pad = 20 },
    @{ stem = 'T_Loot_Ammo12Gauge';       def_id = 'helios.loot.ammo_12gauge';       name = '12 Gauge Shells (8 rd)';               group = 'equipment';  sx = 600;  sy = 846; sw = 38;  sh = 84;  ow = 256; oh = 256; pad = 18 },
    @{ stem = 'T_Loot_Ammo338LM';         def_id = 'helios.loot.ammo_338lm';         name = '.338 LM Match Box (5 rd)';             group = 'equipment';  sx = 648;  sy = 862; sw = 68;  sh = 68;  ow = 256; oh = 256; pad = 18 },

    # --- Equipment: Weapon Parts & Mods (4) ---
    @{ stem = 'T_Loot_OpticMagnified';    def_id = 'helios.loot.optic_magnified';    name = 'Optic (Magnified)';                    group = 'equipment';  sx = 735;  sy = 851; sw = 95;  sh = 76;  ow = 256; oh = 256; pad = 18; exclude = @(822, 886, 10, 42) },
    @{ stem = 'T_Loot_SuppressorMulti';   def_id = 'helios.loot.suppressor_multi';   name = 'Suppressor (7.62 / Multi)';            group = 'equipment';  sx = 820;  sy = 846; sw = 84;  sh = 83;  ow = 256; oh = 256; pad = 18; exclude = @(820, 846, 14, 36, 892, 884, 14, 46) },
    @{ stem = 'T_Loot_HandguardAR';       def_id = 'helios.loot.handguard_ar';       name = 'Handguard (AR-Style)';                 group = 'equipment';  sx = 895;  sy = 850; sw = 92;  sh = 78;  ow = 256; oh = 256; pad = 18; exclude = @(895, 850, 12, 34) },
    @{ stem = 'T_Loot_StockFolding';      def_id = 'helios.loot.stock_folding';      name = 'Stock (Folding)';                      group = 'equipment';  sx = 984;  sy = 849; sw = 74;  sh = 78;  ow = 256; oh = 256; pad = 18 },

    # --- Equipment: Field & Operator Gear (6) ---
    @{ stem = 'T_Loot_BackpackField';     def_id = 'helios.loot.backpack_field';     name = 'Backpack (Field)';                     group = 'equipment';  sx = 1078; sy = 830; sw = 96;  sh = 115; ow = 256; oh = 256; pad = 14 },
    @{ stem = 'T_Loot_MedkitIFAK';        def_id = 'helios.loot.medkit_ifak';        name = 'Medkit (IFAK)';                        group = 'equipment';  sx = 1179; sy = 852; sw = 72;  sh = 90;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_StimInjector';      def_id = 'helios.loot.stim_injector';      name = 'Stim Injector (Performance)';          group = 'equipment';  sx = 1256; sy = 839; sw = 48;  sh = 104; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_MultiTool';         def_id = 'helios.loot.multi_tool';         name = 'Multi-Tool (Utility)';                 group = 'equipment';  sx = 1306; sy = 839; sw = 65;  sh = 104; ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_GpsTracker';        def_id = 'helios.loot.gps_tracker';        name = 'GPS / Tracker (Navigation)';           group = 'equipment';  sx = 1375; sy = 844; sw = 69;  sh = 99;  ow = 256; oh = 256; pad = 16 },
    @{ stem = 'T_Loot_SignalJammer';      def_id = 'helios.loot.signal_jammer';      name = 'Signal Jammer (Electronic)';           group = 'equipment';  sx = 1453; sy = 826; sw = 61;  sh = 117; ow = 256; oh = 256; pad = 14 }
)

function Invoke-SliceSheet {
    param(
        [string]$SourcePath,
        [string]$OutDir,
        [array]$Specs,
        [string]$GamePrefix,
        [string]$RelPrefix,
        [string]$IdField,
        [double]$BgR,
        [double]$BgG,
        [double]$BgB,
        [int[]]$DividerRows,
        [switch]$EmitVerify,
        [string]$VerifyName
    )

    $SrcBmp = [System.Drawing.Bitmap]::FromFile($SourcePath)
    $ManifestItems = @()
    try {
        if ($SrcBmp.Width -ne 1536 -or $SrcBmp.Height -ne 1024) {
            throw "Unexpected sheet dimensions $($SrcBmp.Width)x$($SrcBmp.Height) for $SourcePath (expected 1536x1024)"
        }

        foreach ($sp in $Specs) {
            $sx = [int]$sp.sx; $sy = [int]$sp.sy; $sw = [int]$sp.sw; $sh = [int]$sp.sh
            $ow = [int]$sp.ow; $oh = [int]$sp.oh; $pad = [int]$sp.pad

            if ($sx -lt 0 -or $sy -lt 0 -or ($sx + $sw) -gt $SrcBmp.Width -or ($sy + $sh) -gt $SrcBmp.Height) {
                throw "Crop rect out of bounds for $($sp.stem): ($sx,$sy,${sw}x${sh})"
            }

            $excludeArr = if ($sp.ContainsKey('exclude')) { [int[]]$sp.exclude } else { $null }
            $DstBmp = [HeliosPropSlicer]::SliceAndMatte(
                $SrcBmp, $sx, $sy, $sw, $sh, $ow, $oh, $pad,
                $BgR, $BgG, $BgB, $DividerRows, $excludeArr
            )
            $outPath = Join-Path $OutDir "$($sp.stem).png"
            try {
                $DstBmp.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)
            } finally {
                $DstBmp.Dispose()
            }

            $entry = [ordered]@{}
            $entry[$IdField]          = if ($sp.ContainsKey('def_id')) { $sp.def_id } else { $sp.id }
            $entry['stem']            = $sp.stem
            $entry['display_name']    = $sp.name
            $entry['group']           = $sp.group
            $entry['texture_asset']   = "$GamePrefix/$($sp.stem).$($sp.stem)"
            $entry['package_path']    = "$GamePrefix/$($sp.stem)"
            $entry['source_file']     = "$RelPrefix/$($sp.stem).png"
            $entry['source_rect']     = [ordered]@{ x = $sx; y = $sy; w = $sw; h = $sh }
            $entry['output_size']     = [ordered]@{ w = $ow; h = $oh }
            $entry['transparent_rgba'] = $true
            $ManifestItems += $entry
        }

        if ($EmitVerify) {
            $cols = if ($Specs.Count -le 24) { 5 } else { 10 }
            $rows = [int][Math]::Ceiling($Specs.Count / [double]$cols)
            $cellW = if ($Specs.Count -le 24) { 260 } else { 150 }
            $cellH = 150
            $SheetBmp = New-Object System.Drawing.Bitmap(($cols * $cellW), ($rows * $cellH), [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
            $SG = [System.Drawing.Graphics]::FromImage($SheetBmp)
            $Font = New-Object System.Drawing.Font('Consolas', 8)
            $Brush = [System.Drawing.Brushes]::White
            $Pen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 58, 122, 138), 1)
            $chkA = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 34, 46, 54))
            $chkB = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 50, 66, 76))
            try {
                $SG.Clear([System.Drawing.Color]::FromArgb(255, 16, 22, 28))
                $SG.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                for ($i = 0; $i -lt $Specs.Count; $i++) {
                    $col = $i % $cols
                    $row = [int][Math]::Floor($i / $cols)
                    $cx = $col * $cellW; $cy = $row * $cellH
                    # Draw checkerboard behind icon so RGBA transparency is immediately verifiable
                    for ($py = 0; $py -lt ($cellH - 18); $py += 10) {
                        for ($px = 0; $px -lt $cellW; $px += 10) {
                            $b = if (((($px / 10) + ($py / 10)) % 2) -eq 0) { $chkA } else { $chkB }
                            $SG.FillRectangle($b, $cx + $px, $cy + $py, [Math]::Min(10, $cellW - $px), [Math]::Min(10, ($cellH - 18) - $py))
                        }
                    }
                    $tile = [System.Drawing.Bitmap]::FromFile((Join-Path $OutDir "$($Specs[$i].stem).png"))
                    try {
                        $scale = [Math]::Min(($cellW - 8) / [double]$tile.Width, ($cellH - 22) / [double]$tile.Height)
                        $tw = [int][Math]::Round($tile.Width * $scale)
                        $th = [int][Math]::Round($tile.Height * $scale)
                        $tx = $cx + [int][Math]::Floor(($cellW - $tw) / 2.0)
                        $ty = $cy + 4 + [int][Math]::Floor(($cellH - 22 - $th) / 2.0)
                        $SG.DrawImage($tile, $tx, $ty, $tw, $th)
                    } finally { $tile.Dispose() }
                    $SG.DrawRectangle($Pen, $cx, $cy, $cellW - 1, $cellH - 1)
                    $label = $Specs[$i].stem -replace '^T_(Container|Loot)_', ''
                    $SG.DrawString($label, $Font, $Brush, ($cx + 4), ($cy + $cellH - 16))
                }
                $verifyPath = Join-Path $OutDir $VerifyName
                $SheetBmp.Save($verifyPath, [System.Drawing.Imaging.ImageFormat]::Png)
                Write-Host "Wrote verify sheet: $verifyPath"
            } finally {
                $chkA.Dispose(); $chkB.Dispose(); $Pen.Dispose(); $Font.Dispose(); $SG.Dispose(); $SheetBmp.Dispose()
            }
        }
    } finally {
        $SrcBmp.Dispose()
    }
    return $ManifestItems
}

$ContainerItems = Invoke-SliceSheet `
    -SourcePath $ContainersSheet `
    -OutDir $ContainersOutDir `
    -Specs $ContainerSpecs `
    -GamePrefix '/Game/UI/Containers' `
    -RelPrefix 'content/game/ui/containers' `
    -IdField 'container_id' `
    -BgR 6.0 -BgG 17.0 -BgB 21.0 `
    -DividerRows $ContainerDividerRows `
    -EmitVerify:$EmitVerifySheet `
    -VerifyName '_verify_containers.png'

$LootableItems = Invoke-SliceSheet `
    -SourcePath $LootablesSheet `
    -OutDir $LootablesOutDir `
    -Specs $LootableSpecs `
    -GamePrefix '/Game/UI/Lootables' `
    -RelPrefix 'content/game/ui/lootables' `
    -IdField 'definition_id' `
    -BgR 7.0 -BgG 16.0 -BgB 19.0 `
    -DividerRows $LootableDividerRows `
    -EmitVerify:$EmitVerifySheet `
    -VerifyName '_verify_lootables.png'

$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)

$ContainersManifest = [ordered]@{
    schema_version  = 1
    catalog_id      = 'proxima.helios_arc.containers_ui_manifest'
    source_sheet    = 'docs/art/containers.png'
    sheet_size      = [ordered]@{ w = 1536; h = 1024 }
    container_count = $ContainerItems.Count
    items           = $ContainerItems
}
$ContainersManifestPath = Join-Path $ContainersOutDir 'containers-manifest.json'
[System.IO.File]::WriteAllText($ContainersManifestPath, ($ContainersManifest | ConvertTo-Json -Depth 6) + "`n", $Utf8NoBom)

$LootablesManifest = [ordered]@{
    schema_version = 1
    catalog_id     = 'proxima.helios_arc.lootables_ui_manifest'
    source_sheet   = 'docs/art/lootables.png'
    sheet_size     = [ordered]@{ w = 1536; h = 1024 }
    lootable_count = $LootableItems.Count
    items          = $LootableItems
}
$LootablesManifestPath = Join-Path $LootablesOutDir 'lootables-manifest.json'
[System.IO.File]::WriteAllText($LootablesManifestPath, ($LootablesManifest | ConvertTo-Json -Depth 6) + "`n", $Utf8NoBom)

Write-Host "Sliced $($ContainerItems.Count) container icons -> $ContainersOutDir"
Write-Host "Sliced $($LootableItems.Count) lootable icons  -> $LootablesOutDir"
Write-Host "Wrote manifests: $ContainersManifestPath, $LootablesManifestPath"
