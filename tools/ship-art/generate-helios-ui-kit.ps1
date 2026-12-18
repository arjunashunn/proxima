<#
.SYNOPSIS
    Generates 16 crisp AAA hard-sci-fi Helios Arc UI Kit RGBA PNG textures under
    content/game/ui/helios-arc/kit/ and writes kit-manifest.json.
.DESCRIPTION
    Aligned with docs/art/helios_arc_raid_selection_ui_guide.png and
    docs/art/helios_arc_npc_asset_sheet.png, renders 2x-supersampled System.Drawing
    vector-grade RGBA transparent PNGs:
      - 6 Faction Emblem Badges (256x256):
          T_UI_Emblem_Security, T_UI_Emblem_Civilians, T_UI_Emblem_Scavengers,
          T_UI_Emblem_Rebels, T_UI_Emblem_Drones, T_UI_Emblem_Elites
      - 3 Operator Stance Icons (128x128):
          T_UI_Icon_Stance_Stand, T_UI_Icon_Stance_Crouch, T_UI_Icon_Stance_Prone
      - 4 Tactical HUD Icons (128x128):
          T_UI_Icon_Extract, T_UI_Icon_Medical, T_UI_Icon_Ammo, T_UI_Icon_Warning
      - 3 Glassmorphic UI Frames (512x512 & 512x128):
          T_UI_Frame_GlassPanel, T_UI_Frame_ButtonPrimary, T_UI_Frame_ButtonSecondary
#>
[CmdletBinding()]
param(
    [string]$OutputDir = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $OutputDir) {
    $OutputDir = Join-Path $RepoRoot 'content\game\ui\helios-arc\kit'
}
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

