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

void FProximaFrontendLayout::DrawShell(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale, bool bTranslucentOverlay)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const FLinearColor Amber(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor Cyan(0.32f, 0.78f, 0.90f, 1.0f);
	const FLinearColor SteelBorder(0.16f, 0.25f, 0.30f, 0.95f);

	// Full backdrop (translucent when overlaid in-raid for Iven Daro dispatch).
	HUD.DrawRect(FLinearColor(0.008f, 0.014f, 0.020f, bTranslucentOverlay ? 0.78f : 1.0f), 0.0f, 0.0f, W, H);

	// Top shipboard telemetry bar.
	HUD.DrawRect(FLinearColor(0.016f, 0.026f, 0.034f, 0.96f), 0.0f, 0.0f, W, H * 0.062f);
	HUD.DrawRect(SteelBorder, 0.0f, H * 0.062f, W, 2.0f);
	HUD.DrawRect(Amber, W * 0.07f, H * 0.022f, 10.0f, H * 0.018f);
	HUD.DrawText(TEXT("PROXIMA  //  GENERATION SHIP OPERATIONS TERMINAL"), Cyan,
		W * 0.088f, H * 0.018f, &Font, Scale * 0.62f);
	HUD.DrawText(bTranslucentOverlay ? TEXT("LIVE SHIPBOARD LINK") : TEXT("DECK 04  //  HABITAT & DISPATCH"),
		FLinearColor(0.58f, 0.68f, 0.72f, 1.0f), W * 0.66f, H * 0.018f, &Font, Scale * 0.56f);

	// Left main workspace panel.
	HUD.DrawRect(SteelBorder, W * 0.069f, H * 0.098f, W * 0.482f, H * 0.764f);
	HUD.DrawRect(FLinearColor(0.026f, 0.042f, 0.052f, 0.98f), W * 0.07f, H * 0.10f, W * 0.48f, H * 0.76f);
	HUD.DrawRect(Amber, W * 0.07f, H * 0.10f, 5.0f, H * 0.76f);
	HUD.DrawRect(FLinearColor(0.14f, 0.22f, 0.27f, 0.9f), W * 0.085f, H * 0.215f, W * 0.45f, 1.5f);

	// Right tactical / operator preview panel.
	HUD.DrawRect(SteelBorder, W * 0.589f, H * 0.098f, W * 0.342f, H * 0.764f);
	HUD.DrawRect(FLinearColor(0.020f, 0.032f, 0.040f, 0.98f), W * 0.59f, H * 0.10f, W * 0.34f, H * 0.76f);
	HUD.DrawRect(Cyan, W * 0.59f, H * 0.10f, W * 0.34f, 3.0f);

	// Brand header inside left panel.
	HUD.DrawText(TEXT("PROXIMA"), FLinearColor(0.95f, 0.97f, 0.97f, 1.0f),
		W * 0.09f, H * 0.115f, &Font, Scale * 1.35f);
	HUD.DrawText(TEXT("GENERATION SHIP OPERATIONS"), Amber,
		W * 0.09f, H * 0.115f + (Font.GetMaxCharHeight() * Scale + 10.0f * Scale) * 1.28f,
		&Font, Scale * 0.72f);

	// Bottom footer divider.
	HUD.DrawRect(FLinearColor(0.014f, 0.022f, 0.030f, 0.96f), 0.0f, H * 0.935f, W, H * 0.065f);
	HUD.DrawRect(SteelBorder, 0.0f, H * 0.935f, W, 1.5f);
}

