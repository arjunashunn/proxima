#include "UI/ProximaFrontendLayout.h"

#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "GameFramework/HUD.h"
#include "UI/ProximaFrontendData.h"
#include "UI/ProximaFrontendIcons.h"

namespace
{
	FString FitCardText(AHUD& HUD, UFont& Font, const FString& Text, float MaxWidth, float Scale)
	{
		FString Value = Text.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		float Width = 0.0f;
		float Height = 0.0f;
		HUD.GetTextSize(Value, Width, Height, &Font, Scale);
		if (Width <= MaxWidth) { return Value; }
		while (!Value.IsEmpty())
		{
			Value = Value.LeftChop(1);
			HUD.GetTextSize(Value + TEXT("..."), Width, Height, &Font, Scale);
			if (Width <= MaxWidth) { return Value + TEXT("..."); }
		}
		return FString();
	}

	FLinearColor HeliosSRGB(uint8 R, uint8 G, uint8 B, float A = 1.0f)
	{
		FLinearColor Color = FLinearColor::FromSRGBColor(FColor(R, G, B, 255));
		Color.A = A;
		return Color;
	}

	void DrawHairlineBox(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& Color, float Thickness = 1.0f)
	{
		HUD.DrawRect(Color, X, Y, W, Thickness);
		HUD.DrawRect(Color, X, Y + H - Thickness, W, Thickness);
		HUD.DrawRect(Color, X, Y, Thickness, H);
		HUD.DrawRect(Color, X + W - Thickness, Y, Thickness, H);
	}

	void DrawPanelCornerTicks(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& Color, float ArmLen = 8.0f, float Thickness = 1.5f)
	{
		const float Arm = FMath::Min(ArmLen, FMath::Min(W, H) * 0.25f);
		if (Arm < 3.0f) { return; }
		HUD.DrawRect(Color, X, Y, Arm, Thickness);
		HUD.DrawRect(Color, X, Y, Thickness, Arm);
		HUD.DrawRect(Color, X + W - Arm, Y, Arm, Thickness);
		HUD.DrawRect(Color, X + W - Thickness, Y, Thickness, Arm);
		HUD.DrawRect(Color, X, Y + H - Thickness, Arm, Thickness);
		HUD.DrawRect(Color, X, Y + H - Arm, Thickness, Arm);
		HUD.DrawRect(Color, X + W - Arm, Y + H - Thickness, Arm, Thickness);
		HUD.DrawRect(Color, X + W - Thickness, Y + H - Arm, Thickness, Arm);
	}

	void DrawFittedLine(AHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxWidth, float DesiredScale, bool bCenterX = false)
	{
		FString Clean = Text.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		if (Clean.IsEmpty()) { return; }
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Clean, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxWidth > 8.0f)
			? FMath::Min(DesiredScale, MaxWidth / Tw) : DesiredScale;
		const float DrawX = bCenterX ? (X + FMath::Max(0.0f, (MaxWidth - Tw * FitScale) * 0.5f)) : X;
		HUD.DrawText(Clean, Color, DrawX, Y, &Font, FitScale);
	}

	UTexture2D* ResolveLayoutItemIcon(const UProximaFrontendIconRegistry* Icons,
		const FProximaFrontendProfile& Profile, const FString& DefinitionId, const FString& Category)
	{
		if (!Icons)
		{
			return nullptr;
		}
		if (UTexture2D* Icon = Icons->Resolve(Profile, DefinitionId))
		{
			return Icon;
		}
		if (UTexture2D* RaidIcon = Icons->ResolveForRaidDefinition(FName(*DefinitionId)))
		{
			return RaidIcon;
		}
		return Icons->ResolveExtendedItemIcon(DefinitionId, Category);
	}
}

void FProximaFrontendLayout::Reset()
{
	HitRegions.Reset();
	PreviewViewportBounds = FBox2D(ForceInit);
	CanvasSize = FVector2D::ZeroVector;
	PageTag = INDEX_NONE;
	ModeTag = INDEX_NONE;
}

void FProximaFrontendLayout::SetMousePosition(const FVector2D& CanvasPos)
{
	if (CanvasPos.ContainsNaN())
	{
		ClearMousePosition();
		return;
	}
	LastCanvasMousePos = CanvasPos;
	bHasCanvasMousePos = true;
}

void FProximaFrontendLayout::ClearMousePosition()
{
	LastCanvasMousePos = FVector2D(-1.0, -1.0);
	bHasCanvasMousePos = false;
}

bool FProximaFrontendLayout::IsHovered(const FBox2D& Bounds) const
{
	return bHasCanvasMousePos && Bounds.bIsValid && Bounds.IsInside(LastCanvasMousePos);
}

bool FProximaFrontendLayout::IsHoveredRect(float X, float Y, float W, float H) const
{
	return bHasCanvasMousePos && W > 0.0f && H > 0.0f &&
		LastCanvasMousePos.X >= X && LastCanvasMousePos.X <= X + W &&
		LastCanvasMousePos.Y >= Y && LastCanvasMousePos.Y <= Y + H;
}

void FProximaFrontendLayout::DrawHeliosPanel(AHUD& HUD, float X, float Y, float W, float H,
	const FLinearColor& BgColor, const FLinearColor& BorderColor,
	const FLinearColor& AccentTopColor, bool bCornerTicks)
{
	if (W <= 2.0f || H <= 2.0f) { return; }
	const FLinearColor DropShadow = HeliosSRGB(2, 6, 11, 0.58f);
	HUD.DrawRect(DropShadow, X + 4.0f, Y + 5.0f, W, H);
	HUD.DrawRect(BgColor, X, Y, W, H);
	// Subtle top glass specular sheen
	HUD.DrawRect(FLinearColor(0.55f, 0.85f, 0.96f, 0.045f), X + 1.0f, Y + 1.0f, W - 2.0f, FMath::Min(H * 0.28f, 34.0f));
	DrawHairlineBox(HUD, X, Y, W, H, BorderColor, 1.0f);
	if (AccentTopColor.A > 0.01f)
	{
		HUD.DrawRect(AccentTopColor, X, Y, W, 2.0f);
	}
	if (bCornerTicks)
	{
		const FLinearColor TickCol = AccentTopColor.A > 0.01f
			? FLinearColor(AccentTopColor.R, AccentTopColor.G, AccentTopColor.B, 0.82f)
			: FLinearColor(BorderColor.R, BorderColor.G, BorderColor.B, 0.95f);
		DrawPanelCornerTicks(HUD, X, Y, W, H, TickCol, 8.0f, 1.5f);
	}
}

