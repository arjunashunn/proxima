#include "UI/ProximaRaidHUD.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "UI/ProximaFrontendHeliosMap.h"
#include "UI/ProximaFrontendIcons.h"

namespace
{
	void DrawFitText(
		AProximaRaidHUD& HUD,
		UFont& Font,
		const FString& Text,
		const FLinearColor& Color,
		float X, float Y,
		float MaxW,
		float DesiredScale)
	{
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxW > 8.0f)
			? FMath::Min(DesiredScale, MaxW / Tw) : DesiredScale;
		HUD.DrawText(Text, Color, X, Y, &Font, FitScale);
	}

	void DrawTextureCoverFit(
		AHUD& HUD,
		UTexture2D* Tex,
		float X, float Y, float W, float H,
		const FLinearColor& Tint = FLinearColor::White)
	{
		if (!IsValid(Tex) || W <= 1.0f || H <= 1.0f)
		{
			return;
		}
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

	void DrawPortraitMonogramFallback(
		AHUD& HUD,
		UFont& Font,
		const FString& Name,
		const FLinearColor& Accent,
		float X, float Y, float W, float H)
	{
		HUD.DrawRect(FLinearColor(0.030f, 0.056f, 0.082f, 0.96f), X, Y, W, H);
		HUD.DrawRect(FLinearColor(Accent.R, Accent.G, Accent.B, 0.22f), X, Y, W, H * 0.28f);
		FString Monogram;
		TArray<FString> Words;
		Name.ParseIntoArrayWS(Words);
		for (const FString& Word : Words)
		{
			for (TCHAR Ch : Word)
			{
				if (FChar::IsAlpha(Ch))
				{
					Monogram.AppendChar(FChar::ToUpper(Ch));
					break;
				}
			}
			if (Monogram.Len() >= 2)
			{
				break;
			}
		}
		if (Monogram.IsEmpty())
		{
			Monogram = TEXT("HA");
		}
		float Tw = 0.0f, Th = 0.0f;
		HUD.GetTextSize(Monogram, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && Th > 0.0f)
			? FMath::Clamp(FMath::Min((W * 0.55f) / Tw, (H * 0.55f) / Th), 0.75f, 1.85f)
			: 1.0f;
		HUD.DrawText(Monogram, Accent,
			X + (W - Tw * FitScale) * 0.5f,
			Y + (H - Th * FitScale) * 0.5f,
			&Font, FitScale);
	}

	void DrawWrappedTextLines(
		AProximaRaidHUD& HUD,
		UFont& Font,
		const FString& Text,
		const FLinearColor& Color,
		float X, float Y, float MaxW,
		float DesiredScale,
		float LineStep,
		int32 MaxLines)
	{
		FString Remaining = Text.Left(320).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		float CurY = Y;
		for (int32 Line = 0; Line < MaxLines && !Remaining.IsEmpty(); ++Line)
		{
			float Tw = 0.0f, Th = 0.0f;
			HUD.GetTextSize(Remaining, Tw, Th, &Font, DesiredScale);
			if (Tw <= MaxW || Line == MaxLines - 1)
			{
				DrawFitText(HUD, Font, Remaining, Color, X, CurY, MaxW, DesiredScale);
				break;
			}
			int32 Len = Remaining.Len();
			while (Len > 1 && Tw > MaxW)
			{
				--Len;
				HUD.GetTextSize(Remaining.Left(Len), Tw, Th, &Font, DesiredScale);
			}
			const int32 Space = Remaining.Left(Len).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			if (Space > 0)
			{
				Len = Space;
			}
			HUD.DrawText(Remaining.Left(Len), Color, X, CurY, &Font, DesiredScale);
			Remaining = Remaining.Mid(Len).TrimStart();
			CurY += LineStep;
		}
	}

	UTexture2D* ResolveItemGearIcon(
		const UProximaFrontendIconRegistry* Icons,
		const FProximaFrontendProfile& Profile,
		const FString& DefinitionId,
		const FString& Category)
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

	void DrawPillButton(
		AProximaRaidHUD& HUD,
		FProximaFrontendLayout& Layout,
		UFont& Font,
		const FString& Label,
		float X, float Y, float W, float H,
		float FontScale,
		bool bActive,
		bool bEnabled,
		EProximaFrontendHitAction Action,
		int32 Index,
		const FLinearColor& Primary,
		const FLinearColor& Accent,
		const FLinearColor& Cyan,
		const FLinearColor& Muted)
	{
		(void)Primary;
		(void)Accent;
		(void)Cyan;
		(void)Muted;
		const bool bHovered = bEnabled && HUD.IsCanvasRectHovered(X, Y, W, H);
		FProximaFrontendLayout::DrawHeliosButton(HUD, Font, X, Y, W, H, Label, FontScale,
			bActive, bHovered, false, bEnabled, true);
		if (bEnabled)
		{
			Layout.Add(FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H)), Action, Index);
		}
	}

	void DrawActionCta(
		AProximaRaidHUD& HUD,
		FProximaFrontendLayout& Layout,
		UFont& Font,
		const FString& Label,
		float X, float Y, float W, float H,
		float FontScale,
		bool bEnabled,
		bool bPrimaryCta,
		EProximaFrontendHitAction Action,
		int32 Index,
		const FLinearColor& Primary,
		const FLinearColor& Accent,
		const FLinearColor& Cyan,
		const FLinearColor& Muted)
	{
		(void)Primary;
		(void)Accent;
		(void)Cyan;
		(void)Muted;
		const bool bHovered = bEnabled && HUD.IsCanvasRectHovered(X, Y, W, H);
		FProximaFrontendLayout::DrawHeliosButton(HUD, Font, X, Y, W, H, Label, FontScale,
			false, bHovered, bPrimaryCta, bEnabled, true);
		if (bEnabled)
		{
			Layout.Add(FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H)), Action, Index);
		}
	}
}

void AProximaRaidHUD::DrawFrontendTopNavBar(UFont& Font, float Scale)
{
	if (!Canvas || bMissionProviderOverlayOpen ||
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading)
	{
		return;
	}

	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.549f, 0.659f, 0.722f, 1.0f);          // #8CA8B8
	const FLinearColor TealBorder(0.129f, 0.259f, 0.322f, 0.92f);    // #214252

	static const TCHAR* TabLabels[] = {
		TEXT("1 RAID MAP"),
		TEXT("2 LOADOUT"),
		TEXT("3 TRADERS"),
		TEXT("4 HIDEOUT"),
		TEXT("5 CONTRACTS"),
		TEXT("6 CREW & VOICE"),
		TEXT("7 SETTINGS")
	};
	const int32 ActiveTab = Frontend.PrimaryMenuState.GetActiveHubTab();
	const float BarY = H * 0.058f;
	const float BarH = H * 0.044f;
	DrawRect(FLinearColor(0.024f, 0.055f, 0.082f, 0.94f), 0.0f, BarY, W, BarH);
	DrawRect(TealBorder, 0.0f, BarY + BarH, W, 1.0f);

	const float StartX = W * 0.050f;
	const float TotalTabW = W * 0.695f;
	const float Gap = W * 0.005f;
	const float TabW = (TotalTabW - Gap * (UE_ARRAY_COUNT(TabLabels) - 1)) / static_cast<float>(UE_ARRAY_COUNT(TabLabels));
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(TabLabels); ++Idx)
	{
		const float Tx = StartX + Idx * (TabW + Gap);
		const bool bActive = (Idx == ActiveTab);
		DrawPillButton(*this, FrontendLayout, Font, TabLabels[Idx], Tx, BarY + 3.0f, TabW, BarH - 6.0f,
			UiScale * 0.95f, bActive, true, EProximaFrontendHitAction::HubTab, Idx, Primary, Accent, Cyan, Muted);
	}

	// Top-right live Ship Scrip Credits & Level pill (real service data only).
	const float WalletX = W * 0.755f;
	const float WalletW = W * 0.195f;
	const float PillY = BarY + 3.0f;
	const float PillH = BarH - 6.0f;
	DrawRect(TealBorder, WalletX - 1.0f, PillY - 1.0f, WalletW + 2.0f, PillH + 2.0f);
	DrawRect(FLinearColor(0.039f, 0.090f, 0.133f, 0.94f), WalletX, PillY, WalletW, PillH);
	DrawRect(Beta.Wallet.bLoaded ? Emerald : (FProximaBetaApiBridge::IsAvailable() ? Cyan : Muted),
		WalletX, PillY, 3.0f, PillH);
	const FString WalletSummary = Beta.Wallet.bLoaded
		? FString::Printf(TEXT("LV %d  |  %lld SCRIP"), Beta.Wallet.OperatorLevel, static_cast<long long>(Beta.Wallet.Credits))
		: (FProximaBetaApiBridge::IsAvailable() ? TEXT("WALLET: SYNCING...") : TEXT("WALLET: OFFLINE"));
	float Tw = 0.0f, Th = 0.0f;
	GetTextSize(WalletSummary, Tw, Th, &Font);
	const float FitScale = (Tw > 0.0f && WalletW > 18.0f) ? FMath::Min(UiScale * 0.95f, (WalletW - 16.0f) / Tw) : UiScale * 0.95f;
	DrawText(WalletSummary, Beta.Wallet.bLoaded ? Emerald : Muted,
		WalletX + 10.0f, PillY + (PillH - Font.GetMaxCharHeight() * FitScale) * 0.44f, &Font, FitScale);
}