if (-not ('HeliosUiKitGenerator' -as [type])) {
    $refAssemblies = @(
        [System.Drawing.Bitmap].Assembly.Location
        [System.Drawing.Rectangle].Assembly.Location
    ) + ([AppDomain]::CurrentDomain.GetAssemblies() | Where-Object {
        -not $_.IsDynamic -and $_.Location -and ($_.GetName().Name -like 'System.Drawing*' -or $_.GetName().Name -like 'System.Private.Windows*')
    } | ForEach-Object { $_.Location }) | Select-Object -Unique

    Add-Type -ReferencedAssemblies $refAssemblies -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;

public static class HeliosUiKitGenerator
{
    private static Graphics PrepGraphics(Bitmap bmp)
    {
        Graphics g = Graphics.FromImage(bmp);
        g.Clear(Color.FromArgb(0, 0, 0, 0));
        g.SmoothingMode = SmoothingMode.HighQuality;
        g.InterpolationMode = InterpolationMode.HighQualityBicubic;
        g.PixelOffsetMode = PixelOffsetMode.HighQuality;
        g.CompositingQuality = CompositingQuality.HighQuality;
        return g;
    }

    private static Bitmap Downsample2x(Bitmap hi, int targetW, int targetH)
    {
        Bitmap dst = new Bitmap(targetW, targetH, PixelFormat.Format32bppArgb);
        using (Graphics g = PrepGraphics(dst))
        {
            using (ImageAttributes ia = new ImageAttributes())
            {
                ia.SetWrapMode(WrapMode.TileFlipXY);
                g.DrawImage(hi, new Rectangle(0, 0, targetW, targetH), 0, 0, hi.Width, hi.Height, GraphicsUnit.Pixel, ia);
            }
        }
        hi.Dispose();
        return dst;
    }

    private static void SaveSupersampled(int w, int h, string path, Action<Graphics, float, float> draw)
    {
        int sw = w * 2, sh = h * 2;
        Bitmap hi = new Bitmap(sw, sh, PixelFormat.Format32bppArgb);
        using (Graphics g = PrepGraphics(hi))
        {
            draw(g, sw, sh);
        }
        using (Bitmap finalBmp = Downsample2x(hi, w, h))
        {
            finalBmp.Save(path, ImageFormat.Png);
        }
    }

    private static GraphicsPath ChamferedRect(float x, float y, float w, float h, float c)
    {
        GraphicsPath p = new GraphicsPath();
        p.AddPolygon(new[] {
            new PointF(x + c, y),
            new PointF(x + w - c, y),
            new PointF(x + w, y + c),
            new PointF(x + w, y + h - c),
            new PointF(x + w - c, y + h),
            new PointF(x + c, y + h),
            new PointF(x, y + h - c),
            new PointF(x, y + c)
        });
        return p;
    }

    private static GraphicsPath RegularPolygon(float cx, float cy, float r, int sides, float rotDeg)
    {
        PointF[] pts = new PointF[sides];
        double baseRad = rotDeg * Math.PI / 180.0;
        for (int i = 0; i < sides; i++)
        {
            double a = baseRad + i * (2.0 * Math.PI / sides);
            pts[i] = new PointF(cx + (float)(Math.Cos(a) * r), cy + (float)(Math.Sin(a) * r));
        }
        GraphicsPath p = new GraphicsPath();
        p.AddPolygon(pts);
        return p;
    }

    private static GraphicsPath ShieldPath(float cx, float cy, float rx, float ry)
    {
        GraphicsPath p = new GraphicsPath();
        p.AddPolygon(new[] {
            new PointF(cx, cy - ry),
            new PointF(cx + rx * 0.88f, cy - ry * 0.72f),
            new PointF(cx + rx * 0.82f, cy + ry * 0.14f),
            new PointF(cx + rx * 0.44f, cy + ry * 0.68f),
            new PointF(cx, cy + ry),
            new PointF(cx - rx * 0.44f, cy + ry * 0.68f),
            new PointF(cx - rx * 0.82f, cy + ry * 0.14f),
            new PointF(cx - rx * 0.88f, cy - ry * 0.72f)
        });
        return p;
    }

    private static void DrawGlowStroke(Graphics g, GraphicsPath path, Color glowColor, float baseWidth)
    {
        for (int i = 4; i >= 1; i--)
        {
            int alpha = Math.Min(255, (int)(glowColor.A * (0.14f + 0.10f * (5 - i))));
            using (Pen pen = new Pen(Color.FromArgb(alpha, glowColor), baseWidth + i * 5.0f))
            {
                pen.LineJoin = LineJoin.Round;
                pen.StartCap = LineCap.Round;
                pen.EndCap = LineCap.Round;
                g.DrawPath(pen, path);
            }
        }
        using (Pen core = new Pen(glowColor, baseWidth))
        {
            core.LineJoin = LineJoin.Miter;
            g.DrawPath(core, path);
        }
    }

    private static void FillBadgeBacking(Graphics g, GraphicsPath outer, GraphicsPath inner, Color bgTop, Color bgBot, Color rimColor, Color accentGlow)
    {
        // Soft radial exterior glow behind badge
        RectangleF b = outer.GetBounds();
        using (GraphicsPath glowEllipse = new GraphicsPath())
        {
            glowEllipse.AddEllipse(b.X - 24, b.Y - 24, b.Width + 48, b.Height + 48);
            using (PathGradientBrush pgb = new PathGradientBrush(glowEllipse))
            {
                pgb.CenterColor = Color.FromArgb(85, accentGlow);
                pgb.SurroundColors = new[] { Color.FromArgb(0, accentGlow) };
                g.FillPath(pgb, glowEllipse);
            }
        }

        // Dark metallic chamfered body
        using (LinearGradientBrush bodyBr = new LinearGradientBrush(b, bgTop, bgBot, LinearGradientMode.Vertical))
        {
            g.FillPath(bodyBr, outer);
        }

        // Inner recessed plate
        RectangleF ib = inner.GetBounds();
        using (LinearGradientBrush innerBr = new LinearGradientBrush(ib, Color.FromArgb(245, 10, 22, 30), Color.FromArgb(245, 5, 12, 18), LinearGradientMode.Vertical))
        {
            g.FillPath(innerBr, inner);
        }

        // Subtle diagonal glass specular sheen clipped inside inner plate
        GraphicsState st = g.Save();
        g.SetClip(inner);
        using (LinearGradientBrush sheen = new LinearGradientBrush(
            new PointF(ib.Left, ib.Top), new PointF(ib.Left, ib.Top + ib.Height * 0.55f),
            Color.FromArgb(42, 210, 245, 255), Color.FromArgb(0, 210, 245, 255)))
        {
            g.FillRectangle(sheen, ib.Left, ib.Top, ib.Width, ib.Height * 0.55f);
        }
        g.Restore(st);

        // Bevel strokes
        DrawGlowStroke(g, outer, rimColor, 4.0f);
        using (Pen inPen = new Pen(Color.FromArgb(140, rimColor), 2.0f))
        {
            inPen.LineJoin = LineJoin.Miter;
            g.DrawPath(inPen, inner);
        }
    }

    // =========================================================================
    // 1. SIX FACTION EMBLEM BADGES (256x256 RGBA Transparent)
    // =========================================================================
    public static void GenerateEmblemSecurity(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = ShieldPath(cx, cy, 198, 212))
            using (GraphicsPath inner = ShieldPath(cx, cy, 168, 180))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 28, 44, 56), Color.FromArgb(250, 12, 20, 28),
                    Color.FromArgb(255, 86, 202, 220), Color.FromArgb(255, 58, 180, 205));

                // Top amber security crest bar
                using (GraphicsPath bar = ChamferedRect(cx - 88, cy - 110, 176, 26, 8))
                using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, cy - 110), new PointF(0, cy - 84),
                    Color.FromArgb(255, 248, 184, 72), Color.FromArgb(255, 212, 122, 24)))
                {
                    g.FillPath(br, bar);
                }

                // Dual tactical chevrons (Security Authority)
                for (int k = 0; k < 2; k++)
                {
                    float yOff = cy - 42 + k * 64;
                    using (GraphicsPath chev = new GraphicsPath())
                    {
                        chev.AddPolygon(new[] {
                            new PointF(cx, yOff - 28),
                            new PointF(cx + 96, yOff + 18),
                            new PointF(cx + 96, yOff + 52),
                            new PointF(cx, yOff + 8),
                            new PointF(cx - 96, yOff + 52),
                            new PointF(cx - 96, yOff + 18)
                        });
                        Color c1 = k == 0 ? Color.FromArgb(255, 224, 244, 250) : Color.FromArgb(255, 245, 174, 58);
                        Color c2 = k == 0 ? Color.FromArgb(255, 134, 188, 202) : Color.FromArgb(255, 198, 108, 20);
                        using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, yOff - 30), new PointF(0, yOff + 54), c1, c2))
                            g.FillPath(br, chev);
                    }
                }

                // Lower lock/shield diamond pip
                using (GraphicsPath pip = RegularPolygon(cx, cy + 112, 22, 4, 0))
                using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 86, 224, 238)))
                    g.FillPath(br, pip);
            }
        });
    }

    public static void GenerateEmblemCivilians(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = RegularPolygon(cx, cy, 208, 8, 22.5f))
            using (GraphicsPath inner = RegularPolygon(cx, cy, 176, 8, 22.5f))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 22, 46, 56), Color.FromArgb(250, 10, 24, 32),
                    Color.FromArgb(255, 104, 226, 232), Color.FromArgb(255, 64, 208, 220));

                // Habitat orbital ring
                using (Pen ringPen = new Pen(Color.FromArgb(215, 92, 214, 224), 10.0f))
                    g.DrawEllipse(ringPen, cx - 118, cy - 118, 236, 236);
                using (Pen innerRing = new Pen(Color.FromArgb(110, 210, 245, 250), 3.0f))
                    g.DrawEllipse(innerRing, cx - 96, cy - 96, 192, 192);

                // Three crew silhouettes (central lead + two flanking crew, matching NPC sheet Civilians emblem)
                Action<float, float, float, Color> drawPerson = (px, py, sc, col) =>
                {
                    using (SolidBrush br = new SolidBrush(col))
                    {
                        g.FillEllipse(br, px - 22 * sc, py - 68 * sc, 44 * sc, 44 * sc);
                        using (GraphicsPath torso = new GraphicsPath())
                        {
                            torso.AddPolygon(new[] {
                                new PointF(px - 40 * sc, py + 48 * sc),
                                new PointF(px - 36 * sc, py - 4 * sc),
                                new PointF(px - 20 * sc, py - 18 * sc),
                                new PointF(px + 20 * sc, py - 18 * sc),
                                new PointF(px + 36 * sc, py - 4 * sc),
                                new PointF(px + 40 * sc, py + 48 * sc)
                            });
                            g.FillPath(br, torso);
                        }
                    }
                };

                drawPerson(cx - 58, cy + 16, 0.78f, Color.FromArgb(230, 134, 214, 224));
                drawPerson(cx + 58, cy + 16, 0.78f, Color.FromArgb(230, 134, 214, 224));
                drawPerson(cx, cy + 10, 1.02f, Color.FromArgb(255, 238, 248, 252));
            }
        });
    }

    public static void GenerateEmblemScavengers(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = RegularPolygon(cx, cy, 206, 6, 30f))
            using (GraphicsPath inner = RegularPolygon(cx, cy, 174, 6, 30f))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 44, 34, 22), Color.FromArgb(250, 18, 15, 12),
                    Color.FromArgb(255, 232, 168, 56), Color.FromArgb(255, 216, 136, 34));

                // Salvage gear ring (8 teeth)
                using (SolidBrush gearBr = new SolidBrush(Color.FromArgb(235, 228, 162, 54)))
                {
                    for (int i = 0; i < 8; i++)
                    {
                        double a = i * Math.PI / 4.0;
                        GraphicsState st = g.Save();
                        g.TranslateTransform(cx, cy);
                        g.RotateTransform((float)(a * 180.0 / Math.PI));
                        g.FillRectangle(gearBr, -16, -124, 32, 34);
                        g.Restore(st);
                    }
                    g.FillEllipse(gearBr, cx - 102, cy - 102, 204, 204);
                }
                using (SolidBrush hole = new SolidBrush(Color.FromArgb(255, 14, 16, 18)))
                    g.FillEllipse(hole, cx - 72, cy - 72, 144, 144);

                // Crossed salvage prybar / wrench emblem inside
                for (int s = -1; s <= 1; s += 2)
                {
                    GraphicsState st = g.Save();
                    g.TranslateTransform(cx, cy);
                    g.RotateTransform(s * 42f);
                    using (LinearGradientBrush barBr = new LinearGradientBrush(new PointF(0, -100), new PointF(0, 100),
                        Color.FromArgb(255, 248, 220, 142), Color.FromArgb(255, 186, 114, 28)))
                    {
                        g.FillRectangle(barBr, -14, -92, 28, 184);
                        // Wrench jaw ends
                        g.FillEllipse(barBr, -26, -106, 52, 42);
                        g.FillEllipse(barBr, -22, 68, 44, 38);
                    }
                    using (SolidBrush cut = new SolidBrush(Color.FromArgb(255, 14, 16, 18)))
                        g.FillRectangle(cut, -10, -110, 20, 28);
                    g.Restore(st);
                }

                // Center rivet
                using (SolidBrush centerBr = new SolidBrush(Color.FromArgb(255, 250, 212, 102)))
                    g.FillEllipse(centerBr, cx - 22, cy - 22, 44, 44);
                using (SolidBrush innerDot = new SolidBrush(Color.FromArgb(255, 20, 18, 16)))
                    g.FillEllipse(innerDot, cx - 10, cy - 10, 20, 20);
            }
        });
    }

    public static void GenerateEmblemRebels(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = RegularPolygon(cx, cy, 206, 6, 0f))
            using (GraphicsPath inner = RegularPolygon(cx, cy, 174, 6, 0f))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 48, 18, 22), Color.FromArgb(250, 18, 10, 12),
                    Color.FromArgb(255, 238, 68, 68), Color.FromArgb(255, 216, 40, 44));

                // Fractured circle (broken colony hierarchy)
                using (Pen arcPen = new Pen(Color.FromArgb(235, 232, 68, 68), 14.0f))
                {
                    g.DrawArc(arcPen, cx - 116, cy - 116, 232, 232, 25, 145);
                    g.DrawArc(arcPen, cx - 116, cy - 116, 232, 232, 205, 145);
                }

                // Bold insurgent inverted-V / rising rebellion spearhead
                using (GraphicsPath spear = new GraphicsPath())
                {
                    spear.AddPolygon(new[] {
                        new PointF(cx, cy - 116),
                        new PointF(cx + 88, cy + 72),
                        new PointF(cx + 42, cy + 72),
                        new PointF(cx, cy - 22),
                        new PointF(cx - 42, cy + 72),
                        new PointF(cx - 88, cy + 72)
                    });
                    using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, cy - 116), new PointF(0, cy + 74),
                        Color.FromArgb(255, 255, 122, 102), Color.FromArgb(255, 206, 36, 42)))
                        g.FillPath(br, spear);
                }

                // Diagonal slash strike across lower center
                using (GraphicsPath slash = new GraphicsPath())
                {
                    slash.AddPolygon(new[] {
                        new PointF(cx - 98, cy + 44),
                        new PointF(cx + 98, cy - 16),
                        new PointF(cx + 98, cy + 8),
                        new PointF(cx - 98, cy + 68)
                    });
                    using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 248, 240, 240)))
                        g.FillPath(br, slash);
                }
            }
        });
    }

    public static void GenerateEmblemDrones(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = RegularPolygon(cx, cy, 206, 8, 22.5f))
            using (GraphicsPath inner = RegularPolygon(cx, cy, 174, 8, 22.5f))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 20, 40, 50), Color.FromArgb(250, 10, 18, 26),
                    Color.FromArgb(255, 58, 228, 232), Color.FromArgb(255, 38, 206, 222));

                // Quadruped optical head housing (matching QD1/QD2 sensor turret on NPC sheet)
                using (GraphicsPath turret = ChamferedRect(cx - 110, cy - 58, 220, 104, 22))
                using (LinearGradientBrush tbr = new LinearGradientBrush(new PointF(0, cy - 58), new PointF(0, cy + 46),
                    Color.FromArgb(255, 204, 218, 224), Color.FromArgb(255, 114, 134, 146)))
                {
                    g.FillPath(tbr, turret);
                }
                using (GraphicsPath visor = ChamferedRect(cx - 92, cy - 40, 184, 68, 14))
                using (SolidBrush vbr = new SolidBrush(Color.FromArgb(255, 12, 18, 24)))
                    g.FillPath(vbr, visor);

                // Twin glowing optics: left electric cyan, right caution amber (exact QD1 signature!)
                Action<float, Color> drawLens = (lx, col) =>
                {
                    using (GraphicsPath gp = new GraphicsPath())
                    {
                        gp.AddEllipse(lx - 42, cy - 48, 84, 84);
                        using (PathGradientBrush pgb = new PathGradientBrush(gp))
                        {
                            pgb.CenterColor = Color.FromArgb(180, col);
                            pgb.SurroundColors = new[] { Color.FromArgb(0, col) };
                            g.FillPath(pgb, gp);
                        }
                    }
                    using (SolidBrush ring = new SolidBrush(col))
                        g.FillEllipse(ring, lx - 24, cy - 30, 48, 48);
                    using (SolidBrush core = new SolidBrush(Color.FromArgb(255, 240, 252, 255)))
                        g.FillEllipse(core, lx - 10, cy - 16, 20, 20);
                };
                drawLens(cx - 42, Color.FromArgb(255, 42, 226, 245));
                drawLens(cx + 42, Color.FromArgb(255, 250, 152, 36));

                // Precision sensor telemetry brackets + lower quad legs hint
                using (Pen brk = new Pen(Color.FromArgb(230, 68, 226, 232), 6.0f))
                {
                    g.DrawLine(brk, cx - 72, cy - 90, cx + 72, cy - 90);
                    g.DrawLine(brk, cx, cy - 90, cx, cy - 62);
                    // Lower mechanical struts
                    g.DrawLines(brk, new[] { new PointF(cx - 80, cy + 56), new PointF(cx - 56, cy + 96), new PointF(cx - 94, cy + 122) });
                    g.DrawLines(brk, new[] { new PointF(cx + 80, cy + 56), new PointF(cx + 56, cy + 96), new PointF(cx + 94, cy + 122) });
                    g.DrawLine(brk, cx - 32, cy + 72, cx + 32, cy + 72);
                }
            }
        });
    }

    public static void GenerateEmblemElites(string outPath)
    {
        SaveSupersampled(256, 256, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            using (GraphicsPath outer = ShieldPath(cx, cy, 206, 214))
            using (GraphicsPath inner = ShieldPath(cx, cy, 174, 182))
            {
                FillBadgeBacking(g, outer, inner,
                    Color.FromArgb(250, 32, 28, 24), Color.FromArgb(250, 10, 10, 12),
                    Color.FromArgb(255, 252, 166, 46), Color.FromArgb(255, 242, 120, 22));

                // Swept twin command wings
                for (int s = -1; s <= 1; s += 2)
                {
                    using (GraphicsPath wing = new GraphicsPath())
                    {
                        wing.AddPolygon(new[] {
                            new PointF(cx + s * 40, cy - 26),
                            new PointF(cx + s * 138, cy - 78),
                            new PointF(cx + s * 124, cy - 32),
                            new PointF(cx + s * 142, cy - 16),
                            new PointF(cx + s * 108, cy + 20),
                            new PointF(cx + s * 44, cy + 24)
                        });
                        using (LinearGradientBrush wbr = new LinearGradientBrush(new PointF(0, cy - 80), new PointF(0, cy + 30),
                            Color.FromArgb(255, 255, 198, 86), Color.FromArgb(255, 204, 102, 18)))
                            g.FillPath(wbr, wing);
                    }
                }

                // Armored Elite Commander helm silhouette center
                using (GraphicsPath helm = new GraphicsPath())
                {
                    helm.AddPolygon(new[] {
                        new PointF(cx, cy - 102),
                        new PointF(cx + 58, cy - 68),
                        new PointF(cx + 66, cy + 8),
                        new PointF(cx + 42, cy + 78),
                        new PointF(cx, cy + 102),
                        new PointF(cx - 42, cy + 78),
                        new PointF(cx - 66, cy + 8),
                        new PointF(cx - 58, cy - 68)
                    });
                    using (LinearGradientBrush hbr = new LinearGradientBrush(new PointF(0, cy - 102), new PointF(0, cy + 102),
                        Color.FromArgb(255, 74, 82, 90), Color.FromArgb(255, 24, 28, 34)))
                        g.FillPath(hbr, helm);
                    using (Pen hp = new Pen(Color.FromArgb(255, 245, 168, 52), 4.0f))
                        g.DrawPath(hp, helm);
                }

                // Molten amber glowing T-visor (Elite Boss signature!)
                using (GraphicsPath visor = new GraphicsPath())
                {
                    visor.AddPolygon(new[] {
                        new PointF(cx - 46, cy - 26),
                        new PointF(cx, cy - 10),
                        new PointF(cx + 46, cy - 26),
                        new PointF(cx + 40, cy - 2),
                        new PointF(cx, cy + 12),
                        new PointF(cx - 40, cy - 2)
                    });
                    DrawGlowStroke(g, visor, Color.FromArgb(255, 255, 164, 34), 3.0f);
                    using (SolidBrush vbr = new SolidBrush(Color.FromArgb(255, 255, 224, 130)))
                        g.FillPath(vbr, visor);
                }

                // Crown triad pips above helm
                for (int i = -1; i <= 1; i++)
                {
                    using (GraphicsPath pip = RegularPolygon(cx + i * 34, cy - 130 + Math.Abs(i) * 10, i == 0 ? 15f : 11f, 4, 0))
                    using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 255, 204, 86)))
                        g.FillPath(br, pip);
                }
            }
        });
    }

    // =========================================================================
    // 2. THREE OPERATOR STANCE ICONS (128x128 RGBA Transparent)
    // =========================================================================
    private static void DrawStanceBackdrop(Graphics g, float w, float h)
    {
        // Subtle HUD corner ticks + bottom deck datum line
        using (Pen p = new Pen(Color.FromArgb(115, 76, 214, 226), 3.5f))
        {
            float m = 20, len = 24;
            g.DrawLines(p, new[] { new PointF(m, m + len), new PointF(m, m), new PointF(m + len, m) });
            g.DrawLines(p, new[] { new PointF(w - m - len, m), new PointF(w - m, m), new PointF(w - m, m + len) });
            g.DrawLine(p, m, h - 22, w - m, h - 22);
        }
    }

    private static void FillSilhouetteWithGlow(Graphics g, GraphicsPath silhouette, Color glow, Color topCol, Color botCol)
    {
        DrawGlowStroke(g, silhouette, glow, 3.0f);
        RectangleF b = silhouette.GetBounds();
        if (b.Height < 2) b = new RectangleF(0, 0, 256, 256);
        using (LinearGradientBrush br = new LinearGradientBrush(b, topCol, botCol, LinearGradientMode.Vertical))
        {
            g.FillPath(br, silhouette);
        }
    }

    public static void GenerateStanceStand(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            DrawStanceBackdrop(g, w, h);
            Color glow = Color.FromArgb(180, 56, 222, 232);
            Color cTop = Color.FromArgb(255, 236, 250, 254);
            Color cBot = Color.FromArgb(255, 134, 206, 220);

            using (GraphicsPath fig = new GraphicsPath())
            {
                // Helmeted head
                fig.AddEllipse(104, 28, 42, 42);
                // Torso & armored plate carrier + standing legs
                fig.AddPolygon(new[] {
                    new PointF(92, 76),
                    new PointF(158, 76),
                    new PointF(166, 98),
                    new PointF(150, 148),
                    new PointF(164, 224),
                    new PointF(142, 224),
                    new PointF(128, 160),
                    new PointF(122, 160),
                    new PointF(108, 224),
                    new PointF(86, 224),
                    new PointF(100, 148),
                    new PointF(84, 98)
                });
                FillSilhouetteWithGlow(g, fig, glow, cTop, cBot);
            }
            // Tactical carbine held at low-ready across chest
            using (GraphicsPath gun = new GraphicsPath())
            {
                gun.AddPolygon(new[] {
                    new PointF(98, 102),
                    new PointF(206, 124),
                    new PointF(204, 136),
                    new PointF(162, 128),
                    new PointF(156, 148),
                    new PointF(144, 146),
                    new PointF(148, 124),
                    new PointF(94, 114)
                });
                using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 250, 184, 64)))
                    g.FillPath(br, gun);
            }
        });
    }

    public static void GenerateStanceCrouch(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            DrawStanceBackdrop(g, w, h);
            Color glow = Color.FromArgb(180, 56, 222, 232);
            Color cTop = Color.FromArgb(255, 236, 250, 254);
            Color cBot = Color.FromArgb(255, 134, 206, 220);

            using (GraphicsPath fig = new GraphicsPath())
            {
                // Helmeted head (lowered)
                fig.AddEllipse(102, 68, 42, 42);
                // Crouched torso + bent knee + planted rear boot
                fig.AddPolygon(new[] {
                    new PointF(88, 114),
                    new PointF(148, 114),
                    new PointF(164, 140),
                    new PointF(144, 166),
                    new PointF(176, 186),
                    new PointF(168, 224),
                    new PointF(144, 224),
                    new PointF(148, 194),
                    new PointF(118, 182),
                    new PointF(108, 224),
                    new PointF(76, 224),
                    new PointF(84, 192),
                    new PointF(96, 164),
                    new PointF(78, 138)
                });
                FillSilhouetteWithGlow(g, fig, glow, cTop, cBot);
            }
            // Carbine sighted forward
            using (GraphicsPath gun = new GraphicsPath())
            {
                gun.AddPolygon(new[] {
                    new PointF(116, 124),
                    new PointF(216, 124),
                    new PointF(216, 136),
                    new PointF(178, 136),
                    new PointF(174, 156),
                    new PointF(162, 156),
                    new PointF(164, 136),
                    new PointF(116, 138)
                });
                using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 250, 184, 64)))
                    g.FillPath(br, gun);
            }
        });
    }

    public static void GenerateStanceProne(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            DrawStanceBackdrop(g, w, h);
            Color glow = Color.FromArgb(180, 56, 222, 232);
            Color cTop = Color.FromArgb(255, 236, 250, 254);
            Color cBot = Color.FromArgb(255, 134, 206, 220);

            using (GraphicsPath fig = new GraphicsPath())
            {
                // Helmeted head looking forward right
                fig.AddEllipse(144, 148, 38, 38);
                // Low prone body stretched left-to-right along deck
                fig.AddPolygon(new[] {
                    new PointF(30, 202),
                    new PointF(44, 190),
                    new PointF(98, 188),
                    new PointF(138, 174),
                    new PointF(174, 186),
                    new PointF(192, 206),
                    new PointF(180, 218),
                    new PointF(146, 212),
                    new PointF(100, 216),
                    new PointF(32, 218)
                });
                FillSilhouetteWithGlow(g, fig, glow, cTop, cBot);
            }
            // Rifle extended forward with bipod line
            using (GraphicsPath gun = new GraphicsPath())
            {
                gun.AddPolygon(new[] {
                    new PointF(158, 180),
                    new PointF(236, 180),
                    new PointF(236, 191),
                    new PointF(214, 191),
                    new PointF(220, 216),
                    new PointF(210, 216),
                    new PointF(204, 191),
                    new PointF(158, 192)
                });
                using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 250, 184, 64)))
                    g.FillPath(br, gun);
            }
        });
    }

    // =========================================================================
    // 3. FOUR TACTICAL HUD ICONS (128x128 RGBA Transparent)
    // =========================================================================
    public static void GenerateIconExtract(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            Color emerald = Color.FromArgb(255, 48, 236, 184);
            using (GraphicsPath oct = RegularPolygon(cx, cy, 108, 8, 22.5f))
            {
                using (SolidBrush bg = new SolidBrush(Color.FromArgb(185, 8, 32, 30)))
                    g.FillPath(bg, oct);
                DrawGlowStroke(g, oct, emerald, 5.0f);
            }
            // Upward extraction arrow + airlock threshold bar
            using (GraphicsPath arrow = new GraphicsPath())
            {
                arrow.AddPolygon(new[] {
                    new PointF(cx, 56),
                    new PointF(cx + 58, 118),
                    new PointF(cx + 26, 118),
                    new PointF(cx + 26, 174),
                    new PointF(cx - 26, 174),
                    new PointF(cx - 26, 118),
                    new PointF(cx - 58, 118)
                });
                using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, 56), new PointF(0, 176),
                    Color.FromArgb(255, 210, 255, 240), emerald))
                    g.FillPath(br, arrow);
            }
            using (GraphicsPath bar = ChamferedRect(cx - 54, 186, 108, 18, 5))
            using (SolidBrush br = new SolidBrush(emerald))
                g.FillPath(br, bar);
        });
    }

    public static void GenerateIconMedical(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            Color medCyan = Color.FromArgb(255, 96, 224, 236);
            using (GraphicsPath hex = RegularPolygon(cx, cy, 108, 6, 30f))
            {
                using (SolidBrush bg = new SolidBrush(Color.FromArgb(195, 10, 24, 34)))
                    g.FillPath(bg, hex);
                DrawGlowStroke(g, hex, medCyan, 5.0f);
            }
            // Crisp chamfered trauma cross
            float t = 28f, arm = 72f;
            using (GraphicsPath cross = new GraphicsPath())
            {
                cross.AddPolygon(new[] {
                    new PointF(cx - t, cy - arm), new PointF(cx + t, cy - arm),
                    new PointF(cx + t, cy - t),   new PointF(cx + arm, cy - t),
                    new PointF(cx + arm, cy + t), new PointF(cx + t, cy + t),
                    new PointF(cx + t, cy + arm), new PointF(cx - t, cy + arm),
                    new PointF(cx - t, cy + t),   new PointF(cx - arm, cy + t),
                    new PointF(cx - arm, cy - t), new PointF(cx - t, cy - t)
                });
                DrawGlowStroke(g, cross, Color.FromArgb(180, 242, 82, 82), 3.0f);
                using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, cy - arm), new PointF(0, cy + arm),
                    Color.FromArgb(255, 250, 254, 255), Color.FromArgb(255, 212, 238, 244)))
                    g.FillPath(br, cross);
            }
            // Inner crimson med core diamond
            using (GraphicsPath core = RegularPolygon(cx, cy, 16, 4, 0))
            using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 236, 68, 72)))
                g.FillPath(br, core);
        });
    }

    public static void GenerateIconAmmo(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f, cy = h * 0.5f;
            // Draw 3 crisp tactical cartridges side-by-side (staggered height for visual punch)
            float[] xs = { cx - 56, cx, cx + 56 };
            float[] yTops = { 56, 36, 56 };

            for (int i = 0; i < 3; i++)
            {
                float bx = xs[i], yt = yTops[i], yb = 216;
                float bw = 34;

                // Projectile bullet tip (copper-amber)
                using (GraphicsPath tip = new GraphicsPath())
                {
                    tip.AddPolygon(new[] {
                        new PointF(bx, yt),
                        new PointF(bx + bw * 0.42f, yt + 36),
                        new PointF(bx + bw * 0.46f, yt + 62),
                        new PointF(bx - bw * 0.46f, yt + 62),
                        new PointF(bx - bw * 0.42f, yt + 36)
                    });
                    using (LinearGradientBrush br = new LinearGradientBrush(new PointF(bx - 16, yt), new PointF(bx + 16, yt),
                        Color.FromArgb(255, 255, 206, 118), Color.FromArgb(255, 194, 108, 28)))
                        g.FillPath(br, tip);
                }

                // Neck & metallic brass casing
                using (GraphicsPath casing = new GraphicsPath())
                {
                    casing.AddPolygon(new[] {
                        new PointF(bx - bw * 0.46f, yt + 62),
                        new PointF(bx + bw * 0.46f, yt + 62),
                        new PointF(bx + bw * 0.54f, yt + 78),
                        new PointF(bx + bw * 0.54f, yb - 12),
                        new PointF(bx + bw * 0.42f, yb - 12),
                        new PointF(bx + bw * 0.42f, yb - 4),
                        new PointF(bx + bw * 0.56f, yb - 4),
                        new PointF(bx + bw * 0.56f, yb + 6),
                        new PointF(bx - bw * 0.56f, yb + 6),
                        new PointF(bx - bw * 0.56f, yb - 4),
                        new PointF(bx - bw * 0.42f, yb - 4),
                        new PointF(bx - bw * 0.42f, yb - 12),
                        new PointF(bx - bw * 0.54f, yb - 12),
                        new PointF(bx - bw * 0.54f, yt + 78)
                    });
                    using (LinearGradientBrush br = new LinearGradientBrush(new PointF(bx - 20, yt + 62), new PointF(bx + 20, yt + 62),
                        Color.FromArgb(255, 232, 240, 246), Color.FromArgb(255, 120, 146, 160)))
                        g.FillPath(br, casing);
                    using (Pen outline = new Pen(Color.FromArgb(200, 246, 184, 68), 2.5f))
                        g.DrawPath(outline, casing);
                }
            }
        });
    }

    public static void GenerateIconWarning(string outPath)
    {
        SaveSupersampled(128, 128, outPath, (g, w, h) =>
        {
            float cx = w * 0.5f;
            Color amber = Color.FromArgb(255, 250, 174, 42);
            // Chamfered hazard triangle
            using (GraphicsPath tri = new GraphicsPath())
            {
                tri.AddPolygon(new[] {
                    new PointF(cx - 12, 34),
                    new PointF(cx + 12, 34),
                    new PointF(228, 206),
                    new PointF(216, 224),
                    new PointF(40, 224),
                    new PointF(28, 206)
                });
                using (LinearGradientBrush bg = new LinearGradientBrush(new PointF(0, 34), new PointF(0, 224),
                    Color.FromArgb(215, 58, 34, 8), Color.FromArgb(215, 28, 16, 6)))
                    g.FillPath(bg, tri);
                DrawGlowStroke(g, tri, amber, 6.0f);
            }
            // Bold exclamation pillar
            using (GraphicsPath pillar = new GraphicsPath())
            {
                pillar.AddPolygon(new[] {
                    new PointF(cx - 15, 86),
                    new PointF(cx + 15, 86),
                    new PointF(cx + 11, 162),
                    new PointF(cx - 11, 162)
                });
                using (LinearGradientBrush br = new LinearGradientBrush(new PointF(0, 86), new PointF(0, 164),
                    Color.FromArgb(255, 255, 236, 176), amber))
                    g.FillPath(br, pillar);
            }
            // Diamond exclamation dot
            using (GraphicsPath dot = RegularPolygon(cx, 192, 16, 4, 0))
            using (SolidBrush br = new SolidBrush(Color.FromArgb(255, 255, 224, 132)))
                g.FillPath(br, dot);
        });
    }

    // =========================================================================
    // 4. THREE GLASSMORPHIC UI FRAMES (512x512 & 512x128 RGBA Transparent)
    // =========================================================================
    public static void GenerateFrameGlassPanel(string outPath)
    {
        SaveSupersampled(512, 512, outPath, (g, w, h) =>
        {
            float m = 28f, ch = 34f;
            using (GraphicsPath outer = ChamferedRect(m, m, w - 2 * m, h - 2 * m, ch))
            using (GraphicsPath inner = ChamferedRect(m + 10, m + 10, w - 2 * (m + 10), h - 2 * (m + 10), ch - 6))
            {
                // Translucent deep obsidian-teal glass body
                using (LinearGradientBrush fill = new LinearGradientBrush(new PointF(0, m), new PointF(0, h - m),
                    Color.FromArgb(218, 12, 30, 42), Color.FromArgb(228, 6, 16, 24)))
                    g.FillPath(fill, outer);

                // Clip interior micro-grid & top glass sheen
                GraphicsState st = g.Save();
                g.SetClip(inner);
                using (LinearGradientBrush topSheen = new LinearGradientBrush(new PointF(0, m), new PointF(0, m + 160),
                    Color.FromArgb(46, 118, 226, 238), Color.FromArgb(0, 118, 226, 238)))
                    g.FillRectangle(topSheen, m, m, w - 2 * m, 160);

                // Subtle scanlines for hard-sci-fi glass feel
                using (Pen scanPen = new Pen(Color.FromArgb(14, 92, 206, 218), 1.5f))
                {
                    for (float y = m + 16; y < h - m; y += 16)
                        g.DrawLine(scanPen, m, y, w - m, y);
                }
                g.Restore(st);

                // Outer luminous teal glow + crisp 2px rim
                DrawGlowStroke(g, outer, Color.FromArgb(235, 62, 198, 216), 3.5f);

                // Inner subtle bevel
                using (Pen inPen = new Pen(Color.FromArgb(95, 130, 232, 242), 2.0f))
                    g.DrawPath(inPen, inner);

                // Precision bright emerald-cyan corner L-brackets
                using (Pen brk = new Pen(Color.FromArgb(255, 86, 240, 226), 5.0f))
                {
                    float bx = m - 6, by = m - 6, bw = w - 2 * bx, bh = h - 2 * by, bl = 52;
                    // Top-left chamfer accent
                    g.DrawLines(brk, new[] { new PointF(bx, by + ch + bl), new PointF(bx, by + ch), new PointF(bx + ch, by), new PointF(bx + ch + bl, by) });
                    // Top-right
                    g.DrawLines(brk, new[] { new PointF(bx + bw - ch - bl, by), new PointF(bx + bw - ch, by), new PointF(bx + bw, by + ch), new PointF(bx + bw, by + ch + bl) });
                    // Bottom-left
                    g.DrawLines(brk, new[] { new PointF(bx, by + bh - ch - bl), new PointF(bx, by + bh - ch), new PointF(bx + ch, by + bh), new PointF(bx + ch + bl, by + bh) });
                    // Bottom-right
                    g.DrawLines(brk, new[] { new PointF(bx + bw - ch - bl, by + bh), new PointF(bx + bw - ch, by + bh), new PointF(bx + bw, by + bh - ch), new PointF(bx + bw, by + bh - ch - bl) });
                }
            }
        });
    }

    public static void GenerateFrameButtonPrimary(string outPath)
    {
        SaveSupersampled(512, 128, outPath, (g, w, h) =>
        {
            float mx = 26f, my = 20f, ch = 26f;
            using (GraphicsPath outer = ChamferedRect(mx, my, w - 2 * mx, h - 2 * my, ch))
            using (GraphicsPath inner = ChamferedRect(mx + 8, my + 8, w - 2 * (mx + 8), h - 2 * (my + 8), ch - 5))
            {
                // Radiant emerald-teal CTA fill (matching "DEPLOY TO RAID" in helios_arc_raid_selection_ui_guide.png)
                using (LinearGradientBrush fill = new LinearGradientBrush(new PointF(0, my), new PointF(0, h - my),
                    Color.FromArgb(238, 28, 138, 118), Color.FromArgb(245, 10, 68, 66)))
                    g.FillPath(fill, outer);

                // Central radiant emerald core bloom
                GraphicsState st = g.Save();
                g.SetClip(outer);
                using (GraphicsPath bloom = new GraphicsPath())
                {
                    bloom.AddEllipse(w * 0.12f, my - 20, w * 0.76f, h * 0.95f);
                    using (PathGradientBrush pgb = new PathGradientBrush(bloom))
                    {
                        pgb.CenterColor = Color.FromArgb(115, 74, 248, 206);
                        pgb.SurroundColors = new[] { Color.FromArgb(0, 40, 198, 162) };
                        g.FillPath(pgb, bloom);
                    }
                }
                // Crisp top glass reflection strip
                using (LinearGradientBrush sheen = new LinearGradientBrush(new PointF(0, my), new PointF(0, my + 78),
                    Color.FromArgb(95, 224, 255, 246), Color.FromArgb(0, 224, 255, 246)))
                    g.FillRectangle(sheen, mx, my, w - 2 * mx, 78);
                g.Restore(st);

                // Luminous emerald-cyan outer glow + crisp bevel border
                DrawGlowStroke(g, outer, Color.FromArgb(255, 76, 244, 202), 4.0f);
                using (Pen inPen = new Pen(Color.FromArgb(150, 200, 255, 240), 2.0f))
                    g.DrawPath(inPen, inner);

                // Left & right precision emerald indicator bars
                using (SolidBrush tickBr = new SolidBrush(Color.FromArgb(255, 196, 255, 238)))
                {
                    g.FillRectangle(tickBr, mx + 26, h * 0.5f - 24, 8, 48);
                    g.FillRectangle(tickBr, w - mx - 34, h * 0.5f - 24, 8, 48);
                }
            }
        });
    }

    public static void GenerateFrameButtonSecondary(string outPath)
    {
        SaveSupersampled(512, 128, outPath, (g, w, h) =>
        {
            float mx = 26f, my = 20f, ch = 24f;
            using (GraphicsPath outer = ChamferedRect(mx, my, w - 2 * mx, h - 2 * my, ch))
            using (GraphicsPath inner = ChamferedRect(mx + 8, my + 8, w - 2 * (mx + 8), h - 2 * (my + 8), ch - 5))
            {
                // Dark translucent slate-teal tactical glass fill
                using (LinearGradientBrush fill = new LinearGradientBrush(new PointF(0, my), new PointF(0, h - my),
                    Color.FromArgb(215, 18, 42, 54), Color.FromArgb(228, 9, 22, 32)))
                    g.FillPath(fill, outer);

                GraphicsState st = g.Save();
                g.SetClip(outer);
                using (LinearGradientBrush sheen = new LinearGradientBrush(new PointF(0, my), new PointF(0, my + 68),
                    Color.FromArgb(52, 160, 232, 244), Color.FromArgb(0, 160, 232, 244)))
                    g.FillRectangle(sheen, mx, my, w - 2 * mx, 68);
                g.Restore(st);

                // Crisp steel-cyan outer glow + bevel border
                DrawGlowStroke(g, outer, Color.FromArgb(225, 76, 186, 206), 3.5f);
                using (Pen inPen = new Pen(Color.FromArgb(95, 148, 224, 236), 2.0f))
                    g.DrawPath(inPen, inner);

                // Subtle corner notches
                using (Pen notch = new Pen(Color.FromArgb(215, 118, 226, 238), 4.0f))
                {
                    g.DrawLine(notch, mx + ch + 12, my, mx + ch + 46, my);
                    g.DrawLine(notch, w - mx - ch - 46, h - my, w - mx - ch - 12, h - my);
                }
            }
        });
    }
}
'@
}