void FProximaFrontendLayout::DrawHeliosButton(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
	const FString& Label, float Scale, bool bSelected, bool bHovered,
	bool bPrimaryCta, bool bEnabled, bool bCenterText)
{
	if (W <= 4.0f || H <= 4.0f) { return; }
	const FLinearColor Emerald = HeliosSRGB(56, 224, 142, 1.0f);       // #38E08E
	const FLinearColor EmeraldDeep = HeliosSRGB(16, 185, 129, 1.0f);   // #10B981
	const FLinearColor Cyan = HeliosSRGB(75, 226, 245, 1.0f);          // #4BE2F5
	const FLinearColor Hairline = HeliosSRGB(33, 66, 82, 0.92f);       // #214252
	const FLinearColor TextPrimary = HeliosSRGB(241, 245, 249, 1.0f);
	const FLinearColor TextMuted = HeliosSRGB(120, 142, 158, 0.92f);

	const bool bActiveHover = bEnabled && bHovered;
	const bool bHighlight = bEnabled && (bSelected || bPrimaryCta);

	// Outer glow on hover or primary CTA
	if (bEnabled && (bPrimaryCta || bActiveHover || bSelected))
	{
		const FLinearColor GlowCol = (bPrimaryCta || bSelected)
			? FLinearColor(EmeraldDeep.R, EmeraldDeep.G, EmeraldDeep.B, bActiveHover ? 0.34f : 0.20f)
			: FLinearColor(Cyan.R, Cyan.G, Cyan.B, 0.22f);
		const float Pad = bActiveHover ? 3.0f : 2.0f;
		HUD.DrawRect(GlowCol, X - Pad, Y - Pad, W + Pad * 2.0f, H + Pad * 2.0f);
	}

	// Glassmorphic fill
	FLinearColor Fill;
	if (!bEnabled)
	{
		Fill = HeliosSRGB(8, 17, 25, 0.80f);
	}
	else if (bPrimaryCta)
	{
		Fill = bActiveHover ? HeliosSRGB(20, 118, 84, 0.97f) : HeliosSRGB(14, 92, 66, 0.96f);
	}
	else if (bSelected)
	{
		Fill = bActiveHover ? HeliosSRGB(18, 72, 68, 0.97f) : HeliosSRGB(14, 56, 54, 0.95f);
	}
	else if (bActiveHover)
	{
		Fill = HeliosSRGB(18, 44, 62, 0.96f);
	}
	else
	{
		Fill = HeliosSRGB(10, 23, 34, 0.92f);
	}
	HUD.DrawRect(Fill, X, Y, W, H);

	// Top specular highlight sheen band
	if (bEnabled)
	{
		const float SheenAlpha = bPrimaryCta ? (bActiveHover ? 0.28f : 0.20f)
			: (bActiveHover ? 0.14f : 0.06f);
		const FLinearColor SheenCol = (bPrimaryCta || bSelected)
			? FLinearColor(Emerald.R, Emerald.G, Emerald.B, SheenAlpha)
			: FLinearColor(Cyan.R, Cyan.G, Cyan.B, SheenAlpha);
		HUD.DrawRect(SheenCol, X + 1.0f, Y + 1.0f, W - 2.0f, H * 0.42f);
	}

	// Crisp border
	const FLinearColor BorderCol = !bEnabled ? HeliosSRGB(22, 42, 54, 0.72f)
		: bPrimaryCta ? Emerald
		: bSelected ? (bActiveHover ? TextPrimary : Emerald)
		: bActiveHover ? Cyan
		: Hairline;
	DrawHairlineBox(HUD, X, Y, W, H, BorderCol, (bPrimaryCta || bActiveHover || bSelected) ? 1.5f : 1.0f);

	// Left accent bar + subtle bottom accent glow
	const FLinearColor AccentBar = !bEnabled ? HeliosSRGB(28, 48, 60, 0.60f)
		: (bHighlight ? Emerald : (bActiveHover ? Cyan : HeliosSRGB(44, 96, 122, 0.90f)));
	HUD.DrawRect(AccentBar, X, Y, bHighlight || bActiveHover ? 3.5f : 2.5f, H);
	if (bEnabled && (bPrimaryCta || bActiveHover || bSelected))
	{
		HUD.DrawRect(FLinearColor(AccentBar.R, AccentBar.G, AccentBar.B, 0.75f), X, Y + H - 2.0f, W, 2.0f);
	}

	const FLinearColor TextCol = !bEnabled ? TextMuted
		: bPrimaryCta ? TextPrimary
		: (bSelected ? (bActiveHover ? TextPrimary : Emerald) : (bActiveHover ? TextPrimary : HeliosSRGB(226, 236, 244, 1.0f)));
	const float PadX = bCenterText ? 8.0f : 12.0f;
	const float MaxTextW = FMath::Max(16.0f, W - PadX * 2.0f);
	float Tw = 0.0f, Th = 0.0f;
	HUD.GetTextSize(Label, Tw, Th, &Font);
	const float FitScale = (Tw > 0.0f && MaxTextW > 8.0f) ? FMath::Min(Scale, MaxTextW / Tw) : Scale;
	const float TextY = Y + (H - Font.GetMaxCharHeight() * FitScale) * 0.44f;
	DrawFittedLine(HUD, Font, Label, TextCol, X + PadX, TextY, MaxTextW, FitScale, bCenterText);
}

