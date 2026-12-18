#include "UI/ProximaFrontendHeliosMap.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "UI/ProximaRaidHUD.h"

namespace
{
	FLinearColor HeliosColor(uint8 R, uint8 G, uint8 B, float Alpha = 1.0f)
	{
		FLinearColor Color = FLinearColor::FromSRGBColor(FColor(R, G, B, 255));
		Color.A = Alpha;
		return Color;
	}

	struct FHeliosPalette
	{
		FLinearColor DeepSpaceBg = HeliosColor(5, 12, 20, 1.0f);        // #050C14
		FLinearColor GlassPanelBg = HeliosColor(7, 15, 24, 0.92f);      // rgba(7, 15, 24, 0.92)
		FLinearColor GlassSidebarBg = HeliosColor(7, 15, 24, 0.86f);
		FLinearColor GlassCardBg = HeliosColor(10, 22, 34, 0.92f);      // #0A1622
		FLinearColor GlassPillBg = HeliosColor(9, 20, 32, 0.88f);
		FLinearColor DropShadow = HeliosColor(2, 6, 11, 0.62f);
		FLinearColor HairlineBorder = HeliosColor(30, 58, 82, 0.92f);   // #1E3A52
		FLinearColor Divider = HeliosColor(22, 44, 64, 0.85f);

		FLinearColor TextPrimary = HeliosColor(241, 245, 249, 1.0f);    // #F1F5F9
		FLinearColor TextSecondary = HeliosColor(148, 163, 184, 1.0f);  // #94A3B8
		FLinearColor TextMuted = HeliosColor(100, 116, 139, 1.0f);      // #64748B
		FLinearColor Cyan = HeliosColor(56, 189, 248, 1.0f);            // #38BDF8
		FLinearColor Amber = HeliosColor(245, 158, 11, 1.0f);           // #F59E0B

		// Tier colors matching the Helios Arc mockup
		FLinearColor EarlyPrimary = HeliosColor(52, 211, 153, 1.0f);    // #34D399
		FLinearColor EarlyBorder = HeliosColor(47, 168, 110, 1.0f);     // #2FA86E
		FLinearColor MidPrimary = HeliosColor(90, 160, 232, 1.0f);      // #5AA0E8
		FLinearColor MidBorder = HeliosColor(58, 111, 168, 1.0f);       // #3A6FA8
		FLinearColor EndPrimary = HeliosColor(232, 90, 90, 1.0f);       // #E85A5A
		FLinearColor EndBorder = HeliosColor(168, 59, 59, 1.0f);        // #A83B3B
	};

	void GetTierColors(const FHeliosPalette& P, EProximaRaidProgressionTier Tier,
		FLinearColor& OutPrimary, FLinearColor& OutBorder)
	{
		switch (Tier)
		{
		case EProximaRaidProgressionTier::MidGame:
			OutPrimary = P.MidPrimary;
			OutBorder = P.MidBorder;
			break;
		case EProximaRaidProgressionTier::EndGame:
			OutPrimary = P.EndPrimary;
			OutBorder = P.EndBorder;
			break;
		case EProximaRaidProgressionTier::Beginning:
		default:
			OutPrimary = P.EarlyPrimary;
			OutBorder = P.EarlyBorder;
			break;
		}
	}

	FLinearColor GetThreatColor(const FHeliosPalette& P, const TCHAR* ThreatLabel)
	{
		if (!ThreatLabel) { return P.TextPrimary; }
		if (FCString::Stricmp(ThreatLabel, TEXT("Low")) == 0) { return P.EarlyPrimary; }
		if (FCString::Stricmp(ThreatLabel, TEXT("Moderate")) == 0) { return P.Cyan; }
		if (FCString::Stricmp(ThreatLabel, TEXT("Elevated")) == 0) { return P.Amber; }
		if (FCString::Stricmp(ThreatLabel, TEXT("High")) == 0) { return P.Amber; }
		return P.EndPrimary;
	}

	void DrawHeliosFitText(AHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxWidth, float DesiredScale, bool bCenterX = false)
	{
		if (Text.IsEmpty()) { return; }
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxWidth > 4.0f)
			? FMath::Min(DesiredScale, MaxWidth / Tw) : DesiredScale;
		const float DrawX = bCenterX ? (X + FMath::Max(0.0f, (MaxWidth - Tw * FitScale) * 0.5f)) : X;
		HUD.DrawText(Text, Color, DrawX, Y, &Font, FitScale);
	}

	void DrawHeliosRightText(AHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float RightX, float Y, float MaxWidth, float DesiredScale)
	{
		if (Text.IsEmpty()) { return; }
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxWidth > 4.0f)
			? FMath::Min(DesiredScale, MaxWidth / Tw) : DesiredScale;
		const float FinalW = Tw * FitScale;
		HUD.DrawText(Text, Color, RightX - FinalW, Y, &Font, FitScale);
	}

	void DrawHairlineBorder(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& BorderColor, float Thickness = 1.0f)
	{
		HUD.DrawRect(BorderColor, X, Y, W, Thickness);
		HUD.DrawRect(BorderColor, X, Y + H - Thickness, W, Thickness);
		HUD.DrawRect(BorderColor, X, Y, Thickness, H);
		HUD.DrawRect(BorderColor, X + W - Thickness, Y, Thickness, H);
	}

	void DrawCornerBrackets(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& Color, float ArmLen, float Thickness = 2.0f)
	{
		// Top-left
		HUD.DrawRect(Color, X, Y, ArmLen, Thickness);
		HUD.DrawRect(Color, X, Y, Thickness, ArmLen);
		// Top-right
		HUD.DrawRect(Color, X + W - ArmLen, Y, ArmLen, Thickness);
		HUD.DrawRect(Color, X + W - Thickness, Y, Thickness, ArmLen);
		// Bottom-left
		HUD.DrawRect(Color, X, Y + H - Thickness, ArmLen, Thickness);
		HUD.DrawRect(Color, X, Y + H - ArmLen, Thickness, ArmLen);
		// Bottom-right
		HUD.DrawRect(Color, X + W - ArmLen, Y + H - Thickness, ArmLen, Thickness);
		HUD.DrawRect(Color, X + W - Thickness, Y + H - ArmLen, Thickness, ArmLen);
	}

	void DrawGlassCard(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& Fill, const FLinearColor& Border, const FLinearColor& Shadow,
		bool bWithShadow = true, float BorderThickness = 1.0f)
	{
		if (bWithShadow)
		{
			HUD.DrawRect(Shadow, X + 4.0f, Y + 5.0f, W, H);
		}
		HUD.DrawRect(Fill, X, Y, W, H);
		DrawHairlineBorder(HUD, X, Y, W, H, Border, BorderThickness);
	}

	// Draw a texture filling (X, Y, W, H) with aspect-preserving center crop ("cover" fit)
	void DrawTextureCover(AHUD& HUD, UTexture2D* Tex, float X, float Y, float W, float H,
		const FLinearColor& Tint = FLinearColor::White)
	{
		if (!Tex || W <= 0.0f || H <= 0.0f) { return; }
		const float TexW = static_cast<float>(FMath::Max(1, Tex->GetSizeX()));
		const float TexH = static_cast<float>(FMath::Max(1, Tex->GetSizeY()));
		const float TexAspect = TexW / TexH;
		const float BoxAspect = W / H;

		float U = 0.0f, V = 0.0f, UW = 1.0f, VH = 1.0f;
		if (BoxAspect > TexAspect)
		{
			VH = TexAspect / BoxAspect;
			V = (1.0f - VH) * 0.5f;
		}
		else if (BoxAspect < TexAspect)
		{
			UW = BoxAspect / TexAspect;
			U = (1.0f - UW) * 0.5f;
		}
		HUD.DrawTexture(Tex, X, Y, W, H, U, V, UW, VH, Tint, BLEND_Translucent);
	}

	void DrawProceduralVectorIcon(AHUD& HUD, const FString& AssetName, float X, float Y, float Size,
		const FLinearColor& Color)
	{
		const float Cx = X + Size * 0.5f;
		const float Cy = Y + Size * 0.5f;
		const float R = Size * 0.34f;
		const float T = FMath::Max(1.4f, Size * 0.09f);

		if (AssetName.Contains(TEXT("Check")))
		{
			HUD.DrawLine(X + Size * 0.18f, Y + Size * 0.54f, X + Size * 0.42f, Y + Size * 0.78f, Color, T * 1.15f);
			HUD.DrawLine(X + Size * 0.42f, Y + Size * 0.78f, X + Size * 0.84f, Y + Size * 0.24f, Color, T * 1.15f);
			return;
		}
		if (AssetName.Contains(TEXT("Lock")))
		{
			// Padlock shackle + body
			DrawHairlineBorder(HUD, X + Size * 0.30f, Y + Size * 0.14f, Size * 0.40f, Size * 0.34f, Color, T);
			HUD.DrawRect(Color, X + Size * 0.20f, Y + Size * 0.44f, Size * 0.60f, Size * 0.44f);
			return;
		}
		if (AssetName.Contains(TEXT("Emblem")))
		{
			// Concentric ship arc diamond
			HUD.DrawLine(Cx, Y + Size * 0.10f, X + Size * 0.88f, Cy, Color, T);
			HUD.DrawLine(X + Size * 0.88f, Cy, Cx, Y + Size * 0.90f, Color, T);
			HUD.DrawLine(Cx, Y + Size * 0.90f, X + Size * 0.12f, Cy, Color, T);
			HUD.DrawLine(X + Size * 0.12f, Cy, Cx, Y + Size * 0.10f, Color, T);
			HUD.DrawRect(Color, Cx - R * 0.35f, Cy - R * 0.35f, R * 0.70f, R * 0.70f);
			return;
		}
		if (AssetName.Contains(TEXT("Med")))
		{
			// Medical cross
			HUD.DrawRect(Color, Cx - Size * 0.12f, Y + Size * 0.18f, Size * 0.24f, Size * 0.64f);
			HUD.DrawRect(Color, X + Size * 0.18f, Cy - Size * 0.12f, Size * 0.64f, Size * 0.24f);
			return;
		}
		if (AssetName.Contains(TEXT("Shield")))
		{
			HUD.DrawLine(X + Size * 0.20f, Y + Size * 0.18f, X + Size * 0.80f, Y + Size * 0.18f, Color, T);
			HUD.DrawLine(X + Size * 0.20f, Y + Size * 0.18f, X + Size * 0.24f, Y + Size * 0.62f, Color, T);
			HUD.DrawLine(X + Size * 0.80f, Y + Size * 0.18f, X + Size * 0.76f, Y + Size * 0.62f, Color, T);
			HUD.DrawLine(X + Size * 0.24f, Y + Size * 0.62f, Cx, Y + Size * 0.86f, Color, T);
			HUD.DrawLine(X + Size * 0.76f, Y + Size * 0.62f, Cx, Y + Size * 0.86f, Color, T);
			return;
		}
		if (AssetName.Contains(TEXT("Reactor")))
		{
			// Core diamond + crosshairs
			HUD.DrawRect(Color, Cx - Size * 0.14f, Cy - Size * 0.14f, Size * 0.28f, Size * 0.28f);
			HUD.DrawLine(Cx, Y + Size * 0.12f, Cx, Y + Size * 0.88f, Color, T * 0.9f);
			HUD.DrawLine(X + Size * 0.12f, Cy, X + Size * 0.88f, Cy, Color, T * 0.9f);
			return;
		}
		if (AssetName.Contains(TEXT("Cryo")))
		{
			// Snowflake / cryo star
			HUD.DrawLine(Cx, Y + Size * 0.14f, Cx, Y + Size * 0.86f, Color, T);
			HUD.DrawLine(X + Size * 0.18f, Y + Size * 0.30f, X + Size * 0.82f, Y + Size * 0.70f, Color, T);
			HUD.DrawLine(X + Size * 0.82f, Y + Size * 0.30f, X + Size * 0.18f, Y + Size * 0.70f, Color, T);
			return;
		}
		if (AssetName.Contains(TEXT("Leaf")))
		{
			HUD.DrawLine(X + Size * 0.22f, Y + Size * 0.80f, X + Size * 0.78f, Y + Size * 0.20f, Color, T);
			DrawHairlineBorder(HUD, X + Size * 0.28f, Y + Size * 0.24f, Size * 0.44f, Size * 0.44f, Color, T);
			return;
		}
		// Clean sci-fi diamond/box glyph for remaining sector/nav icons
		DrawHairlineBorder(HUD, X + Size * 0.18f, Y + Size * 0.18f, Size * 0.64f, Size * 0.64f, Color, T);
		HUD.DrawRect(Color, Cx - Size * 0.14f, Cy - Size * 0.14f, Size * 0.28f, Size * 0.28f);
	}

	void DrawIconOrFallback(AHUD& HUD, UTexture2D* Tex, const FString& AssetName,
		float X, float Y, float Size, const FLinearColor& Tint)
	{
		if (Tex)
		{
			HUD.DrawTexture(Tex, X, Y, Size, Size, 0.0f, 0.0f, 1.0f, 1.0f, Tint, BLEND_Translucent);
		}
		else
		{
			DrawProceduralVectorIcon(HUD, AssetName, X, Y, Size, Tint);
		}
	}

	void DrawProceduralHeroBackdrop(AHUD& HUD, const FHeliosPalette& P, float X, float Y, float W, float H)
	{
		HUD.DrawRect(HeliosColor(4, 11, 20, 1.0f), X, Y, W, H);
		// Subtle orbital nebula horizontal glow bands
		HUD.DrawRect(HeliosColor(12, 34, 54, 0.35f), X, Y + H * 0.18f, W, H * 0.34f);
		HUD.DrawRect(HeliosColor(18, 56, 78, 0.24f), X + W * 0.18f, Y + H * 0.26f, W * 0.64f, H * 0.22f);
		// Stylized ship silhouette hull lines in the center-upper hero
		const float ShipLeft = X + W * 0.24f;
		const float ShipRight = X + W * 0.74f;
		const float ShipMidY = Y + H * 0.50f;
		HUD.DrawLine(ShipLeft, ShipMidY, ShipRight, ShipMidY, HeliosColor(56, 189, 248, 0.28f), 2.5f);
		HUD.DrawLine(ShipLeft + W * 0.08f, ShipMidY - H * 0.12f, ShipRight - W * 0.04f, ShipMidY - H * 0.08f,
			HeliosColor(52, 211, 153, 0.22f), 1.5f);
		HUD.DrawLine(ShipLeft + W * 0.08f, ShipMidY + H * 0.12f, ShipRight - W * 0.04f, ShipMidY + H * 0.08f,
			HeliosColor(56, 189, 248, 0.22f), 1.5f);
		// Forward centrifuge ring frame
		DrawHairlineBorder(HUD, ShipLeft - W * 0.03f, ShipMidY - H * 0.20f, W * 0.08f, H * 0.40f,
			HeliosColor(52, 211, 153, 0.30f), 1.5f);
		// Aft engine glow
		HUD.DrawRect(HeliosColor(56, 189, 248, 0.35f), ShipRight - 6.0f, ShipMidY - H * 0.07f, 10.0f, H * 0.14f);
	}

	void DrawProceduralShipSchematic(AHUD& HUD, const FHeliosPalette& P, float X, float Y, float W, float H)
	{
		HUD.DrawRect(HeliosColor(5, 13, 22, 0.96f), X, Y, W, H);
		// Subtle coordinate blueprint grid
		const FLinearColor GridColor = HeliosColor(24, 52, 74, 0.28f);
		for (int32 Col = 1; Col < 12; ++Col)
		{
			const float Gx = X + (W * Col) / 12.0f;
			HUD.DrawLine(Gx, Y, Gx, Y + H, GridColor, 1.0f);
		}
		for (int32 Row = 1; Row < 6; ++Row)
		{
			const float Gy = Y + (H * Row) / 6.0f;
			HUD.DrawLine(X, Gy, X + W, Gy, GridColor, 1.0f);
		}

		// Blueprint ship hull cutaway silhouette aligned with the 12 sector coordinates
		const FLinearColor HullLine = HeliosColor(56, 189, 248, 0.36f);
		const FLinearColor HullFill = HeliosColor(11, 27, 42, 0.50f);
		// Outer centrifuge drum (Agronomy + Hydroponics, X: 0.05..0.30)
		HUD.DrawRect(HullFill, X + W * 0.06f, Y + H * 0.14f, W * 0.22f, H * 0.72f);
		DrawHairlineBorder(HUD, X + W * 0.06f, Y + H * 0.14f, W * 0.22f, H * 0.72f, HullLine, 1.5f);
		// Central spine & midship decks (X: 0.28..0.72)
		HUD.DrawRect(HullFill, X + W * 0.28f, Y + H * 0.10f, W * 0.44f, H * 0.80f);
		DrawHairlineBorder(HUD, X + W * 0.28f, Y + H * 0.10f, W * 0.44f, H * 0.80f, HullLine, 1.5f);
		// Aft engineering, command & cryo stern (X: 0.72..0.95)
		HUD.DrawRect(HullFill, X + W * 0.72f, Y + H * 0.12f, W * 0.23f, H * 0.76f);
		DrawHairlineBorder(HUD, X + W * 0.72f, Y + H * 0.12f, W * 0.23f, H * 0.76f, HullLine, 1.5f);
		// Axial keel line
		HUD.DrawLine(X + W * 0.04f, Y + H * 0.50f, X + W * 0.96f, Y + H * 0.50f,
			HeliosColor(56, 189, 248, 0.24f), 1.5f);
	}

	void DrawProceduralSectorPreview(AHUD& HUD, UFont& Font, const FHeliosPalette& P,
		const FProximaHeliosSectorNode& Node, float X, float Y, float W, float H, float UiScale)
	{
		FLinearColor TierPrimary, TierBorder;
		GetTierColors(P, Node.Tier, TierPrimary, TierBorder);

		HUD.DrawRect(HeliosColor(6, 16, 26, 1.0f), X, Y, W, H);
		// Perspective floor/ceiling structural lines
		const FLinearColor Grid = FLinearColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, 0.20f);
		const float Vpx = X + W * 0.50f;
		const float Vpy = Y + H * 0.44f;
		HUD.DrawLine(X, Y, Vpx, Vpy, Grid, 1.2f);
		HUD.DrawLine(X + W, Y, Vpx, Vpy, Grid, 1.2f);
		HUD.DrawLine(X, Y + H, Vpx, Vpy, Grid, 1.2f);
		HUD.DrawLine(X + W, Y + H, Vpx, Vpy, Grid, 1.2f);
		DrawHairlineBorder(HUD, X + W * 0.24f, Y + H * 0.24f, W * 0.52f, H * 0.44f, Grid, 1.2f);
		// Atmospheric horizon glow
		HUD.DrawRect(FLinearColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, 0.14f),
			X, Y + H * 0.36f, W, H * 0.26f);
		DrawHeliosFitText(HUD, Font, FString(Node.DisplayName).ToUpper(),
			FLinearColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, 0.85f),
			X + 12.0f, Y + H * 0.42f, W - 24.0f, UiScale * 1.15f, true);
	}

	void DrawWrappedTextLines(AHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxWidth, float DesiredScale, int32 MaxLines, float LineSpacing)
	{
		FString Remaining = Text.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		float CurY = Y;
		for (int32 LineIdx = 0; LineIdx < MaxLines && !Remaining.IsEmpty(); ++LineIdx)
		{
			int32 Len = Remaining.Len();
			float Tw = 0.0f, Th = 0.0f;
			HUD.GetTextSize(Remaining, Tw, Th, &Font, DesiredScale);
			if (Tw > MaxWidth && LineIdx < MaxLines - 1)
			{
				while (Len > 1 && Tw > MaxWidth)
				{
					--Len;
					HUD.GetTextSize(Remaining.Left(Len), Tw, Th, &Font, DesiredScale);
				}
				const int32 Space = Remaining.Left(Len).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Len = Space; }
				HUD.DrawText(Remaining.Left(Len), Color, X, CurY, &Font, DesiredScale);
				Remaining = Remaining.Mid(Len).TrimStart();
			}
			else
			{
				DrawHeliosFitText(HUD, Font, Remaining, Color, X, CurY, MaxWidth, DesiredScale);
				break;
			}
			CurY += LineSpacing;
		}
	}
}