void FProximaFrontendLayout::DrawSelectedItem(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
	int32 SelectedSlot, int32 SelectedItem)
{
	const float X = Canvas.SizeX * 0.610f;
	const float MaxWidth = Canvas.SizeX * 0.300f;
	const float Small = Scale * 0.48f;
	const float CardTop = Canvas.SizeY * 0.455f;
	const float CardHeight = Canvas.SizeY * 0.132f;
	const FLinearColor Text(0.92f, 0.95f, 0.94f, 1.0f);
	const FLinearColor Muted(0.66f, 0.73f, 0.74f, 1.0f);
	const FLinearColor Amber(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor Cyan(0.32f, 0.78f, 0.90f, 1.0f);

	HUD.DrawRect(FLinearColor(0.032f, 0.050f, 0.062f, 0.96f), X, CardTop, MaxWidth, CardHeight);
	HUD.DrawRect(FLinearColor(0.16f, 0.26f, 0.31f, 0.95f), X, CardTop, MaxWidth, 2.0f);

	if (!Profile.Stash.IsValidIndex(SelectedItem))
	{
		HUD.DrawText(TEXT("ITEM INSPECTOR"), Cyan, X + 8.0f, CardTop + 6.0f, &Font, Small * 0.95f);
		HUD.DrawText(TEXT("Select a stash tile to inspect gear & compatibility."), Muted,
			X + 8.0f, CardTop + CardHeight * 0.42f, &Font, Small);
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

	const float IconSize = FMath::Clamp(CardHeight - 14.0f, 36.0f, 64.0f);
	UTexture2D* Icon = Icons ? Icons->Resolve(Profile, Item.DefinitionId) : nullptr;
	if (!Icon && Icons)
	{
		Icon = Icons->ResolveForRaidDefinition(FName(*Item.DefinitionId));
	}
	UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item.DefinitionId,
		Category ? *Category : FString(), X + 6.0f, CardTop + 7.0f, IconSize);

	const float TextX = X + IconSize + 14.0f;
	const float TextW = FMath::Max(40.0f, MaxWidth - IconSize - 20.0f);
	HUD.DrawText(FitCardText(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), TextW, Small * 1.05f), Text,
		TextX, CardTop + 6.0f, &Font, Small * 1.05f);
	const FString CatLabel = UProximaFrontendIconRegistry::FriendlyShipboardCategory(
		Item.DefinitionId, Category ? *Category : FString()).ToUpper();
	HUD.DrawText(FitCardText(HUD, Font, FString::Printf(TEXT("QTY x%d  |  %s"),
		Item.Quantity, CatLabel.IsEmpty() ? TEXT("GEAR") : *CatLabel), TextW, Small * 0.9f),
		Amber, TextX, CardTop + CardHeight * 0.27f, &Font, Small * 0.9f);
	FString DescLine = Description ? *Description : TEXT("Shipboard supply item.");
	HUD.DrawText(FitCardText(HUD, Font, DescLine, TextW, Small * 0.88f), Muted,
		TextX, CardTop + CardHeight * 0.50f, &Font, Small * 0.88f);
	HUD.DrawText(FitCardText(HUD, Font, State, TextW, Small * 0.9f), StateColor,
		TextX, CardTop + CardHeight * 0.74f, &Font, Small * 0.9f);
}