void FProximaFrontendLayout::DrawHeliosSelector(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
	const FString& Label, const FString& ValueText, float Scale, bool bSelected,
	bool bHovered, int32 HoverSide, FBox2D& OutLeftHit, FBox2D& OutRightHit, bool bEnabled)
{
	OutLeftHit = FBox2D(ForceInit);
	OutRightHit = FBox2D(ForceInit);
	if (W <= 16.0f || H <= 8.0f) { return; }

	const FLinearColor Emerald = HeliosSRGB(56, 224, 142, 1.0f);
	const FLinearColor Cyan = HeliosSRGB(75, 226, 245, 1.0f);
	const FLinearColor Hairline = HeliosSRGB(33, 66, 82, 0.90f);
	const FLinearColor TextPrimary = HeliosSRGB(238, 245, 250, 1.0f);
	const FLinearColor TextMuted = HeliosSRGB(130, 152, 168, 0.95f);

	const bool bRowHighlight = bEnabled && (bSelected || bHovered);
	const FLinearColor RowBg = !bEnabled ? HeliosSRGB(8, 17, 25, 0.78f)
		: bSelected ? HeliosSRGB(14, 48, 52, 0.94f)
		: bHovered ? HeliosSRGB(14, 34, 48, 0.92f)
		: HeliosSRGB(9, 20, 30, 0.88f);
	HUD.DrawRect(RowBg, X, Y, W, H);
	DrawHairlineBox(HUD, X, Y, W, H, bSelected ? Emerald : (bHovered ? Cyan : Hairline), bRowHighlight ? 1.5f : 1.0f);
	HUD.DrawRect(!bEnabled ? Hairline : (bSelected ? Emerald : (bHovered ? Cyan : HeliosSRGB(38, 82, 102, 0.85f))),
		X, Y, bRowHighlight ? 3.5f : 2.0f, H);

	const float LabelW = W * 0.48f;
	const float CtrlX = X + LabelW + 6.0f;
	const float CtrlW = W - LabelW - 14.0f;
	const float CtrlH = FMath::Max(16.0f, H - 6.0f);
	const float CtrlY = Y + (H - CtrlH) * 0.5f;

	const float LabelY = Y + (H - Font.GetMaxCharHeight() * Scale) * 0.44f;
	DrawFittedLine(HUD, Font, Label, !bEnabled ? TextMuted : (bSelected ? Emerald : TextPrimary),
		X + 12.0f, LabelY, LabelW - 14.0f, Scale, false);

	// Stepper container with clickable < and > chevron boxes
	const float ChevW = FMath::Clamp(CtrlH * 1.05f, 22.0f, 34.0f);
	const float LeftX = CtrlX;
	const float RightX = CtrlX + CtrlW - ChevW;
	const float ValX = LeftX + ChevW + 4.0f;
	const float ValW = FMath::Max(24.0f, RightX - ValX - 4.0f);

	// Value pill backdrop
	HUD.DrawRect(HeliosSRGB(6, 14, 22, 0.92f), ValX, CtrlY, ValW, CtrlH);
	DrawHairlineBox(HUD, ValX, CtrlY, ValW, CtrlH, Hairline, 1.0f);
	const float ValScale = Scale * 0.94f;
	const float ValY = CtrlY + (CtrlH - Font.GetMaxCharHeight() * ValScale) * 0.44f;
	DrawFittedLine(HUD, Font, ValueText, !bEnabled ? TextMuted : (bSelected ? TextPrimary : Cyan),
		ValX + 6.0f, ValY, ValW - 12.0f, ValScale, true);

	auto DrawChevron = [&](float Cx, const TCHAR* Glyph, bool bSideHover)
	{
		const bool bGlow = bEnabled && bSideHover;
		if (bGlow)
		{
			HUD.DrawRect(FLinearColor(Emerald.R, Emerald.G, Emerald.B, 0.28f), Cx - 2.0f, CtrlY - 2.0f, ChevW + 4.0f, CtrlH + 4.0f);
		}
		HUD.DrawRect(!bEnabled ? HeliosSRGB(8, 16, 24, 0.72f)
			: bGlow ? HeliosSRGB(18, 98, 72, 0.98f)
			: (bSelected ? HeliosSRGB(14, 44, 52, 0.95f) : HeliosSRGB(11, 26, 38, 0.92f)),
			Cx, CtrlY, ChevW, CtrlH);
		DrawHairlineBox(HUD, Cx, CtrlY, ChevW, CtrlH,
			!bEnabled ? Hairline : (bGlow ? Emerald : (bSelected ? Cyan : Hairline)), bGlow ? 1.5f : 1.0f);
		const float GScale = Scale * 1.02f;
		const float GY = CtrlY + (CtrlH - Font.GetMaxCharHeight() * GScale) * 0.44f;
		DrawFittedLine(HUD, Font, Glyph, !bEnabled ? TextMuted : (bGlow ? TextPrimary : (bSelected ? Emerald : Cyan)),
			Cx, GY, ChevW, GScale, true);
	};

	DrawChevron(LeftX, TEXT("<"), HoverSide < 0);
	DrawChevron(RightX, TEXT(">"), HoverSide > 0);

	if (bEnabled)
	{
		OutLeftHit = FBox2D(FVector2D(LeftX, CtrlY), FVector2D(LeftX + ChevW, CtrlY + CtrlH));
		OutRightHit = FBox2D(FVector2D(RightX, CtrlY), FVector2D(RightX + ChevW, CtrlY + CtrlH));
	}
}

void FProximaFrontendLayout::DrawHeliosToggle(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
	const FString& Label, bool bOn, float Scale, bool bSelected, bool bHovered,
	FBox2D& OutToggleHit, bool bEnabled)
{
	OutToggleHit = FBox2D(ForceInit);
	if (W <= 16.0f || H <= 8.0f) { return; }

	const FLinearColor Emerald = HeliosSRGB(56, 224, 142, 1.0f);
	const FLinearColor EmeraldDeep = HeliosSRGB(16, 185, 129, 1.0f);
	const FLinearColor Cyan = HeliosSRGB(75, 226, 245, 1.0f);
	const FLinearColor Hairline = HeliosSRGB(33, 66, 82, 0.90f);
	const FLinearColor TextPrimary = HeliosSRGB(238, 245, 250, 1.0f);
	const FLinearColor TextMuted = HeliosSRGB(130, 152, 168, 0.95f);

	const bool bRowHighlight = bEnabled && (bSelected || bHovered);
	const FLinearColor RowBg = !bEnabled ? HeliosSRGB(8, 17, 25, 0.78f)
		: bSelected ? HeliosSRGB(14, 48, 52, 0.94f)
		: bHovered ? HeliosSRGB(14, 34, 48, 0.92f)
		: HeliosSRGB(9, 20, 30, 0.88f);
	HUD.DrawRect(RowBg, X, Y, W, H);
	DrawHairlineBox(HUD, X, Y, W, H, bSelected ? Emerald : (bHovered ? Cyan : Hairline), bRowHighlight ? 1.5f : 1.0f);
	HUD.DrawRect(!bEnabled ? Hairline : (bSelected ? Emerald : (bHovered ? Cyan : HeliosSRGB(38, 82, 102, 0.85f))),
		X, Y, bRowHighlight ? 3.5f : 2.0f, H);

	const float LabelY = Y + (H - Font.GetMaxCharHeight() * Scale) * 0.44f;
	DrawFittedLine(HUD, Font, Label, !bEnabled ? TextMuted : (bSelected ? Emerald : TextPrimary),
		X + 12.0f, LabelY, W * 0.62f, Scale, false);

	// Pill switch on the right
	const float PillH = FMath::Clamp(H * 0.58f, 16.0f, 24.0f);
	const float PillW = PillH * 2.15f;
	const float PillX = X + W - PillW - 12.0f;
	const float PillY = Y + (H - PillH) * 0.5f;

	// State text left of pill
	const float StateScale = Scale * 0.88f;
	const float StateY = Y + (H - Font.GetMaxCharHeight() * StateScale) * 0.44f;
	const FString StateText = !bEnabled ? TEXT("UNAVAILABLE") : (bOn ? TEXT("ON") : TEXT("OFF"));
	DrawFittedLine(HUD, Font, StateText, !bEnabled ? TextMuted : (bOn ? Emerald : TextMuted),
		PillX - 92.0f, StateY, 84.0f, StateScale, true);

	if (bEnabled && (bOn || bHovered))
	{
		HUD.DrawRect(FLinearColor(bOn ? EmeraldDeep.R : Cyan.R, bOn ? EmeraldDeep.G : Cyan.G, bOn ? EmeraldDeep.B : Cyan.B,
			bHovered ? 0.30f : 0.16f), PillX - 2.0f, PillY - 2.0f, PillW + 4.0f, PillH + 4.0f);
	}
	HUD.DrawRect(!bEnabled ? HeliosSRGB(10, 18, 26, 0.80f)
		: bOn ? HeliosSRGB(14, 98, 70, 0.96f)
		: HeliosSRGB(16, 28, 38, 0.94f),
		PillX, PillY, PillW, PillH);
	DrawHairlineBox(HUD, PillX, PillY, PillW, PillH,
		!bEnabled ? Hairline : (bOn ? Emerald : (bHovered ? Cyan : Hairline)), 1.5f);

	const float ThumbPad = 3.0f;
	const float ThumbSz = FMath::Max(8.0f, PillH - ThumbPad * 2.0f);
	const float ThumbX = bOn ? (PillX + PillW - ThumbSz - ThumbPad) : (PillX + ThumbPad);
	const float ThumbY = PillY + ThumbPad;
	HUD.DrawRect(!bEnabled ? TextMuted : (bOn ? TextPrimary : HeliosSRGB(148, 170, 186, 0.95f)),
		ThumbX, ThumbY, ThumbSz, ThumbSz);

	if (bEnabled)
	{
		OutToggleHit = FBox2D(FVector2D(PillX - 6.0f, Y + 1.0f), FVector2D(X + W - 2.0f, Y + H - 1.0f));
	}
}

