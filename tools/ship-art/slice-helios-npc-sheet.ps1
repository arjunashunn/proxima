<#
.SYNOPSIS
    Slices the canonical 1152x768 Helios Arc NPC Asset Sheet into 6 rounded-corner
    transparent Faction Overview Cards and 20 crisp transparent RGBA Character &
    Drone Portraits under content/game/ui/npcs/, and writes npc-manifest.json.
.DESCRIPTION
    Reads docs/art/helios_arc_npc_asset_sheet.png (fallback:
    content/ship-art/reference/helios_arc_npc_sheet.png) and extracts:
      - 6 Faction Overview Cards (full rounded teal card border with transparent outer corners)
      - 17 Character Portraits (256x512 transparent RGBA cutouts)
      - 3 Quadruped Drone Portraits (512x512 transparent RGBA cutouts)
    Uses pixel-verified non-clipping crop rectangles, per-row gradient-aware
    perimeter BFS flood-fill background matting with enclosed-hole clearing,
    smooth anti-aliased edge feathering + background decontamination, and
    HighQualityBicubic scaling.
#>
[CmdletBinding()]
param(
    [string]$SourceSheet = "",
    [string]$OutputDir = "",
    [switch]$EmitVerifySheet
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$SourceSheetRel = "docs/art/helios_arc_npc_asset_sheet.png"
if (-not $SourceSheet) {
    $primary  = Join-Path $RepoRoot "docs\art\helios_arc_npc_asset_sheet.png"
    $fallback = Join-Path $RepoRoot "content\ship-art\reference\helios_arc_npc_sheet.png"
    if (Test-Path -LiteralPath $primary) {
        $SourceSheet = $primary
        $SourceSheetRel = "docs/art/helios_arc_npc_asset_sheet.png"
    } elseif (Test-Path -LiteralPath $fallback) {
        $SourceSheet = $fallback
        $SourceSheetRel = "content/ship-art/reference/helios_arc_npc_sheet.png"
    } else {
        throw "Source NPC sheet not found at $primary or $fallback"
    }
}
if (-not $OutputDir) {
    $OutputDir = Join-Path $RepoRoot "content\game\ui\npcs"
}

if (-not (Test-Path -LiteralPath $SourceSheet)) {
    throw "Source NPC sheet not found: $SourceSheet"
}

New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null

Add-Type -AssemblyName System.Drawing

if (-not ('HeliosNpcSlicer' -as [type])) {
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

public static class HeliosNpcSlicer
{
    private static double Dist3(double r, double g, double b, double tr, double tg, double tb)
    {
        double dr = r - tr, dg = g - tg, db = b - tb;
        return Math.Sqrt(dr * dr + dg * dg + db * db);
    }

    // Slice a Faction Overview Card: preserve full glowing rounded border & dark slate interior,
    // and apply a crisp anti-aliased rounded-rectangle exterior alpha mask so outer corners are transparent RGBA.
    public static Bitmap SliceFactionCard(Bitmap src, int sx, int sy, int sw, int sh)
    {
        Bitmap bmp = new Bitmap(sw, sh, PixelFormat.Format32bppArgb);
        using (Graphics g = Graphics.FromImage(bmp))
        {
            g.Clear(Color.FromArgb(0, 0, 0, 0));
            g.SmoothingMode = SmoothingMode.HighQuality;
            g.InterpolationMode = InterpolationMode.HighQualityBicubic;
            g.PixelOffsetMode = PixelOffsetMode.HighQuality;
            g.CompositingQuality = CompositingQuality.HighQuality;

            float inset = 2.0f;
            float rx = inset, ry = inset;
            float rw = sw - inset * 2.0f, rh = sh - inset * 2.0f;
            float rad = 11.0f;
            float d = rad * 2.0f;

            using (GraphicsPath path = new GraphicsPath())
            {
                path.AddArc(rx, ry, d, d, 180, 90);
                path.AddArc(rx + rw - d, ry, d, d, 270, 90);
                path.AddArc(rx + rw - d, ry + rh - d, d, d, 0, 90);
                path.AddArc(rx, ry + rh - d, d, d, 90, 90);
                path.CloseFigure();

                g.SetClip(path, CombineMode.Replace);
                g.DrawImage(src, new Rectangle(0, 0, sw, sh), new Rectangle(sx, sy, sw, sh), GraphicsUnit.Pixel);
                g.ResetClip();

                // Crisp anti-aliased subtle outer rim sheen to seal the rounded card bevel cleanly
                using (Pen rimPen = new Pen(Color.FromArgb(145, 92, 166, 178), 1.25f))
                {
                    g.DrawPath(rimPen, path);
                }
            }
        }
        return bmp;
    }

    // Slice & matte an individual Character or Quadruped Drone portrait to crisp transparent RGBA
    public static Bitmap SlicePortrait(
        Bitmap src,
        int sx, int sy, int sw, int sh,
        int ow, int oh, int pad,
        int[] excludeRectsFlat)
    {
        Bitmap cropBmp = new Bitmap(sw, sh, PixelFormat.Format32bppArgb);
        using (Graphics g = Graphics.FromImage(cropBmp))
        {
            g.CompositingMode = CompositingMode.SourceCopy;
            g.DrawImage(src, new Rectangle(0, 0, sw, sh), new Rectangle(sx, sy, sw, sh), GraphicsUnit.Pixel);
        }

        BitmapData bd = cropBmp.LockBits(new Rectangle(0, 0, sw, sh), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
        byte[] buf = new byte[Math.Abs(bd.Stride) * sh];
        int stride = bd.Stride;
        Marshal.Copy(bd.Scan0, buf, 0, buf.Length);

        // Estimate smooth vertical background gradient inside the faction card from left/right edge cool-teal pixels
        double[] rowBgR = new double[sh];
        double[] rowBgG = new double[sh];
        double[] rowBgB = new double[sh];
        double defR = 15.0, defG = 26.0, defB = 30.0;
        for (int y = 0; y < sh; y++)
        {
            double sr = 0, sg = 0, sb = 0;
            int cnt = 0;
            int[] xs = { 0, 1, 2, sw - 3, sw - 2, sw - 1 };
            foreach (int x in xs)
            {
                if (x < 0 || x >= sw) continue;
                int pi = y * stride + x * 4;
                byte r = buf[pi + 2], g = buf[pi + 1], b = buf[pi + 0];
                if (r <= 28 && g <= 40 && b <= 46 && (b - r) >= 6 && (g - r) >= 4)
                {
                    sr += r; sg += g; sb += b; cnt++;
                }
            }
            if (cnt > 0) { rowBgR[y] = sr / cnt; rowBgG[y] = sg / cnt; rowBgB[y] = sb / cnt; }
            else { rowBgR[y] = defR; rowBgG[y] = defG; rowBgB[y] = defB; }
        }
        // Smooth row profile with 7-row moving average
        double[] smR = new double[sh], smG = new double[sh], smB = new double[sh];
        for (int y = 0; y < sh; y++)
        {
            double ar = 0, ag = 0, ab = 0; int c = 0;
            for (int dy = -3; dy <= 3; dy++)
            {
                int yy = Math.Max(0, Math.Min(sh - 1, y + dy));
                ar += rowBgR[yy]; ag += rowBgG[yy]; ab += rowBgB[yy]; c++;
            }
            smR[y] = ar / c; smG[y] = ag / c; smB[y] = ab / c;
        }

        // Apply explicit exclusions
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
                    {
                        int idx = y * stride + x * 4;
                        buf[idx + 0] = (byte)Math.Round(smB[y]);
                        buf[idx + 1] = (byte)Math.Round(smG[y]);
                        buf[idx + 2] = (byte)Math.Round(smR[y]);
                        buf[idx + 3] = 255;
                    }
            }
        }

        Func<byte, byte, byte, int, double, bool> isBgLike = (r, g, b, y, maxDist) =>
        {
            double bgR = smR[y], bgG = smG[y], bgB = smB[y];
            double d = Dist3(r, g, b, bgR, bgG, bgB);
            if (d > maxDist) return false;
            // Preserve warm skin tones, amber/gold accents, brown boots, red rebel markings
            if (r > b + 3 && r > 14) return false;
            // Preserve neutral dark armor, black boots, black rifles (card bg has distinct cool teal B-R >= 6)
            int br = b - r;
            int gr = g - r;
            if (d > 6.5 && (br < 5 || gr < 3)) return false;
            if (b <= 15 && g <= 14 && d > 5.0) return false;
            return true;
        };

        int totalPx = sw * sh;
        bool[] isBg = new bool[totalPx];
        int[] bfs = new int[totalPx];
        int qHead = 0, qTail = 0;
        const double FloodThr = 16.5;

        Action<int, int> trySeed = (x, y) =>
        {
            int pos = y * sw + x;
            if (isBg[pos]) return;
            int pi = y * stride + x * 4;
            if (isBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], y, FloodThr + 4.0))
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
            int cx = cur % sw, cy = cur / sw;
            for (int k = 0; k < 4; k++)
            {
                int nx = cx + dx4[k], ny = cy + dy4[k];
                if (nx < 0 || nx >= sw || ny < 0 || ny >= sh) continue;
                int npos = ny * sw + nx;
                if (isBg[npos]) continue;
                int pi = ny * stride + nx * 4;
                if (isBgLike(buf[pi + 2], buf[pi + 1], buf[pi + 0], ny, FloodThr))
                {
                    isBg[npos] = true;
                    bfs[qTail++] = npos;
                }
            }
        }

        // Enclosed background holes (between character legs/arms, under quadruped drone chassis)
        bool[] visitedHole = new bool[totalPx];
        for (int y = 1; y < sh - 1; y++)
        {
            for (int x = 1; x < sw - 1; x++)
            {
                int start = y * sw + x;
                if (isBg[start] || visitedHole[start]) continue;
                int spi = y * stride + x * 4;
                byte sr = buf[spi + 2], sg = buf[spi + 1], sb = buf[spi + 0];
                if (!(Dist3(sr, sg, sb, smR[y], smG[y], smB[y]) <= 11.5 && (sb - sr) >= 6 && (sg - sr) >= 4 && sr <= 22)) continue;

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
                        if (Dist3(pr, pg, pb, smR[ny], smG[ny], smB[ny]) <= 14.5 && (pb - pr) >= 4 && pr <= 25)
                        {
                            visitedHole[npos] = true;
                            bfs[hTail++] = npos;
                        }
                    }
                }
                if (hTail >= 14)
                {
                    for (int i = 0; i < hTail; i++) isBg[bfs[i]] = true;
                }
            }
        }

        // Prune isolated tiny noise specks (< 10 px)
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
                if (cTail < 10)
                {
                    for (int i = 0; i < cTail; i++) isBg[bfs[i]] = true;
                }
            }
        }

        // 1px smooth anti-aliased edge feathering + background decontamination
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
                bool adjBg = false;
                for (int dy = -1; dy <= 1 && !adjBg; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        int nx = x + dx, ny = y + dy;
                        if (nx < 0 || nx >= sw || ny < 0 || ny >= sh || isBg[ny * sw + nx]) { adjBg = true; break; }
                    }
                if (adjBg)
                {
                    byte r = buf[pi + 2], g = buf[pi + 1], b = buf[pi + 0];
                    double d = Dist3(r, g, b, smR[y], smG[y], smB[y]);
                    if (d < 40.0)
                    {
                        double a = Math.Max(0.0, Math.Min(1.0, (d - 13.0) / 27.0));
                        a = a * a * (3.0 - 2.0 * a);
                        if (a < 0.06)
                        {
                            buf[pi + 0] = 0; buf[pi + 1] = 0; buf[pi + 2] = 0; buf[pi + 3] = 0;
                        }
                        else
                        {
                            double nr = (r - (1.0 - a) * smR[y]) / a;
                            double ng = (g - (1.0 - a) * smG[y]) / a;
                            double nb = (b - (1.0 - a) * smB[y]) / a;
                            buf[pi + 2] = (byte)Math.Max(0, Math.Min(255, Math.Round(nr)));
                            buf[pi + 1] = (byte)Math.Max(0, Math.Min(255, Math.Round(ng)));
                            buf[pi + 0] = (byte)Math.Max(0, Math.Min(255, Math.Round(nb)));
                            buf[pi + 3] = (byte)Math.Max(0, Math.Min(255, Math.Round(a * 255.0)));
                        }
                    }
                    else buf[pi + 3] = 255;
                }
                else buf[pi + 3] = 255;
            }
        }

        // Tight non-transparent bounding box
        int minX = sw, minY = sh, maxX = -1, maxY = -1;
        for (int y = 0; y < sh; y++)
            for (int x = 0; x < sw; x++)
                if (buf[y * stride + x * 4 + 3] > 8)
                {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }

        Marshal.Copy(buf, 0, bd.Scan0, buf.Length);
        cropBmp.UnlockBits(bd);

        if (maxX < minX || maxY < minY) { minX = 0; minY = 0; maxX = sw - 1; maxY = sh - 1; }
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