const TArray<FProximaHeliosSectorNode>& FProximaHeliosMapRegistry::GetAllSectors()
{
	static const TArray<FProximaHeliosSectorNode> Sectors = []()
	{
		TArray<FProximaHeliosSectorNode> List;
		List.Reserve(12);

		// EARLY GAME — Access: Lv. 1+
		List.Add({
			FName(TEXT("ship_maintenance_bay")),
			TEXT("Maintenance Bay"),
			TEXT("[MNT]"),
			0.42f, 0.26f,
			EProximaRaidProgressionTier::Beginning, 1,
			TEXT("T_UI_Icon_Sector_Wrench"),
			TEXT("Low"), TEXT("1 - 4 Operators"), 2, 1,
			TEXT("Fasteners, Cables, Tools"),
			TEXT("Primary deck repair yard and dispatch bay. Active watch patrols and salvage lockers.")
		});
		List.Add({
			FName(TEXT("ship_transit_concourse")),
			TEXT("Transit Concourse"),
			TEXT("[TRN]"),
			0.38f, 0.52f,
			EProximaRaidProgressionTier::Beginning, 1,
			TEXT("T_UI_Icon_Sector_Transit"),
			TEXT("Low"), TEXT("1 - 4 Operators"), 2, 1,
			TEXT("Transit Manifests, Electronics"),
			TEXT("Central pressurized transit corridor linking forward maintenance to midship sectors.")
		});
		List.Add({
			FName(TEXT("ship_reclamation_plant")),
			TEXT("Reclamation Plant"),
			TEXT("[REC]"),
			0.42f, 0.78f,
			EProximaRaidProgressionTier::Beginning, 1,
			TEXT("T_UI_Icon_Sector_Recycle"),
			TEXT("Moderate"), TEXT("1 - 4 Operators"), 2, 1,
			TEXT("Lithium Cells, Filters, Scrap Alloy"),
			TEXT("Atmospheric air-loop filtration and raw material reclamation decks under heavy steam.")
		});
		List.Add({
			FName(TEXT("ship_hydroponics_ring")),
			TEXT("Hydroponics Ring"),
			TEXT("[BIO]"),
			0.20f, 0.24f,
			EProximaRaidProgressionTier::Beginning, 1,
			TEXT("T_UI_Icon_Sector_Leaf"),
			TEXT("Moderate"), TEXT("1 - 4 Operators"), 2, 1,
			TEXT("Food, Biotech, Colony Supplies"),
			TEXT("The ship's primary food production ring. Overgrown, contested, and rich in salvage.")
		});

		// MID-GAME — Access: Lv. 5+
		List.Add({
			FName(TEXT("ship_agronomy_vault")),
			TEXT("Agronomy Vault"),
			TEXT("[AGR]"),
			0.09f, 0.56f,
			EProximaRaidProgressionTier::MidGame, 5,
			TEXT("T_UI_Icon_Sector_Vault"),
			TEXT("Elevated"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Seed Banks, Bio-Catalysts, Lab Gear"),
			TEXT("Hardened genetic seed-preservation hub anchored inside the outer centrifuge ring.")
		});
		List.Add({
			FName(TEXT("ship_cargo_spine")),
			TEXT("Cargo Spine"),
			TEXT("[CRG]"),
			0.58f, 0.78f,
			EProximaRaidProgressionTier::MidGame, 5,
			TEXT("T_UI_Icon_Sector_Cargo"),
			TEXT("Elevated"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Weapon Crates, Armor Plates, Freight"),
			TEXT("Four-story freight arterial spanning heavy container cranes, catwalks, and vents.")
		});
		List.Add({
			FName(TEXT("ship_medbay_quarantine")),
			TEXT("Medbay Quarantine"),
			TEXT("[MED]"),
			0.58f, 0.52f,
			EProximaRaidProgressionTier::MidGame, 5,
			TEXT("T_UI_Icon_Sector_Med"),
			TEXT("High"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Trauma Kits, Stims, Surgical Tech"),
			TEXT("Sealed biosafety medical decks with locked surgical wings and scarce trauma salvage.")
		});
		List.Add({
			FName(TEXT("ship_hab_terrace")),
			TEXT("Hab Terrace"),
			TEXT("[HAB]"),
			0.58f, 0.26f,
			EProximaRaidProgressionTier::MidGame, 5,
			TEXT("T_UI_Icon_Sector_Hab"),
			TEXT("High"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Valuables, Keycards, Civilian Gear"),
			TEXT("Multi-level colony quarters overlooking the central promenade with vertical flank routes.")
		});

		// END-GAME — Access: Lv. 10+
		List.Add({
			FName(TEXT("ship_reactor_annulus")),
			TEXT("Reactor Annulus"),
			TEXT("[RCT]"),
			0.84f, 0.53f,
			EProximaRaidProgressionTier::EndGame, 10,
			TEXT("T_UI_Icon_Sector_Reactor"),
			TEXT("Extreme"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Fusion Cores, Railgun Mods, High-Tech"),
			TEXT("Shielded fusion annulus powering the Helios Arc. Extreme heat, elite guards, top loot.")
		});
		List.Add({
			FName(TEXT("ship_security_citadel")),
			TEXT("Security Citadel"),
			TEXT("[SEC]"),
			0.73f, 0.22f,
			EProximaRaidProgressionTier::EndGame, 10,
			TEXT("T_UI_Icon_Sector_Shield"),
			TEXT("Extreme"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Class-6 Armor, Military Optics, Arms"),
			TEXT("Fortified shipboard armory and garrison command controlling aft bulkhead locks.")
		});
		List.Add({
			FName(TEXT("ship_command_deck")),
			TEXT("Command Deck"),
			TEXT("[CMD]"),
			0.87f, 0.28f,
			EProximaRaidProgressionTier::EndGame, 10,
			TEXT("T_UI_Icon_Sector_Command"),
			TEXT("Extreme"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Astrogation Data, Prototype Arms, Intel"),
			TEXT("Upper bridge and telemetry nexus of the Helios Arc. Guarded by Admiral Vance's cadre.")
		});
		List.Add({
			FName(TEXT("ship_cryo_vaults")),
			TEXT("Cryo Vaults"),
			TEXT("[CRY]"),
			0.84f, 0.79f,
			EProximaRaidProgressionTier::EndGame, 10,
			TEXT("T_UI_Icon_Sector_Cryo"),
			TEXT("Extreme"), TEXT("1 - 4 Operators"), 2, 2,
			TEXT("Cryo-Pods, Pre-Launch Relics, Med-Tech"),
			TEXT("Sub-zero colonist suspension chambers deep in the stern hull with silent flank ducts.")
		});

		return List;
	}();
	return Sectors;
}

const FProximaHeliosSectorNode* FProximaHeliosMapRegistry::FindSector(FName MapId)
{
	if (MapId.IsNone()) { return nullptr; }
	for (const FProximaHeliosSectorNode& Node : GetAllSectors())
	{
		if (Node.MapId == MapId)
		{
			return &Node;
		}
	}
	return nullptr;
}

const TArray<FProximaHeliosConduit>& FProximaHeliosMapRegistry::GetConduits()
{
	static const TArray<FProximaHeliosConduit> Conduits = {
		{ FName(TEXT("ship_agronomy_vault")),    FName(TEXT("ship_hydroponics_ring")) },
		{ FName(TEXT("ship_hydroponics_ring")),  FName(TEXT("ship_transit_concourse")) },
		{ FName(TEXT("ship_maintenance_bay")),   FName(TEXT("ship_transit_concourse")) },
		{ FName(TEXT("ship_transit_concourse")), FName(TEXT("ship_reclamation_plant")) },
		{ FName(TEXT("ship_transit_concourse")), FName(TEXT("ship_medbay_quarantine")) },
		{ FName(TEXT("ship_hab_terrace")),       FName(TEXT("ship_medbay_quarantine")) },
		{ FName(TEXT("ship_medbay_quarantine")), FName(TEXT("ship_cargo_spine")) },
		{ FName(TEXT("ship_medbay_quarantine")), FName(TEXT("ship_reactor_annulus")) },
		{ FName(TEXT("ship_security_citadel")),  FName(TEXT("ship_reactor_annulus")) },
		{ FName(TEXT("ship_security_citadel")),  FName(TEXT("ship_command_deck")) },
		{ FName(TEXT("ship_command_deck")),      FName(TEXT("ship_reactor_annulus")) },
		{ FName(TEXT("ship_reactor_annulus")),   FName(TEXT("ship_cryo_vaults")) }
	};
	return Conduits;
}

const TArray<FProximaHeliosVendorInfo>& FProximaHeliosMapRegistry::GetAllVendors()
{
	static const TArray<FProximaHeliosVendorInfo> Vendors = []()
	{
		TArray<FProximaHeliosVendorInfo> List;
		List.Reserve(5);

		List.Add({
			TEXT("elara_vey"),
			TEXT("Dr. Elara Vey"),
			TEXT("ELARA VEY"),
			TEXT("Medical Supplier / Quest Giver"),
			TEXT("MEDICAL"),
			TEXT("MEDBAY - CLINIC"),
			TEXT("Chief Medical Officer for the remaining colonists. Supplies medical gear and pharmaceuticals, and coordinates critical recovery efforts."),
			TEXT("Medical Supplies  |  Recovery Quests  |  Healing & Treatment"),
			TEXT("#E05252"),
			HeliosColor(224, 82, 82, 1.0f),
			4,
			TEXT("/Game/UI/Vendors/T_Vendor_elara_vey_Portrait.T_Vendor_elara_vey_Portrait"),
			TEXT("/Game/UI/Vendors/T_Vendor_elara_vey_Location.T_Vendor_elara_vey_Location")
		});
		List.Add({
			TEXT("marek_dray"),
			TEXT("Marek Dray"),
			TEXT("MAREK DRAY"),
			TEXT("Equipment Specialist / Quest Giver"),
			TEXT("EQUIPMENT"),
			TEXT("EQUIPMENT DEPOT"),
			TEXT("Logistics and field equipment lead. Sources and outfits operators with essential gear, and contracts specialists for high-risk procurement jobs."),
			TEXT("Tactical Gear & Armor  |  Procurement Quests  |  Gear Upgrades"),
			TEXT("#E5A93C"),
			HeliosColor(229, 169, 60, 1.0f),
			3,
			TEXT("/Game/UI/Vendors/T_Vendor_marek_dray_Portrait.T_Vendor_marek_dray_Portrait"),
			TEXT("/Game/UI/Vendors/T_Vendor_marek_dray_Location.T_Vendor_marek_dray_Location")
		});
		List.Add({
			TEXT("iris_kade"),
			TEXT("Iris Kade"),
			TEXT("IRIS KADE"),
			TEXT("AI Core Interface / Quest Giver"),
			TEXT("AI & TECH"),
			TEXT("AI CORE NODE"),
			TEXT("Liaison to the ship's central AI core. Manages data access, system licenses, and AI-assisted operations, and tasks operators with sensitive objectives."),
			TEXT("AI Modules & Licenses  |  Core & Data Quests  |  AI Access"),
			TEXT("#A56EFF"),
			HeliosColor(165, 110, 255, 1.0f),
			5,
			TEXT("/Game/UI/Vendors/T_Vendor_iris_kade_Portrait.T_Vendor_iris_kade_Portrait"),
			TEXT("/Game/UI/Vendors/T_Vendor_iris_kade_Location.T_Vendor_iris_kade_Location")
		});
		List.Add({
			TEXT("rook_halden"),
			TEXT("Rook \"Patch\" Halden"),
			TEXT("ROOK HALDEN"),
			TEXT("Scavenger / Black Market Fixer"),
			TEXT("BLACK MKT"),
			TEXT("THE UNDERDECK (BLACK MARKET)"),
			TEXT("A long-time scavenger and fixer with connections across the ship's underbelly. Trades in rare illicit goods, black market tech, and salvage contracts."),
			TEXT("Black Market Goods  |  Salvage Quests  |  Barter & Rep Trades"),
			TEXT("#65C466"),
			HeliosColor(101, 196, 102, 1.0f),
			6,
			TEXT("/Game/UI/Vendors/T_Vendor_rook_halden_Portrait.T_Vendor_rook_halden_Portrait"),
			TEXT("/Game/UI/Vendors/T_Vendor_rook_halden_Location.T_Vendor_rook_halden_Location")
		});
		List.Add({
			TEXT("tamsin_reyes"),
			TEXT("Tamsin Reyes"),
			TEXT("TAMSIN REYES"),
			TEXT("Technician / Gunsmith / Quest Giver"),
			TEXT("GUNSMITH"),
			TEXT("MAINTENANCE BAY - GUNSMITH"),
			TEXT("The ship's most capable (and opinionated) tech. Maintains, modifies, and builds firearms and weapon systems, and takes on custom gunsmithing jobs."),
			TEXT("Weapons & Parts  |  Modification Quests  |  Weapon Maintenance"),
			TEXT("#52C7A2"),
			HeliosColor(82, 199, 162, 1.0f),
			1,
			TEXT("/Game/UI/Vendors/T_Vendor_tamsin_reyes_Portrait.T_Vendor_tamsin_reyes_Portrait"),
			TEXT("/Game/UI/Vendors/T_Vendor_tamsin_reyes_Location.T_Vendor_tamsin_reyes_Location")
		});

		return List;
	}();
	return Vendors;
}

const FProximaHeliosVendorInfo* FProximaHeliosMapRegistry::FindVendorById(const FString& VendorId)
{
	if (VendorId.IsEmpty())
	{
		return nullptr;
	}
	for (const FProximaHeliosVendorInfo& Vendor : GetAllVendors())
	{
		if (VendorId.Equals(Vendor.VendorId, ESearchCase::IgnoreCase) ||
			VendorId.Contains(Vendor.VendorId, ESearchCase::IgnoreCase))
		{
			return &Vendor;
		}
	}
	return nullptr;
}

int32 FProximaHeliosMapRegistry::GetVendorIndexForTraderCategory(int32 TraderCategoryFilter)
{
	switch (TraderCategoryFilter)
	{
	case 4: return 0; // Medical -> Dr. Elara Vey
	case 3: return 1; // Armor / Equipment -> Marek Dray
	case 5: return 2; // Utility / AI & Tech -> Iris Kade
	case 6: return 3; // Salvage / Black Market -> Rook "Patch" Halden
	case 1:           // Weapons -> Tamsin Reyes
	case 2:           // Ammo -> Tamsin Reyes
		return 4;
	default:
		return 1; // Default showcase: Marek Dray (Equipment Depot)
	}
}

TArray<FString> FProximaHeliosMapRegistry::ResolveFactionCardPaths(const FString& FactionId, const FString& FactionName)
{
	const FString Key = (FactionId + TEXT(" ") + FactionName).ToLower();
	if (Key.Contains(TEXT("security")) || Key.Contains(TEXT("hull_security")) || Key.Contains(TEXT("watch")))
	{
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Security.T_NPC_Faction_Security"),
			TEXT("/Game/UI/NPCs/T_NPC_Security_Admin.T_NPC_Security_Admin")
		};
	}
	if (Key.Contains(TEXT("command")) || Key.Contains(TEXT("elite")) || Key.Contains(TEXT("astrogation")))
	{
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Elite.T_NPC_Faction_Elite"),
			TEXT("/Game/UI/NPCs/T_NPC_Elite_Commander.T_NPC_Elite_Commander")
		};
	}
	if (Key.Contains(TEXT("scavenger")) || Key.Contains(TEXT("salvage")) || Key.Contains(TEXT("deep_keel")) || Key.Contains(TEXT("quartermaster")))
	{
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Scavengers.T_NPC_Faction_Scavengers"),
			TEXT("/Game/UI/NPCs/T_NPC_Scavenger_Trader.T_NPC_Scavenger_Trader")
		};
	}
	if (Key.Contains(TEXT("rebel")) || Key.Contains(TEXT("reclamation")) || Key.Contains(TEXT("insurgent")))
	{
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Rebels.T_NPC_Faction_Rebels"),
			TEXT("/Game/UI/NPCs/T_NPC_Rebel_Operative.T_NPC_Rebel_Operative")
		};
	}
	if (Key.Contains(TEXT("drone")) || Key.Contains(TEXT("ai_core")) || Key.Contains(TEXT("synthetic")))
	{
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Drones.T_NPC_Faction_Drones"),
			TEXT("/Game/UI/Vendors/T_Vendor_iris_kade_Portrait.T_Vendor_iris_kade_Portrait")
		};
	}
	return {
		TEXT("/Game/UI/NPCs/T_NPC_Faction_Civilians.T_NPC_Faction_Civilians"),
		TEXT("/Game/UI/NPCs/T_NPC_Civilian_Maintenance.T_NPC_Civilian_Maintenance")
	};
}

TArray<FString> FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
	const FString& ProviderOrFactionId, const FString& FactionName, const FString& SectorId, FString& OutGiverName)
{
	const FString Key = (ProviderOrFactionId + TEXT(" ") + FactionName + TEXT(" ") + SectorId).ToLower();

	if (Key.Contains(TEXT("elara")) || Key.Contains(TEXT("medical")) || Key.Contains(TEXT("medbay")))
	{
		OutGiverName = TEXT("Dr. Elara Vey");
		return {
			TEXT("/Game/UI/Vendors/T_Vendor_elara_vey_Portrait.T_Vendor_elara_vey_Portrait"),
			TEXT("/Game/UI/NPCs/T_NPC_Civilian_Medical.T_NPC_Civilian_Medical"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Civilians.T_NPC_Faction_Civilians")
		};
	}
	if (Key.Contains(TEXT("marek")) || Key.Contains(TEXT("quartermaster")) || Key.Contains(TEXT("cargo")) || Key.Contains(TEXT("equipment")))
	{
		OutGiverName = TEXT("Marek Dray");
		return {
			TEXT("/Game/UI/Vendors/T_Vendor_marek_dray_Portrait.T_Vendor_marek_dray_Portrait"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Scavengers.T_NPC_Faction_Scavengers")
		};
	}
	if (Key.Contains(TEXT("iris")) || Key.Contains(TEXT("astrogation")) || Key.Contains(TEXT("ai_core")) || Key.Contains(TEXT("cryo")))
	{
		OutGiverName = TEXT("Iris Kade");
		return {
			TEXT("/Game/UI/Vendors/T_Vendor_iris_kade_Portrait.T_Vendor_iris_kade_Portrait"),
			TEXT("/Game/UI/NPCs/T_NPC_Civilian_Researcher.T_NPC_Civilian_Researcher"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Drones.T_NPC_Faction_Drones")
		};
	}
	if (Key.Contains(TEXT("rook")) || Key.Contains(TEXT("scavenger")) || Key.Contains(TEXT("salvager")) || Key.Contains(TEXT("deep_keel")) || Key.Contains(TEXT("reclamation")))
	{
		OutGiverName = TEXT("Rook \"Patch\" Halden");
		return {
			TEXT("/Game/UI/Vendors/T_Vendor_rook_halden_Portrait.T_Vendor_rook_halden_Portrait"),
			TEXT("/Game/UI/NPCs/T_NPC_Scavenger_Trader.T_NPC_Scavenger_Trader"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Scavengers.T_NPC_Faction_Scavengers")
		};
	}
	if (Key.Contains(TEXT("tamsin")) || Key.Contains(TEXT("engineering")) || Key.Contains(TEXT("gunsmith")) || Key.Contains(TEXT("reactor")))
	{
		OutGiverName = TEXT("Tamsin Reyes");
		return {
			TEXT("/Game/UI/Vendors/T_Vendor_tamsin_reyes_Portrait.T_Vendor_tamsin_reyes_Portrait"),
			TEXT("/Game/UI/NPCs/T_NPC_Civilian_Maintenance.T_NPC_Civilian_Maintenance")
		};
	}
	if (Key.Contains(TEXT("shipboard-operations")) || Key.Contains(TEXT("iven")) || Key.Contains(TEXT("transit")) || Key.Contains(TEXT("maintenance")))
	{
		OutGiverName = TEXT("Iven Daro");
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Civilian_Maintenance.T_NPC_Civilian_Maintenance"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Civilians.T_NPC_Faction_Civilians")
		};
	}
	if (Key.Contains(TEXT("security")))
	{
		OutGiverName = TEXT("Hull Security Directorate");
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Security_Admin.T_NPC_Security_Admin"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Security.T_NPC_Faction_Security")
		};
	}
	if (Key.Contains(TEXT("command")) || Key.Contains(TEXT("cadre")))
	{
		OutGiverName = TEXT("Command Cadre");
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Elite_Commander.T_NPC_Elite_Commander"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Elite.T_NPC_Faction_Elite")
		};
	}
	if (Key.Contains(TEXT("hydroponics")) || Key.Contains(TEXT("agronomy")))
	{
		OutGiverName = TEXT("Hydroponics Collective");
		return {
			TEXT("/Game/UI/NPCs/T_NPC_Civilian_Researcher.T_NPC_Civilian_Researcher"),
			TEXT("/Game/UI/NPCs/T_NPC_Faction_Civilians.T_NPC_Faction_Civilians")
		};
	}

	OutGiverName = TEXT("Iven Daro");
	return {
		TEXT("/Game/UI/NPCs/T_NPC_Civilian_Maintenance.T_NPC_Civilian_Maintenance"),
		TEXT("/Game/UI/NPCs/T_NPC_Faction_Civilians.T_NPC_Faction_Civilians")
	};
}