void FProximaFrontendLayout::DrawAspectFitItemIcon(AHUD& HUD, UFont& Font, UTexture2D* Icon,
	const FString& DefinitionId, const FString& CategoryHint,
	float X, float Y, float BoxW, float BoxH)
{
	if (BoxW <= 4.0f || BoxH <= 4.0f) { return; }
	const FLinearColor FrameBg = HeliosSRGB(6, 14, 22, 0.94f);
	const FLinearColor Hairline = HeliosSRGB(33, 66, 82, 0.88f);
	const FLinearColor Cyan = HeliosSRGB(75, 226, 245, 0.85f);

	HUD.DrawRect(FrameBg, X, Y, BoxW, BoxH);
	DrawHairlineBox(HUD, X, Y, BoxW, BoxH, Hairline, 1.0f);
	HUD.DrawRect(Cyan, X, Y, BoxW, 2.0f);

	if (IsValid(Icon))
	{
		const float Pad = FMath::Max(3.0f, FMath::Min(BoxW, BoxH) * 0.08f);
		const float AvailW = FMath::Max(4.0f, BoxW - Pad * 2.0f);
		const float AvailH = FMath::Max(4.0f, BoxH - Pad * 2.0f);
		const float TexW = static_cast<float>(FMath::Max(1, Icon->GetSizeX()));
		const float TexH = static_cast<float>(FMath::Max(1, Icon->GetSizeY()));
		const float FitScale = FMath::Min(AvailW / TexW, AvailH / TexH);
		const float DrawW = TexW * FitScale;
		const float DrawH = TexH * FitScale;
		const float DrawX = X + (BoxW - DrawW) * 0.5f;
		const float DrawY = Y + (BoxH - DrawH) * 0.5f;
		HUD.DrawTexture(Icon, DrawX, DrawY, DrawW, DrawH,
			0.0f, 0.0f, 1.0f, 1.0f, FLinearColor::White, BLEND_Translucent);
		return;
	}

	const float BadgeSz = FMath::Min(BoxW, BoxH);
	UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, nullptr, DefinitionId, CategoryHint,
		X + (BoxW - BadgeSz) * 0.5f, Y + (BoxH - BadgeSz) * 0.5f, BadgeSz);
}

void FProximaFrontendLayout::Add(const FBox2D& Bounds, EProximaFrontendHitAction Action, int32 Index)
{
	if (Bounds.bIsValid && Bounds.Max.X > Bounds.Min.X && Bounds.Max.Y > Bounds.Min.Y)
	{
		HitRegions.Add({ Bounds, Action, Index });
	}
}

const FProximaFrontendHitRegion* FProximaFrontendLayout::HitTest(const FVector2D& Point) const
{
	for (int32 Index = HitRegions.Num() - 1; Index >= 0; --Index)
	{
		if (HitRegions[Index].Bounds.IsInside(Point))
		{
			return &HitRegions[Index];
		}
	}
	return nullptr;
}

bool FProximaFrontendLayout::IsCurrent(int32 Page, int32 Mode) const
{
	return CanvasSize.X > 0.0 && CanvasSize.Y > 0.0 && PageTag == Page && ModeTag == Mode;
}

bool FProximaFrontendLayout::ViewportToCanvas(const FVector2D& Mouse, const FVector2D& Viewport,
	const FVector2D& Origin, const FVector2D& PlayerSize, const FVector2D& Canvas, FVector2D& Out)
{
	if (Mouse.ContainsNaN() || Viewport.ContainsNaN() || Origin.ContainsNaN() ||
		PlayerSize.ContainsNaN() || Canvas.ContainsNaN() ||
		Viewport.X <= 0.0 || Viewport.Y <= 0.0 || PlayerSize.X <= 0.0 || PlayerSize.Y <= 0.0 ||
		Canvas.X <= 0.0 || Canvas.Y <= 0.0)
	{
		return false;
	}
	const FVector2D Local = Mouse - Origin * Viewport;
	const FVector2D Extent = PlayerSize * Viewport;
	if (Local.X < 0.0 || Local.Y < 0.0 || Local.X >= Extent.X || Local.Y >= Extent.Y)
	{
		return false;
	}
	Out = FVector2D(Local.X * Canvas.X / Extent.X, Local.Y * Canvas.Y / Extent.Y);
	return true;
}