$KitSpecs = @(
    # 6 Faction Emblem Badges (256x256 RGBA transparent)
    @{ stem = 'T_UI_Emblem_Security';       category = 'faction_emblem'; name = 'Ship Security Faction Emblem';      w = 256; h = 256; method = 'GenerateEmblemSecurity' },
    @{ stem = 'T_UI_Emblem_Civilians';      category = 'faction_emblem'; name = 'Ship Civilians Faction Emblem';     w = 256; h = 256; method = 'GenerateEmblemCivilians' },
    @{ stem = 'T_UI_Emblem_Scavengers';     category = 'faction_emblem'; name = 'Scavengers Faction Emblem';         w = 256; h = 256; method = 'GenerateEmblemScavengers' },
    @{ stem = 'T_UI_Emblem_Rebels';         category = 'faction_emblem'; name = 'Rebels Faction Emblem';             w = 256; h = 256; method = 'GenerateEmblemRebels' },
    @{ stem = 'T_UI_Emblem_Drones';         category = 'faction_emblem'; name = 'Quadruped Drones Faction Emblem';   w = 256; h = 256; method = 'GenerateEmblemDrones' },
    @{ stem = 'T_UI_Emblem_Elites';         category = 'faction_emblem'; name = 'Elite Units Faction Emblem';        w = 256; h = 256; method = 'GenerateEmblemElites' },

    # 3 Operator Stance Icons (128x128 RGBA transparent)
    @{ stem = 'T_UI_Icon_Stance_Stand';     category = 'stance_icon';    name = 'Operator Stance: Standing';         w = 128; h = 128; method = 'GenerateStanceStand' },
    @{ stem = 'T_UI_Icon_Stance_Crouch';    category = 'stance_icon';    name = 'Operator Stance: Crouched';         w = 128; h = 128; method = 'GenerateStanceCrouch' },
    @{ stem = 'T_UI_Icon_Stance_Prone';     category = 'stance_icon';    name = 'Operator Stance: Prone';            w = 128; h = 128; method = 'GenerateStanceProne' },

    # 4 Tactical HUD Icons (128x128 RGBA transparent)
    @{ stem = 'T_UI_Icon_Extract';          category = 'hud_icon';       name = 'Tactical HUD Icon: Extraction';     w = 128; h = 128; method = 'GenerateIconExtract' },
    @{ stem = 'T_UI_Icon_Medical';          category = 'hud_icon';       name = 'Tactical HUD Icon: Medical';        w = 128; h = 128; method = 'GenerateIconMedical' },
    @{ stem = 'T_UI_Icon_Ammo';             category = 'hud_icon';       name = 'Tactical HUD Icon: Ammunition';     w = 128; h = 128; method = 'GenerateIconAmmo' },
    @{ stem = 'T_UI_Icon_Warning';          category = 'hud_icon';       name = 'Tactical HUD Icon: Hazard Warning'; w = 128; h = 128; method = 'GenerateIconWarning' },

    # 3 Glassmorphic UI Panel & Button Frames (512x512 / 512x128 RGBA transparent)
    @{ stem = 'T_UI_Frame_GlassPanel';      category = 'ui_frame';       name = 'Glassmorphic Panel Frame';          w = 512; h = 512; method = 'GenerateFrameGlassPanel';      margin = @{ left = 0.14; top = 0.14; right = 0.14; bottom = 0.14 } },
    @{ stem = 'T_UI_Frame_ButtonPrimary';   category = 'ui_frame';       name = 'Primary Glassmorphic Button Frame'; w = 512; h = 128; method = 'GenerateFrameButtonPrimary';   margin = @{ left = 0.12; top = 0.25; right = 0.12; bottom = 0.25 } },
    @{ stem = 'T_UI_Frame_ButtonSecondary'; category = 'ui_frame';       name = 'Secondary Glassmorphic Button';     w = 512; h = 128; method = 'GenerateFrameButtonSecondary'; margin = @{ left = 0.12; top = 0.25; right = 0.12; bottom = 0.25 } }
)