FString FProximaHeliosMapRegistry::GetOperatorFallbackPortraitPath()
{
	return TEXT("/Game/UI/Equipment/T_Gear_Operator_Front.T_Gear_Operator_Front");
}

FString FProximaHeliosMapRegistry::GetTextureObjectPath(const FString& AssetName)
{
	if (AssetName.IsEmpty())
	{
		return FString();
	}
	return FString::Printf(TEXT("/Game/UI/Frontend/%s.%s"), *AssetName, *AssetName);
}

FString FProximaHeliosMapRegistry::GetSectorPreviewAssetName(FName MapId)
{
	if (MapId.IsNone())
	{
		return FString();
	}
	return FString::Printf(TEXT("T_UI_Preview_%s"), *MapId.ToString());
}

FString FProximaHeliosMapRegistry::GetHeliosArcHeroBannerPath()
{
	return TEXT("/Game/UI/HeliosArc/T_UI_HeliosArc_HeroBanner.T_UI_HeliosArc_HeroBanner");
}

FString FProximaHeliosMapRegistry::GetHeliosArcCutawayMapPath()
{
	return TEXT("/Game/UI/HeliosArc/T_UI_HeliosArc_CutawayMap.T_UI_HeliosArc_CutawayMap");
}

FString FProximaHeliosMapRegistry::GetHeliosArcEmblemPath()
{
	return TEXT("/Game/UI/HeliosArc/T_UI_HeliosArc_Emblem.T_UI_HeliosArc_Emblem");
}