void FProximaFrontendLayout::DrawShell(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	bool bTranslucentOverlay, UTexture2D* EmblemTexture)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	auto SRGB = [](uint8 R, uint8 G, uint8 B, float A) -> FLinearColor
	{
		FLinearColor C = FLinearColor::FromSRGBColor(FColor(R, G, B, 255));
		C.A = A;
		return C;
	};
	const FLinearColor DeepSpace = SRGB(6, 14, 21, bTranslucentOverlay ? 0.74f : 0.85f);   // #060E15
	const FLinearColor GlassPanel = SRGB(10, 23, 34, 0.92f);                               // #0A1722
	const FLinearColor TopBarBg = SRGB(6, 14, 21, 0.95f);                                  // #060E15
	const FLinearColor Emerald = SRGB(56, 224, 142, 1.0f);                                 // #38E08E
	const FLinearColor Cyan = SRGB(75, 226, 245, 1.0f);                                    // #4BE2F5
	const FLinearColor HairlineBorder = SRGB(33, 66, 82, 0.94f);                           // #214252

	// Helios Arc deep-space translucent vignette backdrop.
	HUD.DrawRect(DeepSpace, 0.0f, 0.0f, W, H);
	HUD.DrawRect(SRGB(3, 8, 14, 0.42f), 0.0f, 0.0f, W, H * 0.10f);
	HUD.DrawRect(SRGB(3, 8, 14, 0.48f), 0.0f, H * 0.88f, W, H * 0.12f);
	HUD.DrawRect(SRGB(3, 8, 14, 0.30f), 0.0f, 0.0f, W * 0.045f, H);
	HUD.DrawRect(SRGB(3, 8, 14, 0.30f), W * 0.955f, 0.0f, W * 0.045f, H);

	// Top Helios Arc shipboard telemetry bar with emblem & crisp 1px teal border.
	const float TopBarH = H * 0.056f;
	HUD.DrawRect(TopBarBg, 0.0f, 0.0f, W, TopBarH);
	HUD.DrawRect(HairlineBorder, 0.0f, TopBarH, W, 1.0f);
	const float EmblemSz = FMath::Clamp(TopBarH * 0.68f, 22.0f, 34.0f);
	const float EmblemX = W * 0.050f;
	const float EmblemY = (TopBarH - EmblemSz) * 0.5f;
	if (EmblemTexture)
	{
		HUD.DrawTexture(EmblemTexture, EmblemX, EmblemY, EmblemSz, EmblemSz,
			0.0f, 0.0f, 1.0f, 1.0f, FLinearColor::White, BLEND_Translucent);
	}
	else
	{
		const float Cx = EmblemX + EmblemSz * 0.5f;
		const float Cy = EmblemY + EmblemSz * 0.5f;
		const float R = EmblemSz * 0.42f;
		HUD.DrawLine(Cx, Cy - R, Cx + R, Cy, Cyan, 1.6f);
		HUD.DrawLine(Cx + R, Cy, Cx, Cy + R, Cyan, 1.6f);
		HUD.DrawLine(Cx, Cy + R, Cx - R, Cy, Cyan, 1.6f);
		HUD.DrawLine(Cx - R, Cy, Cx, Cy - R, Cyan, 1.6f);
		HUD.DrawRect(Emerald, Cx - 2.0f, Cy - 2.0f, 4.0f, 4.0f);
	}
	DrawFittedLine(HUD, Font, TEXT("HELIOS ARC  //  GENERATION COLONY SHIP OPERATIONS"), Cyan,
		EmblemX + EmblemSz + 10.0f, H * 0.014f, W * 0.56f, UiScale * 1.00f);
	DrawFittedLine(HUD, Font,
		bTranslucentOverlay ? TEXT("LIVE SHIPBOARD DISPATCH LINK") : TEXT("HELIOS ARC  ·  14.2 KM  ·  12 SECTORS"),
		SRGB(140, 168, 184, 1.0f), W * 0.66f, H * 0.015f, W * 0.29f, UiScale * 0.94f);

	// Left main glassmorphic panel (drop shadow + 1px hairline border + 2px Emerald top accent + corner ticks).
	const float LeftX = W * 0.050f;
	const float PanelY = H * 0.112f;
	const float LeftW = W * 0.510f;
	const float PanelH = H * 0.758f;
	DrawHeliosPanel(HUD, LeftX, PanelY, LeftW, PanelH, GlassPanel, HairlineBorder, Emerald, true);
	HUD.DrawRect(Emerald, LeftX, PanelY, 3.0f, PanelH);
	HUD.DrawRect(HairlineBorder, W * 0.068f, H * 0.196f, W * 0.474f, 1.0f);

	// Right tactical / intel glassmorphic panel (1px hairline border + 2px Cyan top accent + corner ticks).
	const float RightX = W * 0.580f;
	const float RightW = W * 0.370f;
	DrawHeliosPanel(HUD, RightX, PanelY, RightW, PanelH, GlassPanel, HairlineBorder, Cyan, true);

	// Helios Arc brand header inside left panel.
	DrawFittedLine(HUD, Font, TEXT("HELIOS ARC"), SRGB(236, 244, 248, 1.0f),
		W * 0.072f, H * 0.120f, W * 0.35f, UiScale * 1.48f);
	DrawFittedLine(HUD, Font, TEXT("GENERATION COLONY SHIP"), Emerald,
		W * 0.072f, H * 0.160f, W * 0.38f, UiScale * 0.98f);

	// Bottom footer bar.
	HUD.DrawRect(TopBarBg, 0.0f, H * 0.936f, W, H * 0.064f);
	HUD.DrawRect(HairlineBorder, 0.0f, H * 0.936f, W, 1.0f);
}

