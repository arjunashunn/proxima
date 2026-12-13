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

void FProximaFrontendLayout::DrawShell(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	HUD.DrawRect(FLinearColor(0.012f, 0.020f, 0.028f, 1.0f), 0.0f, 0.0f, W, H);
	HUD.DrawRect(FLinearColor(0.035f, 0.055f, 0.065f, 0.98f), W * 0.07f, H * 0.10f, W * 0.48f, H * 0.76f);
	HUD.DrawRect(FLinearColor(0.95f, 0.63f, 0.24f, 1.0f), W * 0.07f, H * 0.10f, 5.0f, H * 0.76f);
	HUD.DrawRect(FLinearColor(0.025f, 0.040f, 0.048f, 1.0f), W * 0.59f, H * 0.10f, W * 0.34f, H * 0.76f);
	HUD.DrawText(TEXT("PROXIMA"), FLinearColor(0.92f, 0.95f, 0.94f, 1.0f),
		W * 0.09f, H * 0.12f, &Font, Scale * 1.35f);
	HUD.DrawText(TEXT("SHIPBOARD OPERATIONS"), FLinearColor(0.66f, 0.73f, 0.74f, 1.0f),
		W * 0.09f, H * 0.12f + (Font.GetMaxCharHeight() * Scale + 10.0f * Scale) * 1.3f,
		&Font, Scale * 0.76f);
}

void FProximaFrontendLayout::DrawSelectedItem(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, int32 SelectedSlot, int32 SelectedItem)
{
	const float X = Canvas.SizeX * 0.615f;
	const float MaxWidth = Canvas.SizeX * 0.29f;
	const float Small = Scale * 0.48f;
	const FLinearColor Text(0.92f, 0.95f, 0.94f, 1.0f);
	const FLinearColor Muted(0.66f, 0.73f, 0.74f, 1.0f);
	if (!Profile.Stash.IsValidIndex(SelectedItem))
	{
		HUD.DrawText(TEXT("Select a stash item to inspect."), Muted, X, Canvas.SizeY * 0.44f, &Font, Small);
		return;
	}
	const FProximaFrontendItem& Item = Profile.Stash[SelectedItem];
	const FString* Description = Profile.ItemDescriptions.Find(Item.DefinitionId);
	const EProximaFrontendItemAvailability Availability = Profile.ItemAvailability(SelectedSlot, SelectedItem);
	const TCHAR* State = Availability == EProximaFrontendItemAvailability::Compatible ? TEXT("Compatible with selected slot") :
		Availability == EProximaFrontendItemAvailability::EquippedHere ? TEXT("Assigned to selected slot") :
		Availability == EProximaFrontendItemAvailability::AssignedElsewhere ? TEXT("Assigned to another slot") :
		Availability == EProximaFrontendItemAvailability::Incompatible ? TEXT("Not approved for selected slot") :
		TEXT("Select an equipment slot");
	HUD.DrawText(FitCardText(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), MaxWidth, Small), Text,
		X, Canvas.SizeY * 0.41f, &Font, Small);
	HUD.DrawText(FitCardText(HUD, Font, FString::Printf(TEXT("Quantity: %d  Instance: ...%s"),
		Item.Quantity, *Item.InstanceId.Right(8)), MaxWidth, Small), Muted, X, Canvas.SizeY * 0.44f, &Font, Small);
	FString Remaining = Description ? FString::Printf(TEXT("Catalog: %s"), **Description) : TEXT("Catalog description unavailable.");
	Remaining = Remaining.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
	float Width = 0.0f;
	float Height = 0.0f;
	HUD.GetTextSize(Remaining, Width, Height, &Font, Small);
	if (Width <= MaxWidth)
	{
		HUD.DrawText(Remaining, Muted, X, Canvas.SizeY * 0.47f, &Font, Small);
	}
	else
	{
		int32 Length = Remaining.Len();
		while (Length > 0 && Width > MaxWidth)
		{
			--Length;
			HUD.GetTextSize(Remaining.Left(Length), Width, Height, &Font, Small);
		}
		int32 Break = INDEX_NONE;
		Remaining.Left(Length).FindLastChar(TEXT(' '), Break);
		if (Break <= 0) { Break = Length; }
		if (Break > 0)
		{
			HUD.DrawText(Remaining.Left(Break), Muted, X, Canvas.SizeY * 0.47f, &Font, Small);
			Remaining = Remaining.Mid(Break).TrimStart();
			HUD.DrawText(FitCardText(HUD, Font, Remaining, MaxWidth, Small), Muted, X, Canvas.SizeY * 0.50f, &Font, Small);
		}
	}
	HUD.DrawText(FitCardText(HUD, Font, State, MaxWidth, Small), Muted, X, Canvas.SizeY * 0.53f, &Font, Small);
}

