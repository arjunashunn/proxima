#include "UI/ProximaRaidHUD.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "UI/ProximaFrontendIcons.h"

namespace
{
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
		const FLinearColor Bg = !bEnabled ? FLinearColor(0.032f, 0.044f, 0.052f, 0.85f)
			: bActive ? FLinearColor(0.22f, 0.14f, 0.05f, 0.98f)
			: FLinearColor(0.045f, 0.072f, 0.088f, 0.95f);
		HUD.DrawRect(Bg, X, Y, W, H);
		HUD.DrawRect(!bEnabled ? FLinearColor(0.12f, 0.18f, 0.22f, 0.7f) : (bActive ? Accent : Cyan),
			X, Y + H - 2.0f, W, 2.0f);
		HUD.DrawText(Label, !bEnabled ? Muted : (bActive ? Accent : Primary),
			X + 7.0f, Y + (H - Font.GetMaxCharHeight() * FontScale) * 0.44f, &Font, FontScale);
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
		const FLinearColor Bg = !bEnabled ? FLinearColor(0.038f, 0.050f, 0.058f, 0.84f)
			: bPrimaryCta ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f)
			: FLinearColor(0.050f, 0.082f, 0.098f, 0.96f);
		HUD.DrawRect(Bg, X, Y, W, H);
		HUD.DrawRect(!bEnabled ? FLinearColor(0.14f, 0.19f, 0.22f, 0.7f) : (bPrimaryCta ? Accent : Cyan),
			X, Y, 3.0f, H);
		HUD.DrawText(Label, !bEnabled ? Muted : (bPrimaryCta ? Accent : Primary),
			X + 10.0f, Y + (H - Font.GetMaxCharHeight() * FontScale) * 0.44f, &Font, FontScale);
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
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.62f, 0.70f, 0.74f, 1.0f);

	static const TCHAR* TabLabels[] = {
		TEXT("1 DEPLOY"),
		TEXT("2 CHARACTER"),
		TEXT("3 TRADERS"),
		TEXT("4 HIDEOUT"),
		TEXT("5 FACTIONS"),
		TEXT("6 CREW/VOICE"),
		TEXT("7 SETTINGS")
	};
	const int32 ActiveTab = Frontend.PrimaryMenuState.GetActiveHubTab();
	const float BarY = H * 0.064f;
	const float BarH = H * 0.032f;
	DrawRect(FLinearColor(0.012f, 0.020f, 0.028f, 0.96f), 0.0f, BarY, W, BarH);

	const float StartX = W * 0.070f;
	const float TotalTabW = W * 0.675f;
	const float Gap = W * 0.004f;
	const float TabW = (TotalTabW - Gap * (UE_ARRAY_COUNT(TabLabels) - 1)) / static_cast<float>(UE_ARRAY_COUNT(TabLabels));
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(TabLabels); ++Idx)
	{
		const float Tx = StartX + Idx * (TabW + Gap);
		const bool bActive = (Idx == ActiveTab);
		DrawPillButton(*this, FrontendLayout, Font, TabLabels[Idx], Tx, BarY + 2.0f, TabW, BarH - 4.0f,
			Scale * 0.48f, bActive, true, EProximaFrontendHitAction::HubTab, Idx, Primary, Accent, Cyan, Muted);
	}

	// Top-right live Ship Scrip Credits & Level pill (real service data only).
	const float WalletX = W * 0.755f;
	const float WalletW = W * 0.175f;
	DrawRect(FLinearColor(0.028f, 0.046f, 0.058f, 0.96f), WalletX, BarY + 2.0f, WalletW, BarH - 4.0f);
	DrawRect(Beta.Wallet.bLoaded ? Emerald : Muted, WalletX, BarY + 2.0f, 3.0f, BarH - 4.0f);
	const FString WalletSummary = Beta.Wallet.bLoaded
		? FString::Printf(TEXT("LV %d  |  %lld SCRIP"), Beta.Wallet.OperatorLevel, static_cast<long long>(Beta.Wallet.Credits))
		: TEXT("WALLET: SYNCING...");
	DrawText(WalletSummary, Beta.Wallet.bLoaded ? Accent : Muted,
		WalletX + 8.0f, BarY + 5.0f, &Font, Scale * 0.46f);
}

void AProximaRaidHUD::DrawFrontendWalletStrip(UFont& Font, float Scale, float X, float Y, float W)
{
	const float H = Canvas ? Canvas->SizeY : 900.0f;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	const float StripH = H * 0.044f;
	DrawRect(FLinearColor(0.024f, 0.040f, 0.050f, 0.96f), X, Y, W, StripH);
	DrawRect(Beta.Wallet.bLoaded ? Accent : Muted, X, Y, 3.0f, StripH);

	if (Beta.Wallet.bLoaded)
	{
		DrawText(FString::Printf(TEXT("%s: %lld"), *Beta.Wallet.CurrencyLabel.Left(16), static_cast<long long>(Beta.Wallet.Credits)),
			Accent, X + 8.0f, Y + 4.0f, &Font, Scale * 0.50f);
		DrawText(FString::Printf(TEXT("OPERATOR LV %d  (%lld / %lld XP)"),
			Beta.Wallet.OperatorLevel, static_cast<long long>(Beta.Wallet.CurrentXp), static_cast<long long>(Beta.Wallet.NextLevelXp)),
			Cyan, X + W * 0.46f, Y + 4.0f, &Font, Scale * 0.46f);

		const float XpRatio = Beta.Wallet.NextLevelXp > 0
			? FMath::Clamp(static_cast<float>(Beta.Wallet.CurrentXp) / static_cast<float>(Beta.Wallet.NextLevelXp), 0.0f, 1.0f) : 0.0f;
		const float BarY = Y + StripH - 8.0f;
		DrawRect(FLinearColor(0.05f, 0.08f, 0.10f, 1.0f), X + 8.0f, BarY, W - 16.0f, 5.0f);
		DrawRect(Emerald, X + 8.0f, BarY, (W - 16.0f) * XpRatio, 5.0f);
	}
	else
	{
		DrawText(TEXT("SHIP SCRIP WALLET & XP: Awaiting /v1/economy/wallet"),
			Muted, X + 8.0f, Y + 8.0f, &Font, Scale * 0.46f);
	}
}