void FProximaFrontendLayout::DrawSelectedItem(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
	int32 SelectedSlot, int32 SelectedItem)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	const float X = W * 0.598f;
	const float MaxWidth = W * 0.334f;
	const float LabelScale = UiScale * 0.95f;
	const float CardTop = H * 0.452f;
	const float CardHeight = H * 0.136f;
	const FLinearColor Text(0.925f, 0.957f, 0.973f, 1.0f);       // #ECF4F8
	const FLinearColor Muted(0.549f, 0.659f, 0.722f, 1.0f);      // #8CA8B8
	const FLinearColor Amber(0.220f, 0.878f, 0.557f, 1.0f);      // #38E08E
	const FLinearColor Cyan(0.294f, 0.886f, 0.961f, 1.0f);       // #4BE2F5
	const FLinearColor Border(0.129f, 0.259f, 0.322f, 0.92f);    // #214252

	DrawHeliosPanel(HUD, X, CardTop, MaxWidth, CardHeight,
		FLinearColor(0.039f, 0.090f, 0.133f, 0.94f), Border, Cyan, true);

	if (!Profile.Stash.IsValidIndex(SelectedItem))
	{
		DrawFittedLine(HUD, Font, TEXT("ITEM INSPECTOR"), Cyan, X + 10.0f, CardTop + 8.0f, MaxWidth - 20.0f, UiScale * 1.05f);
		DrawFittedLine(HUD, Font, TEXT("Select a stash tile to inspect gear & compatibility."), Muted,
			X + 10.0f, CardTop + CardHeight * 0.44f, MaxWidth - 20.0f, LabelScale);
		return;
	}
	const FProximaFrontendItem& Item = Profile.Stash[SelectedItem];
	const FString* Description = Profile.ItemDescriptions.Find(Item.DefinitionId);
	const FString* Category = Profile.ItemCategories.Find(Item.DefinitionId);
	const EProximaFrontendItemAvailability Availability = Profile.ItemAvailability(SelectedSlot, SelectedItem);
	const TCHAR* State = Availability == EProximaFrontendItemAvailability::Compatible ? TEXT("COMPATIBLE — READY TO EQUIP") :
		Availability == EProximaFrontendItemAvailability::EquippedHere ? TEXT("EQUIPPED IN SELECTED SLOT") :
		Availability == EProximaFrontendItemAvailability::AssignedElsewhere ? TEXT("ASSIGNED TO ANOTHER SLOT") :
		Availability == EProximaFrontendItemAvailability::Incompatible ? TEXT("NOT APPROVED FOR SELECTED SLOT") :
		TEXT("SELECT AN EQUIPMENT SLOT");
	const FLinearColor StateColor = Availability == EProximaFrontendItemAvailability::Compatible ? Cyan
		: Availability == EProximaFrontendItemAvailability::EquippedHere ? Amber : Muted;

	const float IconH = FMath::Clamp(CardHeight - 16.0f, 44.0f, 76.0f);
	UTexture2D* Icon = ResolveLayoutItemIcon(Icons, Profile, Item.DefinitionId, Category ? *Category : FString());
	const float TexAspect = (IsValid(Icon) && Icon->GetSizeY() > 0)
		? FMath::Clamp(static_cast<float>(Icon->GetSizeX()) / static_cast<float>(Icon->GetSizeY()), 1.0f, 2.0f)
		: 1.0f;
	const float IconW = FMath::Min(MaxWidth * 0.34f, IconH * TexAspect);
	DrawAspectFitItemIcon(HUD, Font, Icon, Item.DefinitionId,
		Category ? *Category : FString(), X + 8.0f, CardTop + 8.0f, IconW, IconH);

	const float TextX = X + IconW + 16.0f;
	const float TextW = FMath::Max(40.0f, MaxWidth - IconW - 24.0f);
	DrawFittedLine(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), Text,
		TextX, CardTop + 8.0f, TextW, UiScale * 1.05f);
	const FString CatLabel = UProximaFrontendIconRegistry::FriendlyShipboardCategory(
		Item.DefinitionId, Category ? *Category : FString()).ToUpper();
	DrawFittedLine(HUD, Font, FString::Printf(TEXT("QTY x%d  |  %s"),
		Item.Quantity, CatLabel.IsEmpty() ? TEXT("GEAR") : *CatLabel),
		Amber, TextX, CardTop + CardHeight * 0.30f, TextW, LabelScale);
	const FString DescLine = Description ? *Description : TEXT("Shipboard supply item.");
	DrawFittedLine(HUD, Font, DescLine, Muted,
		TextX, CardTop + CardHeight * 0.54f, TextW, LabelScale);
	DrawFittedLine(HUD, Font, State, StateColor,
		TextX, CardTop + CardHeight * 0.76f, TextW, LabelScale);
}