$ManifestItems = @()
foreach ($sp in $KitSpecs) {
    $outPath = Join-Path $OutputDir "$($sp.stem).png"
    [HeliosUiKitGenerator]::($sp.method)($outPath)

    $entry = [ordered]@{
        stem             = $sp.stem
        display_name     = $sp.name
        category         = $sp.category
        width            = $sp.w
        height           = $sp.h
        transparent_rgba = $true
        source_file      = "content/game/ui/helios-arc/kit/$($sp.stem).png"
        package_path     = "/Game/UI/HeliosArc/Kit/$($sp.stem)"
        texture_asset    = "/Game/UI/HeliosArc/Kit/$($sp.stem).$($sp.stem)"
    }
    if ($sp.ContainsKey('margin')) {
        $entry['nine_slice_margin'] = $sp.margin
    }
    $ManifestItems += $entry
}

$Manifest = [ordered]@{
    schema_version = 1
    catalog_id     = 'proxima.helios_arc.ui_kit_manifest'
    texture_count  = $ManifestItems.Count
    items          = $ManifestItems
}
$ManifestPath = Join-Path $OutputDir 'kit-manifest.json'
$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($ManifestPath, ($Manifest | ConvertTo-Json -Depth 6) + "`n", $Utf8NoBom)

Write-Host "Generated $($ManifestItems.Count) Helios Arc UI Kit RGBA PNGs -> $OutputDir"
Write-Host "Wrote manifest: $ManifestPath"