void FProximaFrontendLayout::DrawInventory(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
	int32 SelectedSlot, int32 SelectedItem, int32 StashOffset, bool bPending)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const float X = W * 0.100f;
	const float PanelWidth = W * 0.425f;
	const float Gap = W * 0.007f;
	const float Small = Scale * 0.55f;
	const FLinearColor Text(0.92f, 0.95f, 0.94f, 1.0f);
	const FLinearColor Muted(0.66f, 0.73f, 0.74f, 1.0f);
	const FLinearColor Accent(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor Cyan(0.32f, 0.78f, 0.90f, 1.0f);
	const TArray<FString> SlotIds = Profile.EditableSlotIds();

	// Equipment header with equipped count badge.
	const int32 EquippedCount = Profile.Slots.Num();
	HUD.DrawText(TEXT("EQUIPMENT LOADOUT"), Text, X, H * 0.285f, &Font, Small);
	HUD.DrawText(FString::Printf(TEXT("%d / %d SLOTS EQUIPPED"), EquippedCount, SlotIds.Num()),
		EquippedCount > 0 ? Cyan : Accent, X + PanelWidth * 0.56f, H * 0.285f, &Font, Small * 0.88f);

	const int32 FirstSlot = FMath::Clamp(SelectedSlot - 3, 0, FMath::Max(0, SlotIds.Num() - 4));
	const float SlotWidth = (PanelWidth - Gap) / 2.0f;
	const float SlotHeight = H * 0.084f;
	for (int32 Index = FirstSlot; Index < FMath::Min(FirstSlot + 4, SlotIds.Num()); ++Index)
	{
		const int32 Cell = Index - FirstSlot;
		const float CellX = X + (Cell % 2) * (SlotWidth + Gap);
		const float CellY = H * 0.322f + (Cell / 2) * (SlotHeight + H * 0.010f);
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
		HUD.DrawRect(bSelected ? FLinearColor(0.20f, 0.13f, 0.06f, 1.0f) : FLinearColor(0.050f, 0.078f, 0.092f, 1.0f),
			CellX, CellY, SlotWidth, SlotHeight);
		HUD.DrawRect(bSelected ? Accent : (Item ? Cyan : FLinearColor(0.18f, 0.26f, 0.29f, 1.0f)),
			CellX, CellY, 3.0f, SlotHeight);

		const float IconSize = FMath::Max(28.0f, FMath::Min(SlotHeight - 10.0f, SlotWidth * 0.28f));
		if (Item)
		{
			UTexture2D* Icon = Icons ? Icons->Resolve(Profile, Item->DefinitionId) : nullptr;
			if (!Icon && Icons)
			{
				Icon = Icons->ResolveForRaidDefinition(FName(*Item->DefinitionId));
			}
			const FString* Category = Profile.ItemCategories.Find(Item->DefinitionId);
			UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item->DefinitionId,
				Category ? *Category : FString(), CellX + SlotWidth - IconSize - 5.0f, CellY + 5.0f, IconSize);
		}
		else
		{
			HUD.DrawRect(FLinearColor(0.030f, 0.045f, 0.055f, 0.9f),
				CellX + SlotWidth - IconSize - 5.0f, CellY + 5.0f, IconSize, IconSize);
		}

		const float MaxWidth = FMath::Max(0.0f, SlotWidth - 16.0f - IconSize);
		HUD.DrawText(FitCardText(HUD, Font, (Supported ? Supported->DisplayName : SlotId).ToUpper(), MaxWidth, Small * 0.85f),
			bSelected ? Accent : Cyan, CellX + 8.0f, CellY + 4.0f, &Font, Small * 0.85f);
		const FString ItemText = Item ? Profile.ItemDisplayName(Item->DefinitionId) : Slot ? TEXT("Item details unavailable") : TEXT("Empty Slot");
		HUD.DrawText(FitCardText(HUD, Font, ItemText, MaxWidth, Small * 0.95f), Item ? Text : Muted,
			CellX + 8.0f, CellY + SlotHeight * 0.38f, &Font, Small * 0.95f);
		if (Item && Item->Quantity > 1)
		{
			HUD.DrawText(FString::Printf(TEXT("x%d"), Item->Quantity), Accent,
				CellX + 8.0f, CellY + SlotHeight * 0.68f, &Font, Small * 0.82f);
		}
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + SlotWidth, CellY + SlotHeight)),
				EProximaFrontendHitAction::Slot, Index);
		}
	}
	if (SlotIds.IsEmpty())
	{
		HUD.DrawText(TEXT("No supported equipment slots returned."), Muted, X, H * 0.34f, &Font, Small);
	}

	// Stash header + utilization bar.
	const float StashHeaderY = H * 0.518f;
	const FString StashSummary = Profile.bHasStashCapacity
		? FString::Printf(TEXT("SHIPBOARD STASH   %d / %d SLOTS"), Profile.Stash.Num(), Profile.StashCapacitySlots)
		: FString::Printf(TEXT("SHIPBOARD STASH   %d ITEMS"), Profile.Stash.Num());
	HUD.DrawText(FitCardText(HUD, Font, StashSummary, PanelWidth * 0.72f, Small), Text, X, StashHeaderY, &Font, Small);
	if (Profile.bHasStashCapacity && Profile.StashCapacitySlots > 0)
	{
		const float BarW = PanelWidth * 0.25f;
		const float BarX = X + PanelWidth - BarW;
		const float BarY = StashHeaderY + 5.0f;
		const float FillRatio = FMath::Clamp(static_cast<float>(Profile.Stash.Num()) / static_cast<float>(Profile.StashCapacitySlots), 0.0f, 1.0f);
		HUD.DrawRect(FLinearColor(0.05f, 0.08f, 0.10f, 1.0f), BarX, BarY, BarW, 8.0f);
		HUD.DrawRect(FillRatio > 0.85f ? Accent : Cyan, BarX, BarY, BarW * FillRatio, 8.0f);
	}

	const int32 SafeOffset = FMath::Clamp(StashOffset, 0, FMath::Max(0, Profile.Stash.Num() - StashPageSize));
	const int32 Visible = FMath::Min(StashPageSize, Profile.Stash.Num() - SafeOffset);
	const float CardWidth = (PanelWidth - Gap * 2.0f) / 3.0f;
	const float CardHeight = H * 0.084f;
	for (int32 Cell = 0; Cell < Visible; ++Cell)
	{
		const int32 Index = SafeOffset + Cell;
		const FProximaFrontendItem& Item = Profile.Stash[Index];
		const EProximaFrontendItemAvailability Availability = Profile.ItemAvailability(SelectedSlot, Index);
		const bool bCompatible = Availability == EProximaFrontendItemAvailability::Compatible;
		const bool bEquippedHere = Availability == EProximaFrontendItemAvailability::EquippedHere;
		const float CellX = X + (Cell % 3) * (CardWidth + Gap);
		const float CellY = H * 0.558f + (Cell / 3) * (CardHeight + H * 0.010f);
		HUD.DrawRect(bCompatible ? FLinearColor(0.075f, 0.145f, 0.135f, 1.0f)
			: bEquippedHere ? FLinearColor(0.15f, 0.11f, 0.06f, 1.0f)
			: FLinearColor(0.048f, 0.068f, 0.080f, 1.0f),
			CellX, CellY, CardWidth, CardHeight);
		if (Index == SelectedItem)
		{
			HUD.DrawRect(Accent, CellX, CellY, 3.0f, CardHeight);
		}
		else if (bCompatible)
		{
			HUD.DrawRect(Cyan, CellX, CellY, 2.0f, CardHeight);
		}

		const float IconSize = FMath::Max(26.0f, FMath::Min(CardHeight - 10.0f, CardWidth * 0.30f));
		UTexture2D* Icon = Icons ? Icons->Resolve(Profile, Item.DefinitionId) : nullptr;
		if (!Icon && Icons)
		{
			Icon = Icons->ResolveForRaidDefinition(FName(*Item.DefinitionId));
		}
		const FString* Category = Profile.ItemCategories.Find(Item.DefinitionId);
		UProximaFrontendIconRegistry::DrawItemIconOrBadge(HUD, Font, Icon, Item.DefinitionId,
			Category ? *Category : FString(), CellX + CardWidth - IconSize - 4.0f, CellY + 5.0f, IconSize);

		const float TextWidth = FMath::Max(0.0f, CardWidth - 12.0f - IconSize);
		HUD.DrawText(FitCardText(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), TextWidth, Small * 0.90f), Text,
			CellX + 6.0f, CellY + 4.0f, &Font, Small * 0.90f);
		const TCHAR* State = Availability == EProximaFrontendItemAvailability::Compatible ? TEXT("EQUIP") :
			Availability == EProximaFrontendItemAvailability::EquippedHere ? TEXT("EQUIPPED") :
			Availability == EProximaFrontendItemAvailability::AssignedElsewhere ? TEXT("IN SLOT") :
			Availability == EProximaFrontendItemAvailability::Incompatible ? TEXT("LOCKED") : TEXT("SELECT SLOT");
		const FString Detail = FString::Printf(TEXT("x%d"), Item.Quantity);
		HUD.DrawText(FitCardText(HUD, Font, Detail, TextWidth, Small * 0.84f),
			Muted, CellX + 6.0f, CellY + CardHeight * 0.36f, &Font, Small * 0.84f);
		HUD.DrawText(FitCardText(HUD, Font, State, TextWidth, Small * 0.82f),
			bCompatible ? Cyan : (bEquippedHere ? Accent : Muted),
			CellX + 6.0f, CellY + CardHeight * 0.66f, &Font, Small * 0.82f);
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + CardWidth, CellY + CardHeight)),
				EProximaFrontendHitAction::StashItem, Index);
		}
	}
	if (Profile.Stash.IsEmpty())
	{
		HUD.DrawText(TEXT("No stash items returned."), Muted, X, H * 0.58f, &Font, Small);
	}
	else
	{
		const float PageY = H * 0.752f;
		HUD.DrawText(FString::Printf(TEXT("SHOWING %d-%d OF %d"), SafeOffset + 1, SafeOffset + Visible, Profile.Stash.Num()),
			Muted, X, PageY, &Font, Small * 0.90f);
		HUD.DrawText(TEXT("< PREV"), SafeOffset > 0 && !bPending ? Accent : Muted, X + PanelWidth * 0.58f, PageY, &Font, Small * 0.92f);
		HUD.DrawText(TEXT("NEXT >"), SafeOffset + Visible < Profile.Stash.Num() && !bPending ? Accent : Muted,
			X + PanelWidth * 0.81f, PageY, &Font, Small * 0.92f);
		if (!bPending && SafeOffset > 0)
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.56f, PageY - 4.0f),
				FVector2D(X + PanelWidth * 0.78f, PageY + H * 0.045f)), EProximaFrontendHitAction::StashPrevious);
		}
		if (!bPending && SafeOffset + Visible < Profile.Stash.Num())
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.79f, PageY - 4.0f),
				FVector2D(X + PanelWidth, PageY + H * 0.045f)), EProximaFrontendHitAction::StashNext);
		}
	}
}