void FProximaFrontendLayout::DrawInventory(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
	int32 SelectedSlot, int32 SelectedItem, int32 StashOffset, bool bPending)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	const float X = W * 0.072f;
	const float PanelWidth = W * 0.468f;
	const float Gap = W * 0.008f;
	const float HeaderScale = UiScale * 1.08f;
	const float LabelScale = UiScale * 0.95f;
	const FLinearColor Text(0.925f, 0.957f, 0.973f, 1.0f);       // #ECF4F8
	const FLinearColor Muted(0.549f, 0.659f, 0.722f, 1.0f);      // #8CA8B8
	const FLinearColor Accent(0.220f, 0.878f, 0.557f, 1.0f);     // #38E08E
	const FLinearColor Cyan(0.294f, 0.886f, 0.961f, 1.0f);       // #4BE2F5
	const FLinearColor Border(0.129f, 0.259f, 0.322f, 0.90f);    // #214252
	const TArray<FString> SlotIds = Profile.EditableSlotIds();

	// Equipment header with equipped count badge.
	const int32 EquippedCount = Profile.Slots.Num();
	DrawFittedLine(HUD, Font, TEXT("EQUIPMENT LOADOUT"), Text, X, H * 0.296f, PanelWidth * 0.54f, HeaderScale);
	DrawFittedLine(HUD, Font, FString::Printf(TEXT("%d / %d SLOTS EQUIPPED"), EquippedCount, SlotIds.Num()),
		EquippedCount > 0 ? Cyan : Accent, X + PanelWidth * 0.56f, H * 0.298f, PanelWidth * 0.44f, LabelScale);

	const int32 FirstSlot = FMath::Clamp(SelectedSlot - 3, 0, FMath::Max(0, SlotIds.Num() - 4));
	const float SlotWidth = (PanelWidth - Gap) / 2.0f;
	const float SlotHeight = H * 0.084f;
	for (int32 Index = FirstSlot; Index < FMath::Min(FirstSlot + 4, SlotIds.Num()); ++Index)
	{
		const int32 Cell = Index - FirstSlot;
		const float CellX = X + (Cell % 2) * (SlotWidth + Gap);
		const float CellY = H * 0.330f + (Cell / 2) * (SlotHeight + H * 0.010f);
		const FString& SlotId = SlotIds[Index];
		const FProximaFrontendSlot* Slot = Profile.Slots.FindByPredicate(
			[&SlotId](const FProximaFrontendSlot& Candidate) { return Candidate.SlotId == SlotId; });
		const FProximaFrontendSupportedSlot* Supported = Profile.SupportedSlots.FindByPredicate(
			[&SlotId](const FProximaFrontendSupportedSlot& Candidate) { return Candidate.SlotId == SlotId; });
		const FProximaFrontendItem* Item = Slot ? Profile.Stash.FindByPredicate(
			[Slot](const FProximaFrontendItem& Candidate) { return Candidate.InstanceId == Slot->InstanceId; }) : nullptr;
		if (!Item && Slot)
		{
			Item = Profile.LoadoutItems.FindByPredicate(
				[Slot](const FProximaFrontendItem& Candidate) { return Candidate.InstanceId == Slot->InstanceId; });
		}
		const bool bSelected = SelectedSlot == Index;
		const bool bHovered = !bPending && IsHoveredRect(CellX, CellY, SlotWidth, SlotHeight);
		if (bSelected || bHovered)
		{
			const FLinearColor GlowCol = bSelected
				? FLinearColor(Accent.R, Accent.G, Accent.B, bHovered ? 0.28f : 0.16f)
				: FLinearColor(Cyan.R, Cyan.G, Cyan.B, 0.20f);
			HUD.DrawRect(GlowCol, CellX - 2.0f, CellY - 2.0f, SlotWidth + 4.0f, SlotHeight + 4.0f);
		}
		const FLinearColor SlotBg = bSelected ? HeliosSRGB(14, 60, 56, 0.96f)
			: bHovered ? HeliosSRGB(16, 40, 58, 0.96f)
			: HeliosSRGB(10, 23, 34, 0.92f);
		HUD.DrawRect(SlotBg, CellX, CellY, SlotWidth, SlotHeight);
		HUD.DrawRect(FLinearColor(0.55f, 0.85f, 0.96f, bHovered ? 0.09f : 0.04f), CellX + 1.0f, CellY + 1.0f, SlotWidth - 2.0f, SlotHeight * 0.40f);
		DrawHairlineBox(HUD, CellX, CellY, SlotWidth, SlotHeight,
			bSelected ? Accent : (bHovered ? Cyan : Border), (bSelected || bHovered) ? 1.5f : 1.0f);
		HUD.DrawRect(bSelected ? Accent : (bHovered ? Cyan : (Item ? Cyan : Border)),
			CellX, CellY, (bSelected || bHovered) ? 3.5f : 2.5f, SlotHeight);

		const float IconH = FMath::Max(28.0f, SlotHeight - 10.0f);
		UTexture2D* Icon = nullptr;
		const FString* Category = nullptr;
		if (Item)
		{
			Category = Profile.ItemCategories.Find(Item->DefinitionId);
			Icon = ResolveLayoutItemIcon(Icons, Profile, Item->DefinitionId, Category ? *Category : FString());
		}
		const float TexAspect = (IsValid(Icon) && Icon->GetSizeY() > 0)
			? FMath::Clamp(static_cast<float>(Icon->GetSizeX()) / static_cast<float>(Icon->GetSizeY()), 1.0f, 1.95f)
			: 1.0f;
		const float IconW = FMath::Min(SlotWidth * 0.36f, FMath::Max(IconH, IconH * TexAspect));
		if (Item)
		{
			DrawAspectFitItemIcon(HUD, Font, Icon, Item->DefinitionId,
				Category ? *Category : FString(), CellX + SlotWidth - IconW - 5.0f, CellY + 5.0f, IconW, IconH);
		}
		else
		{
			HUD.DrawRect(HeliosSRGB(6, 14, 22, 0.88f),
				CellX + SlotWidth - IconH - 5.0f, CellY + 5.0f, IconH, IconH);
			DrawHairlineBox(HUD, CellX + SlotWidth - IconH - 5.0f, CellY + 5.0f, IconH, IconH, Border, 1.0f);
		}

		const float ReservedIconW = Item ? IconW : IconH;
		const float MaxWidth = FMath::Max(20.0f, SlotWidth - 18.0f - ReservedIconW);
		DrawFittedLine(HUD, Font, (Supported ? Supported->DisplayName : SlotId).ToUpper(),
			bSelected ? Accent : Cyan, CellX + 10.0f, CellY + 5.0f, MaxWidth, LabelScale);
		const FString ItemText = Item ? Profile.ItemDisplayName(Item->DefinitionId) : Slot ? TEXT("Item details unavailable") : TEXT("Empty Slot");
		DrawFittedLine(HUD, Font, ItemText, Item ? Text : Muted,
			CellX + 10.0f, CellY + SlotHeight * 0.40f, MaxWidth, LabelScale);
		if (Item && Item->Quantity > 1)
		{
			DrawFittedLine(HUD, Font, FString::Printf(TEXT("x%d"), Item->Quantity), Accent,
				CellX + 10.0f, CellY + SlotHeight * 0.70f, MaxWidth, LabelScale);
		}
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + SlotWidth, CellY + SlotHeight)),
				EProximaFrontendHitAction::Slot, Index);
		}
	}
	if (SlotIds.IsEmpty())
	{
		DrawFittedLine(HUD, Font, TEXT("No supported equipment slots returned."), Muted, X, H * 0.34f, PanelWidth, LabelScale);
	}

	// Stash header + utilization bar.
	const float StashHeaderY = H * 0.522f;
	const FString StashSummary = Profile.bHasStashCapacity
		? FString::Printf(TEXT("SHIPBOARD STASH   %d / %d SLOTS"), Profile.Stash.Num(), Profile.StashCapacitySlots)
		: FString::Printf(TEXT("SHIPBOARD STASH   %d ITEMS"), Profile.Stash.Num());
	DrawFittedLine(HUD, Font, StashSummary, Text, X, StashHeaderY, PanelWidth * 0.70f, HeaderScale);
	if (Profile.bHasStashCapacity && Profile.StashCapacitySlots > 0)
	{
		const float BarW = PanelWidth * 0.25f;
		const float BarX = X + PanelWidth - BarW;
		const float BarY = StashHeaderY + 6.0f;
		const float FillRatio = FMath::Clamp(static_cast<float>(Profile.Stash.Num()) / static_cast<float>(Profile.StashCapacitySlots), 0.0f, 1.0f);
		HUD.DrawRect(FLinearColor(0.05f, 0.08f, 0.11f, 1.0f), BarX, BarY, BarW, 8.0f);
		HUD.DrawRect(FillRatio > 0.85f ? Accent : Cyan, BarX, BarY, BarW * FillRatio, 8.0f);
	}

	const int32 SafeOffset = FMath::Clamp(StashOffset, 0, FMath::Max(0, Profile.Stash.Num() - StashPageSize));
	const int32 Visible = FMath::Min(StashPageSize, Profile.Stash.Num() - SafeOffset);
	const float CardWidth = (PanelWidth - Gap * 2.0f) / 3.0f;
	const float CardHeight = H * 0.086f;
	for (int32 Cell = 0; Cell < Visible; ++Cell)
	{
		const int32 Index = SafeOffset + Cell;
		const FProximaFrontendItem& Item = Profile.Stash[Index];
		const EProximaFrontendItemAvailability Availability = Profile.ItemAvailability(SelectedSlot, Index);
		const bool bCompatible = Availability == EProximaFrontendItemAvailability::Compatible;
		const bool bEquippedHere = Availability == EProximaFrontendItemAvailability::EquippedHere;
		const bool bSelectedTile = (Index == SelectedItem);
		const float CellX = X + (Cell % 3) * (CardWidth + Gap);
		const float CellY = H * 0.560f + (Cell / 3) * (CardHeight + H * 0.010f);
		const bool bHovered = !bPending && IsHoveredRect(CellX, CellY, CardWidth, CardHeight);

		if (bSelectedTile || bHovered)
		{
			const FLinearColor GlowCol = bSelectedTile
				? FLinearColor(Accent.R, Accent.G, Accent.B, bHovered ? 0.28f : 0.16f)
				: FLinearColor(Cyan.R, Cyan.G, Cyan.B, 0.22f);
			HUD.DrawRect(GlowCol, CellX - 2.0f, CellY - 2.0f, CardWidth + 4.0f, CardHeight + 4.0f);
		}
		const FLinearColor TileBg = bHovered ? HeliosSRGB(18, 44, 62, 0.96f)
			: bCompatible ? FLinearColor(0.055f, 0.135f, 0.155f, 0.94f)
			: bEquippedHere ? FLinearColor(0.055f, 0.180f, 0.140f, 0.94f)
			: HeliosSRGB(10, 23, 34, 0.92f);
		HUD.DrawRect(TileBg, CellX, CellY, CardWidth, CardHeight);
		HUD.DrawRect(FLinearColor(0.55f, 0.85f, 0.96f, bHovered ? 0.09f : 0.04f), CellX + 1.0f, CellY + 1.0f, CardWidth - 2.0f, CardHeight * 0.40f);
		DrawHairlineBox(HUD, CellX, CellY, CardWidth, CardHeight,
			bSelectedTile ? Accent : (bHovered ? Cyan : Border), (bSelectedTile || bHovered) ? 1.5f : 1.0f);
		if (bSelectedTile)
		{
			HUD.DrawRect(Accent, CellX, CellY, 3.0f, CardHeight);
		}
		else if (bHovered || bCompatible)
		{
			HUD.DrawRect(Cyan, CellX, CellY, 2.5f, CardHeight);
		}

		const FString* Category = Profile.ItemCategories.Find(Item.DefinitionId);
		UTexture2D* Icon = ResolveLayoutItemIcon(Icons, Profile, Item.DefinitionId, Category ? *Category : FString());
		const float IconH = FMath::Max(26.0f, CardHeight - 10.0f);
		const float TexAspect = (IsValid(Icon) && Icon->GetSizeY() > 0)
			? FMath::Clamp(static_cast<float>(Icon->GetSizeX()) / static_cast<float>(Icon->GetSizeY()), 1.0f, 1.85f)
			: 1.0f;
		const float IconW = FMath::Min(CardWidth * 0.40f, FMath::Max(IconH, IconH * TexAspect));
		DrawAspectFitItemIcon(HUD, Font, Icon, Item.DefinitionId,
			Category ? *Category : FString(), CellX + CardWidth - IconW - 4.0f, CellY + 5.0f, IconW, IconH);

		const float TextWidth = FMath::Max(20.0f, CardWidth - 14.0f - IconW);
		DrawFittedLine(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), Text,
			CellX + 7.0f, CellY + 5.0f, TextWidth, LabelScale);
		const TCHAR* State = Availability == EProximaFrontendItemAvailability::Compatible ? TEXT("EQUIP") :
			Availability == EProximaFrontendItemAvailability::EquippedHere ? TEXT("EQUIPPED") :
			Availability == EProximaFrontendItemAvailability::AssignedElsewhere ? TEXT("IN SLOT") :
			Availability == EProximaFrontendItemAvailability::Incompatible ? TEXT("LOCKED") : TEXT("SELECT SLOT");
		const FString Detail = FString::Printf(TEXT("x%d"), Item.Quantity);
		DrawFittedLine(HUD, Font, Detail, Muted,
			CellX + 7.0f, CellY + CardHeight * 0.38f, TextWidth, LabelScale);
		DrawFittedLine(HUD, Font, State,
			bCompatible ? Cyan : (bEquippedHere ? Accent : Muted),
			CellX + 7.0f, CellY + CardHeight * 0.68f, TextWidth, LabelScale);
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + CardWidth, CellY + CardHeight)),
				EProximaFrontendHitAction::StashItem, Index);
		}
	}
	if (Profile.Stash.IsEmpty())
	{
		DrawFittedLine(HUD, Font, TEXT("No stash items returned."), Muted, X, H * 0.58f, PanelWidth, LabelScale);
	}
	else
	{
		const float PageY = H * 0.758f;
		const float PageH = FMath::Max(26.0f, H * 0.036f);
		DrawFittedLine(HUD, Font, FString::Printf(TEXT("SHOWING %d-%d OF %d"), SafeOffset + 1, SafeOffset + Visible, Profile.Stash.Num()),
			Muted, X, PageY + (PageH - Font.GetMaxCharHeight() * LabelScale) * 0.44f, PanelWidth * 0.52f, LabelScale);
		const float PrevX = X + PanelWidth * 0.56f;
		const float PrevW = PanelWidth * 0.20f;
		const float NextX = X + PanelWidth * 0.79f;
		const float NextW = PanelWidth * 0.21f;
		const bool bCanPrev = SafeOffset > 0 && !bPending;
		const bool bCanNext = SafeOffset + Visible < Profile.Stash.Num() && !bPending;
		DrawHeliosButton(HUD, Font, PrevX, PageY, PrevW, PageH, TEXT("< PREV"), LabelScale * 0.92f,
			false, bCanPrev && IsHoveredRect(PrevX, PageY, PrevW, PageH), false, bCanPrev, true);
		DrawHeliosButton(HUD, Font, NextX, PageY, NextW, PageH, TEXT("NEXT >"), LabelScale * 0.92f,
			false, bCanNext && IsHoveredRect(NextX, PageY, NextW, PageH), false, bCanNext, true);
		if (bCanPrev)
		{
			Add(FBox2D(FVector2D(PrevX, PageY), FVector2D(PrevX + PrevW, PageY + PageH)), EProximaFrontendHitAction::StashPrevious);
		}
		if (bCanNext)
		{
			Add(FBox2D(FVector2D(NextX, PageY), FVector2D(NextX + NextW, PageY + PageH)), EProximaFrontendHitAction::StashNext);
		}
	}
}