void FProximaFrontendLayout::DrawInventory(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
	const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
	int32 SelectedSlot, int32 SelectedItem, int32 StashOffset, bool bPending)
{
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	const float X = W * 0.105f;
	const float PanelWidth = W * 0.415f;
	const float Gap = W * 0.007f;
	const float Small = Scale * 0.57f;
	const FLinearColor Text(0.92f, 0.95f, 0.94f, 1.0f);
	const FLinearColor Muted(0.66f, 0.73f, 0.74f, 1.0f);
	const FLinearColor Accent(0.95f, 0.63f, 0.24f, 1.0f);
	const TArray<FString> SlotIds = Profile.EditableSlotIds();
	HUD.DrawText(TEXT("EQUIPMENT"), Text, X, H * 0.295f, &Font, Small);
	HUD.DrawText(TEXT("RAID RISK POLICY UNAVAILABLE"), Muted, X + PanelWidth * 0.42f, H * 0.295f, &Font, Small * 0.85f);
	const int32 FirstSlot = FMath::Clamp(SelectedSlot - 3, 0, FMath::Max(0, SlotIds.Num() - 4));
	const float SlotWidth = (PanelWidth - Gap) / 2.0f;
	const float SlotHeight = H * 0.078f;
	for (int32 Index = FirstSlot; Index < FMath::Min(FirstSlot + 4, SlotIds.Num()); ++Index)
	{
		const int32 Cell = Index - FirstSlot;
		const float CellX = X + (Cell % 2) * (SlotWidth + Gap);
		const float CellY = H * 0.33f + (Cell / 2) * H * 0.087f;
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
		HUD.DrawRect(bSelected ? FLinearColor(0.23f, 0.15f, 0.07f, 1.0f) : FLinearColor(0.07f, 0.11f, 0.12f, 1.0f),
			CellX, CellY, SlotWidth, SlotHeight);
		HUD.DrawRect(bSelected ? Accent : FLinearColor(0.20f, 0.28f, 0.28f, 1.0f), CellX, CellY, 3.0f, SlotHeight);
		UTexture2D* Icon = Item && Icons ? Icons->Resolve(Profile, Item->DefinitionId) : nullptr;
		const float IconSize = Icon ? FMath::Max(0.0f, FMath::Min(SlotHeight - 8.0f, SlotWidth * 0.28f)) : 0.0f;
		if (IconSize > 0.0f)
		{
			HUD.DrawTexture(Icon, CellX + SlotWidth - IconSize - 4.0f, CellY + 4.0f, IconSize, IconSize,
				0.0f, 0.0f, 1.0f, 1.0f);
		}
		const float MaxWidth = FMath::Max(0.0f, SlotWidth - 12.0f - (IconSize > 0.0f ? IconSize + 4.0f : 0.0f));
		HUD.DrawText(FitCardText(HUD, Font, Supported ? Supported->DisplayName : SlotId, MaxWidth, Small),
			bSelected ? Accent : Muted, CellX + 7.0f, CellY + 3.0f, &Font, Small);
		const FString ItemText = Item ? Profile.ItemDisplayName(Item->DefinitionId) : Slot ? TEXT("Item details unavailable") : TEXT("Empty");
		HUD.DrawText(FitCardText(HUD, Font, ItemText, MaxWidth, Small), Text,
			CellX + 7.0f, CellY + SlotHeight * 0.48f, &Font, Small);
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + SlotWidth, CellY + SlotHeight)),
				EProximaFrontendHitAction::Slot, Index);
		}
	}
	if (SlotIds.IsEmpty())
	{
		HUD.DrawText(TEXT("No supported equipment slots returned."), Muted, X, H * 0.35f, &Font, Small);
	}
	const FString StashSummary = Profile.bHasStashCapacity
		? FString::Printf(TEXT("STASH   %d / %d slots"), Profile.Stash.Num(), Profile.StashCapacitySlots)
		: FString::Printf(TEXT("STASH   %d instances  |  capacity unavailable"), Profile.Stash.Num());
	HUD.DrawText(FitCardText(HUD, Font, StashSummary, PanelWidth, Small), Text, X, H * 0.53f, &Font, Small);
	const int32 SafeOffset = FMath::Clamp(StashOffset, 0, FMath::Max(0, Profile.Stash.Num() - StashPageSize));
	const int32 Visible = FMath::Min(StashPageSize, Profile.Stash.Num() - SafeOffset);
	const float CardWidth = (PanelWidth - Gap * 2.0f) / 3.0f;
	const float CardHeight = H * 0.075f;
	for (int32 Cell = 0; Cell < Visible; ++Cell)
	{
		const int32 Index = SafeOffset + Cell;
		const FProximaFrontendItem& Item = Profile.Stash[Index];
		const EProximaFrontendItemAvailability Availability = Profile.ItemAvailability(SelectedSlot, Index);
		const bool bCompatible = Availability == EProximaFrontendItemAvailability::Compatible;
		const float CellX = X + (Cell % 3) * (CardWidth + Gap);
		const float CellY = H * 0.575f + (Cell / 3) * H * 0.085f;
		HUD.DrawRect(bCompatible ? FLinearColor(0.10f, 0.17f, 0.15f, 1.0f) : FLinearColor(0.065f, 0.085f, 0.09f, 1.0f),
			CellX, CellY, CardWidth, CardHeight);
		if (Index == SelectedItem)
		{
			HUD.DrawRect(Accent, CellX, CellY, 3.0f, CardHeight);
		}
		UTexture2D* Icon = Icons ? Icons->Resolve(Profile, Item.DefinitionId) : nullptr;
		const float IconSize = Icon ? FMath::Max(0.0f, FMath::Min(CardHeight - 8.0f, CardWidth * 0.28f)) : 0.0f;
		if (IconSize > 0.0f)
		{
			HUD.DrawTexture(Icon, CellX + CardWidth - IconSize - 4.0f, CellY + 4.0f, IconSize, IconSize,
				0.0f, 0.0f, 1.0f, 1.0f);
		}
		const float TextWidth = FMath::Max(0.0f, CardWidth - 10.0f - (IconSize > 0.0f ? IconSize + 4.0f : 0.0f));
		HUD.DrawText(FitCardText(HUD, Font, Profile.ItemDisplayName(Item.DefinitionId), TextWidth, Small), Text,
			CellX + 5.0f, CellY + 3.0f, &Font, Small);
		const TCHAR* State = Availability == EProximaFrontendItemAvailability::Compatible ? TEXT("ASSIGN") :
			Availability == EProximaFrontendItemAvailability::EquippedHere ? TEXT("EQUIPPED") :
			Availability == EProximaFrontendItemAvailability::AssignedElsewhere ? TEXT("IN OTHER SLOT") :
			Availability == EProximaFrontendItemAvailability::Incompatible ? TEXT("INCOMPATIBLE") : TEXT("SELECT SLOT");
		const FString* Category = Profile.ItemCategories.Find(Item.DefinitionId);
		const FString Detail = Category
			? FString::Printf(TEXT("x%d  #%s  %s"), Item.Quantity, *Item.InstanceId.Right(6), **Category)
			: FString::Printf(TEXT("x%d  #%s"), Item.Quantity, *Item.InstanceId.Right(6));
		HUD.DrawText(FitCardText(HUD, Font, Detail, TextWidth, Small * 0.85f),
			Muted, CellX + 5.0f, CellY + CardHeight * 0.32f, &Font, Small * 0.85f);
		HUD.DrawText(FitCardText(HUD, Font, State, TextWidth, Small * 0.85f),
			bCompatible ? Accent : Muted, CellX + 5.0f, CellY + CardHeight * 0.62f, &Font, Small * 0.85f);
		if (!bPending)
		{
			Add(FBox2D(FVector2D(CellX, CellY), FVector2D(CellX + CardWidth, CellY + CardHeight)),
				EProximaFrontendHitAction::StashItem, Index);
		}
	}
	if (Profile.Stash.IsEmpty())
	{
		HUD.DrawText(TEXT("No items returned."), Muted, X, H * 0.59f, &Font, Small);
	}
	else
	{
		HUD.DrawText(FString::Printf(TEXT("%d-%d / %d"), SafeOffset + 1, SafeOffset + Visible, Profile.Stash.Num()),
			Muted, X, H * 0.755f, &Font, Small);
		HUD.DrawText(TEXT("< PREV"), SafeOffset > 0 && !bPending ? Accent : Muted, X + PanelWidth * 0.57f, H * 0.755f, &Font, Small);
		HUD.DrawText(TEXT("NEXT >"), SafeOffset + Visible < Profile.Stash.Num() && !bPending ? Accent : Muted,
			X + PanelWidth * 0.80f, H * 0.755f, &Font, Small);
		if (!bPending && SafeOffset > 0)
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.55f, H * 0.75f),
				FVector2D(X + PanelWidth * 0.77f, H * 0.80f)), EProximaFrontendHitAction::StashPrevious);
		}
		if (!bPending && SafeOffset + Visible < Profile.Stash.Num())
		{
			Add(FBox2D(FVector2D(X + PanelWidth * 0.78f, H * 0.75f),
				FVector2D(X + PanelWidth, H * 0.80f)), EProximaFrontendHitAction::StashNext);
		}
	}
}