void AProximaRaidHUD::DrawFrontendWalletStrip(UFont& Font, float Scale, float X, float Y, float W)
{
	const float H = Canvas ? Canvas->SizeY : 900.0f;
	const float UiScale = Canvas ? FMath::Clamp(Canvas->SizeX / 1600.0f, 0.90f, 1.35f) : FMath::Max(0.90f, Scale);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.549f, 0.659f, 0.722f, 1.0f);
	const FLinearColor TealBorder(0.129f, 0.259f, 0.322f, 0.92f);

	const float StripH = H * 0.056f;
	DrawRect(TealBorder, X - 1.0f, Y - 1.0f, W + 2.0f, StripH + 2.0f);
	DrawRect(FLinearColor(0.039f, 0.090f, 0.133f, 0.94f), X, Y, W, StripH);
	DrawRect(Beta.Wallet.bLoaded ? Emerald : Muted, X, Y, 3.0f, StripH);

	if (Beta.Wallet.bLoaded)
	{
		DrawFitText(*this, Font,
			FString::Printf(TEXT("%s: %lld"), *Beta.Wallet.CurrencyLabel.Left(16), static_cast<long long>(Beta.Wallet.Credits)),
			Accent, X + 10.0f, Y + 5.0f, W * 0.48f, UiScale * 1.00f);
		DrawFitText(*this, Font,
			FString::Printf(TEXT("LV %d [%s]  %lld/%lld XP"),
				Beta.Wallet.OperatorLevel, *Beta.Wallet.ProgressionTier.Left(10),
				static_cast<long long>(Beta.Wallet.CurrentXp), static_cast<long long>(Beta.Wallet.NextLevelXp)),
			Cyan, X + W * 0.50f, Y + 5.0f, W * 0.48f, UiScale * 0.95f);

		const float XpRatio = Beta.Wallet.NextLevelXp > 0
			? FMath::Clamp(static_cast<float>(Beta.Wallet.CurrentXp) / static_cast<float>(Beta.Wallet.NextLevelXp), 0.0f, 1.0f) : 0.0f;
		const float BarY = Y + StripH - 9.0f;
		DrawRect(FLinearColor(0.06f, 0.10f, 0.14f, 1.0f), X + 10.0f, BarY, W - 20.0f, 5.0f);
		DrawRect(Emerald, X + 10.0f, BarY, (W - 20.0f) * XpRatio, 5.0f);
	}
	else
	{
		DrawFitText(*this, Font,
			FProximaBetaApiBridge::IsAvailable()
				? TEXT("OPERATOR WALLET & PROGRESSION: Syncing /v1/economy/wallet...")
				: TEXT("OPERATOR WALLET: Local game-api credentials not configured"),
			Muted, X + 10.0f, Y + (StripH - Font.GetMaxCharHeight() * UiScale * 0.95f) * 0.45f, W - 20.0f, UiScale * 0.95f);
	}
}