FString FProximaHeliosMapRegistry::GetHeliosArcSectorPreviewPath(FName MapId)
{
	if (MapId.IsNone())
	{
		return FString();
	}
	const FString IdStr = MapId.ToString();
	return FString::Printf(TEXT("/Game/UI/HeliosArc/T_UI_Sector_%s.T_UI_Sector_%s"), *IdStr, *IdStr);
}

UTexture2D* FProximaHeliosTextureCache::LoadOrGetFromPaths(
	FName CacheKey, const TArray<FString>& CandidateObjectPaths, TArray<TObjectPtr<UTexture2D>>& HeldTextures)
{
	if (CacheKey.IsNone() || CandidateObjectPaths.IsEmpty() || !FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return nullptr;
	}

	if (const TWeakObjectPtr<UTexture2D>* Existing = CachedTextures.Find(CacheKey))
	{
		if (Existing->IsValid())
		{
			return Existing->Get();
		}
	}
	if (AttemptedAssets.Contains(CacheKey))
	{
		return nullptr;
	}
	AttemptedAssets.Add(CacheKey);

	for (const FString& ObjectPath : CandidateObjectPaths)
	{
		if (ObjectPath.IsEmpty())
		{
			continue;
		}
		const FString PackagePath = FPackageName::ObjectPathToPackageName(ObjectPath);
		if (!FPackageName::IsValidLongPackageName(PackagePath) || !FPackageName::DoesPackageExist(PackagePath))
		{
			continue;
		}
		if (UTexture2D* Loaded = LoadObject<UTexture2D>(nullptr, *ObjectPath))
		{
			HeldTextures.AddUnique(Loaded);
			CachedTextures.Add(CacheKey, Loaded);
			return Loaded;
		}
	}
	return nullptr;
}

UTexture2D* FProximaHeliosTextureCache::LoadOrGet(const FString& AssetName, TArray<TObjectPtr<UTexture2D>>& HeldTextures)
{
	if (AssetName.IsEmpty())
	{
		return nullptr;
	}
	const TArray<FString> Candidates = {
		FString::Printf(TEXT("/Game/UI/HeliosArc/%s.%s"), *AssetName, *AssetName),
		FProximaHeliosMapRegistry::GetTextureObjectPath(AssetName)
	};
	return LoadOrGetFromPaths(FName(*AssetName), Candidates, HeldTextures);
}

void FProximaHeliosTextureCache::Reset()
{
	CachedTextures.Reset();
	AttemptedAssets.Reset();
}