void AProximaRaidHUD::DrawTradersMarketplacePage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	const float LeftX = W * 0.100f;
	const float LeftW = W * 0.425f;
	const float Rx = W * 0.610f;
	const float Rw = W * 0.300f;

	// Sub-tabs: SHIP TRADERS | PLAYER MARKETPLACE
	const float SubY = H * 0.232f;
	const float SubH = H * 0.038f;
	const float SubW = (LeftW - 8.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[1] SHIP TRADERS"), LeftX, SubY, SubW, SubH,
		Scale * 0.54f, Beta.CommerceSubTab == 0, !Beta.bBusy, EProximaFrontendHitAction::CommerceSubTab, 0,
		Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[2] PLAYER MARKETPLACE"), LeftX + SubW + 8.0f, SubY, SubW, SubH,
		Scale * 0.54f, Beta.CommerceSubTab == 1, !Beta.bBusy, EProximaFrontendHitAction::CommerceSubTab, 1,
		Primary, Accent, Cyan, Muted);

	DrawFrontendWalletStrip(Font, Scale, Rx, H * 0.125f, Rw);

	if (Beta.CommerceSubTab == 0)
	{
		// Category filter strip
		static const TCHAR* Cats[] = { TEXT("ALL"), TEXT("WPN"), TEXT("AMO"), TEXT("ARM"), TEXT("MED"), TEXT("UTL"), TEXT("SLV") };
		const float CatY = H * 0.280f;
		const float CatH = H * 0.032f;
		const float CatW = (LeftW - 18.0f) / 7.0f;
		for (int32 C = 0; C < 7; ++C)
		{
			DrawPillButton(*this, FrontendLayout, Font, Cats[C], LeftX + C * (CatW + 3.0f), CatY, CatW, CatH,
				Scale * 0.44f, Beta.TraderCategoryFilter == C, !Beta.bBusy,
				EProximaFrontendHitAction::TraderCategory, C, Primary, Accent, Cyan, Muted);
		}

		const TArray<FProximaBetaTraderItem> Items = Beta.GetFilteredTraderItems();
		const int32 PageSize = 6;
		const int32 MaxPage = FMath::Max(0, (Items.Num() - 1) / PageSize);
		Beta.TraderPage = FMath::Clamp(Beta.TraderPage, 0, MaxPage);
		const int32 StartIdx = Beta.TraderPage * PageSize;
		const int32 EndIdx = FMath::Min(StartIdx + PageSize, Items.Num());

		float RowY = H * 0.324f;
		const float RowH = H * 0.072f;
		if (!Beta.bTradersLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading shipboard traders from /v1/economy/traders...")
				: TEXT("Ship traders unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Items.IsEmpty())
		{
			DrawText(TEXT("No trader offers in this category."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			for (int32 Idx = StartIdx; Idx < EndIdx; ++Idx)
			{
				const FProximaBetaTraderItem& Item = Items[Idx];
				const bool bSel = (Idx == Beta.TraderSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.044f, 0.068f, 0.082f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : Cyan, LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *Item.DisplayName.Left(36)),
					bSel ? Accent : Primary, LeftX + 10.0f, RowY + 5.0f, &Font, Scale * 0.56f);
				DrawText(FString::Printf(TEXT("%lld SCRIP"), static_cast<long long>(Item.BuyCredits)),
					Emerald, LeftX + LeftW - 115.0f, RowY + 5.0f, &Font, Scale * 0.52f);
				DrawText(FString::Printf(TEXT("%s  |  %s  |  Stock %d"), *Item.TraderName.Left(20), *Item.Rarity.Left(12), Item.Stock),
					Muted, LeftX + 10.0f, RowY + RowH * 0.52f, &Font, Scale * 0.44f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::TraderItem, Idx);
				RowY += RowH + 5.0f;
			}

			// Pagination strip
			const float PageY = H * 0.785f;
			DrawText(FString::Printf(TEXT("PAGE %d / %d  (%d OFFERS)"), Beta.TraderPage + 1, MaxPage + 1, Items.Num()),
				Muted, LeftX, PageY + 4.0f, &Font, Scale * 0.46f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.58f, PageY, LeftW * 0.19f, H * 0.032f,
				Scale * 0.46f, false, Beta.TraderPage > 0 && !Beta.bBusy, EProximaFrontendHitAction::TraderPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.032f,
				Scale * 0.46f, false, Beta.TraderPage < MaxPage && !Beta.bBusy, EProximaFrontendHitAction::TraderNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right inspector + Buy / Sell CTAs
		float Iy = H * 0.190f;
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, Iy, Rw, H * 0.310f);
		DrawRect(Cyan, Rx, Iy, Rw, 2.0f);
		DrawText(TEXT("TRADER OFFER INSPECTOR"), Cyan, Rx + 10.0f, Iy + 8.0f, &Font, Scale * 0.56f);
		if (Items.IsValidIndex(Beta.TraderSelected))
		{
			const FProximaBetaTraderItem& Sel = Items[Beta.TraderSelected];
			DrawText(Sel.DisplayName.Left(34), Primary, Rx + 10.0f, Iy + 36.0f, &Font, Scale * 0.62f);
			DrawText(FString::Printf(TEXT("Vendor: %s  (Tier %d)"), *Sel.TraderName.Left(24), Sel.RequiredRank),
				Accent, Rx + 10.0f, Iy + 64.0f, &Font, Scale * 0.48f);
			DrawText(FString::Printf(TEXT("Rarity: %s   |   Category: %s"), *Sel.Rarity.Left(14), *Sel.Category.Left(14)),
				Cyan, Rx + 10.0f, Iy + 88.0f, &Font, Scale * 0.46f);
			DrawText(Sel.StatsSummary.Left(78), Muted, Rx + 10.0f, Iy + 116.0f, &Font, Scale * 0.44f);
			DrawText(FString::Printf(TEXT("Buy: %lld Scrip   |   Sell Value: %lld Scrip"),
				static_cast<long long>(Sel.BuyCredits), static_cast<long long>(Sel.SellCredits)),
				Emerald, Rx + 10.0f, Iy + 150.0f, &Font, Scale * 0.48f);
		}
		else
		{
			DrawText(TEXT("Select an offer to inspect stats & price."), Muted, Rx + 10.0f, Iy + 44.0f, &Font, Scale * 0.48f);
		}

		const bool bCanBuy = !Beta.bBusy && Items.IsValidIndex(Beta.TraderSelected);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ BUY SELECTED OFFER ]"), Rx, H * 0.530f, Rw, H * 0.052f,
			Scale * 0.58f, bCanBuy, true, EProximaFrontendHitAction::TraderBuy, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ SELL STASH ITEM TO TRADER ]"), Rx, H * 0.596f, Rw, H * 0.050f,
			Scale * 0.54f, !Beta.bBusy && Frontend.bFrontendDataAvailable && !Frontend.FrontendProfile.Stash.IsEmpty(), false,
			EProximaFrontendHitAction::TraderSell, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH TRADERS (F5) ]"), Rx, H * 0.662f, Rw, H * 0.048f,
			Scale * 0.52f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// PLAYER MARKETPLACE
		const int32 PageSize = 6;
		const int32 MaxPage = FMath::Max(0, (Beta.MarketListings.Num() - 1) / PageSize);
		Beta.MarketPage = FMath::Clamp(Beta.MarketPage, 0, MaxPage);
		const int32 StartIdx = Beta.MarketPage * PageSize;
		const int32 EndIdx = FMath::Min(StartIdx + PageSize, Beta.MarketListings.Num());

		float RowY = H * 0.286f;
		const float RowH = H * 0.075f;
		if (!Beta.bMarketLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading player listings from /v1/marketplace/listings...")
				: TEXT("Marketplace unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Beta.MarketListings.IsEmpty())
		{
			DrawText(TEXT("No active player listings. List an item from your stash!"), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			for (int32 Idx = StartIdx; Idx < EndIdx; ++Idx)
			{
				const FProximaBetaMarketListing& Listing = Beta.MarketListings[Idx];
				const bool bSel = (Idx == Beta.MarketSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.044f, 0.068f, 0.082f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : (Listing.bOwnedByPlayer ? Emerald : Cyan), LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s x%d"), bSel ? TEXT(">") : TEXT(" "), *Listing.DisplayName.Left(32), Listing.Quantity),
					bSel ? Accent : Primary, LeftX + 10.0f, RowY + 6.0f, &Font, Scale * 0.56f);
				DrawText(FString::Printf(TEXT("%lld SCRIP"), static_cast<long long>(Listing.PriceCredits)),
					Emerald, LeftX + LeftW - 115.0f, RowY + 6.0f, &Font, Scale * 0.52f);
				DrawText(FString::Printf(TEXT("Seller: %s%s  |  %s"),
					*Listing.SellerId.Left(20), Listing.bOwnedByPlayer ? TEXT(" (YOU)") : TEXT(""), *Listing.Status.ToUpper()),
					Muted, LeftX + 10.0f, RowY + RowH * 0.54f, &Font, Scale * 0.44f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::MarketListing, Idx);
				RowY += RowH + 5.0f;
			}

			const float PageY = H * 0.785f;
			DrawText(FString::Printf(TEXT("PAGE %d / %d  (%d LISTINGS)"), Beta.MarketPage + 1, MaxPage + 1, Beta.MarketListings.Num()),
				Muted, LeftX, PageY + 4.0f, &Font, Scale * 0.46f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.58f, PageY, LeftW * 0.19f, H * 0.032f,
				Scale * 0.46f, false, Beta.MarketPage > 0 && !Beta.bBusy, EProximaFrontendHitAction::MarketPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.032f,
				Scale * 0.46f, false, Beta.MarketPage < MaxPage && !Beta.bBusy, EProximaFrontendHitAction::MarketNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right panel: Listing inspector + Buy / List / Cancel
		const bool bHasSel = Beta.MarketListings.IsValidIndex(Beta.MarketSelected);
		const bool bOwnSel = bHasSel && Beta.MarketListings[Beta.MarketSelected].bOwnedByPlayer;
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, H * 0.190f, Rw, H * 0.260f);
		DrawRect(Accent, Rx, H * 0.190f, Rw, 2.0f);
		DrawText(TEXT("MARKETPLACE ORDER SETTLEMENT"), Accent, Rx + 10.0f, H * 0.200f, &Font, Scale * 0.54f);
		if (bHasSel)
		{
			const FProximaBetaMarketListing& Sel = Beta.MarketListings[Beta.MarketSelected];
			DrawText(FString::Printf(TEXT("%s  x%d"), *Sel.DisplayName.Left(30), Sel.Quantity), Primary, Rx + 10.0f, H * 0.242f, &Font, Scale * 0.60f);
			DrawText(FString::Printf(TEXT("Ask Price: %lld Ship Scrip"), static_cast<long long>(Sel.PriceCredits)), Emerald, Rx + 10.0f, H * 0.286f, &Font, Scale * 0.52f);
			DrawText(FString::Printf(TEXT("Seller: %s  |  Status: %s"), *Sel.SellerId.Left(22), *Sel.Status), Muted, Rx + 10.0f, H * 0.326f, &Font, Scale * 0.46f);
			DrawText(TEXT("Atomic SQLite credit & stash settlement on confirm."), Cyan, Rx + 10.0f, H * 0.376f, &Font, Scale * 0.44f);
		}
		else
		{
			DrawText(TEXT("Select a listing to buy or cancel."), Muted, Rx + 10.0f, H * 0.250f, &Font, Scale * 0.48f);
		}

		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ BUY SELECTED LISTING ]"), Rx, H * 0.478f, Rw, H * 0.052f,
			Scale * 0.56f, !Beta.bBusy && bHasSel && !bOwnSel, true, EProximaFrontendHitAction::MarketBuy, 0,
			Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ LIST STASH ITEM (250 SCRIP) ]"), Rx, H * 0.544f, Rw, H * 0.050f,
			Scale * 0.52f, !Beta.bBusy && Frontend.bFrontendDataAvailable && !Frontend.FrontendProfile.Stash.IsEmpty(), false,
			EProximaFrontendHitAction::MarketListStash, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ CANCEL OWN LISTING ]"), Rx, H * 0.608f, Rw, H * 0.050f,
			Scale * 0.52f, !Beta.bBusy && bOwnSel, false, EProximaFrontendHitAction::MarketCancel, 0,
			Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH MARKET (F5) ]"), Rx, H * 0.672f, Rw, H * 0.048f,
			Scale * 0.52f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawHideoutCraftingPage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	const float LeftX = W * 0.100f;
	const float LeftW = W * 0.425f;
	const float Rx = W * 0.610f;
	const float Rw = W * 0.300f;

	const float SubY = H * 0.232f;
	const float SubH = H * 0.038f;
	const float SubW = (LeftW - 8.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[1] SHIPBOARD HIDEOUT (8)"), LeftX, SubY, SubW, SubH,
		Scale * 0.52f, Beta.HideoutSubTab == 0, !Beta.bBusy, EProximaFrontendHitAction::HideoutSubTab, 0,
		Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[2] CRAFTING BENCH (1000+)"), LeftX + SubW + 8.0f, SubY, SubW, SubH,
		Scale * 0.52f, Beta.HideoutSubTab == 1, !Beta.bBusy, EProximaFrontendHitAction::HideoutSubTab, 1,
		Primary, Accent, Cyan, Muted);

	DrawFrontendWalletStrip(Font, Scale, Rx, H * 0.125f, Rw);

	if (Beta.HideoutSubTab == 0)
	{
		float RowY = H * 0.284f;
		const float RowH = H * 0.062f;
		if (!Beta.bHideoutLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading 8 shipboard hideout stations from /v1/hideout/state...")
				: TEXT("Hideout state unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Beta.HideoutStations.IsEmpty())
		{
			DrawText(TEXT("No hideout stations returned by service."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			const int32 MaxVisible = FMath::Min(8, Beta.HideoutStations.Num());
			for (int32 Idx = 0; Idx < MaxVisible; ++Idx)
			{
				const FProximaBetaHideoutStation& St = Beta.HideoutStations[Idx];
				const bool bSel = (Idx == Beta.HideoutSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.044f, 0.068f, 0.082f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : (St.Level >= St.MaxLevel ? Emerald : Cyan), LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *St.DisplayName.Left(26)),
					bSel ? Accent : Primary, LeftX + 10.0f, RowY + 5.0f, &Font, Scale * 0.54f);
				DrawText(FString::Printf(TEXT("LV %d / %d"), St.Level, St.MaxLevel),
					St.Level >= St.MaxLevel ? Emerald : Accent, LeftX + LeftW - 88.0f, RowY + 5.0f, &Font, Scale * 0.50f);

				// 5 level progress pips
				const float PipX = LeftX + 12.0f;
				const float PipY = RowY + RowH - 12.0f;
				for (int32 Pip = 0; Pip < FMath::Min(5, St.MaxLevel); ++Pip)
				{
					DrawRect(Pip < St.Level ? Emerald : FLinearColor(0.10f, 0.16f, 0.20f, 1.0f),
						PipX + Pip * 22.0f, PipY, 18.0f, 6.0f);
				}
				DrawText(St.PassiveBonus.Left(46), Muted, PipX + 120.0f, RowY + RowH * 0.54f, &Font, Scale * 0.42f);

				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::HideoutStation, Idx);
				RowY += RowH + 4.0f;
			}
		}

		// Right station detail & upgrade CTA
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, H * 0.190f, Rw, H * 0.340f);
		DrawRect(Emerald, Rx, H * 0.190f, Rw, 2.0f);
		DrawText(TEXT("STATION UPGRADE MODULE"), Emerald, Rx + 10.0f, H * 0.200f, &Font, Scale * 0.56f);
		bool bCanUpgrade = false;
		if (Beta.HideoutStations.IsValidIndex(Beta.HideoutSelected))
		{
			const FProximaBetaHideoutStation& St = Beta.HideoutStations[Beta.HideoutSelected];
			bCanUpgrade = !Beta.bBusy && St.Level < St.MaxLevel && St.bCanUpgrade;
			DrawText(FString::Printf(TEXT("%s  (Level %d / %d)"), *St.DisplayName.Left(26), St.Level, St.MaxLevel),
				Primary, Rx + 10.0f, H * 0.242f, &Font, Scale * 0.58f);
			DrawText(FString::Printf(TEXT("Active Bonus: %s"), *St.PassiveBonus.Left(48)),
				Cyan, Rx + 10.0f, H * 0.286f, &Font, Scale * 0.46f);
			if (!St.NextBonus.IsEmpty())
			{
				DrawText(FString::Printf(TEXT("Next Level: %s"), *St.NextBonus.Left(48)),
					Emerald, Rx + 10.0f, H * 0.326f, &Font, Scale * 0.46f);
			}
			DrawText(St.Level >= St.MaxLevel
				? TEXT("MAX LEVEL REACHED")
				: FString::Printf(TEXT("Upgrade Cost: %lld Ship Scrip"), static_cast<long long>(St.UpgradeCostCredits)),
				St.Level >= St.MaxLevel ? Emerald : Accent, Rx + 10.0f, H * 0.376f, &Font, Scale * 0.50f);
			if (!St.RequiredMaterials.IsEmpty())
			{
				DrawText(FString::Printf(TEXT("Materials: %s"), *St.RequiredMaterials.Left(54)),
					Muted, Rx + 10.0f, H * 0.420f, &Font, Scale * 0.44f);
			}
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ UPGRADE STATION ]"), Rx, H * 0.556f, Rw, H * 0.054f,
			Scale * 0.58f, bCanUpgrade, true, EProximaFrontendHitAction::HideoutUpgrade, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH HIDEOUT (F5) ]"), Rx, H * 0.626f, Rw, H * 0.048f,
			Scale * 0.52f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// CRAFTING BENCH (1,000+ Recipes)
		static const TCHAR* StationLabels[] = {
			TEXT("ALL"), TEXT("WRK"), TEXT("MED"), TEXT("AIR"), TEXT("PWR"), TEXT("STH"), TEXT("ARM"), TEXT("HYD"), TEXT("COM")
		};
		const float FiltY = H * 0.278f;
		const float FiltH = H * 0.030f;
		const float FiltW = (LeftW - 16.0f) / 9.0f;
		for (int32 S = 0; S < 9; ++S)
		{
			DrawPillButton(*this, FrontendLayout, Font, StationLabels[S], LeftX + S * (FiltW + 2.0f), FiltY, FiltW, FiltH,
				Scale * 0.40f, Beta.CraftStationFilter == S, !Beta.bBusy,
				EProximaFrontendHitAction::CraftStationFilter, S, Primary, Accent, Cyan, Muted);
		}

		float RowY = H * 0.320f;
		const float RowH = H * 0.056f;
		if (!Beta.Crafting.bLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading crafting recipes from /v1/crafting/recipes...")
				: TEXT("Crafting catalog unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Beta.Crafting.Recipes.IsEmpty())
		{
			DrawText(TEXT("No recipes found for this station filter."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			const int32 Visible = FMath::Min(8, Beta.Crafting.Recipes.Num());
			for (int32 Idx = 0; Idx < Visible; ++Idx)
			{
				const FProximaBetaCraftingRecipe& Recipe = Beta.Crafting.Recipes[Idx];
				const bool bSel = (Idx == Beta.CraftSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.044f, 0.068f, 0.082f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : (Recipe.bCraftable ? Emerald : Muted), LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *Recipe.DisplayName.Left(36)),
					bSel ? Accent : Primary, LeftX + 10.0f, RowY + 4.0f, &Font, Scale * 0.50f);
				DrawText(Recipe.bCraftable ? TEXT("READY") : TEXT("MISSING"),
					Recipe.bCraftable ? Emerald : Danger, LeftX + LeftW - 76.0f, RowY + 4.0f, &Font, Scale * 0.44f);
				DrawText(FString::Printf(TEXT("%s  ->  %s x%d"), *Recipe.StationName.Left(16), *Recipe.OutputName.Left(26), Recipe.OutputQuantity),
					Muted, LeftX + 10.0f, RowY + RowH * 0.52f, &Font, Scale * 0.42f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::CraftRecipe, Idx);
				RowY += RowH + 3.0f;
			}

			const float PageY = H * 0.800f;
			DrawText(FString::Printf(TEXT("PAGE %d / %d  (%d TOTAL RECIPES)"),
				Beta.Crafting.Page, Beta.Crafting.TotalPages, Beta.Crafting.TotalCount),
				Cyan, LeftX, PageY + 3.0f, &Font, Scale * 0.44f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.60f, PageY, LeftW * 0.18f, H * 0.030f,
				Scale * 0.44f, false, Beta.CraftPage > 1 && !Beta.bBusy, EProximaFrontendHitAction::CraftPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.030f,
				Scale * 0.44f, false, Beta.CraftPage < Beta.Crafting.TotalPages && !Beta.bBusy, EProximaFrontendHitAction::CraftNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right recipe blueprint card & Craft CTA
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, H * 0.190f, Rw, H * 0.340f);
		DrawRect(Accent, Rx, H * 0.190f, Rw, 2.0f);
		DrawText(TEXT("CRAFTING SCHEMATIC"), Accent, Rx + 10.0f, H * 0.200f, &Font, Scale * 0.56f);
		bool bCanCraft = false;
		if (Beta.Crafting.Recipes.IsValidIndex(Beta.CraftSelected))
		{
			const FProximaBetaCraftingRecipe& Sel = Beta.Crafting.Recipes[Beta.CraftSelected];
			bCanCraft = !Beta.bBusy && Sel.bCraftable;
			DrawText(Sel.DisplayName.Left(34), Primary, Rx + 10.0f, H * 0.242f, &Font, Scale * 0.58f);
			DrawText(FString::Printf(TEXT("Station: %s"), *Sel.StationName.Left(26)), Cyan, Rx + 10.0f, H * 0.286f, &Font, Scale * 0.46f);
			DrawText(FString::Printf(TEXT("Output: %s x%d"), *Sel.OutputName.Left(28), Sel.OutputQuantity), Emerald, Rx + 10.0f, H * 0.326f, &Font, Scale * 0.48f);
			DrawText(FString::Printf(TEXT("Inputs: %s"), *Sel.IngredientsSummary.Left(60)), Muted, Rx + 10.0f, H * 0.372f, &Font, Scale * 0.44f);
			DrawText(FString::Printf(TEXT("Fee: %lld Scrip  |  %s"),
				static_cast<long long>(Sel.CreditCost),
				Sel.bCraftable ? TEXT("ELIGIBLE — INSTANT INTO STASH") : *Sel.IneligibleReason.Left(30)),
				Sel.bCraftable ? Emerald : Danger, Rx + 10.0f, H * 0.432f, &Font, Scale * 0.44f);
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ CRAFT INTO DURABLE STASH ]"), Rx, H * 0.556f, Rw, H * 0.054f,
			Scale * 0.56f, bCanCraft, true, EProximaFrontendHitAction::CraftExecute, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH RECIPES (F5) ]"), Rx, H * 0.626f, Rw, H * 0.048f,
			Scale * 0.52f, !Beta.bBusy, false, EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawFactionsQuestsSubPage(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	const float LeftX = W * 0.100f;
	const float LeftW = W * 0.425f;
	const float Rx = W * 0.610f;
	const float Rw = W * 0.300f;

	DrawFrontendWalletStrip(Font, Scale, Rx, H * 0.125f, Rw);

	if (Beta.FactionsQuestsSubTab == 1)
	{
		// 500+ QUESTS CATALOG
		static const TCHAR* TierLabels[] = { TEXT("ALL TIERS"), TEXT("BEGINNING"), TEXT("MID GAME"), TEXT("END GAME") };
		const float FiltY = H * 0.278f;
		const float FiltH = H * 0.030f;
		const float FiltW = (LeftW - 12.0f) / 4.0f;
		for (int32 T = 0; T < 4; ++T)
		{
			DrawPillButton(*this, FrontendLayout, Font, TierLabels[T], LeftX + T * (FiltW + 4.0f), FiltY, FiltW, FiltH,
				Scale * 0.44f, Beta.QuestTierFilter == T, !Beta.bBusy,
				EProximaFrontendHitAction::QuestTierFilter, T, Primary, Accent, Cyan, Muted);
		}

		float RowY = H * 0.320f;
		const float RowH = H * 0.056f;
		if (!Beta.Quests.bLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading 500+ shipboard quests from /v1/quests/catalog...")
				: TEXT("Quest catalog unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Beta.Quests.Quests.IsEmpty())
		{
			DrawText(TEXT("No quests in this progression tier."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			const int32 Visible = FMath::Min(8, Beta.Quests.Quests.Num());
			for (int32 Idx = 0; Idx < Visible; ++Idx)
			{
				const FProximaBetaQuestEntry& Q = Beta.Quests.Quests[Idx];
				const bool bSel = (Idx == Beta.QuestSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.044f, 0.068f, 0.082f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : (Q.bClaimable ? Emerald : Cyan), LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *Q.Title.Left(36)),
					bSel ? Accent : Primary, LeftX + 10.0f, RowY + 4.0f, &Font, Scale * 0.50f);
				const FString Badge = Q.bClaimable ? TEXT("CLAIM!") : Q.Status.ToUpper();
				DrawText(Badge.Left(12), Q.bClaimable ? Emerald : Cyan, LeftX + LeftW - 86.0f, RowY + 4.0f, &Font, Scale * 0.44f);
				DrawText(FString::Printf(TEXT("[%s] %s  |  %s"), *Q.Tier.ToUpper(), *Q.FactionName.Left(20), *Q.RewardSummary.Left(26)),
					Muted, LeftX + 10.0f, RowY + RowH * 0.52f, &Font, Scale * 0.42f);
				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::QuestEntry, Idx);
				RowY += RowH + 3.0f;
			}

			const float PageY = H * 0.800f;
			DrawText(FString::Printf(TEXT("PAGE %d / %d  (%d TOTAL QUESTS)"),
				Beta.Quests.Page, Beta.Quests.TotalPages, Beta.Quests.TotalCount),
				Cyan, LeftX, PageY + 3.0f, &Font, Scale * 0.44f);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("< PREV"), LeftX + LeftW * 0.60f, PageY, LeftW * 0.18f, H * 0.030f,
				Scale * 0.44f, false, Beta.QuestPage > 1 && !Beta.bBusy, EProximaFrontendHitAction::QuestPrevPage, 0,
				Primary, Accent, Cyan, Muted);
			DrawPillButton(*this, FrontendLayout, Font, TEXT("NEXT >"), LeftX + LeftW * 0.80f, PageY, LeftW * 0.20f, H * 0.030f,
				Scale * 0.44f, false, Beta.QuestPage < Beta.Quests.TotalPages && !Beta.bBusy, EProximaFrontendHitAction::QuestNextPage, 0,
				Primary, Accent, Cyan, Muted);
		}

		// Right quest briefing & Accept / Claim CTAs
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, H * 0.190f, Rw, H * 0.340f);
		DrawRect(Cyan, Rx, H * 0.190f, Rw, 2.0f);
		DrawText(TEXT("QUEST BRIEFING & REWARDS"), Cyan, Rx + 10.0f, H * 0.200f, &Font, Scale * 0.54f);
		bool bCanAccept = false;
		bool bCanClaim = false;
		const bool bProbation = (Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active);
		if (Beta.Quests.Quests.IsValidIndex(Beta.QuestSelected))
		{
			const FProximaBetaQuestEntry& Sel = Beta.Quests.Quests[Beta.QuestSelected];
			bCanAccept = !Beta.bBusy && Sel.bAvailable && !bProbation;
			bCanClaim = !Beta.bBusy && Sel.bClaimable;
			DrawText(Sel.Title.Left(34), Primary, Rx + 10.0f, H * 0.240f, &Font, Scale * 0.56f);
			DrawText(FString::Printf(TEXT("Faction: %s  |  Tier: %s"), *Sel.FactionName.Left(18), *Sel.Tier.ToUpper()),
				Accent, Rx + 10.0f, H * 0.280f, &Font, Scale * 0.46f);
			DrawText(FString::Printf(TEXT("Rewards: %s"), *Sel.RewardSummary.Left(48)),
				Emerald, Rx + 10.0f, H * 0.318f, &Font, Scale * 0.46f);
			float Oy = H * 0.362f;
			for (int32 O = 0; O < FMath::Min(3, Sel.Objectives.Num()); ++O)
			{
				DrawText(FString::Printf(TEXT("- %s"), *Sel.Objectives[O].Left(48)), Muted, Rx + 10.0f, Oy, &Font, Scale * 0.44f);
				Oy += 22.0f;
			}
			if (bProbation)
			{
				DrawText(TEXT("PROBATION ACTIVE: Extract cleanly to unlock."), Danger, Rx + 10.0f, H * 0.488f, &Font, Scale * 0.44f);
			}
		}

		DrawActionCta(*this, FrontendLayout, Font, bProbation ? TEXT("ACCEPT BLOCKED (PROBATION)") : TEXT("[ ACCEPT QUEST ]"),
			Rx, H * 0.548f, Rw, H * 0.052f, Scale * 0.54f, bCanAccept, bCanAccept && !bCanClaim,
			EProximaFrontendHitAction::QuestAccept, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ CLAIM QUEST REWARD ]"),
			Rx, H * 0.612f, Rw, H * 0.052f, Scale * 0.54f, bCanClaim, bCanClaim,
			EProximaFrontendHitAction::QuestClaim, 0, Primary, Accent, Cyan, Muted);
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH QUESTS (F5) ]"),
			Rx, H * 0.676f, Rw, H * 0.048f, Scale * 0.50f, !Beta.bBusy, false,
			EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
	else
	{
		// 12 SHIPBOARD FACTIONS STANDING
		float RowY = H * 0.282f;
		const float RowH = H * 0.044f;
		if (!Beta.bFactionsLoaded)
		{
			DrawText(Beta.bBusy ? TEXT("Loading 12 shipboard factions from /v1/factions/standing...")
				: TEXT("Faction standing unavailable. Press F5 to retry."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else if (Beta.Factions.IsEmpty())
		{
			DrawText(TEXT("No factions returned by service."), Muted, LeftX, RowY + 8.0f, &Font, Scale * 0.54f);
		}
		else
		{
			const int32 MaxRows = FMath::Min(12, Beta.Factions.Num());
			for (int32 Idx = 0; Idx < MaxRows; ++Idx)
			{
				const FProximaBetaFactionStanding& Fac = Beta.Factions[Idx];
				const bool bSel = (Idx == Beta.FactionSelected);
				DrawRect(bSel ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.042f, 0.064f, 0.078f, 0.95f),
					LeftX, RowY, LeftW, RowH);
				DrawRect(bSel ? Accent : Cyan, LeftX, RowY, 3.0f, RowH);

				DrawText(FString::Printf(TEXT("%s %s"), bSel ? TEXT(">") : TEXT(" "), *Fac.DisplayName.Left(28)),
					bSel ? Accent : Primary, LeftX + 8.0f, RowY + 4.0f, &Font, Scale * 0.46f);
				DrawText(FString::Printf(TEXT("%s  (T%d)"), *Fac.RankLabel.Left(12), Fac.UnlockedTraderTier),
					Emerald, LeftX + LeftW - 118.0f, RowY + 4.0f, &Font, Scale * 0.44f);

				const float Ratio = Fac.NextRankThreshold > 0
					? FMath::Clamp(static_cast<float>(Fac.Standing) / static_cast<float>(Fac.NextRankThreshold), 0.0f, 1.0f) : 0.0f;
				DrawRect(FLinearColor(0.06f, 0.10f, 0.12f, 1.0f), LeftX + 10.0f, RowY + RowH - 8.0f, LeftW - 20.0f, 5.0f);
				DrawRect(bSel ? Accent : Emerald, LeftX + 10.0f, RowY + RowH - 8.0f, (LeftW - 20.0f) * Ratio, 5.0f);

				FrontendLayout.Add(FBox2D(FVector2D(LeftX, RowY), FVector2D(LeftX + LeftW, RowY + RowH)),
					EProximaFrontendHitAction::FactionEntry, Idx);
				RowY += RowH + 2.5f;
			}
		}

		// Right faction standing inspector
		DrawRect(FLinearColor(0.030f, 0.048f, 0.060f, 0.96f), Rx, H * 0.190f, Rw, H * 0.360f);
		DrawRect(Emerald, Rx, H * 0.190f, Rw, 2.0f);
		DrawText(TEXT("FACTION STANDING PROFILE"), Emerald, Rx + 10.0f, H * 0.200f, &Font, Scale * 0.56f);
		if (Beta.Factions.IsValidIndex(Beta.FactionSelected))
		{
			const FProximaBetaFactionStanding& Sel = Beta.Factions[Beta.FactionSelected];
			DrawText(Sel.DisplayName.Left(32), Primary, Rx + 10.0f, H * 0.244f, &Font, Scale * 0.60f);
			DrawText(FString::Printf(TEXT("Current Rank: %s"), *Sel.RankLabel), Accent, Rx + 10.0f, H * 0.288f, &Font, Scale * 0.52f);
			DrawText(FString::Printf(TEXT("Standing: %d / %d"), Sel.Standing, Sel.NextRankThreshold), Cyan, Rx + 10.0f, H * 0.328f, &Font, Scale * 0.50f);
			DrawText(FString::Printf(TEXT("Unlocked Trader Tier: Tier %d"), Sel.UnlockedTraderTier), Emerald, Rx + 10.0f, H * 0.368f, &Font, Scale * 0.50f);
			if (!Sel.Summary.IsEmpty())
			{
				DrawText(Sel.Summary.Left(74), Muted, Rx + 10.0f, H * 0.416f, &Font, Scale * 0.45f);
			}
		}
		DrawActionCta(*this, FrontendLayout, Font, TEXT("[ REFRESH FACTIONS (F5) ]"),
			Rx, H * 0.580f, Rw, H * 0.050f, Scale * 0.52f, !Beta.bBusy, false,
			EProximaFrontendHitAction::Refresh, 0, Primary, Accent, Cyan, Muted);
	}
}

void AProximaRaidHUD::DrawVoiceCommsSidePanel(UFont& Font, float Scale)
{
	if (!Canvas) { return; }
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	const float Rx = W * 0.610f;
	const float Rw = W * 0.300f;
	const float Vy = H * 0.742f;
	const float Vh = H * 0.112f;

	DrawRect(FLinearColor(0.024f, 0.042f, 0.054f, 0.96f), Rx, Vy, Rw, Vh);
	DrawRect(Beta.Voice.Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) ? Danger : Emerald, Rx, Vy, 4.0f, Vh);

	const FString ChannelStr = Beta.Voice.DisplayChannelUpper();
	DrawText(FString::Printf(TEXT("VOICE COMMS: %s"), *ChannelStr),
		Beta.Voice.Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) ? Danger : Emerald,
		Rx + 10.0f, Vy + 6.0f, &Font, Scale * 0.52f);
	DrawText(FString::Printf(TEXT("Mode: %s  |  Link: %s  |  Speakers: %d"),
		Beta.Voice.bPushToTalk ? TEXT("PTT [V]") : TEXT("OPEN MIC"),
		Beta.Voice.bLoaded && Beta.Voice.bConnected ? TEXT("LIVE") : TEXT("STANDBY"),
		Beta.Voice.ActiveSpeakers),
		Muted, Rx + 10.0f, Vy + 30.0f, &Font, Scale * 0.44f);

	const float BtnY = Vy + Vh - H * 0.036f - 4.0f;
	const float BtnW = (Rw - 24.0f) * 0.5f;
	DrawPillButton(*this, FrontendLayout, Font, TEXT("[V] CYCLE CHANNEL"), Rx + 8.0f, BtnY, BtnW, H * 0.034f,
		Scale * 0.44f, false, true, EProximaFrontendHitAction::VoiceCycleChannel, 0, Primary, Accent, Cyan, Muted);
	DrawPillButton(*this, FrontendLayout, Font, Beta.Voice.bPushToTalk ? TEXT("SWITCH OPEN MIC") : TEXT("SWITCH PTT"),
		Rx + 14.0f + BtnW, BtnY, BtnW, H * 0.034f,
		Scale * 0.44f, false, true, EProximaFrontendHitAction::VoiceTogglePtt, 0, Primary, Accent, Cyan, Muted);
}