$sourceImage = [System.Drawing.Bitmap]::FromFile($SourceSheet)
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
        # 6 Faction Overview Cards (full rounded teal frame + transparent outer corners)
        @{ stem = "T_NPC_Faction_Security";   kind = "faction_card";       faction = "security";         x = 4;   y = 54;  w = 575; h = 240 },
        @{ stem = "T_NPC_Faction_Civilians";  kind = "faction_card";       faction = "civilians";        x = 581; y = 54;  w = 568; h = 240 },
        @{ stem = "T_NPC_Faction_Scavengers"; kind = "faction_card";       faction = "scavengers";       x = 4;   y = 296; w = 575; h = 225 },
        @{ stem = "T_NPC_Faction_Rebels";     kind = "faction_card";       faction = "rebels";           x = 581; y = 296; w = 568; h = 225 },
        @{ stem = "T_NPC_Faction_Drones";     kind = "faction_card";       faction = "quadruped_drones"; x = 4;   y = 524; w = 575; h = 232 },
        @{ stem = "T_NPC_Faction_Elite";      kind = "faction_card";       faction = "elite_units";      x = 581; y = 524; w = 568; h = 232 },

        # Security Portraits (4) — 256x512 RGBA transparent
        @{ stem = "T_NPC_Security_Patrol";    kind = "character_portrait"; faction = "security";         x = 18;  y = 89;  w = 89;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Security_Operator";  kind = "character_portrait"; faction = "security";         x = 106; y = 89;  w = 74;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Security_Riot";      kind = "character_portrait"; faction = "security";         x = 178; y = 89;  w = 91;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Security_Admin";     kind = "character_portrait"; faction = "security";         x = 413; y = 89;  w = 74;  h = 173; ow = 256; oh = 512; pad = 12 },

        # Civilian Portraits (4) — 256x512 RGBA transparent
        @{ stem = "T_NPC_Civilian_Researcher";  kind = "character_portrait"; faction = "civilians";      x = 600; y = 89;  w = 72;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Civilian_Maintenance"; kind = "character_portrait"; faction = "civilians";      x = 673; y = 89;  w = 80;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Civilian_Resident";    kind = "character_portrait"; faction = "civilians";      x = 753; y = 89;  w = 72;  h = 173; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Civilian_Medical";     kind = "character_portrait"; faction = "civilians";      x = 908; y = 89;  w = 70;  h = 173; ow = 256; oh = 512; pad = 12 },

        # Scavenger Portraits (3) — 256x512 RGBA transparent
        @{ stem = "T_NPC_Scavenger_Raider";   kind = "character_portrait"; faction = "scavengers";       x = 17;  y = 330; w = 86;  h = 161; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Scavenger_Bruiser";  kind = "character_portrait"; faction = "scavengers";       x = 183; y = 330; w = 92;  h = 161; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Scavenger_Trader";   kind = "character_portrait"; faction = "scavengers";       x = 414; y = 330; w = 74;  h = 161; ow = 256; oh = 512; pad = 12 },

        # Rebel Portraits (3) — 256x512 RGBA transparent
        @{ stem = "T_NPC_Rebel_Rifleman";     kind = "character_portrait"; faction = "rebels";           x = 592; y = 330; w = 79;  h = 161; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Rebel_Marksman";     kind = "character_portrait"; faction = "rebels";           x = 670; y = 330; w = 85;  h = 161; ow = 256; oh = 512; pad = 12; exclude = @(748, 330, 8, 66, 751, 410, 5, 81) },
        @{ stem = "T_NPC_Rebel_Operative";    kind = "character_portrait"; faction = "rebels";           x = 835; y = 330; w = 76;  h = 161; ow = 256; oh = 512; pad = 12 },

        # Quadruped Drone Portraits (3) — 512x512 RGBA transparent
        @{ stem = "T_NPC_Drone_QD1_Watcher";  kind = "drone_portrait";     faction = "quadruped_drones"; x = 14;  y = 559; w = 173; h = 163; ow = 512; oh = 512; pad = 18 },
        @{ stem = "T_NPC_Drone_QD2_Warden";   kind = "drone_portrait";     faction = "quadruped_drones"; x = 186; y = 559; w = 165; h = 163; ow = 512; oh = 512; pad = 18 },
        @{ stem = "T_NPC_Drone_QD3_Carrier";  kind = "drone_portrait";     faction = "quadruped_drones"; x = 351; y = 559; w = 146; h = 163; ow = 512; oh = 512; pad = 18 },

        # Elite Boss Portraits (3) — 256x512 RGBA transparent
        @{ stem = "T_NPC_Elite_Vanguard";     kind = "character_portrait"; faction = "elite_units";      x = 773; y = 559; w = 107; h = 163; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Elite_Infiltrator";  kind = "character_portrait"; faction = "elite_units";      x = 881; y = 559; w = 80;  h = 163; ow = 256; oh = 512; pad = 12 },
        @{ stem = "T_NPC_Elite_Commander";    kind = "character_portrait"; faction = "elite_units";      x = 965; y = 559; w = 95;  h = 163; ow = 256; oh = 512; pad = 12 }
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
        if ($s.kind -eq "faction_card") {
            $destBmp = [HeliosNpcSlicer]::SliceFactionCard($sourceImage, $rx, $ry, $rw, $rh)
            $outW = $rw; $outH = $rh
        } else {
            $outW = [int]$s.ow; $outH = [int]$s.oh; $pad = [int]$s.pad
            $excl = $null
            if ($s.ContainsKey("exclude")) {
                $scaledExcl = New-Object int[] $s.exclude.Count
                for ($i = 0; $i -lt $s.exclude.Count; $i += 4) {
                    $scaledExcl[$i]     = [int][Math]::Round($s.exclude[$i]     * $scaleX)
                    $scaledExcl[$i + 1] = [int][Math]::Round($s.exclude[$i + 1] * $scaleY)
                    $scaledExcl[$i + 2] = [int][Math]::Round($s.exclude[$i + 2] * $scaleX)
                    $scaledExcl[$i + 3] = [int][Math]::Round($s.exclude[$i + 3] * $scaleY)
                }
                $excl = $scaledExcl
            }
            $destBmp = [HeliosNpcSlicer]::SlicePortrait($sourceImage, $rx, $ry, $rw, $rh, $outW, $outH, $pad, $excl)
        }
        try {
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
            width              = $outW
            height             = $outH
            transparent_rgba   = $true
            crop_rect          = [ordered]@{ x = $rx; y = $ry; w = $rw; h = $rh }
            unreal_package     = $uePackage
            unreal_object_path = $ueObjectPath
        })
    }

    $manifest = [ordered]@{
        schema_version = 1
        catalog_id     = "helios_arc.ui.npcs"
        source_sheet   = $SourceSheetRel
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
