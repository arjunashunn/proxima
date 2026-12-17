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

	void DrawFittedLine(AHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxWidth, float DesiredScale)
	{
		FString Clean = Text.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Clean, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxWidth > 8.0f)
			? FMath::Min(DesiredScale, MaxWidth / Tw) : DesiredScale;
		HUD.DrawText(Clean, Color, X, Y, &Font, FitScale);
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
	const FLinearColor DropShadow = SRGB(2, 6, 11, 0.62f);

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

	// Left main glassmorphic panel (drop shadow + 1px hairline border + 2px Emerald top accent).
	const float LeftX = W * 0.050f;
	const float PanelY = H * 0.112f;
	const float LeftW = W * 0.510f;
	const float PanelH = H * 0.758f;
	HUD.DrawRect(DropShadow, LeftX + 5.0f, PanelY + 6.0f, LeftW, PanelH);
	HUD.DrawRect(GlassPanel, LeftX, PanelY, LeftW, PanelH);
	HUD.DrawRect(HairlineBorder, LeftX, PanelY, LeftW, 1.0f);
	HUD.DrawRect(HairlineBorder, LeftX, PanelY + PanelH - 1.0f, LeftW, 1.0f);
	HUD.DrawRect(HairlineBorder, LeftX, PanelY, 1.0f, PanelH);
	HUD.DrawRect(HairlineBorder, LeftX + LeftW - 1.0f, PanelY, 1.0f, PanelH);
	HUD.DrawRect(Emerald, LeftX, PanelY, LeftW, 2.0f);
	HUD.DrawRect(Emerald, LeftX, PanelY, 3.0f, PanelH);
	HUD.DrawRect(HairlineBorder, W * 0.068f, H * 0.196f, W * 0.474f, 1.0f);

	// Right tactical / intel glassmorphic panel (1px hairline border + 2px Cyan top accent).
	const float RightX = W * 0.580f;
	const float RightW = W * 0.370f;
	HUD.DrawRect(DropShadow, RightX + 5.0f, PanelY + 6.0f, RightW, PanelH);
	HUD.DrawRect(GlassPanel, RightX, PanelY, RightW, PanelH);
	HUD.DrawRect(HairlineBorder, RightX, PanelY, RightW, 1.0f);
	HUD.DrawRect(HairlineBorder, RightX, PanelY + PanelH - 1.0f, RightW, 1.0f);
	HUD.DrawRect(HairlineBorder, RightX, PanelY, 1.0f, PanelH);
	HUD.DrawRect(HairlineBorder, RightX + RightW - 1.0f, PanelY, 1.0f, PanelH);
	HUD.DrawRect(Cyan, RightX, PanelY, RightW, 2.0f);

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

	HUD.DrawRect(Border, X - 1.0f, CardTop - 1.0f, MaxWidth + 2.0f, CardHeight + 2.0f);
	HUD.DrawRect(FLinearColor(0.039f, 0.090f, 0.133f, 0.94f), X, CardTop, MaxWidth, CardHeight);
	HUD.DrawRect(Cyan, X, CardTop, MaxWidth, 2.0f);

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

	const float IconSize = FMath::Clamp(CardHeight - 16.0f, 40.0f, 68.0f);
	UTexture2D* Icon = ResolveLayoutItemIcon(Icons, Profile, Item.DefinitionId, Category ? *Category : FString());
	UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item.DefinitionId,
		Category ? *Category : FString(), X + 8.0f, CardTop + 8.0f, IconSize);

	const float TextX = X + IconSize + 16.0f;
	const float TextW = FMath::Max(40.0f, MaxWidth - IconSize - 24.0f);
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
		HUD.DrawRect(bSelected ? Accent : Border, CellX - 1.0f, CellY - 1.0f, SlotWidth + 2.0f, SlotHeight + 2.0f);
		HUD.DrawRect(bSelected ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f) : FLinearColor(0.039f, 0.090f, 0.133f, 0.92f),
			CellX, CellY, SlotWidth, SlotHeight);
		HUD.DrawRect(bSelected ? Accent : (Item ? Cyan : Border),
			CellX, CellY, 3.0f, SlotHeight);

		const float IconSize = FMath::Max(28.0f, FMath::Min(SlotHeight - 10.0f, SlotWidth * 0.26f));
		if (Item)
		{
			const FString* Category = Profile.ItemCategories.Find(Item->DefinitionId);
			UTexture2D* Icon = ResolveLayoutItemIcon(Icons, Profile, Item->DefinitionId, Category ? *Category : FString());
			UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item->DefinitionId,
				Category ? *Category : FString(), CellX + SlotWidth - IconSize - 5.0f, CellY + 5.0f, IconSize);
		}
		else
		{
			HUD.DrawRect(FLinearColor(0.025f, 0.040f, 0.055f, 0.9f),
				CellX + SlotWidth - IconSize - 5.0f, CellY + 5.0f, IconSize, IconSize);
		}

		const float MaxWidth = FMath::Max(20.0f, SlotWidth - 18.0f - IconSize);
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
		const float CellX = X + (Cell % 3) * (CardWidth + Gap);
		const float CellY = H * 0.560f + (Cell / 3) * (CardHeight + H * 0.010f);
		HUD.DrawRect(bCompatible ? FLinearColor(0.070f, 0.140f, 0.155f, 0.94f)
			: bEquippedHere ? FLinearColor(0.16f, 0.11f, 0.05f, 0.94f)
			: FLinearColor(0.042f, 0.064f, 0.084f, 0.92f),
			CellX, CellY, CardWidth, CardHeight);
		if (Index == SelectedItem)
		{
			HUD.DrawRect(Accent, CellX, CellY, 3.0f, CardHeight);
		}
		else if (bCompatible)
		{
			HUD.DrawRect(Cyan, CellX, CellY, 2.0f, CardHeight);
		}

		const float IconSize = FMath::Max(26.0f, FMath::Min(CardHeight - 10.0f, CardWidth * 0.28f));
		const FString* Category = Profile.ItemCategories.Find(Item.DefinitionId);
		UTexture2D* Icon = ResolveLayoutItemIcon(Icons, Profile, Item.DefinitionId, Category ? *Category : FString());
		UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item.DefinitionId,
			Category ? *Category : FString(), CellX + CardWidth - IconSize - 4.0f, CellY + 5.0f, IconSize);

		const float TextWidth = FMath::Max(20.0f, CardWidth - 14.0f - IconSize);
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
		const float PageY = H * 0.760f;
		DrawFittedLine(HUD, Font, FString::Printf(TEXT("SHOWING %d-%d OF %d"), SafeOffset + 1, SafeOffset + Visible, Profile.Stash.Num()),
			Muted, X, PageY, PanelWidth * 0.52f, LabelScale);
		DrawFittedLine(HUD, Font, TEXT("< PREV"), SafeOffset > 0 && !bPending ? Accent : Muted, X + PanelWidth * 0.56f, PageY, PanelWidth * 0.20f, LabelScale);
		DrawFittedLine(HUD, Font, TEXT("NEXT >"), SafeOffset + Visible < Profile.Stash.Num() && !bPending ? Accent : Muted,
			X + PanelWidth * 0.79f, PageY, PanelWidth * 0.20f, LabelScale);
		if (!bPending && SafeOffset > 0)
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.54f, PageY - 4.0f),
				FVector2D(X + PanelWidth * 0.76f, PageY + H * 0.045f)), EProximaFrontendHitAction::StashPrevious);
		}
		if (!bPending && SafeOffset + Visible < Profile.Stash.Num())
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.77f, PageY - 4.0f),
				FVector2D(X + PanelWidth, PageY + H * 0.045f)), EProximaFrontendHitAction::StashNext);
		}
	}
}