void AProximaRaidHUD::DrawHeliosRaidSelectionScreen(UFont& Font, float Scale)
{
	if (!Canvas)
	{
		return;
	}
	(void)Scale;

	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.80f, 1.30f);
	const FHeliosPalette P;

	// Ensure all 12 sectors are indexed consistently without tier filtering hiding nodes.
	Beta.SectorTierFilter = 0;

	// Resolve canonical active map order matching Frontend.FrontendRaidMaps / Beta.Sectors / Catalog.
	TArray<FName> CanonicalMapOrder;
	if (!Beta.Sectors.IsEmpty())
	{
		CanonicalMapOrder.Reserve(Beta.Sectors.Num());
		for (const FProximaBetaSectorInfo& Sec : Beta.Sectors)
		{
			CanonicalMapOrder.Add(Sec.MapId);
		}
	}
	else if (!Frontend.FrontendRaidMaps.Maps.IsEmpty())
	{
		CanonicalMapOrder.Reserve(Frontend.FrontendRaidMaps.Maps.Num());
		for (const FProximaFrontendRaidMapChoice& Choice : Frontend.FrontendRaidMaps.Maps)
		{
			CanonicalMapOrder.Add(Choice.MapId);
		}
	}
	else
	{
		const TArray<FProximaRaidMapOption> CatalogMaps = UProximaRaidMapCatalog::GetRaidMapOptions();
		CanonicalMapOrder.Reserve(CatalogMaps.Num());
		for (const FProximaRaidMapOption& Opt : CatalogMaps)
		{
			CanonicalMapOrder.Add(Opt.MapId);
		}
	}

	auto FindCanonicalIndex = [&CanonicalMapOrder](FName MapId) -> int32
	{
		const int32 Found = CanonicalMapOrder.IndexOfByKey(MapId);
		return Found != INDEX_NONE ? Found : 0;
	};

	const int32 ActiveIndex = CanonicalMapOrder.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption)
		? Frontend.PrimaryMenuState.SelectedOption : 0;
	const FName SelectedMapId = CanonicalMapOrder.IsValidIndex(ActiveIndex)
		? CanonicalMapOrder[ActiveIndex] : FName(TEXT("ship_maintenance_bay"));
	const FProximaHeliosSectorNode* SelectedNode = FProximaHeliosMapRegistry::FindSector(SelectedMapId);
	if (!SelectedNode && !FProximaHeliosMapRegistry::GetAllSectors().IsEmpty())
	{
		SelectedNode = &FProximaHeliosMapRegistry::GetAllSectors()[0];
	}

	const TArray<FProximaRaidMapOption> NativeCatalog = UProximaRaidMapCatalog::GetRaidMapOptions();
	int32 AccessibleZoneCount = 0;
	for (const FProximaRaidMapOption& Opt : NativeCatalog)
	{
		if (Opt.bAvailable)
		{
			++AccessibleZoneCount;
		}
	}
	const int32 OperatorLevel = Beta.Wallet.bLoaded ? FMath::Max(1, Beta.Wallet.OperatorLevel) : 1;

	auto GetTex = [this](const FString& AssetName) -> UTexture2D*
	{
		return HeliosTextureCache.LoadOrGet(AssetName, HeliosHeldTextures);
	};
	auto GetHeroBannerTex = [this]() -> UTexture2D*
	{
		const TArray<FString> Candidates = {
			FProximaHeliosMapRegistry::GetHeliosArcHeroBannerPath(),
			FProximaHeliosMapRegistry::GetTextureObjectPath(TEXT("T_UI_HeliosArc_HeroBanner"))
		};
		return HeliosTextureCache.LoadOrGetFromPaths(FName(TEXT("HeliosArc_HeroBanner")), Candidates, HeliosHeldTextures);
	};
	auto GetCutawayMapTex = [this]() -> UTexture2D*
	{
		const TArray<FString> Candidates = {
			FProximaHeliosMapRegistry::GetHeliosArcCutawayMapPath(),
			FProximaHeliosMapRegistry::GetTextureObjectPath(TEXT("T_UI_HeliosArc_ShipSchematic"))
		};
		return HeliosTextureCache.LoadOrGetFromPaths(FName(TEXT("HeliosArc_CutawayMap")), Candidates, HeliosHeldTextures);
	};
	auto GetEmblemTex = [this]() -> UTexture2D*
	{
		const TArray<FString> Candidates = {
			FProximaHeliosMapRegistry::GetHeliosArcEmblemPath(),
			FProximaHeliosMapRegistry::GetTextureObjectPath(TEXT("T_UI_HeliosArc_Emblem"))
		};
		return HeliosTextureCache.LoadOrGetFromPaths(FName(TEXT("HeliosArc_Emblem")), Candidates, HeliosHeldTextures);
	};
	auto GetSectorPreviewTex = [this](FName MapId) -> UTexture2D*
	{
		const TArray<FString> Candidates = {
			FProximaHeliosMapRegistry::GetHeliosArcSectorPreviewPath(MapId),
			FProximaHeliosMapRegistry::GetTextureObjectPath(FProximaHeliosMapRegistry::GetSectorPreviewAssetName(MapId))
		};
		return HeliosTextureCache.LoadOrGetFromPaths(
			FName(*FString::Printf(TEXT("HeliosArc_SectorPreview_%s"), *MapId.ToString())),
			Candidates, HeliosHeldTextures);
	};

	const bool bLocalModeRequested = FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));
	const bool bUnresolvedTravel = HasUnresolvedLocalRaidTravel();

	// =========================================================================
	// 1. FULL-BLEED DARK SPACE BACKDROP & TOP HERO HEADER (Y: 0% .. 28.5%)
	// =========================================================================
	DrawRect(P.DeepSpaceBg, 0.0f, 0.0f, W, H);

	const float HeroH = H * 0.285f;
	if (UTexture2D* HeroTex = GetHeroBannerTex())
	{
		DrawTextureCover(*this, HeroTex, 0.0f, 0.0f, W, HeroH, FLinearColor::White);
	}
	else
	{
		DrawProceduralHeroBackdrop(*this, P, 0.0f, 0.0f, W, HeroH);
	}

	// Subtle left-side readability scrim and stepped bottom gradient fade into #050C14
	DrawRect(HeliosColor(5, 12, 20, 0.42f), 0.0f, 0.0f, W * 0.36f, HeroH);
	DrawRect(HeliosColor(5, 12, 20, 0.26f), 0.0f, HeroH * 0.54f, W, HeroH * 0.16f);
	DrawRect(HeliosColor(5, 12, 20, 0.56f), 0.0f, HeroH * 0.70f, W, HeroH * 0.15f);
	DrawRect(HeliosColor(5, 12, 20, 0.88f), 0.0f, HeroH * 0.85f, W, HeroH * 0.15f);
	DrawRect(P.HairlineBorder, 0.0f, HeroH, W, 1.0f);

	// Top-Left Brand Header: Emblem + "Raid Selection" + Subtitle (X: 1.8%, Y: 1.6%)
	const float EmblemX = W * 0.018f;
	const float EmblemY = H * 0.016f;
	const float EmblemSz = FMath::Clamp(H * 0.062f, 38.0f, 76.0f);
	DrawGlassCard(*this, EmblemX, EmblemY, EmblemSz, EmblemSz,
		HeliosColor(8, 19, 30, 0.86f), P.EarlyBorder, P.DropShadow, false, 1.0f);
	DrawIconOrFallback(*this, GetEmblemTex(), TEXT("T_UI_HeliosArc_Emblem"),
		EmblemX + 4.0f, EmblemY + 4.0f, EmblemSz - 8.0f, P.EarlyPrimary);

	const float TitleX = EmblemX + EmblemSz + W * 0.010f;
	DrawHeliosFitText(*this, Font, TEXT("Raid Selection"), P.TextPrimary,
		TitleX, H * 0.016f, W * 0.44f, UiScale * 1.72f);
	DrawHeliosFitText(*this, Font,
		TEXT("Select a raid area aboard the Helios Arc — a generation colony ship"),
		P.TextSecondary, TitleX, H * 0.056f, W * 0.56f, UiScale * 0.94f);

	// Top-Right Date Badge + "Helios Arc — Generation Colony Ship" Telemetry Panel (X: 78.0% .. 98.2%)
	const float RightInfoX = W * 0.780f;
	const float RightInfoW = W * 0.202f;

	const float DateW = W * 0.088f;
	const float DateH = H * 0.028f;
	const float DateX = RightInfoX + RightInfoW - DateW;
	const float DateY = H * 0.014f;
	DrawGlassCard(*this, DateX, DateY, DateW, DateH,
		HeliosColor(7, 15, 24, 0.86f), P.HairlineBorder, P.DropShadow, false, 1.0f);
	DrawRect(P.EarlyPrimary, DateX + 8.0f, DateY + DateH * 0.34f, 6.0f, 6.0f);
	DrawHeliosFitText(*this, Font, TEXT("2026-12-16"), P.TextPrimary,
		DateX + 20.0f, DateY + (DateH - Font.GetMaxCharHeight() * UiScale * 0.84f) * 0.44f,
		DateW - 26.0f, UiScale * 0.84f);

	const float TelY = H * 0.050f;
	const float TelH = H * 0.218f;
	DrawGlassCard(*this, RightInfoX, TelY, RightInfoW, TelH,
		HeliosColor(7, 15, 24, 0.88f), P.HairlineBorder, P.DropShadow, true, 1.0f);
	DrawRect(P.Cyan, RightInfoX, TelY, RightInfoW, 2.0f);

	const float TelPad = W * 0.008f;
	DrawHeliosFitText(*this, Font, TEXT("HELIOS ARC"), P.TextPrimary,
		RightInfoX + TelPad, TelY + H * 0.008f, RightInfoW * 0.46f, UiScale * 1.02f);
	DrawHeliosRightText(*this, Font, TEXT("Generation Colony Ship"), P.Cyan,
		RightInfoX + RightInfoW - TelPad, TelY + H * 0.010f, RightInfoW * 0.52f, UiScale * 0.82f);
	DrawRect(P.Divider, RightInfoX + TelPad, TelY + H * 0.036f, RightInfoW - TelPad * 2.0f, 1.0f);

	const FString RaidZonesVal = (AccessibleZoneCount >= 12 || AccessibleZoneCount == 0)
		? FString(TEXT("12 (All Accessible)"))
		: FString::Printf(TEXT("12 (%d Accessible)"), AccessibleZoneCount);
	struct FTelRow { const TCHAR* Label; FString Value; FLinearColor Color; };
	const FTelRow TelRows[] = {
		{ TEXT("Type"),            TEXT("Generation Colony Ship"), P.TextPrimary },
		{ TEXT("Length"),          TEXT("14.2 km"),                P.TextPrimary },
		{ TEXT("Crew (Original)"), TEXT("250,000"),                P.TextPrimary },
		{ TEXT("Status"),          TEXT("Partially Operational"),  P.Amber },
		{ TEXT("Raid Zones"),      RaidZonesVal,                   P.EarlyPrimary }
	};
	const float TelRowStartY = TelY + H * 0.044f;
	const float TelRowStep = (TelH - H * 0.052f) / 5.0f;
	for (int32 RowIdx = 0; RowIdx < UE_ARRAY_COUNT(TelRows); ++RowIdx)
	{
		const float Ry = TelRowStartY + RowIdx * TelRowStep;
		DrawHeliosFitText(*this, Font, TelRows[RowIdx].Label, P.TextSecondary,
			RightInfoX + TelPad, Ry, RightInfoW * 0.46f, UiScale * 0.82f);
		DrawHeliosRightText(*this, Font, TelRows[RowIdx].Value, TelRows[RowIdx].Color,
			RightInfoX + RightInfoW - TelPad, Ry, RightInfoW * 0.52f, UiScale * 0.82f);
	}

	// =========================================================================
	// 2. FLOATING LEFT GLASSMORPHIC SIDEBAR (X: 1.6% .. 14.5%, Y: 9.8% .. 27.5%)
	// =========================================================================
	const float SideX = W * 0.016f;
	const float SideY = H * 0.098f;
	const float SideW = W * 0.129f;
	const float SideH = H * 0.177f;
	DrawGlassCard(*this, SideX, SideY, SideW, SideH,
		P.GlassSidebarBg, P.HairlineBorder, P.DropShadow, true, 1.0f);

	struct FSidebarNavEntry
	{
		const TCHAR* Label;
		const TCHAR* IconAsset;
		int32 HubTabIndex;
		bool bActive;
	};
	const FSidebarNavEntry MainNav[] = {
		{ TEXT("Raid Selection"), TEXT("T_UI_Icon_Nav_Raid"),      0, true  },
		{ TEXT("Loadout"),        TEXT("T_UI_Icon_Nav_Loadout"),   1, false },
		{ TEXT("Stash"),          TEXT("T_UI_Icon_Nav_Stash"),     1, false },
		{ TEXT("Vendor"),         TEXT("T_UI_Icon_Nav_Vendor"),    2, false },
		{ TEXT("Contracts"),      TEXT("T_UI_Icon_Nav_Contracts"), 4, false }
	};

	const float NavPadX = W * 0.005f;
	const float NavStartY = SideY + H * 0.006f;
	const float NavAreaH = SideH * 0.76f;
	const float NavGap = 2.0f;
	const float NavRowH = (NavAreaH - NavGap * 4.0f) / 5.0f;
	for (int32 NavIdx = 0; NavIdx < UE_ARRAY_COUNT(MainNav); ++NavIdx)
	{
		const float Ny = NavStartY + NavIdx * (NavRowH + NavGap);
		const float Nx = SideX + NavPadX;
		const float Nw = SideW - NavPadX * 2.0f;
		const bool bAct = MainNav[NavIdx].bActive;
		const bool bNavHovered = IsCanvasRectHovered(Nx, Ny, Nw, NavRowH);

		if (bAct)
		{
			DrawRect(HeliosColor(16, 185, 129, bNavHovered ? 0.30f : 0.22f), Nx, Ny, Nw, NavRowH);
			DrawHairlineBorder(*this, Nx, Ny, Nw, NavRowH, bNavHovered ? P.EarlyPrimary : P.EarlyBorder, 1.0f);
			DrawRect(P.EarlyPrimary, Nx, Ny, 3.0f, NavRowH);
		}
		else if (bNavHovered)
		{
			DrawRect(HeliosColor(18, 44, 64, 0.88f), Nx, Ny, Nw, NavRowH);
			DrawHairlineBorder(*this, Nx, Ny, Nw, NavRowH, P.Cyan, 1.0f);
			DrawRect(P.Cyan, Nx, Ny, 3.0f, NavRowH);
		}
		else
		{
			DrawRect(HeliosColor(11, 23, 36, 0.56f), Nx, Ny, Nw, NavRowH);
		}

		const float IconSz = FMath::Clamp(NavRowH * 0.64f, 12.0f, 20.0f);
		const float IconY = Ny + (NavRowH - IconSz) * 0.5f;
		DrawIconOrFallback(*this, GetTex(MainNav[NavIdx].IconAsset), MainNav[NavIdx].IconAsset,
			Nx + 8.0f, IconY, IconSz, bAct ? P.EarlyPrimary : (bNavHovered ? P.Cyan : P.TextSecondary));

		const float TextScale = UiScale * 0.84f;
		const float TextY = Ny + (NavRowH - Font.GetMaxCharHeight() * TextScale) * 0.44f;
		DrawHeliosFitText(*this, Font, MainNav[NavIdx].Label,
			bAct ? P.EarlyPrimary : (bNavHovered ? P.TextPrimary : HeliosColor(216, 228, 238, 1.0f)),
			Nx + IconSz + 14.0f, TextY, Nw - IconSz - 20.0f, TextScale);

		FrontendLayout.Add(FBox2D(FVector2D(Nx, Ny), FVector2D(Nx + Nw, Ny + NavRowH)),
			EProximaFrontendHitAction::HubTab, MainNav[NavIdx].HubTabIndex);
	}

	// Compact bottom utility row inside sidebar: Hideout | Factions | Crew | Settings
	const float UtilY = SideY + SideH - H * 0.032f;
	const float UtilH = H * 0.026f;
	struct FUtilTab { const TCHAR* Label; int32 HubTabIndex; };
	const FUtilTab UtilTabs[] = {
		{ TEXT("Hideout"),  3 },
		{ TEXT("Factions"), 4 },
		{ TEXT("Crew"),     5 },
		{ TEXT("Settings"), 6 }
	};
	const float UtilGap = 2.0f;
	const float UtilW = (SideW - NavPadX * 2.0f - UtilGap * 3.0f) / 4.0f;
	for (int32 UIdx = 0; UIdx < UE_ARRAY_COUNT(UtilTabs); ++UIdx)
	{
		const float Ux = SideX + NavPadX + UIdx * (UtilW + UtilGap);
		const bool bUtilHovered = IsCanvasRectHovered(Ux, UtilY, UtilW, UtilH);
		DrawRect(bUtilHovered ? HeliosColor(18, 44, 64, 0.94f) : HeliosColor(10, 22, 34, 0.82f), Ux, UtilY, UtilW, UtilH);
		DrawHairlineBorder(*this, Ux, UtilY, UtilW, UtilH, bUtilHovered ? P.Cyan : P.HairlineBorder, 1.0f);
		const float UTextScale = UiScale * 0.72f;
		DrawHeliosFitText(*this, Font, UtilTabs[UIdx].Label, bUtilHovered ? P.TextPrimary : P.TextSecondary,
			Ux + 2.0f, UtilY + (UtilH - Font.GetMaxCharHeight() * UTextScale) * 0.44f,
			UtilW - 4.0f, UTextScale, true);
		FrontendLayout.Add(FBox2D(FVector2D(Ux, UtilY), FVector2D(Ux + UtilW, UtilY + UtilH)),
			EProximaFrontendHitAction::HubTab, UtilTabs[UIdx].HubTabIndex);
	}

	// =========================================================================
	// 3. CENTER-LEFT PANEL: SHIP OVERVIEW / AREAS (X: 1.6%..75.2%, Y: 29.8%..76.8%)
	// =========================================================================
	const float OverviewX = W * 0.016f;
	const float OverviewY = H * 0.298f;
	const float OverviewW = W * 0.736f;
	const float OverviewH = H * 0.470f;
	DrawGlassCard(*this, OverviewX, OverviewY, OverviewW, OverviewH,
		P.GlassPanelBg, P.HairlineBorder, P.DropShadow, true, 1.0f);

	// Panel Header (Y: 29.8% .. 33.4%)
	const float HeaderH = H * 0.036f;
	DrawRect(HeliosColor(9, 20, 32, 0.90f), OverviewX + 1.0f, OverviewY + 1.0f, OverviewW - 2.0f, HeaderH);
	DrawRect(P.EarlyPrimary, OverviewX + W * 0.010f, OverviewY + HeaderH * 0.34f, 6.0f, HeaderH * 0.32f);
	DrawHeliosFitText(*this, Font, TEXT("SHIP OVERVIEW / AREAS"), P.TextPrimary,
		OverviewX + W * 0.020f, OverviewY + (HeaderH - Font.GetMaxCharHeight() * UiScale * 0.92f) * 0.44f,
		OverviewW * 0.36f, UiScale * 0.92f);

	const FString HeaderRightText = !Frontend.PrimaryMenuFeedback.IsEmpty()
		? Frontend.PrimaryMenuFeedback.Left(92)
		: FString(TEXT("CLICK SECTOR TO INSPECT  ·  DOUBLE-CLICK OR [ENTER] TO DEPLOY"));
	DrawHeliosRightText(*this, Font, HeaderRightText,
		!Frontend.PrimaryMenuFeedback.IsEmpty() ? P.Cyan : P.TextMuted,
		OverviewX + OverviewW - W * 0.012f,
		OverviewY + (HeaderH - Font.GetMaxCharHeight() * UiScale * 0.80f) * 0.46f,
		OverviewW * 0.56f, UiScale * 0.80f);
	DrawRect(P.HairlineBorder, OverviewX, OverviewY + HeaderH, OverviewW, 1.0f);

	// Schematic Body (Y: 33.6% .. 70.8%)
	const float MapX = OverviewX + W * 0.004f;
	const float MapY = H * 0.336f;
	const float MapW = OverviewW - W * 0.008f;
	const float MapH = H * 0.372f;

	if (UTexture2D* SchematicTex = GetCutawayMapTex())
	{
		DrawTextureCover(*this, SchematicTex, MapX, MapY, MapW, MapH, FLinearColor::White);
	}
	else
	{
		DrawProceduralShipSchematic(*this, P, MapX, MapY, MapW, MapH);
	}

	// Subtle dark vignette around schematic edges so nodes pop sharply
	DrawRect(HeliosColor(5, 12, 20, 0.32f), MapX, MapY, MapW, MapH * 0.08f);
	DrawRect(HeliosColor(5, 12, 20, 0.36f), MapX, MapY + MapH * 0.92f, MapW, MapH * 0.08f);

	// Glowing Conduit Lines connecting neighboring sectors
	for (const FProximaHeliosConduit& Conduit : FProximaHeliosMapRegistry::GetConduits())
	{
		const FProximaHeliosSectorNode* FromNode = FProximaHeliosMapRegistry::FindSector(Conduit.FromMapId);
		const FProximaHeliosSectorNode* ToNode = FProximaHeliosMapRegistry::FindSector(Conduit.ToMapId);
		if (!FromNode || !ToNode) { continue; }

		const float X1 = MapX + FromNode->NormX * MapW;
		const float Y1 = MapY + FromNode->NormY * MapH;
		const float X2 = MapX + ToNode->NormX * MapW;
		const float Y2 = MapY + ToNode->NormY * MapH;

		const bool bHighlighted = (SelectedNode && (FromNode->MapId == SelectedNode->MapId || ToNode->MapId == SelectedNode->MapId));
		const FLinearColor OuterGlow = bHighlighted
			? HeliosColor(52, 211, 153, 0.36f)
			: HeliosColor(56, 189, 248, 0.18f);
		const FLinearColor InnerCore = bHighlighted
			? HeliosColor(52, 211, 153, 0.85f)
			: HeliosColor(90, 180, 232, 0.56f);

		DrawLine(X1, Y1, X2, Y2, OuterGlow, bHighlighted ? 4.5f : 3.2f);
		DrawLine(X1, Y1, X2, Y2, InnerCore, bHighlighted ? 1.8f : 1.2f);
	}

	// 12 Interactive Clickable Sector Nodes at exact (NormX, NormY)
	const float PillW = W * 0.099f;
	const float PillH = H * 0.056f;
	UTexture2D* CheckTex = GetTex(TEXT("T_UI_Icon_Check"));
	UTexture2D* LockTex = GetTex(TEXT("T_UI_Icon_Lock"));

	for (const FProximaHeliosSectorNode& Node : FProximaHeliosMapRegistry::GetAllSectors())
	{
		const bool bSelected = (SelectedNode && SelectedNode->MapId == Node.MapId);
		const bool bAccessible = (OperatorLevel >= Node.UnlockLevel);
		FLinearColor TierPrimary, TierBorder;
		GetTierColors(P, Node.Tier, TierPrimary, TierBorder);

		const float CenterX = MapX + Node.NormX * MapW;
		const float CenterY = MapY + Node.NormY * MapH;
		const float Px = FMath::Clamp(CenterX - PillW * 0.5f, MapX + 4.0f, MapX + MapW - PillW - 4.0f);
		const float Py = FMath::Clamp(CenterY - PillH * 0.5f, MapY + 4.0f, MapY + MapH - PillH - 4.0f);
		const bool bHovered = IsCanvasRectHovered(Px, Py, PillW, PillH);

		// Outer glow (enhanced on hover & selection)
		const float GlowPad = bSelected ? (bHovered ? 5.0f : 4.0f) : (bHovered ? 4.0f : 2.0f);
		const float GlowAlpha = bSelected ? (bHovered ? 0.44f : 0.34f) : (bHovered ? 0.32f : 0.14f);
		const FLinearColor GlowColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, GlowAlpha);
		DrawRect(GlowColor, Px - GlowPad, Py - GlowPad, PillW + GlowPad * 2.0f, PillH + GlowPad * 2.0f);

		// Translucent dark glass pill body
		const float BlendFactor = bSelected ? (bHovered ? 0.24f : 0.16f) : (bHovered ? 0.14f : 0.0f);
		const FLinearColor PillBg = BlendFactor > 0.0f
			? FLinearColor(
				FMath::Lerp(P.GlassPillBg.R, TierPrimary.R, BlendFactor),
				FMath::Lerp(P.GlassPillBg.G, TierPrimary.G, BlendFactor),
				FMath::Lerp(P.GlassPillBg.B, TierPrimary.B, BlendFactor),
				0.96f)
			: P.GlassPillBg;
		DrawRect(PillBg, Px, Py, PillW, PillH);
		if (bSelected || bHovered)
		{
			DrawRect(FLinearColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, bHovered ? 0.14f : 0.08f),
				Px + 1.0f, Py + 1.0f, PillW - 2.0f, PillH * 0.42f);
		}

		// Border + double-thickness bright glow & corner brackets when selected or hovered
		DrawHairlineBorder(*this, Px, Py, PillW, PillH,
			(bSelected || bHovered) ? TierPrimary : TierBorder, (bSelected || bHovered) ? 2.0f : 1.0f);
		DrawRect(TierPrimary, Px, Py, (bSelected || bHovered) ? 3.5f : 2.5f, PillH);
		if (bSelected || bHovered)
		{
			DrawCornerBrackets(*this, Px - 3.0f, Py - 3.0f, PillW + 6.0f, PillH + 6.0f,
				bSelected ? TierPrimary : FLinearColor(TierPrimary.R, TierPrimary.G, TierPrimary.B, 0.85f),
				FMath::Clamp(PillH * 0.24f, 6.0f, 12.0f), bSelected ? 2.0f : 1.5f);
		}

		// Sector Icon on the left
		const float NodeIconSz = FMath::Clamp(PillH * 0.50f, 16.0f, 28.0f);
		const float NodeIconX = Px + 7.0f;
		const float NodeIconY = Py + (PillH - NodeIconSz) * 0.5f;
		DrawIconOrFallback(*this, GetTex(Node.SectorIconAssetName), Node.SectorIconAssetName,
			NodeIconX, NodeIconY, NodeIconSz, (bSelected || bHovered) ? P.TextPrimary : TierPrimary);

		// Sector Name (1-2 crisp lines)
		const float NameX = NodeIconX + NodeIconSz + 6.0f;
		const float BadgeAreaW = 18.0f;
		const float NameW = FMath::Max(24.0f, PillW - (NameX - Px) - BadgeAreaW);
		const FString FullName(Node.DisplayName);
		FString Line1, Line2;
		const float NameScale = UiScale * 0.82f;
		if (FullName.Split(TEXT(" "), &Line1, &Line2) && !Line2.IsEmpty())
		{
			const float LineH = Font.GetMaxCharHeight() * NameScale;
			const float TopTextY = Py + (PillH - LineH * 2.0f - 2.0f) * 0.45f;
			DrawHeliosFitText(*this, Font, Line1, (bSelected || bHovered) ? P.TextPrimary : HeliosColor(226, 232, 240, 1.0f),
				NameX, TopTextY, NameW, NameScale);
			DrawHeliosFitText(*this, Font, Line2, (bSelected || bHovered) ? TierPrimary : P.TextSecondary,
				NameX, TopTextY + LineH + 1.0f, NameW, NameScale * 0.94f);
		}
		else
		{
			const float CenterTextY = Py + (PillH - Font.GetMaxCharHeight() * NameScale) * 0.45f;
			DrawHeliosFitText(*this, Font, FullName, (bSelected || bHovered) ? P.TextPrimary : HeliosColor(226, 232, 240, 1.0f),
				NameX, CenterTextY, NameW, NameScale);
		}

		// Bottom-right Checkmark (Accessible) or Lock (Lv. 5+ / Lv. 10+) badge
		const float BadgeSz = FMath::Clamp(PillH * 0.28f, 10.0f, 15.0f);
		const float BadgeX = Px + PillW - BadgeSz - 5.0f;
		const float BadgeY = Py + PillH - BadgeSz - 4.0f;
		if (bAccessible)
		{
			DrawIconOrFallback(*this, CheckTex, TEXT("T_UI_Icon_Check"), BadgeX, BadgeY, BadgeSz, P.EarlyPrimary);
		}
		else
		{
			DrawIconOrFallback(*this, LockTex, TEXT("T_UI_Icon_Lock"), BadgeX, BadgeY, BadgeSz, TierPrimary);
		}

		// Register clickable hit region using exact canonical index
		const int32 CanonicalIdx = FindCanonicalIndex(Node.MapId);
		FrontendLayout.Add(FBox2D(FVector2D(Px, Py), FVector2D(Px + PillW, Py + PillH)),
			EProximaFrontendHitAction::RaidOption, CanonicalIdx);
	}

	// Bottom Legend Strip inside Ship Overview (Y: 71.8% .. 76.0%)
	const float LegendTopY = H * 0.714f;
	DrawRect(P.HairlineBorder, OverviewX, LegendTopY, OverviewW, 1.0f);
	const float LegendY = H * 0.722f;
	const float LegendH = H * 0.036f;
	const float LegendIconSz = FMath::Clamp(LegendH * 0.46f, 11.0f, 16.0f);
	const float LegendTextScale = UiScale * 0.78f;
	const float LegendTextY = LegendY + (LegendH - Font.GetMaxCharHeight() * LegendTextScale) * 0.44f;
	const float LegendIconY = LegendY + (LegendH - LegendIconSz) * 0.5f;

	struct FLegendItem
	{
		const TCHAR* Label;
		FLinearColor Color;
		bool bUseCheck;
		bool bUseLock;
	};
	const FLegendItem LegendItems[] = {
		{ TEXT("Accessible (Raid Now)"),                P.EarlyPrimary, true,  false },
		{ TEXT("Locked (Unlock Progression)"),          P.TextSecondary, false, true },
		{ TEXT("Early Game Area (Ship Access Lv. 1+)"), P.EarlyPrimary, false, false },
		{ TEXT("Mid-Game Area (Ship Access Lv. 5+)"),   P.MidPrimary,   false, false },
		{ TEXT("End-Game Area (Ship Access Lv. 10+)"),  P.EndPrimary,   false, false }
	};
	const float LegendWeights[] = { 0.165f, 0.195f, 0.215f, 0.210f, 0.215f };
	float Lx = OverviewX + W * 0.010f;
	const float LegendTotalW = OverviewW - W * 0.020f;
	for (int32 LIdx = 0; LIdx < UE_ARRAY_COUNT(LegendItems); ++LIdx)
	{
		const float SlotW = LegendTotalW * LegendWeights[LIdx];
		if (LegendItems[LIdx].bUseCheck)
		{
			DrawRect(HeliosColor(16, 185, 129, 0.24f), Lx, LegendIconY, LegendIconSz, LegendIconSz);
			DrawHairlineBorder(*this, Lx, LegendIconY, LegendIconSz, LegendIconSz, P.EarlyPrimary, 1.0f);
			DrawIconOrFallback(*this, CheckTex, TEXT("T_UI_Icon_Check"), Lx + 1.0f, LegendIconY + 1.0f, LegendIconSz - 2.0f, P.EarlyPrimary);
		}
		else if (LegendItems[LIdx].bUseLock)
		{
			DrawIconOrFallback(*this, LockTex, TEXT("T_UI_Icon_Lock"), Lx, LegendIconY, LegendIconSz, P.TextSecondary);
		}
		else
		{
			DrawRect(LegendItems[LIdx].Color, Lx + 1.0f, LegendIconY + 2.0f, LegendIconSz - 2.0f, LegendIconSz - 4.0f);
		}
		DrawHeliosFitText(*this, Font, LegendItems[LIdx].Label, P.TextSecondary,
			Lx + LegendIconSz + 6.0f, LegendTextY, SlotW - LegendIconSz - 10.0f, LegendTextScale);
		Lx += SlotW;
	}

	// =========================================================================
	// 4. CENTER-RIGHT PANEL: SELECTED SECTOR TACTICAL PREVIEW CARD
	//    (X: 76.4% .. 98.4%, Y: 29.8% .. 97.6%)
	// =========================================================================
	const float CardX = W * 0.764f;
	const float CardY = H * 0.298f;
	const float CardW = W * 0.220f;
	const float CardH = H * 0.678f;

	FLinearColor SelTierPrimary = P.EarlyPrimary;
	FLinearColor SelTierBorder = P.EarlyBorder;
	if (SelectedNode)
	{
		GetTierColors(P, SelectedNode->Tier, SelTierPrimary, SelTierBorder);
	}

	DrawGlassCard(*this, CardX, CardY, CardW, CardH,
		P.GlassPanelBg, P.HairlineBorder, P.DropShadow, true, 1.0f);
	DrawRect(SelTierPrimary, CardX, CardY, CardW, 2.0f);

	const float CardPad = W * 0.010f;
	const float InnerX = CardX + CardPad;
	const float InnerW = CardW - CardPad * 2.0f;

	if (SelectedNode)
	{
		FProximaRaidMapOption NativeOption;
		const bool bHasNative = UProximaRaidMapCatalog::TryGetRaidMapOption(SelectedNode->MapId, NativeOption);
		const bool bSelAccessible = bHasNative && NativeOption.bAvailable;

		// Top 16:9 photorealistic interior image (~28% of card)
		const float ImgX = InnerX;
		const float ImgY = CardY + H * 0.012f;
		const float ImgW = InnerW;
		const float ImgH = FMath::Min(CardH * 0.280f, ImgW * (9.0f / 16.0f));

		if (UTexture2D* PreviewTex = GetSectorPreviewTex(SelectedNode->MapId))
		{
			DrawTextureCover(*this, PreviewTex, ImgX, ImgY, ImgW, ImgH, FLinearColor::White);
		}
		else
		{
			DrawProceduralSectorPreview(*this, Font, P, *SelectedNode, ImgX, ImgY, ImgW, ImgH, UiScale);
		}
		// Subtle bottom vignette + hairline frame on preview
		DrawRect(HeliosColor(5, 12, 20, 0.52f), ImgX, ImgY + ImgH * 0.72f, ImgW, ImgH * 0.28f);
		DrawHairlineBorder(*this, ImgX, ImgY, ImgW, ImgH, P.HairlineBorder, 1.0f);

		// Corner tier tag on preview image
		const FString TierTagText = FString::Printf(TEXT("%s  %s"),
			SelectedNode->TagCode,
			SelectedNode->Tier == EProximaRaidProgressionTier::EndGame ? TEXT("END-GAME")
				: SelectedNode->Tier == EProximaRaidProgressionTier::MidGame ? TEXT("MID-GAME")
				: TEXT("EARLY GAME"));
		DrawRect(HeliosColor(5, 12, 20, 0.78f), ImgX + 6.0f, ImgY + 6.0f, ImgW * 0.48f, H * 0.022f);
		DrawRect(SelTierPrimary, ImgX + 6.0f, ImgY + 6.0f, 3.0f, H * 0.022f);
		DrawHeliosFitText(*this, Font, TierTagText, SelTierPrimary,
			ImgX + 13.0f, ImgY + 8.0f, ImgW * 0.44f, UiScale * 0.72f);

		// Sector Icon + Large Sector Name + Glowing ACCESSIBLE / OFFLINE Badge
		float CurY = ImgY + ImgH + H * 0.012f;
		const float HeadIconSz = FMath::Clamp(H * 0.032f, 20.0f, 34.0f);
		DrawIconOrFallback(*this, GetTex(SelectedNode->SectorIconAssetName), SelectedNode->SectorIconAssetName,
			InnerX, CurY, HeadIconSz, SelTierPrimary);

		const float BadgeW = InnerW * 0.34f;
		const float BadgeH = H * 0.028f;
		const float NameMaxW = InnerW - HeadIconSz - BadgeW - 14.0f;
		DrawHeliosFitText(*this, Font, SelectedNode->DisplayName, P.TextPrimary,
			InnerX + HeadIconSz + 8.0f, CurY + 2.0f, NameMaxW, UiScale * 1.18f);

		const FString BadgeText = bSelAccessible ? TEXT("ACCESSIBLE") : TEXT("OFFLINE");
		const FLinearColor BadgeColor = bSelAccessible ? P.EarlyPrimary : P.EndPrimary;
		const FLinearColor BadgeBg = FLinearColor(BadgeColor.R, BadgeColor.G, BadgeColor.B, 0.18f);
		const float BadgeX = InnerX + InnerW - BadgeW;
		const float BadgeY = CurY + 2.0f;
		DrawRect(BadgeBg, BadgeX, BadgeY, BadgeW, BadgeH);
		DrawHairlineBorder(*this, BadgeX, BadgeY, BadgeW, BadgeH, BadgeColor, 1.0f);
		DrawHeliosFitText(*this, Font, BadgeText, BadgeColor,
			BadgeX + 4.0f, BadgeY + (BadgeH - Font.GetMaxCharHeight() * UiScale * 0.74f) * 0.44f,
			BadgeW - 8.0f, UiScale * 0.74f, true);

		CurY += FMath::Max(HeadIconSz, BadgeH) + H * 0.008f;

		// Clean 2-3 line sector description
		const float DescScale = UiScale * 0.82f;
		const float DescStep = Font.GetMaxCharHeight() * DescScale + 3.0f;
		DrawWrappedTextLines(*this, Font, SelectedNode->Description, P.TextSecondary,
			InnerX, CurY, InnerW, DescScale, 3, DescStep);
		CurY += DescStep * 2.4f + H * 0.006f;

		// Horizontal divider
		DrawRect(P.Divider, InnerX, CurY, InnerW, 1.0f);
		CurY += H * 0.008f;

		// 6 Clean Key-Value Telemetry Rows (Threat, Raid Size, Extracts, Verticality, Bosses, Key Loot)
		const FString VerticalityValue = bHasNative
			? FString::Printf(TEXT("%d Decks (%s)"), FMath::Max(3, NativeOption.StoryCount), *NativeOption.SizeLabel)
			: TEXT("3 Decks (0.30 x 0.28 km)");
		const FString ExtractsValue = FString::Printf(TEXT("%d"), SelectedNode->ExtractCount);
		const FString BossesValue = SelectedNode->BossCount == 1
			? FString(TEXT("1 Sector Boss"))
			: FString::Printf(TEXT("%d Sector Bosses"), SelectedNode->BossCount);

		struct FSectorTelemetryRow
		{
			const TCHAR* Label;
			FString Value;
			FLinearColor AccentDot;
			FLinearColor ValueColor;
		};
		const FSectorTelemetryRow Rows[] = {
			{ TEXT("Threat"),      SelectedNode->ThreatLabel,   GetThreatColor(P, SelectedNode->ThreatLabel), GetThreatColor(P, SelectedNode->ThreatLabel) },
			{ TEXT("Raid Size"),   SelectedNode->RaidSizeLabel, P.Cyan,          P.TextPrimary },
			{ TEXT("Extracts"),    ExtractsValue,               P.EarlyPrimary,  P.TextPrimary },
			{ TEXT("Verticality"), VerticalityValue,            P.MidPrimary,    P.TextPrimary },
			{ TEXT("Bosses"),      BossesValue,                 P.EndPrimary,    P.Amber },
			{ TEXT("Key Loot"),    SelectedNode->KeyLoot,       P.Amber,         P.TextPrimary }
		};

		const float BottomBlockTop = CardY + CardH - H * 0.168f;
		const float AvailableRowsH = FMath::Max(H * 0.14f, BottomBlockTop - CurY - H * 0.006f);
		const float RowH = AvailableRowsH / 6.0f;
		const float RowScale = UiScale * 0.80f;

		for (int32 RIdx = 0; RIdx < UE_ARRAY_COUNT(Rows); ++RIdx)
		{
			const float Ry = CurY + RIdx * RowH;
			// Subtle alternating row glass tint + hairline divider
			if (RIdx % 2 == 0)
			{
				DrawRect(HeliosColor(10, 22, 34, 0.56f), InnerX, Ry, InnerW, RowH - 1.0f);
			}
			DrawRect(P.Divider, InnerX, Ry + RowH - 1.0f, InnerW, 1.0f);
			DrawRect(Rows[RIdx].AccentDot, InnerX + 6.0f, Ry + RowH * 0.36f, 5.0f, 5.0f);
			const float TextY = Ry + (RowH - Font.GetMaxCharHeight() * RowScale) * 0.42f;
			DrawHeliosFitText(*this, Font, Rows[RIdx].Label, P.TextSecondary,
				InnerX + 18.0f, TextY, InnerW * 0.34f, RowScale);
			DrawHeliosRightText(*this, Font, Rows[RIdx].Value, Rows[RIdx].ValueColor,
				InnerX + InnerW - 6.0f, TextY, InnerW * 0.60f, RowScale);
		}

		// Compact Loadout Readiness badge (OPERATOR ARMED / UNARMED) + Wallet & [F5] Sync
		const float ReadyY = CardY + CardH - H * 0.162f;
		const float ReadyH = H * 0.024f;
		const bool bArmed = Frontend.bFrontendDataAvailable && Frontend.FrontendProfile.Slots.ContainsByPredicate(
			[](const FProximaFrontendSlot& Slot) { return Slot.SlotId == TEXT("weapon_primary"); });
		const FLinearColor ReadyColor = !Frontend.bFrontendDataAvailable ? P.Cyan : (bArmed ? P.EarlyPrimary : P.Amber);
		const FString ReadyLabel = !Frontend.bFrontendDataAvailable
			? (Frontend.bFrontendRequestPending ? TEXT("LOADOUT SYNCING") : TEXT("STAGING READY"))
			: (bArmed ? TEXT("OPERATOR ARMED") : TEXT("UNARMED"));
		const float ReadyBadgeW = InnerW * 0.44f;
		DrawRect(FLinearColor(ReadyColor.R, ReadyColor.G, ReadyColor.B, 0.16f), InnerX, ReadyY, ReadyBadgeW, ReadyH);
		DrawHairlineBorder(*this, InnerX, ReadyY, ReadyBadgeW, ReadyH, ReadyColor, 1.0f);
		DrawHeliosFitText(*this, Font, ReadyLabel, ReadyColor,
			InnerX + 6.0f, ReadyY + (ReadyH - Font.GetMaxCharHeight() * UiScale * 0.72f) * 0.44f,
			ReadyBadgeW - 10.0f, UiScale * 0.72f, true);

		const FString WalletLine = Beta.Wallet.bLoaded
			? FString::Printf(TEXT("LV %d · %lld CR"), Beta.Wallet.OperatorLevel, static_cast<long long>(Beta.Wallet.Credits))
			: TEXT("[F5] SYNC");
		DrawHeliosRightText(*this, Font, WalletLine, Beta.Wallet.bLoaded ? P.Cyan : P.TextMuted,
			InnerX + InnerW, ReadyY + (ReadyH - Font.GetMaxCharHeight() * UiScale * 0.74f) * 0.44f,
			InnerW - ReadyBadgeW - 8.0f, UiScale * 0.74f);
		FrontendLayout.Add(FBox2D(FVector2D(InnerX + ReadyBadgeW + 4.0f, ReadyY - 2.0f),
			FVector2D(InnerX + InnerW, ReadyY + ReadyH + 2.0f)), EProximaFrontendHitAction::Refresh);

		const float ToggleY = CardY + CardH - H * 0.128f;
		const float ToggleH = H * 0.036f;
		const float ToggleGap = W * 0.006f;
		const float ToggleW = (InnerW - ToggleGap) * 0.5f;

		// [I] INSURE LOADOUT
		const bool bInsured = Beta.Insurance.bLoadoutInsured;
		const bool bInsureHovered = !Beta.bBusy && IsCanvasRectHovered(InnerX, ToggleY, ToggleW, ToggleH);
		FProximaFrontendLayout::DrawHeliosButton(*this, Font, InnerX, ToggleY, ToggleW, ToggleH,
			bInsured ? TEXT("[I] INSURED") : TEXT("[I] INSURE LOADOUT"), UiScale * 0.78f,
			bInsured, bInsureHovered, false, !Beta.bBusy, true);
		if (!Beta.bBusy)
		{
			FrontendLayout.Add(FBox2D(FVector2D(InnerX, ToggleY), FVector2D(InnerX + ToggleW, ToggleY + ToggleH)),
				EProximaFrontendHitAction::InsuranceToggle);
		}

		// [M] QUEUE
		const float QueueX = InnerX + ToggleW + ToggleGap;
		const bool bQueued = Beta.Matchmaking.bInQueue;
		const bool bQueueHovered = !Beta.bBusy && IsCanvasRectHovered(QueueX, ToggleY, ToggleW, ToggleH);
		const FString QueueLabel = bQueued
			? FString::Printf(TEXT("[M] QUEUED (%d)"), Beta.Matchmaking.PlayersQueued)
			: TEXT("[M] QUEUE");
		FProximaFrontendLayout::DrawHeliosButton(*this, Font, QueueX, ToggleY, ToggleW, ToggleH,
			QueueLabel, UiScale * 0.78f, bQueued, bQueueHovered, false, !Beta.bBusy, true);
		if (!Beta.bBusy)
		{
			FrontendLayout.Add(FBox2D(FVector2D(QueueX, ToggleY), FVector2D(QueueX + ToggleW, ToggleY + ToggleH)),
				EProximaFrontendHitAction::MatchmakingToggle);
		}

		// Full-Width Glowing Emerald "SELECT RAID ->" CTA Button
		const float CtaH = H * 0.056f;
		const float CtaY = CardY + CardH - CtaH - H * 0.012f;
		const bool bCanLaunch = bLocalModeRequested && !bUnresolvedTravel &&
			Frontend.bFrontendRaidMapsAvailable && bHasNative && NativeOption.bAvailable;
		const bool bCanRetryCatalog = !Frontend.bFrontendRaidMapsAvailable && !Frontend.bFrontendRequestPending;
		const bool bCtaHovered = (bCanLaunch || bCanRetryCatalog) && IsCanvasRectHovered(InnerX, CtaY, InnerW, CtaH);

		// Soft emerald outer glow (boosted on hover)
		if (bCanLaunch)
		{
			const float GlowPad = bCtaHovered ? 4.5f : 3.0f;
			DrawRect(HeliosColor(16, 185, 129, bCtaHovered ? 0.42f : 0.28f),
				InnerX - GlowPad, CtaY - GlowPad, InnerW + GlowPad * 2.0f, CtaH + GlowPad * 2.0f);
		}
		else if (bCanRetryCatalog && bCtaHovered)
		{
			DrawRect(HeliosColor(56, 189, 248, 0.30f), InnerX - 3.0f, CtaY - 3.0f, InnerW + 6.0f, CtaH + 6.0f);
		}
		DrawRect(bCanLaunch ? (bCtaHovered ? HeliosColor(20, 122, 86, 0.98f) : HeliosColor(14, 92, 66, 0.96f))
			: (bCanRetryCatalog ? (bCtaHovered ? HeliosColor(20, 78, 112, 0.96f) : HeliosColor(14, 58, 86, 0.92f)) : HeliosColor(16, 30, 42, 0.88f)),
			InnerX, CtaY, InnerW, CtaH);
		if (bCanLaunch)
		{
			// Top glossy specular highlight band
			DrawRect(HeliosColor(52, 211, 153, bCtaHovered ? 0.32f : 0.24f), InnerX + 1.0f, CtaY + 1.0f, InnerW - 2.0f, CtaH * 0.42f);
		}
		DrawHairlineBorder(*this, InnerX, CtaY, InnerW, CtaH,
			bCanLaunch ? (bCtaHovered ? P.TextPrimary : P.EarlyPrimary) : (bCanRetryCatalog ? P.Cyan : P.HairlineBorder),
			(bCanLaunch || bCtaHovered) ? 2.0f : 1.0f);

		const FString CtaLabel = bUnresolvedTravel ? TEXT("TRAVEL REQUEST PENDING")
			: !Frontend.bFrontendRaidMapsAvailable
				? (Frontend.bFrontendRequestPending ? TEXT("SYNCING SHIP SECTORS...") : TEXT("SYNC SHIP SECTORS  ->"))
			: !bLocalModeRequested ? TEXT("LOCAL LAUNCH REQUIRES -ProximaLocalRaid")
			: (bHasNative && !NativeOption.bAvailable) ? TEXT("SECTOR MAP NOT COOKED")
			: TEXT("SELECT RAID  ->");

		const float CtaTextScale = UiScale * 1.06f;
		DrawHeliosFitText(*this, Font, CtaLabel,
			bCanLaunch ? P.TextPrimary : (bCanRetryCatalog ? P.Cyan : P.TextSecondary),
			InnerX + 10.0f, CtaY + (CtaH - Font.GetMaxCharHeight() * CtaTextScale) * 0.44f,
			InnerW - 20.0f, CtaTextScale, true);

		if (bCanLaunch)
		{
			FrontendLayout.Add(FBox2D(FVector2D(InnerX, CtaY), FVector2D(InnerX + InnerW, CtaY + CtaH)),
				EProximaFrontendHitAction::RaidLaunch);
		}
		else if (bCanRetryCatalog)
		{
			FrontendLayout.Add(FBox2D(FVector2D(InnerX, CtaY), FVector2D(InnerX + InnerW, CtaY + CtaH)),
				EProximaFrontendHitAction::Refresh);
		}
	}

	// =========================================================================
	// 5. BOTTOM STRIP: AREAS (12) 3-COLUMN TIER DIRECTORY
	//    (X: 1.6% .. 75.2%, Y: 78.2% .. 97.6%)
	// =========================================================================
	const float DirX = W * 0.016f;
	const float DirY = H * 0.782f;
	const float DirW = W * 0.736f;
	const float DirH = H * 0.194f;
	DrawGlassCard(*this, DirX, DirY, DirW, DirH,
		P.GlassPanelBg, P.HairlineBorder, P.DropShadow, true, 1.0f);

	const float DirHeaderH = H * 0.028f;
	DrawHeliosFitText(*this, Font, TEXT("AREAS (12)"), P.TextPrimary,
		DirX + W * 0.010f, DirY + H * 0.005f, DirW * 0.25f, UiScale * 0.90f);
	DrawHeliosRightText(*this, Font,
		TEXT("[Arrows] Cycle Areas   ·   [Enter] Deploy   ·   [I] Insure   ·   [M] Queue   ·   [Esc] Hub"),
		P.TextMuted, DirX + DirW - W * 0.010f, DirY + H * 0.006f, DirW * 0.70f, UiScale * 0.76f);

	const float ColAreaX = DirX + W * 0.008f;
	const float ColAreaY = DirY + DirHeaderH + H * 0.003f;
	const float ColAreaW = DirW - W * 0.016f;
	const float ColAreaH = DirH - DirHeaderH - H * 0.010f;
	const float ColGap = W * 0.008f;
	const float ColW = (ColAreaW - ColGap * 2.0f) / 3.0f;

	struct FTierColumnSpec
	{
		const TCHAR* Title;
		const TCHAR* AccessText;
		EProximaRaidProgressionTier Tier;
		FLinearColor AccentColor;
		FLinearColor BorderColor;
		FName MapIds[4];
	};
	const FTierColumnSpec Columns[3] = {
		{
			TEXT("EARLY GAME"), TEXT("Access: Lv. 1+"),
			EProximaRaidProgressionTier::Beginning, P.EarlyPrimary, P.EarlyBorder,
			{
				FName(TEXT("ship_maintenance_bay")),
				FName(TEXT("ship_transit_concourse")),
				FName(TEXT("ship_reclamation_plant")),
				FName(TEXT("ship_hydroponics_ring"))
			}
		},
		{
			TEXT("MID-GAME"), TEXT("Access: Lv. 5+"),
			EProximaRaidProgressionTier::MidGame, P.MidPrimary, P.MidBorder,
			{
				FName(TEXT("ship_agronomy_vault")),
				FName(TEXT("ship_cargo_spine")),
				FName(TEXT("ship_medbay_quarantine")),
				FName(TEXT("ship_hab_terrace"))
			}
		},
		{
			TEXT("END-GAME"), TEXT("Access: Lv. 10+"),
			EProximaRaidProgressionTier::EndGame, P.EndPrimary, P.EndBorder,
			{
				FName(TEXT("ship_reactor_annulus")),
				FName(TEXT("ship_security_citadel")),
				FName(TEXT("ship_command_deck")),
				FName(TEXT("ship_cryo_vaults"))
			}
		}
	};

	const float ColHeadH = H * 0.026f;
	for (int32 CIdx = 0; CIdx < 3; ++CIdx)
	{
		const FTierColumnSpec& Col = Columns[CIdx];
		const float Cx = ColAreaX + CIdx * (ColW + ColGap);
		const float Cy = ColAreaY;

		DrawGlassCard(*this, Cx, Cy, ColW, ColAreaH,
			P.GlassCardBg, P.HairlineBorder, P.DropShadow, false, 1.0f);
		DrawRect(Col.AccentColor, Cx, Cy, ColW, 2.0f);

		DrawHeliosFitText(*this, Font, Col.Title, Col.AccentColor,
			Cx + 10.0f, Cy + 5.0f, ColW * 0.50f, UiScale * 0.80f);
		DrawHeliosRightText(*this, Font, Col.AccessText, P.TextSecondary,
			Cx + ColW - 10.0f, Cy + 5.0f, ColW * 0.44f, UiScale * 0.76f);
		DrawRect(P.Divider, Cx + 6.0f, Cy + ColHeadH, ColW - 12.0f, 1.0f);

		const float RowsStartY = Cy + ColHeadH + 3.0f;
		const float RowsAvailH = ColAreaH - ColHeadH - 6.0f;
		const float RowGap = 2.0f;
		const float RowH = (RowsAvailH - RowGap * 3.0f) / 4.0f;

		for (int32 RIdx = 0; RIdx < 4; ++RIdx)
		{
			const FProximaHeliosSectorNode* RowNode = FProximaHeliosMapRegistry::FindSector(Col.MapIds[RIdx]);
			if (!RowNode) { continue; }

			const bool bSelected = (SelectedNode && SelectedNode->MapId == RowNode->MapId);
			const bool bRowAccessible = (OperatorLevel >= RowNode->UnlockLevel);
			const float Rx = Cx + 5.0f;
			const float Ry = RowsStartY + RIdx * (RowH + RowGap);
			const float Rw = ColW - 10.0f;
			const bool bRowHovered = IsCanvasRectHovered(Rx, Ry, Rw, RowH);

			if (bSelected)
			{
				DrawRect(FLinearColor(Col.AccentColor.R, Col.AccentColor.G, Col.AccentColor.B, bRowHovered ? 0.30f : 0.22f),
					Rx, Ry, Rw, RowH);
				DrawHairlineBorder(*this, Rx, Ry, Rw, RowH, Col.AccentColor, 1.0f);
				DrawRect(Col.AccentColor, Rx, Ry, 3.0f, RowH);
			}
			else if (bRowHovered)
			{
				DrawRect(FLinearColor(Col.AccentColor.R, Col.AccentColor.G, Col.AccentColor.B, 0.14f),
					Rx, Ry, Rw, RowH);
				DrawHairlineBorder(*this, Rx, Ry, Rw, RowH, Col.AccentColor, 1.0f);
				DrawRect(Col.AccentColor, Rx, Ry, 2.5f, RowH);
			}
			else
			{
				DrawRect(HeliosColor(7, 16, 26, 0.68f), Rx, Ry, Rw, RowH);
			}

			const float RIconSz = FMath::Clamp(RowH * 0.62f, 11.0f, 18.0f);
			const float RIconY = Ry + (RowH - RIconSz) * 0.5f;
			DrawIconOrFallback(*this, GetTex(RowNode->SectorIconAssetName), RowNode->SectorIconAssetName,
				Rx + 7.0f, RIconY, RIconSz, (bSelected || bRowHovered) ? P.TextPrimary : Col.AccentColor);

			const float RTextScale = UiScale * 0.80f;
			const float RTextY = Ry + (RowH - Font.GetMaxCharHeight() * RTextScale) * 0.44f;
			DrawHeliosFitText(*this, Font, RowNode->DisplayName,
				(bSelected || bRowHovered) ? P.TextPrimary : HeliosColor(203, 213, 225, 1.0f),
				Rx + RIconSz + 13.0f, RTextY, Rw - RIconSz - 42.0f, RTextScale);

			const float StatusSz = FMath::Clamp(RowH * 0.50f, 10.0f, 14.0f);
			const float StatusY = Ry + (RowH - StatusSz) * 0.5f;
			if (bRowAccessible)
			{
				DrawIconOrFallback(*this, CheckTex, TEXT("T_UI_Icon_Check"),
					Rx + Rw - StatusSz - 7.0f, StatusY, StatusSz, P.EarlyPrimary);
			}
			else
			{
				const FString LvBadge = FString::Printf(TEXT("Lv.%d+"), RowNode->UnlockLevel);
				const float LvScale = UiScale * 0.68f;
				const float LvY = Ry + (RowH - Font.GetMaxCharHeight() * LvScale) * 0.45f;
				DrawHeliosRightText(*this, Font, LvBadge, Col.AccentColor,
					Rx + Rw - StatusSz - 11.0f, LvY, 36.0f, LvScale);
				DrawIconOrFallback(*this, LockTex, TEXT("T_UI_Icon_Lock"),
					Rx + Rw - StatusSz - 6.0f, StatusY, StatusSz, Col.AccentColor);
			}

			const int32 CanonicalIdx = FindCanonicalIndex(RowNode->MapId);
			FrontendLayout.Add(FBox2D(FVector2D(Rx, Ry), FVector2D(Rx + Rw, Ry + RowH)),
				EProximaFrontendHitAction::RaidOption, CanonicalIdx);
		}
	}
}