void AProximaRaidHUD::DrawTradersMarketplacePage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	const float LeftX = W * 0.072f;
	const float LeftW = W * 0.468f;
	const float Rx = W * 0.598f;
	const float Rw = W * 0.334f;

	// Sub-tabs: SHIP TRADERS | PLAYER MARKETPLACE
	const float SubY = H * 0.242f;
	const float SubH = H * 0.040f;
	const float SubW = (LeftW - 8.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("1  SHIP TRADERS"), LeftX, SubY, SubW, SubH,
		UiScale * 0.96f, Beta.CommerceSubTab == 0, !Beta.bBusy, EProximaFrontendHitAction::CommerceSubTab, 0,
		Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, TEXT("2  PLAYER MARKETPLACE"), LeftX + SubW + 8.0f, SubY, SubW, SubH,
		UiScale * 0.96f, Beta.CommerceSubTab == 1, !Beta.bBusy, EProximaFrontendHitAction::CommerceSubTab, 1,
		Primary, Accent, Cyan, Muted);

	DrawFrontendWalletStrip(Font, UiScale, Rx, H * 0.126f, Rw);

	if (Beta.CommerceSubTab == 0)
	{
		// 5-Vendor Helios Arc Showcase Strip (Portraits, Names, Roles, Accent Bars + Hover Glow)
		const TArray<FProximaHeliosVendorInfo>& Vendors = FProximaHeliosMapRegistry::GetAllVendors();
		if (Vendors.Num() > 0)
		{
			Beta.SelectedVendorIndex = FMath::Clamp(Beta.SelectedVendorIndex, 0, Vendors.Num() - 1);
		}
		const float StripY = H * 0.286f;
		const float StripH = H * 0.112f;
		const float CardGap = 5.0f;
		const float CardW = Vendors.Num() > 0
			? (LeftW - CardGap * static_cast<float>(Vendors.Num() - 1)) / static_cast<float>(Vendors.Num())
			: LeftW;
		for (int32 VIdx = 0; VIdx < Vendors.Num(); ++VIdx)
		{
			const FProximaHeliosVendorInfo& Vendor = Vendors[VIdx];
			const bool bActiveVendor = (VIdx == Beta.SelectedVendorIndex);
			const float Vx = LeftX + VIdx * (CardW + CardGap);
			const bool bVendorHovered = !Beta.bBusy && IsCanvasRectHovered(Vx, StripY, CardW, StripH);
			if (bActiveVendor || bVendorHovered)
			{
				DrawRect(FLinearColor(Vendor.AccentColor.R, Vendor.AccentColor.G, Vendor.AccentColor.B,
					bActiveVendor ? 0.28f : 0.20f), Vx - 2.0f, StripY - 2.0f, CardW + 4.0f, StripH + 4.0f);
			}
			const FLinearColor BorderCol = (bActiveVendor || bVendorHovered)
				? Vendor.AccentColor
				: FLinearColor(0.129f, 0.259f, 0.322f, 0.88f);
			DrawRect(BorderCol, Vx - 1.0f, StripY - 1.0f, CardW + 2.0f, StripH + 2.0f);
			DrawRect(bActiveVendor ? FLinearColor(0.058f, 0.115f, 0.155f, 0.98f)
				: bVendorHovered ? FLinearColor(0.050f, 0.105f, 0.145f, 0.96f)
				: FLinearColor(0.028f, 0.056f, 0.082f, 0.94f),
				Vx, StripY, CardW, StripH);
			DrawRect(Vendor.AccentColor, Vx, StripY, CardW, (bActiveVendor || bVendorHovered) ? 3.0f : 2.0f);

			const float PortY = StripY + (bActiveVendor ? 3.0f : 2.0f);
			const float PortH = StripH * 0.58f;
			const FName CacheKey(*FString::Printf(TEXT("VendorPortrait_%s"), Vendor.VendorId));
			UTexture2D* PortraitTex = HeliosTextureCache.LoadOrGetFromPaths(
				CacheKey, { FString(Vendor.PortraitAssetPath) }, HeliosHeldTextures);
			if (IsValid(PortraitTex))
			{
				DrawTextureCoverFit(*this, PortraitTex, Vx + 2.0f, PortY + 1.0f, CardW - 4.0f, PortH - 2.0f);
			}
			else
			{
				DrawPortraitMonogramFallback(*this, Font, Vendor.DisplayName, Vendor.AccentColor,
					Vx + 2.0f, PortY + 1.0f, CardW - 4.0f, PortH - 2.0f);
			}
			if (bActiveVendor)
			{
				DrawRect(FLinearColor(Vendor.AccentColor.R, Vendor.AccentColor.G, Vendor.AccentColor.B, 0.20f),
					Vx + 2.0f, PortY + PortH - 3.0f, CardW - 4.0f, 2.0f);
			}

			const float LabelY = PortY + PortH + 2.0f;
			DrawFitText(*this, Font, Vendor.ShortName, bActiveVendor ? Primary : Muted,
				Vx + 4.0f, LabelY, CardW - 8.0f, UiScale * 0.80f);
			DrawFitText(*this, Font, Vendor.ShortRole, Vendor.AccentColor,
				Vx + 4.0f, LabelY + (StripH - PortH) * 0.44f, CardW - 8.0f, UiScale * 0.72f);

			if (!Beta.bBusy)
			{
				FrontendLayout.Add(FBox2D(FVector2D(Vx, StripY), FVector2D(Vx + CardW, StripY + StripH)),
					EProximaFrontendHitAction::TraderVendorSelect, VIdx);
			}
		}

		// Category filter strip
		static const TCHAR* Cats[] = { TEXT("ALL"), TEXT("WPN"), TEXT("AMO"), TEXT("ARM"), TEXT("MED"), TEXT("UTL"), TEXT("SLV") };
		const float CatY = H * 0.404f;
		const float CatH = H * 0.030f;
		const float CatW = (LeftW - 18.0f) / 7.0f;
		for (int32 C = 0; C < 7; ++C)
		{
			DrawPillButton(*this, FrontendLayout, Font, Cats[C], LeftX + C * (CatW + 3.0f), CatY, CatW, CatH,
				UiScale * 0.90f, Beta.TraderCategoryFilter == C, !Beta.bBusy,
				EProximaFrontendHitAction::TraderCategory, C, Primary, Accent, Cyan, Muted);
		}

		const TArray<FProximaBetaTraderItem> Items = Beta.GetFilteredTraderItems();
		const int32 PageSize = 6;
		const int32 MaxPage = FMath::Max(0, (Items.Num() - 1) / PageSize);
		Beta.TraderPage = FMath::Clamp(Beta.TraderPage, 0, MaxPage);
		const int32 StartIdx = Beta.TraderPage * PageSize;
		const int32 EndIdx = FMath::Min(StartIdx + PageSize, Items.Num());

		float RowY = H * 0.440f;
		const float RowH = H * 0.054f;
		if (!Beta.bTradersLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading shipboard traders from /v1/economy/traders...")
				: TEXT("Ship traders unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.96f);
		}
		else if (Items.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No trader offers in this category. Click ALL or switch vendor."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.94f);
		}
		else
		{
			for (int32 Idx = StartIdx; Idx < EndIdx; ++Idx)
			{
				const FProximaBetaTraderItem& Item = Items[Idx];
				const bool bSel = (Idx == Beta.TraderSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : Cyan, LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				const float IconH = FMath::Min(38.0f, FMath::Max(26.0f, RowH - 6.0f));
				UTexture2D* GearIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
					Item.DefinitionId, Item.Category);
				const float Aspect = (IsValid(GearIcon) && GearIcon->GetSizeY() > 0)
					? FMath::Clamp(static_cast<float>(GearIcon->GetSizeX()) / static_cast<float>(GearIcon->GetSizeY()), 1.0f, 1.85f)
					: 1.0f;
				const float IconW = FMath::Min(LeftW * 0.16f, IconH * Aspect);
				FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, GearIcon,
					Item.DefinitionId, Item.Category, LeftX + 7.0f, RowY + (RowH - IconH) * 0.5f, IconW, IconH);

				const float TextX = LeftX + IconW + 14.0f;
				const float TextW = FMath::Max(40.0f, LeftW - IconW - 22.0f);
				DrawFitText(*this, Font, Item.DisplayName,
					bSel ? Emerald : Primary, TextX, RowY + 3.0f, TextW * 0.68f, UiScale * 0.95f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%lld SCRIP"), static_cast<long long>(Item.BuyCredits)),
					Emerald, TextX + TextW * 0.70f, RowY + 3.0f, TextW * 0.30f, UiScale * 0.92f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%s  |  %s  |  Stock %d"), *Item.TraderName, *Item.Rarity, Item.Stock),
					Muted, TextX, RowY + RowH * 0.52f, TextW, UiScale * 0.86f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::TraderItem, Idx);
				RowY += RowH + 4.0f;
			}

			// Pagination strip
			const float PageY = H * 0.802f;
			DrawFitText(*this, Font, FString::Printf(TEXT("PAGE %d / %d  (%d OFFERS)"), Beta.TraderPage + 1, MaxPage + 1, Items.Num()),
				Muted, LeftX, PageY + 5.0f, LeftW * 0.56f, UiScale * 0.95f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.58f, PageY, LeftW * 0.19f, H * 0.036f,
				UiScale * 0.95f, false, Beta.TraderPage > 0 && !Beta.bBusy, EProximaFrontendHitAction::TraderPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.036f,
				UiScale * 0.95f, false, Beta.TraderPage < MaxPage && !Beta.bBusy, EProximaFrontendHitAction::TraderNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right upper panel: Active Vendor Shop Location Backdrop + Bio + Services
		const float Vy = H * 0.190f;
		const float Vh = H * 0.236f;
		if (Vendors.IsValidIndex(Beta.SelectedVendorIndex))
		{
			const FProximaHeliosVendorInfo& ActiveVendor = Vendors[Beta.SelectedVendorIndex];
			DrawRect(ActiveVendor.AccentColor, Rx - 1.0f, Vy - 1.0f, Rw + 2.0f, Vh + 2.0f);
			DrawRect(FLinearColor(0.026f, 0.048f, 0.068f, 0.96f), Rx, Vy, Rw, Vh);
			DrawRect(ActiveVendor.AccentColor, Rx, Vy, Rw, 3.0f);

			const float BannerH = Vh * 0.50f;
			const FName LocKey(*FString::Printf(TEXT("VendorLocation_%s"), ActiveVendor.VendorId));
			UTexture2D* LocationTex = HeliosTextureCache.LoadOrGetFromPaths(
				LocKey, { FString(ActiveVendor.LocationAssetPath) }, HeliosHeldTextures);
			if (IsValid(LocationTex))
			{
				DrawTextureCoverFit(*this, LocationTex, Rx + 2.0f, Vy + 3.0f, Rw - 4.0f, BannerH - 3.0f);
				// Subtle gradient scrim at bottom of shop location for crisp readable overlay text
				DrawRect(FLinearColor(0.015f, 0.030f, 0.045f, 0.62f), Rx + 2.0f, Vy + BannerH * 0.48f, Rw - 4.0f, BannerH * 0.52f);
				DrawRect(FLinearColor(0.015f, 0.030f, 0.045f, 0.58f), Rx + 2.0f, Vy + 3.0f, Rw * 0.66f, 20.0f);
			}
			else
			{
				DrawRect(FLinearColor(0.034f, 0.064f, 0.092f, 0.96f), Rx + 2.0f, Vy + 3.0f, Rw - 4.0f, BannerH - 3.0f);
			}

			// Inset portrait thumbnail in top-right of location banner
			const float InsetH = BannerH - 12.0f;
			const float InsetW = FMath::Min(Rw * 0.28f, InsetH * 1.38f);
			const float InsetX = Rx + Rw - InsetW - 8.0f;
			const float InsetY = Vy + 7.0f;
			DrawRect(ActiveVendor.AccentColor, InsetX - 1.0f, InsetY - 1.0f, InsetW + 2.0f, InsetH + 2.0f);
			const FName PortKey(*FString::Printf(TEXT("VendorPortrait_%s"), ActiveVendor.VendorId));
			UTexture2D* InsetPort = HeliosTextureCache.LoadOrGetFromPaths(
				PortKey, { FString(ActiveVendor.PortraitAssetPath) }, HeliosHeldTextures);
			if (IsValid(InsetPort))
			{
				DrawTextureCoverFit(*this, InsetPort, InsetX, InsetY, InsetW, InsetH);
			}
			else
			{
				DrawPortraitMonogramFallback(*this, Font, ActiveVendor.DisplayName, ActiveVendor.AccentColor,
					InsetX, InsetY, InsetW, InsetH);
			}

			const float BannerTextW = FMath::Max(60.0f, Rw - InsetW - 24.0f);
			DrawFitText(*this, Font, FString::Printf(TEXT("LOCATION: %s"), ActiveVendor.Location),
				ActiveVendor.AccentColor, Rx + 8.0f, Vy + 5.0f, BannerTextW, UiScale * 0.78f);
			DrawFitText(*this, Font, ActiveVendor.DisplayName, Primary,
				Rx + 8.0f, Vy + BannerH * 0.54f, BannerTextW, UiScale * 1.02f);
			DrawFitText(*this, Font, ActiveVendor.Role, ActiveVendor.AccentColor,
				Rx + 8.0f, Vy + BannerH * 0.78f, BannerTextW, UiScale * 0.80f);

			const float BioY = Vy + BannerH + 6.0f;
			DrawWrappedTextLines(*this, Font, ActiveVendor.Bio, Primary,
				Rx + 10.0f, BioY, Rw - 20.0f, UiScale * 0.82f, Font.GetMaxCharHeight() * UiScale * 0.86f + 4.0f, 2);
			DrawFitText(*this, Font, FString::Printf(TEXT("SERVICES: %s"), ActiveVendor.ServicesSummary),
				ActiveVendor.AccentColor, Rx + 10.0f, Vy + Vh - 22.0f * UiScale, Rw - 20.0f, UiScale * 0.78f);
		}

		// Right mid panel: Selected Offer Inspector with Helios Arc Aspect-Fit Gear Icon
		const float Iy = H * 0.434f;
		const float Ih = H * 0.136f;
		FProximaFrontendLayout::DrawHeliosPanel(*this, Rx, Iy, Rw, Ih,
			FLinearColor(0.036f, 0.082f, 0.122f, 0.94f), FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), Cyan, true);
		DrawFitText(*this, Font, TEXT("TRADER OFFER INSPECTOR"), Cyan, Rx + 10.0f, Iy + 6.0f, Rw - 20.0f, UiScale * 0.96f);
		if (Items.IsValidIndex(Beta.TraderSelected))
		{
			const FProximaBetaTraderItem& Sel = Items[Beta.TraderSelected];
			const float IconH = FMath::Clamp(Ih - 34.0f, 44.0f, 74.0f);
			UTexture2D* SelIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
				Sel.DefinitionId, Sel.Category);
			const float Aspect = (IsValid(SelIcon) && SelIcon->GetSizeY() > 0)
				? FMath::Clamp(static_cast<float>(SelIcon->GetSizeX()) / static_cast<float>(SelIcon->GetSizeY()), 1.0f, 1.9f)
				: 1.0f;
			const float IconW = FMath::Min(Rw * 0.34f, IconH * Aspect);
			FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, SelIcon,
				Sel.DefinitionId, Sel.Category, Rx + 10.0f, Iy + 28.0f, IconW, IconH);

			const float Tx = Rx + IconW + 18.0f;
			const float Tw = FMath::Max(40.0f, Rw - IconW - 28.0f);
			DrawFitText(*this, Font, Sel.DisplayName, Primary, Tx, Iy + 26.0f, Tw, UiScale * 0.98f);
			DrawFitText(*this, Font, FString::Printf(TEXT("%s (T%d)  |  %s  |  %s"),
				*Sel.TraderName, Sel.RequiredRank, *Sel.Rarity, *Sel.Category),
				Accent, Tx, Iy + 26.0f + Ih * 0.20f, Tw, UiScale * 0.84f);
			DrawFitText(*this, Font, Sel.StatsSummary.Left(72), Muted,
				Tx, Iy + 26.0f + Ih * 0.40f, Tw, UiScale * 0.82f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Buy: %lld Scrip  |  Sell: %lld Scrip"),
				static_cast<long long>(Sel.BuyCredits), static_cast<long long>(Sel.SellCredits)),
				Emerald, Tx, Iy + 26.0f + Ih * 0.58f, Tw, UiScale * 0.88f);
		}
		else
		{
			DrawFitText(*this, Font, TEXT("Select an offer to inspect gear icon, stats & price."), Muted,
				Rx + 10.0f, Iy + Ih * 0.44f, Rw - 20.0f, UiScale * 0.90f);
		}

		const bool bCanBuy = !Beta.bBusy && Items.IsValidIndex(Beta.TraderSelected);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("BUY SELECTED OFFER"), Rx, H * 0.582f, Rw, H * 0.052f,
			UiScale * 0.98f, bCanBuy, true, EProximaFrontendHitAction::TraderBuy, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("SELL STASH ITEM TO TRADER"), Rx, H * 0.646f, Rw, H * 0.050f,
			UiScale * 0.96f, !Beta.bBusy && Frontend.bFrontendDataAvailable && !Frontend.FrontendProfile.Stash.IsEmpty(), false,
			EProximaFrontendHitAction::TraderSell, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH TRADERS  (F5)"), Rx, H * 0.708f, Rw, H * 0.048f,
			UiScale * 0.94f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// PLAYER MARKETPLACE
		const int32 PageSize = 6;
		const int32 MaxPage = FMath::Max(0, (Beta.MarketListings.Num() - 1) / PageSize);
		Beta.MarketPage = FMath::Clamp(Beta.MarketPage, 0, MaxPage);
		const int32 StartIdx = Beta.MarketPage * PageSize;
		const int32 EndIdx = FMath::Min(StartIdx + PageSize, Beta.MarketListings.Num());

		float RowY = H * 0.294f;
		const float RowH = H * 0.075f;
		if (!Beta.bMarketLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading player listings from /v1/marketplace/listings...")
				: TEXT("Marketplace unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else if (Beta.MarketListings.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No active player listings. List an item from your stash!"), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else
		{
			for (int32 Idx = StartIdx; Idx < EndIdx; ++Idx)
			{
				const FProximaBetaMarketListing& Listing = Beta.MarketListings[Idx];
				const bool bSel = (Idx == Beta.MarketSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (Listing.bOwnedByPlayer ? Emerald : Cyan), LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				const float IconH = FMath::Min(38.0f, FMath::Max(26.0f, RowH - 8.0f));
				UTexture2D* ListingIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
					Listing.DefinitionId, Listing.Category);
				const float Aspect = (IsValid(ListingIcon) && ListingIcon->GetSizeY() > 0)
					? FMath::Clamp(static_cast<float>(ListingIcon->GetSizeX()) / static_cast<float>(ListingIcon->GetSizeY()), 1.0f, 1.85f)
					: 1.0f;
				const float IconW = FMath::Min(LeftW * 0.16f, IconH * Aspect);
				FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, ListingIcon,
					Listing.DefinitionId, Listing.Category, LeftX + 7.0f, RowY + (RowH - IconH) * 0.5f, IconW, IconH);

				const float TextX = LeftX + IconW + 14.0f;
				const float TextW = FMath::Max(40.0f, LeftW - IconW - 22.0f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%s x%d"), *Listing.DisplayName, Listing.Quantity),
					bSel ? Emerald : Primary, TextX, RowY + 6.0f, TextW * 0.68f, UiScale * 0.98f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%lld SCRIP"), static_cast<long long>(Listing.PriceCredits)),
					Emerald, TextX + TextW * 0.70f, RowY + 6.0f, TextW * 0.30f, UiScale * 0.94f);
				DrawFitText(*this, Font, FString::Printf(TEXT("Seller: %s%s  |  %s"),
					*Listing.SellerId, Listing.bOwnedByPlayer ? TEXT(" (YOU)") : TEXT(""), *Listing.Status.ToUpper()),
					Muted, TextX, RowY + RowH * 0.54f, TextW, UiScale * 0.90f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::MarketListing, Idx);
				RowY += RowH + 5.0f;
			}

			const float PageY = H * 0.800f;
			DrawFitText(*this, Font, FString::Printf(TEXT("PAGE %d / %d  (%d LISTINGS)"), Beta.MarketPage + 1, MaxPage + 1, Beta.MarketListings.Num()),
				Muted, LeftX, PageY + 5.0f, LeftW * 0.56f, UiScale * 0.95f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.58f, PageY, LeftW * 0.19f, H * 0.036f,
				UiScale * 0.95f, false, Beta.MarketPage > 0 && !Beta.bBusy, EProximaFrontendHitAction::MarketPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.036f,
				UiScale * 0.95f, false, Beta.MarketPage < MaxPage && !Beta.bBusy, EProximaFrontendHitAction::MarketNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right panel: Listing inspector + Buy / List / Cancel
		const bool bHasSel = Beta.MarketListings.IsValidIndex(Beta.MarketSelected);
		const bool bOwnSel = bHasSel && Beta.MarketListings[Beta.MarketSelected].bOwnedByPlayer;
		FProximaFrontendLayout::DrawHeliosPanel(*this, Rx, H * 0.196f, Rw, H * 0.265f,
			FLinearColor(0.036f, 0.082f, 0.122f, 0.94f), FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), Cyan, true);
		DrawFitText(*this, Font, TEXT("MARKETPLACE ORDER SETTLEMENT"), Cyan, Rx + 12.0f, H * 0.206f, Rw - 24.0f, UiScale * 1.10f);
		if (bHasSel)
		{
			const FProximaBetaMarketListing& Sel = Beta.MarketListings[Beta.MarketSelected];
			const float IconH = FMath::Clamp(H * 0.088f, 48.0f, 76.0f);
			UTexture2D* SelIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
				Sel.DefinitionId, Sel.Category);
			const float Aspect = (IsValid(SelIcon) && SelIcon->GetSizeY() > 0)
				? FMath::Clamp(static_cast<float>(SelIcon->GetSizeX()) / static_cast<float>(SelIcon->GetSizeY()), 1.0f, 1.9f)
				: 1.0f;
			const float IconW = FMath::Min(Rw * 0.34f, IconH * Aspect);
			FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, SelIcon,
				Sel.DefinitionId, Sel.Category, Rx + 12.0f, H * 0.252f, IconW, IconH);

			const float Tx = Rx + IconW + 20.0f;
			const float Tw = FMath::Max(40.0f, Rw - IconW - 32.0f);
			DrawFitText(*this, Font, FString::Printf(TEXT("%s  x%d"), *Sel.DisplayName, Sel.Quantity), Primary, Tx, H * 0.252f, Tw, UiScale * 1.02f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Ask Price: %lld Ship Scrip"), static_cast<long long>(Sel.PriceCredits)), Emerald, Tx, H * 0.296f, Tw, UiScale * 0.96f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Seller: %s  |  Status: %s"), *Sel.SellerId, *Sel.Status), Muted, Tx, H * 0.340f, Tw, UiScale * 0.90f);
			DrawFitText(*this, Font, TEXT("Atomic SQLite credit & stash settlement on confirm."), Cyan, Rx + 12.0f, H * 0.398f, Rw - 24.0f, UiScale * 0.90f);
		}
		else
		{
			DrawFitText(*this, Font, TEXT("Select a listing to buy or cancel."), Muted, Rx + 12.0f, H * 0.260f, Rw - 24.0f, UiScale * 0.95f);
		}

		DrawActionCta(*this, FrontendLayout, Font, TEXT("BUY SELECTED LISTING"), Rx, H * 0.484f, Rw, H * 0.054f,
			UiScale * 1.00f, !Beta.bBusy && bHasSel && !bOwnSel, true, EProximaFrontendHitAction::MarketBuy, 0,
			Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("LIST STASH ITEM (250 SCRIP)"), Rx, H * 0.550f, Rw, H * 0.052f,
			UiScale * 0.96f, !Beta.bBusy && Frontend.bFrontendDataAvailable && !Frontend.FrontendProfile.Stash.IsEmpty(), false,
			EProximaFrontendHitAction::MarketListStash, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("CANCEL OWN LISTING"), Rx, H * 0.616f, Rw, H * 0.052f,
			UiScale * 0.96f, !Beta.bBusy && bOwnSel, false, EProximaFrontendHitAction::MarketCancel, 0,
			Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH MARKET  (F5)"), Rx, H * 0.682f, Rw, H * 0.050f,
			UiScale * 0.96f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawHideoutCraftingPage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	const float LeftX = W * 0.072f;
	const float LeftW = W * 0.468f;
	const float Rx = W * 0.598f;
	const float Rw = W * 0.334f;

	const float SubY = H * 0.242f;
	const float SubH = H * 0.040f;
	const float SubW = (LeftW - 8.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("1  SHIPBOARD HIDEOUT (8)"), LeftX, SubY, SubW, SubH,
		UiScale * 0.96f, Beta.HideoutSubTab == 0, !Beta.bBusy, EProximaFrontendHitAction::HideoutSubTab, 0,
		Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, TEXT("2  CRAFTING BENCH (1000+)"), LeftX + SubW + 8.0f, SubY, SubW, SubH,
		UiScale * 0.96f, Beta.HideoutSubTab == 1, !Beta.bBusy, EProximaFrontendHitAction::HideoutSubTab, 1,
		Primary, Accent, Cyan, Muted);

	DrawFrontendWalletStrip(Font, UiScale, Rx, H * 0.126f, Rw);

	if (Beta.HideoutSubTab == 0)
	{
		float RowY = H * 0.292f;
		const float RowH = H * 0.064f;
		if (!Beta.bHideoutLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading 8 shipboard hideout stations from /v1/hideout/state...")
				: TEXT("Hideout state unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else if (Beta.HideoutStations.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No hideout stations returned by service."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else
		{
			const int32 MaxVisible = FMath::Min(8, Beta.HideoutStations.Num());
			for (int32 Idx = 0; Idx < MaxVisible; ++Idx)
			{
				const FProximaBetaHideoutStation& St = Beta.HideoutStations[Idx];
				const bool bSel = (Idx == Beta.HideoutSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (St.Level >= St.MaxLevel ? Emerald : Cyan), LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				DrawFitText(*this, Font, St.DisplayName,
					bSel ? Emerald : Primary, LeftX + 12.0f, RowY + 5.0f, LeftW * 0.72f, UiScale * 0.98f);
				DrawFitText(*this, Font, FString::Printf(TEXT("LV %d / %d"), St.Level, St.MaxLevel),
					St.Level >= St.MaxLevel ? Emerald : Accent, LeftX + LeftW * 0.76f, RowY + 5.0f, LeftW * 0.22f, UiScale * 0.96f);

				// 5 level progress pips
				const float PipX = LeftX + 12.0f;
				const float PipY = RowY + RowH - 12.0f;
				for (int32 Pip = 0; Pip < FMath::Min(5, St.MaxLevel); ++Pip)
				{
					DrawRect(Pip < St.Level ? Emerald : FLinearColor(0.10f, 0.16f, 0.22f, 1.0f),
						PipX + Pip * 22.0f, PipY, 18.0f, 6.0f);
				}
				DrawFitText(*this, Font, St.PassiveBonus.Left(54), Muted, PipX + 120.0f, RowY + RowH * 0.54f, LeftW - 140.0f, UiScale * 0.95f);

				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::HideoutStation, Idx);
				RowY += RowH + 4.0f;
			}
		}

		// Right station detail & upgrade CTA
		FProximaFrontendLayout::DrawHeliosPanel(*this, Rx, H * 0.196f, Rw, H * 0.340f,
			FLinearColor(0.036f, 0.082f, 0.122f, 0.94f), FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), Emerald, true);
		DrawFitText(*this, Font, TEXT("STATION UPGRADE MODULE"), Emerald, Rx + 12.0f, H * 0.206f, Rw - 24.0f, UiScale * 1.12f);
		bool bCanUpgrade = false;
		if (Beta.HideoutStations.IsValidIndex(Beta.HideoutSelected))
		{
			const FProximaBetaHideoutStation& St = Beta.HideoutStations[Beta.HideoutSelected];
			bCanUpgrade = !Beta.bBusy && St.Level < St.MaxLevel && St.bCanUpgrade;
			DrawFitText(*this, Font, FString::Printf(TEXT("%s  (Level %d / %d)"), *St.DisplayName, St.Level, St.MaxLevel),
				Primary, Rx + 12.0f, H * 0.252f, Rw - 24.0f, UiScale * 1.05f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Active Bonus: %s"), *St.PassiveBonus),
				Cyan, Rx + 12.0f, H * 0.298f, Rw - 24.0f, UiScale * 0.95f);
			if (!St.NextBonus.IsEmpty())
			{
				DrawFitText(*this, Font, FString::Printf(TEXT("Next Level: %s"), *St.NextBonus),
					Emerald, Rx + 12.0f, H * 0.340f, Rw - 24.0f, UiScale * 0.95f);
			}
			DrawFitText(*this, Font, St.Level >= St.MaxLevel
				? TEXT("MAX LEVEL REACHED")
				: FString::Printf(TEXT("Upgrade Cost: %lld Ship Scrip"), static_cast<long long>(St.UpgradeCostCredits)),
				St.Level >= St.MaxLevel ? Emerald : Accent, Rx + 12.0f, H * 0.390f, Rw - 24.0f, UiScale * 1.00f);
			if (!St.RequiredMaterials.IsEmpty())
			{
				DrawFitText(*this, Font, FString::Printf(TEXT("Materials: %s"), *St.RequiredMaterials),
					Muted, Rx + 12.0f, H * 0.436f, Rw - 24.0f, UiScale * 0.95f);
			}
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("UPGRADE STATION"), Rx, H * 0.558f, Rw, H * 0.056f,
			UiScale * 1.00f, bCanUpgrade, true, EProximaFrontendHitAction::HideoutUpgrade, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH HIDEOUT  (F5)"), Rx, H * 0.628f, Rw, H * 0.050f,
			UiScale * 0.96f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// CRAFTING BENCH (1,000+ Recipes)
		static const TCHAR* StationLabels[] = {
			TEXT("ALL"), TEXT("WRK"), TEXT("MED"), TEXT("AIR"), TEXT("PWR"), TEXT("STH"), TEXT("ARM"), TEXT("HYD"), TEXT("COM")
		};
		const float FiltY = H * 0.288f;
		const float FiltH = H * 0.034f;
		const float FiltW = (LeftW - 16.0f) / 9.0f;
		for (int32 S = 0; S < 9; ++S)
		{
			DrawPillButton(*this, FrontendLayout, Font, StationLabels[S], LeftX + S * (FiltW + 2.0f), FiltY, FiltW, FiltH,
				UiScale * 0.95f, Beta.CraftStationFilter == S, !Beta.bBusy,
				EProximaFrontendHitAction::CraftStationFilter, S, Primary, Accent, Cyan, Muted);
		}

		float RowY = H * 0.332f;
		const float RowH = H * 0.056f;
		if (!Beta.Crafting.bLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading crafting recipes from /v1/crafting/recipes...")
				: TEXT("Crafting catalog unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else if (Beta.Crafting.Recipes.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No recipes found for this station filter."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else
		{
			const int32 Visible = FMath::Min(8, Beta.Crafting.Recipes.Num());
			for (int32 Idx = 0; Idx < Visible; ++Idx)
			{
				const FProximaBetaCraftingRecipe& Recipe = Beta.Crafting.Recipes[Idx];
				const bool bSel = (Idx == Beta.CraftSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (Recipe.bCraftable ? Emerald : Muted), LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				const float IconH = FMath::Max(24.0f, RowH - 8.0f);
				UTexture2D* RecipeIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
					Recipe.OutputDefinitionId, FString());
				const float Aspect = (IsValid(RecipeIcon) && RecipeIcon->GetSizeY() > 0)
					? FMath::Clamp(static_cast<float>(RecipeIcon->GetSizeX()) / static_cast<float>(RecipeIcon->GetSizeY()), 1.0f, 1.85f)
					: 1.0f;
				const float IconW = FMath::Min(LeftW * 0.16f, IconH * Aspect);
				FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, RecipeIcon,
					Recipe.OutputDefinitionId, FString(), LeftX + 7.0f, RowY + 4.0f, IconW, IconH);

				const float TextX = LeftX + IconW + 14.0f;
				const float TextW = FMath::Max(40.0f, LeftW - IconW - 22.0f);
				DrawFitText(*this, Font, Recipe.DisplayName,
					bSel ? Emerald : Primary, TextX, RowY + 4.0f, TextW * 0.74f, UiScale * 0.94f);
				DrawFitText(*this, Font, Recipe.bCraftable ? TEXT("READY") : TEXT("MISSING"),
					Recipe.bCraftable ? Emerald : Danger, TextX + TextW * 0.76f, RowY + 4.0f, TextW * 0.24f, UiScale * 0.90f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%s  ->  %s x%d"), *Recipe.StationName, *Recipe.OutputName, Recipe.OutputQuantity),
					Muted, TextX, RowY + RowH * 0.52f, TextW, UiScale * 0.88f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::CraftRecipe, Idx);
				RowY += RowH + 3.0f;
			}

			const float PageY = H * 0.806f;
			DrawFitText(*this, Font, FString::Printf(TEXT("PAGE %d / %d  (%d TOTAL RECIPES)"),
				Beta.Crafting.Page, Beta.Crafting.TotalPages, Beta.Crafting.TotalCount),
				Cyan, LeftX, PageY + 4.0f, LeftW * 0.58f, UiScale * 0.95f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.60f, PageY, LeftW * 0.18f, H * 0.036f,
				UiScale * 0.95f, false, Beta.CraftPage > 1 && !Beta.bBusy, EProximaFrontendHitAction::CraftPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.036f,
				UiScale * 0.95f, false, Beta.CraftPage < Beta.Crafting.TotalPages && !Beta.bBusy, EProximaFrontendHitAction::CraftNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right recipe blueprint card & Craft CTA
		FProximaFrontendLayout::DrawHeliosPanel(*this, Rx, H * 0.196f, Rw, H * 0.340f,
			FLinearColor(0.036f, 0.082f, 0.122f, 0.94f), FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), Cyan, true);
		DrawFitText(*this, Font, TEXT("CRAFTING SCHEMATIC"), Cyan, Rx + 12.0f, H * 0.206f, Rw - 24.0f, UiScale * 1.12f);
		bool bCanCraft = false;
		if (Beta.Crafting.Recipes.IsValidIndex(Beta.CraftSelected))
		{
			const FProximaBetaCraftingRecipe& Sel = Beta.Crafting.Recipes[Beta.CraftSelected];
			bCanCraft = !Beta.bBusy && Sel.bCraftable;
			const float IconH = FMath::Clamp(H * 0.088f, 48.0f, 76.0f);
			UTexture2D* SelIcon = ResolveItemGearIcon(FrontendIconRegistry, Frontend.FrontendProfile,
				Sel.OutputDefinitionId, FString());
			const float Aspect = (IsValid(SelIcon) && SelIcon->GetSizeY() > 0)
				? FMath::Clamp(static_cast<float>(SelIcon->GetSizeX()) / static_cast<float>(SelIcon->GetSizeY()), 1.0f, 1.9f)
				: 1.0f;
			const float IconW = FMath::Min(Rw * 0.34f, IconH * Aspect);
			FProximaFrontendLayout::DrawAspectFitItemIcon(*this, Font, SelIcon,
				Sel.OutputDefinitionId, FString(), Rx + 12.0f, H * 0.252f, IconW, IconH);

			const float Tx = Rx + IconW + 20.0f;
			const float Tw = FMath::Max(40.0f, Rw - IconW - 32.0f);
			DrawFitText(*this, Font, Sel.DisplayName, Primary, Tx, H * 0.252f, Tw, UiScale * 1.02f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Station: %s"), *Sel.StationName), Cyan, Tx, H * 0.296f, Tw, UiScale * 0.92f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Output: %s x%d"), *Sel.OutputName, Sel.OutputQuantity), Emerald, Tx, H * 0.338f, Tw, UiScale * 0.94f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Inputs: %s"), *Sel.IngredientsSummary), Muted, Rx + 12.0f, H * 0.392f, Rw - 24.0f, UiScale * 0.92f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Fee: %lld Scrip  |  %s"),
				static_cast<long long>(Sel.CreditCost),
				Sel.bCraftable ? TEXT("ELIGIBLE — INSTANT INTO STASH") : *Sel.IneligibleReason),
				Sel.bCraftable ? Emerald : Danger, Rx + 12.0f, H * 0.448f, Rw - 24.0f, UiScale * 0.92f);
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("CRAFT INTO DURABLE STASH"), Rx, H * 0.558f, Rw, H * 0.056f,
			UiScale * 1.00f, bCanCraft, true, EProximaFrontendHitAction::CraftExecute, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH RECIPES  (F5)"), Rx, H * 0.628f, Rw, H * 0.050f,
			UiScale * 0.96f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawFactionsQuestsSubPage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	const float LeftX = W * 0.072f;
	const float LeftW = W * 0.468f;
	const float Rx = W * 0.598f;
	const float Rw = W * 0.334f;

	DrawFrontendWalletStrip(Font, UiScale, Rx, H * 0.126f, Rw);

	if (Beta.FactionsQuestsSubTab == 1)
	{
		// 500+ QUESTS CATALOG
		static const TCHAR* TierLabels[] = { TEXT("ALL TIERS"), TEXT("BEGINNING"), TEXT("MID GAME"), TEXT("END GAME") };
		const float FiltY = H * 0.288f;
		const float FiltH = H * 0.034f;
		const float FiltW = (LeftW - 12.0f) / 4.0f;
		for (int32 T = 0; T < 4; ++T)
		{
			DrawPillButton(*this, FrontendLayout, Font, TierLabels[T], LeftX + T * (FiltW + 4.0f), FiltY, FiltW, FiltH,
				UiScale * 0.95f, Beta.QuestTierFilter == T, !Beta.bBusy,
				EProximaFrontendHitAction::QuestTierFilter, T, Primary, Accent, Cyan, Muted);
		}

		float RowY = H * 0.332f;
		const float RowH = H * 0.056f;
		if (!Beta.Quests.bLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading 500+ shipboard quests from /v1/quests/catalog...")
				: TEXT("Quest catalog unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else if (Beta.Quests.Quests.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No quests in this progression tier."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else
		{
			const int32 Visible = FMath::Min(8, Beta.Quests.Quests.Num());
			for (int32 Idx = 0; Idx < Visible; ++Idx)
			{
				const FProximaBetaQuestEntry& Q = Beta.Quests.Quests[Idx];
				const bool bSel = (Idx == Beta.QuestSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (Q.bClaimable ? Emerald : Cyan), LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				DrawFitText(*this, Font, Q.Title,
					bSel ? Emerald : Primary, LeftX + 12.0f, RowY + 4.0f, LeftW * 0.74f, UiScale * 0.96f);
				const FString Badge = Q.bClaimable ? TEXT("CLAIM!") : Q.Status.ToUpper();
				DrawFitText(*this, Font, Badge.Left(12), Q.bClaimable ? Emerald : Cyan, LeftX + LeftW * 0.78f, RowY + 4.0f, LeftW * 0.20f, UiScale * 0.95f);
				DrawFitText(*this, Font, FString::Printf(TEXT("[%s] %s  |  %s"), *Q.Tier.ToUpper(), *Q.FactionName, *Q.RewardSummary),
					Muted, LeftX + 10.0f, RowY + RowH * 0.52f, LeftW - 20.0f, UiScale * 0.95f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::QuestEntry, Idx);
				RowY += RowH + 3.0f;
			}

			const float PageY = H * 0.806f;
			DrawFitText(*this, Font, FString::Printf(TEXT("PAGE %d / %d  (%d TOTAL QUESTS)"),
				Beta.Quests.Page, Beta.Quests.TotalPages, Beta.Quests.TotalCount),
				Cyan, LeftX, PageY + 4.0f, LeftW * 0.58f, UiScale * 0.95f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.60f, PageY, LeftW * 0.18f, H * 0.036f,
				UiScale * 0.95f, false, Beta.QuestPage > 1 && !Beta.bBusy, EProximaFrontendHitAction::QuestPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.036f,
				UiScale * 0.95f, false, Beta.QuestPage < Beta.Quests.TotalPages && !Beta.bBusy, EProximaFrontendHitAction::QuestNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right quest briefing & Rewards with Quest Giver Portrait
		DrawRect(FLinearColor(0.034f, 0.054f, 0.074f, 0.94f), Rx, H * 0.196f, Rw, H * 0.340f);
		DrawRect(Cyan, Rx, H * 0.196f, Rw, 2.0f);
		DrawFitText(*this, Font, TEXT("QUEST BRIEFING & REWARDS"), Cyan, Rx + 12.0f, H * 0.204f, Rw - 24.0f, UiScale * 1.08f);
		bool bCanAccept = false;
		bool bCanClaim = false;
		const bool bProbation = (Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active);
		if (Beta.Quests.Quests.IsValidIndex(Beta.QuestSelected))
		{
			const FProximaBetaQuestEntry& Sel = Beta.Quests.Quests[Beta.QuestSelected];
			bCanAccept = !Beta.bBusy && Sel.bAvailable && !bProbation;
			bCanClaim = !Beta.bBusy && Sel.bClaimable;

			FString GiverName;
			const TArray<FString> PortraitPaths = FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
				Sel.FactionId, Sel.FactionName, Sel.SectorId, GiverName);
			const FName PortCacheKey(*FString::Printf(TEXT("QuestGiver_%s_%s"), *Sel.FactionId, *Sel.SectorId));
			UTexture2D* GiverTex = HeliosTextureCache.LoadOrGetFromPaths(PortCacheKey, PortraitPaths, HeliosHeldTextures);

			const float PortX = Rx + 12.0f;
			const float PortY = H * 0.244f;
			const float PortW = FMath::Clamp(Rw * 0.28f, 84.0f, 136.0f);
			const float PortH = FMath::Clamp(H * 0.112f, 64.0f, 102.0f);
			DrawRect(Cyan, PortX - 1.0f, PortY - 1.0f, PortW + 2.0f, PortH + 2.0f);
			if (IsValid(GiverTex))
			{
				DrawTextureCoverFit(*this, GiverTex, PortX, PortY, PortW, PortH);
			}
			else
			{
				DrawPortraitMonogramFallback(*this, Font, GiverName, Cyan, PortX, PortY, PortW, PortH);
			}

			const float Tx = PortX + PortW + 12.0f;
			const float Tw = FMath::Max(40.0f, Rw - PortW - 36.0f);
			DrawFitText(*this, Font, Sel.Title, Primary, Tx, PortY, Tw, UiScale * 1.00f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Giver: %s"), *GiverName), Cyan, Tx, PortY + PortH * 0.28f, Tw, UiScale * 0.88f);
			DrawFitText(*this, Font, FString::Printf(TEXT("%s  |  %s"), *Sel.FactionName, *Sel.Tier.ToUpper()),
				Accent, Tx, PortY + PortH * 0.54f, Tw, UiScale * 0.84f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Rewards: %s"), *Sel.RewardSummary),
				Emerald, Tx, PortY + PortH * 0.78f, Tw, UiScale * 0.84f);

			float Oy = PortY + PortH + 12.0f;
			for (int32 O = 0; O < FMath::Min(3, Sel.Objectives.Num()); ++O)
			{
				DrawFitText(*this, Font, FString::Printf(TEXT("- %s"), *Sel.Objectives[O]), Muted, Rx + 12.0f, Oy, Rw - 24.0f, UiScale * 0.90f);
				Oy += H * 0.032f;
			}
			if (bProbation)
			{
				DrawFitText(*this, Font, TEXT("PROBATION ACTIVE: Extract cleanly to unlock."), Danger, Rx + 12.0f, H * 0.498f, Rw - 24.0f, UiScale * 0.92f);
			}
		}

		DrawActionCta(*this, FrontendLayout, Font, bProbation ? TEXT("ACCEPT BLOCKED (PROBATION)") : TEXT("ACCEPT QUEST"),
			Rx, H * 0.552f, Rw, H * 0.054f, UiScale * 1.00f, bCanAccept, bCanAccept && !bCanClaim,
			EProximaFrontendHitAction::QuestAccept, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("CLAIM QUEST REWARD"),
			Rx, H * 0.618f, Rw, H * 0.054f, UiScale * 1.00f, bCanClaim, bCanClaim,
			EProximaFrontendHitAction::QuestClaim, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH QUESTS  (F5)"),
			Rx, H * 0.684f, Rw, H * 0.050f, UiScale * 0.96f, !Beta.bBusy, false,
			EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// 12 SHIPBOARD FACTIONS STANDING
		float RowY = H * 0.290f;
		const float RowH = H * 0.044f;
		if (!Beta.bFactionsLoaded)
		{
			DrawFitText(*this, Font, Beta.bBusy ? TEXT("Loading 12 shipboard factions from /v1/factions/standing...")
				: TEXT("Faction standing unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else if (Beta.Factions.IsEmpty())
		{
			DrawFitText(*this, Font, TEXT("No factions returned by service."), Muted, LeftX, RowY + 8.0f, LeftW, UiScale * 0.98f);
		}
		else
		{
			const int32 MaxRows = FMath::Min(12, Beta.Factions.Num());
			for (int32 Idx = 0; Idx < MaxRows; ++Idx)
			{
				const FProximaBetaFactionStanding& Fac = Beta.Factions[Idx];
				const bool bSel = (Idx == Beta.FactionSelected);
				const bool bRowHovered = IsCanvasRectHovered(LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? FLinearColor(0.055f, 0.205f, 0.195f, 0.96f)
					: bRowHovered ? FLinearColor(0.065f, 0.155f, 0.215f, 0.95f)
					: FLinearColor(0.036f, 0.078f, 0.115f, 0.92f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : (bRowHovered ? Cyan : FLinearColor(0.129f, 0.259f, 0.322f, 0.80f)), LeftX, RowY + RowH - 1.0f, LeftW, 1.0f);
				DrawRect(bSel ? Emerald : Cyan, LeftX, RowY, (bSel || bRowHovered) ? 3.5f : 2.5f, RowH);

				// Faction portrait thumbnail beside each faction card.
				const float ThumbH = FMath::Max(24.0f, RowH - 6.0f);
				const float ThumbW = FMath::RoundToFloat(ThumbH * 1.45f);
				const float ThumbX = LeftX + 6.0f;
				const float ThumbY = RowY + (RowH - ThumbH) * 0.5f;
				const FString FactionLookupKey = Fac.FactionId + TEXT(" ") + Fac.DisplayName;
				UTexture2D* RowFactionTex = FrontendIconRegistry
					? FrontendIconRegistry->ResolveNpcPortrait(FactionLookupKey) : nullptr;
				if (!IsValid(RowFactionTex))
				{
					const TArray<FString> RowFactionPaths = FProximaHeliosMapRegistry::ResolveFactionCardPaths(
						Fac.FactionId, Fac.DisplayName);
					RowFactionTex = HeliosTextureCache.LoadOrGetFromPaths(
						FName(*FString::Printf(TEXT("FactionCard_%s"), *Fac.FactionId)), RowFactionPaths, HeliosHeldTextures);
				}
				DrawRect(bSel ? Accent : FLinearColor(0.129f, 0.259f, 0.322f, 0.90f),
					ThumbX - 1.0f, ThumbY - 1.0f, ThumbW + 2.0f, ThumbH + 2.0f);
				if (IsValid(RowFactionTex))
				{
					DrawTextureCoverFit(*this, RowFactionTex, ThumbX, ThumbY, ThumbW, ThumbH);
				}
				else
				{
					DrawPortraitMonogramFallback(*this, Font, Fac.DisplayName, bSel ? Accent : Emerald,
						ThumbX, ThumbY, ThumbW, ThumbH);
				}

				const float ContentX = ThumbX + ThumbW + 8.0f;
				const float ContentW = FMath::Max(60.0f, LeftW - (ContentX - LeftX) - 10.0f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *Fac.DisplayName),
					bSel ? Accent : Primary, ContentX, RowY + 4.0f, ContentW * 0.70f, UiScale * 0.95f);
				DrawFitText(*this, Font, FString::Printf(TEXT("%s  (T%d)"), *Fac.RankLabel, Fac.UnlockedTraderTier),
					Emerald, ContentX + ContentW * 0.72f, RowY + 4.0f, ContentW * 0.28f, UiScale * 0.95f);

				const float Ratio = Fac.NextRankThreshold > 0
					? FMath::Clamp(static_cast<float>(Fac.Standing) / static_cast<float>(Fac.NextRankThreshold), 0.0f, 1.0f) : 0.0f;
				DrawRect(FLinearColor(0.06f, 0.10f, 0.14f, 1.0f), ContentX, RowY + RowH - 8.0f, ContentW, 5.0f);
				DrawRect(bSel ? Accent : Emerald, ContentX, RowY + RowH - 8.0f, ContentW * Ratio, 5.0f);

				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::FactionEntry, Idx);
				RowY += RowH + 2.5f;
			}
		}

		// Right faction standing inspector with NPC Faction Card visual banner
		DrawRect(FLinearColor(0.034f, 0.054f, 0.074f, 0.94f), Rx, H * 0.196f, Rw, H * 0.372f);
		DrawRect(Emerald, Rx, H * 0.196f, Rw, 2.0f);
		DrawFitText(*this, Font, TEXT("FACTION STANDING PROFILE"), Emerald, Rx + 12.0f, H * 0.204f, Rw - 24.0f, UiScale * 1.06f);
		if (Beta.Factions.IsValidIndex(Beta.FactionSelected))
		{
			const FProximaBetaFactionStanding& Sel = Beta.Factions[Beta.FactionSelected];
			UTexture2D* FactionCardTex = FrontendIconRegistry
				? FrontendIconRegistry->ResolveNpcPortrait(Sel.FactionId + TEXT(" ") + Sel.DisplayName) : nullptr;
			if (!IsValid(FactionCardTex))
			{
				const TArray<FString> FactionCardPaths = FProximaHeliosMapRegistry::ResolveFactionCardPaths(
					Sel.FactionId, Sel.DisplayName);
				const FName FactionKey(*FString::Printf(TEXT("FactionCard_%s"), *Sel.FactionId));
				FactionCardTex = HeliosTextureCache.LoadOrGetFromPaths(FactionKey, FactionCardPaths, HeliosHeldTextures);
			}

			const float BannerX = Rx + 10.0f;
			const float BannerY = H * 0.240f;
			const float BannerW = Rw - 20.0f;
			const float BannerH = H * 0.140f;
			DrawRect(FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), BannerX - 1.0f, BannerY - 1.0f, BannerW + 2.0f, BannerH + 2.0f);
			if (IsValid(FactionCardTex))
			{
				DrawTextureCoverFit(*this, FactionCardTex, BannerX, BannerY, BannerW, BannerH);
				DrawRect(FLinearColor(0.015f, 0.030f, 0.045f, 0.56f), BannerX, BannerY + BannerH * 0.68f, BannerW, BannerH * 0.32f);
				DrawFitText(*this, Font, Sel.DisplayName.ToUpper(), Primary, BannerX + 8.0f, BannerY + BannerH * 0.72f, BannerW - 16.0f, UiScale * 0.96f);
			}
			else
			{
				DrawPortraitMonogramFallback(*this, Font, Sel.DisplayName, Emerald, BannerX, BannerY, BannerW, BannerH);
			}

			const float InfoY = BannerY + BannerH + 8.0f;
			DrawFitText(*this, Font, FString::Printf(TEXT("Rank: %s  |  Trader Tier %d"), *Sel.RankLabel, Sel.UnlockedTraderTier),
				Accent, Rx + 12.0f, InfoY, Rw - 24.0f, UiScale * 0.94f);
			DrawFitText(*this, Font, FString::Printf(TEXT("Standing: %d / %d"), Sel.Standing, Sel.NextRankThreshold),
				Cyan, Rx + 12.0f, InfoY + H * 0.034f, Rw - 24.0f, UiScale * 0.92f);

			const float BarY = InfoY + H * 0.068f;
			const float Ratio = Sel.NextRankThreshold > 0
				? FMath::Clamp(static_cast<float>(Sel.Standing) / static_cast<float>(Sel.NextRankThreshold), 0.0f, 1.0f) : 0.0f;
			DrawRect(FLinearColor(0.06f, 0.10f, 0.14f, 1.0f), Rx + 12.0f, BarY, Rw - 24.0f, 6.0f);
			DrawRect(Emerald, Rx + 12.0f, BarY, (Rw - 24.0f) * Ratio, 6.0f);

			if (!Sel.Summary.IsEmpty())
			{
				DrawWrappedTextLines(*this, Font, Sel.Summary, Muted,
					Rx + 12.0f, BarY + 14.0f, Rw - 24.0f, UiScale * 0.86f, Font.GetMaxCharHeight() * UiScale * 0.88f + 4.0f, 2);
			}
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("REFRESH FACTIONS  (F5)"),
			Rx, H * 0.584f, Rw, H * 0.052f, UiScale * 0.98f, !Beta.bBusy, false,
			EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawVoiceCommsSidePanel(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float UiScale = FMath::Clamp(W / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	const float Rx = W * 0.598f;
	const float Rw = W * 0.334f;
	const float Vy = H * 0.736f;
	const float Vh = H * 0.120f;
	const bool bMutedVoice = Beta.Voice.Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase);

	FProximaFrontendLayout::DrawHeliosPanel(*this, Rx, Vy, Rw, Vh,
		FLinearColor(0.036f, 0.082f, 0.122f, 0.94f), FLinearColor(0.129f, 0.259f, 0.322f, 0.92f),
		bMutedVoice ? Danger : Emerald, true);
	DrawRect(bMutedVoice ? Danger : Emerald, Rx, Vy, 3.5f, Vh);

	const FString ChannelStr = Beta.Voice.DisplayChannelUpper();
	DrawFitText(*this, Font, FString::Printf(TEXT("VOICE COMMS: %s"), *ChannelStr),
		Beta.Voice.Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) ? Danger : Emerald,
		Rx + 12.0f, Vy + 8.0f, Rw - 24.0f, UiScale * 1.02f);
	DrawFitText(*this, Font, FString::Printf(TEXT("Mode: %s  |  Link: %s  |  Speakers: %d"),
		Beta.Voice.bPushToTalk ? TEXT("PTT [V]") : TEXT("OPEN MIC"),
		Beta.Voice.bLoaded && Beta.Voice.bConnected ? TEXT("LIVE") : TEXT("STANDBY"),
		Beta.Voice.ActiveSpeakers),
		Muted, Rx + 12.0f, Vy + H * 0.036f, Rw - 24.0f, UiScale * 0.95f);

	const float BtnY = Vy + Vh - H * 0.040f - 6.0f;
	const float BtnW = (Rw - 26.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[V] CYCLE CHANNEL"), Rx + 10.0f, BtnY, BtnW, H * 0.038f,
		UiScale * 0.95f, false, true, EProximaFrontendHitAction::VoiceCycleChannel, 0, Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, Beta.Voice.bPushToTalk ? TEXT("SWITCH OPEN MIC") : TEXT("SWITCH PTT"),
		Rx + 16.0f + BtnW, BtnY, BtnW, H * 0.038f,
		UiScale * 0.95f, false, true, EProximaFrontendHitAction::VoiceTogglePtt, 0, Primary, Accent, Cyan, Muted);
}
