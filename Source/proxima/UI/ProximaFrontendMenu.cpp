#include "UI/ProximaRaidHUD.h"

#include "Accessibility/ProximaAccessibleLayout.h"
#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "UI/ProximaFrontendIcons.h"
#include "UI/ProximaLoadingScreenSubsystem.h"

namespace
{
	const TCHAR* GetSectorDescription(FName MapId)
	{
		if (MapId == FName(TEXT("ship_maintenance_bay")))
		{
			return TEXT("Deck 04 repair yard & parcel station. Armed watch patrols; Iven Daro holds the dispatch post.");
		}
		if (MapId == FName(TEXT("ship_transit_concourse")))
		{
			return TEXT("Deck 02 passenger corridor & dispatch lockers. Long sightlines with heavier concourse security.");
		}
		if (MapId == FName(TEXT("ship_reclamation_plant")))
		{
			return TEXT("Deck 06 air-loop filtration & lithium recovery racks. Tight industrial cover and dense salvage.");
		}
		return TEXT("Enclosed shipboard operations sector aboard Generation Ship Proxima.");
	}

	FString FormatUnavailableReason(const FString& Reason)
	{
		if (Reason == TEXT("SECURITY_PROBATION_ACTIVE"))
		{
			return TEXT("SECURITY_PROBATION_ACTIVE — Civilian harm probation active; extract cleanly to clear.");
		}
		if (Reason == TEXT("AlreadyActive"))
		{
			return TEXT("Already active for this operator.");
		}
		if (Reason == TEXT("PrerequisitesNotMet"))
		{
			return TEXT("Prerequisites not met.");
		}
		return Reason;
	}

	void DrawMenuFitText(AProximaRaidHUD& HUD, UFont& Font, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxW, float DesiredScale)
	{
		float Tw = 0.0f;
		float Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, &Font);
		const float FitScale = (Tw > 0.0f && MaxW > 8.0f)
			? FMath::Min(DesiredScale, MaxW / Tw) : DesiredScale;
		HUD.DrawText(Text, Color, X, Y, &Font, FitScale);
	}

	void DrawMenuPortraitCover(AProximaRaidHUD& HUD, UTexture2D* Tex, float X, float Y, float W, float H)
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
			V = (1.0f - VH) * 0.22f;
		}
		else if (BoxAspect < TexAspect)
		{
			UW = BoxAspect / TexAspect;
			U = (1.0f - UW) * 0.5f;
		}
		HUD.DrawTexture(Tex, X, Y, W, H, U, V, UW, VH, FLinearColor::White, BLEND_Translucent);
	}
}

void AProximaRaidHUD::DrawOperationsBriefingRightPanel(UFont& Font, float Scale,
	const TCHAR* ContextTitle, const FString& ContextDetail, bool bIsAlert, bool bShowSectors)
{
	if (!Canvas) { return; }
	const float Width = Canvas->SizeX;
	const float Height = Canvas->SizeY;
	const float UiScale = FMath::Clamp(Width / 1600.0f, 0.90f, 1.35f);
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	const float Rx = Width * 0.598f;
	const float Rw = Width * 0.334f;
	DrawFrontendWalletStrip(Font, UiScale, Rx, Height * 0.126f, Rw);

	float Ry = Height * 0.194f;
	DrawMenuFitText(*this, Font, TEXT("VESSEL OPERATIONS BRIEFING"), Accent, Rx, Ry, Rw, UiScale * 1.18f);
	Ry += Height * 0.036f;

	const float CardH = Height * 0.178f;
	DrawRect(FLinearColor(0.034f, 0.054f, 0.074f, 0.92f), Rx, Ry, Rw, CardH);
	DrawRect(Cyan, Rx, Ry, 3.0f, CardH);
	DrawMenuFitText(*this, Font, TEXT("HELIOS ARC — GENERATION COLONY SHIP"), Primary, Rx + 12.0f, Ry + 8.0f, Rw - 24.0f, UiScale * 1.10f);
	DrawMenuFitText(*this, Font, TEXT("12 Sectors (0.26-0.43 km2)  |  3-4 Vertical Decks"),
		Cyan, Rx + 12.0f, Ry + CardH * 0.27f, Rw - 24.0f, UiScale * 0.95f);
	DrawMenuFitText(*this, Font, TEXT("20 Sector Bosses  |  8 Hideout Stations  |  540+ Quests"),
		Muted, Rx + 12.0f, Ry + CardH * 0.51f, Rw - 24.0f, UiScale * 0.95f);

	// Live faction rank summary or Iven Daro dispatch telemetry.
	FString RankOrDispatchLine;
	FLinearColor StatusLineColor = Emerald;
	if (Beta.bFactionsLoaded && !Beta.Factions.IsEmpty())
	{
		int32 HighestRep = 0;
		const FProximaBetaFactionStanding* TopFaction = &Beta.Factions[0];
		for (const FProximaBetaFactionStanding& Fac : Beta.Factions)
		{
			if (Fac.Standing > HighestRep)
			{
				HighestRep = Fac.Standing;
				TopFaction = &Fac;
			}
		}
		RankOrDispatchLine = FString::Printf(TEXT("Factions: %d Active  |  Top: %s (%s)"),
			Beta.Factions.Num(), *TopFaction->DisplayName.Left(20), *TopFaction->RankLabel);
	}
	else
	{
		const EProximaShipboardNpcStatus NpcStatus = FProximaRaidHUDStatus::QueryShipboardNpcStatus(GetWorld());
		RankOrDispatchLine = NpcStatus != EProximaShipboardNpcStatus::Unknown
			? FProximaRaidHUDStatus::ShipboardNpcStatusText(NpcStatus)
			: FString(TEXT("Dispatch: Iven Daro — Maintenance Bay Deck 04"));
		StatusLineColor = NpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Emerald;
	}
	DrawMenuFitText(*this, Font, RankOrDispatchLine, StatusLineColor, Rx + 12.0f, Ry + CardH * 0.75f, Rw - 24.0f, UiScale * 0.95f);
	Ry += CardH + Height * 0.018f;

	if (ContextTitle && FCString::Strlen(ContextTitle) > 0)
	{
		const float DiagH = Height * 0.255f;
		DrawRect(bIsAlert ? FLinearColor(0.24f, 0.07f, 0.06f, 0.92f) : FLinearColor(0.032f, 0.052f, 0.070f, 0.92f),
			Rx, Ry, Rw, DiagH);
		DrawRect(bIsAlert ? Danger : Accent, Rx, Ry, 4.0f, DiagH);
		DrawMenuFitText(*this, Font, ContextTitle, bIsAlert ? Danger : Accent, Rx + 12.0f, Ry + 10.0f, Rw - 24.0f, UiScale * 1.12f);

		// Wrap ContextDetail cleanly up to 3 lines.
		FString Remaining = ContextDetail.Left(260).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		float Dy = Ry + Height * 0.048f;
		for (int32 LineIdx = 0; LineIdx < 3 && !Remaining.IsEmpty(); ++LineIdx)
		{
			int32 Len = Remaining.Len();
			float Tw = 0.0f, Th = 0.0f;
			GetTextSize(Remaining, Tw, Th, &Font, UiScale * 0.95f);
			while (Len > 1 && Tw > Rw - 26.0f)
			{
				--Len;
				GetTextSize(Remaining.Left(Len), Tw, Th, &Font, UiScale * 0.95f);
			}
			if (Len < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Len).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Len = Space; }
			}
			DrawMenuFitText(*this, Font, Remaining.Left(Len), Primary, Rx + 12.0f, Dy, Rw - 24.0f, UiScale * 0.95f);
			Dy += Height * 0.034f;
			Remaining = Remaining.Mid(Len).TrimStart();
		}

		const FString ServiceLinkLine = Beta.Wallet.bLoaded
			? FString::Printf(TEXT("Game API Link: ONLINE  (LV %d  |  %lld Scrip)"),
				Beta.Wallet.OperatorLevel, static_cast<long long>(Beta.Wallet.Credits))
			: FProximaBetaApiBridge::IsAvailable()
			? FString(TEXT("Game API Link: CONNECTING TO LOCAL SERVICE..."))
			: FString(TEXT("Game API Link: LOCAL CREDENTIALS NOT SET"));
		DrawMenuFitText(*this, Font, ServiceLinkLine, Beta.Wallet.bLoaded ? Emerald : Accent,
			Rx + 12.0f, Ry + DiagH - Height * 0.072f, Rw - 24.0f, UiScale * 0.95f);
		DrawMenuFitText(*this, Font, TEXT("Actions: [Enter] Confirm  |  [F1] Settings & Controls"),
			Muted, Rx + 12.0f, Ry + DiagH - Height * 0.036f, Rw - 24.0f, UiScale * 0.95f);
		Ry += DiagH + Height * 0.016f;
	}

	if (bShowSectors)
	{
		if (!Beta.WorldEvents.IsEmpty())
		{
			const FProximaBetaWorldEvent& Ev = Beta.WorldEvents[0];
			const float EvH = Height * 0.078f;
			DrawRect(FLinearColor(0.24f, 0.13f, 0.04f, 0.92f), Rx, Ry, Rw, EvH);
			DrawRect(Accent, Rx, Ry, 4.0f, EvH);
			DrawMenuFitText(*this, Font, FString::Printf(TEXT("ACTIVE EVENT: %s"), *Ev.Title).ToUpper(),
				Accent, Rx + 12.0f, Ry + 6.0f, Rw - 24.0f, UiScale * 0.98f);
			DrawMenuFitText(*this, Font, FString::Printf(TEXT("%s  |  %ds remaining"), *Ev.SectorId, Ev.RemainingSeconds),
				Primary, Rx + 12.0f, Ry + EvH * 0.50f, Rw - 24.0f, UiScale * 0.95f);
			Ry += EvH + Height * 0.014f;
		}

		DrawMenuFitText(*this, Font, TEXT("OPERATIONAL SECTORS"), Cyan, Rx, Ry, Rw, UiScale * 1.08f);
		Ry += Height * 0.032f;
		const TArray<FProximaRaidMapOption> NativeMaps = UProximaRaidMapCatalog::GetRaidMapOptions();
		const int32 PreviewCount = FMath::Min(3, NativeMaps.Num());
		const float RowH = Height * 0.082f;
		for (int32 Idx = 0; Idx < PreviewCount && Ry + RowH <= Height * 0.825f; ++Idx)
		{
			const FProximaRaidMapOption& MapOption = NativeMaps[Idx];
			DrawRect(FLinearColor(0.034f, 0.056f, 0.076f, 0.92f), Rx, Ry, Rw, RowH);
			DrawRect(MapOption.bAvailable ? Emerald : Accent, Rx, Ry, 3.0f, RowH);
			DrawMenuFitText(*this, Font, MapOption.DisplayName.ToString().ToUpper(), Primary, Rx + 12.0f, Ry + 6.0f, Rw * 0.72f, UiScale * 1.00f);
			DrawMenuFitText(*this, Font, MapOption.bAvailable ? TEXT("READY") : TEXT("SERVER"),
				MapOption.bAvailable ? Emerald : Muted, Rx + Rw * 0.76f, Ry + 6.0f, Rw * 0.22f, UiScale * 0.95f);
			DrawMenuFitText(*this, Font, FString(GetSectorDescription(MapOption.MapId)), Muted,
				Rx + 12.0f, Ry + RowH * 0.50f, Rw - 24.0f, UiScale * 0.95f);
			Ry += RowH + Height * 0.010f;
		}
	}

	DrawMenuFitText(*this, Font, TEXT("[LB/RB or Top Bar] Hub Tabs  |  [Enter] Open  |  [F1] Settings"),
		Muted, Rx, Height * 0.832f, Rw, UiScale * 0.95f);
}

void AProximaRaidHUD::DrawPrimaryMenu()
{
	if (!Canvas || !GEngine)
	{
		return;
	}

	EnsureBetaBootstrapSync(0.0f);

	UFont* Font = GEngine->GetMediumFont();
	if (!Font)
	{
		Font = GEngine->GetSmallFont();
	}
	if (!Font)
	{
		return;
	}
	const float Width = Canvas->SizeX;
	const float Height = Canvas->SizeY;
	const float Scale = FMath::Clamp(Width / 1600.0f, 0.90f, 1.35f);
	const float Left = Width * 0.072f;
	const float LeftW = Width * 0.468f;
	const float LineHeight = Font->GetMaxCharHeight() * Scale + 12.0f * Scale;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.68f, 0.76f, 0.80f, 1.0f);

	FrontendLayout.Reset();
	FrontendLayout.CanvasSize = FVector2D(Width, Height);

	const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FrontendLayout.PageTag = static_cast<int32>(Frontend.PrimaryMenuState.Page);
	FrontendLayout.ModeTag = GameState ? static_cast<int32>(GameState->FrontendMode) : INDEX_NONE;
	const APawn* LocalPawn = IsValid(PlayerOwner) && PlayerOwner->IsLocalController() ? PlayerOwner->GetPawn() : nullptr;
	const UProximaExtractionComponent* Extraction = IsValid(LocalPawn) && LocalPawn->IsLocallyControlled() &&
		LocalPawn->GetController() == PlayerOwner ? LocalPawn->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	const FProximaFrontendTerminalView Terminal = FProximaFrontendTerminalView::FromState(
		GameState, IsValid(Extraction) ? &Extraction->FinalizedResult : nullptr);

	if (GameState && GameState->FrontendMode != EProximaFrontendMode::AdmissionPending &&
		!Terminal.bVisible && !bMissionProviderOverlayOpen &&
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection)
	{
		DrawHeliosRaidSelectionScreen(*Font, Scale);
		return;
	}

	UTexture2D* HeliosEmblemTex = HeliosTextureCache.LoadOrGetFromPaths(
		FName(TEXT("HeliosArc_Emblem")),
		{
			FProximaHeliosMapRegistry::GetHeliosArcEmblemPath(),
			FProximaHeliosMapRegistry::GetTextureObjectPath(TEXT("T_UI_HeliosArc_Emblem"))
		},
		HeliosHeldTextures);
	FProximaFrontendLayout::DrawShell(*this, *Canvas, *Font, Scale, bMissionProviderOverlayOpen, HeliosEmblemTex);
	DrawFrontendTopNavBar(*Font, Scale);

	float Y = Height * 0.210f;
	auto DrawLine = [this, Font, Scale, &Y, LineHeight, Left, LeftW](const FString& Text, const FLinearColor& Color, float ScaleMult = 1.0f)
	{
		FString Remaining = Text.Left(512).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		const float MaxWidth = LeftW - 14.0f;
		const float DesiredScale = Scale * ScaleMult;
		const float StepH = Font->GetMaxCharHeight() * DesiredScale + 10.0f * Scale;
		while (!Remaining.IsEmpty() && Y < Canvas->SizeY * 0.850f)
		{
			int32 Length = Remaining.Len();
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			GetTextSize(Remaining, TextWidth, TextHeight, Font, DesiredScale);
			while (Length > 1 && TextWidth > MaxWidth)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, DesiredScale);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Color, Left + 10.0f, Y, Font, DesiredScale);
			Y += StepH;
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	};
	auto DrawButton = [this, Font, Scale, &Y, Height, Left, LeftW, &Primary, &Emerald](
		const FString& Label, EProximaFrontendHitAction Action, int32 Index, bool bSelected)
	{
		const float StartY = Y;
		const float BtnH = FMath::Max(32.0f * Scale, Height * 0.052f);
		if (StartY + BtnH >= Height * 0.858f)
		{
			return;
		}
		const FLinearColor BorderCol = bSelected ? Emerald : FLinearColor(0.129f, 0.259f, 0.322f, 0.90f);
		DrawRect(BorderCol, Left - 1.0f, StartY - 1.0f, LeftW + 2.0f, BtnH + 2.0f);
		DrawRect(bSelected ? FLinearColor(0.055f, 0.215f, 0.195f, 0.96f) : FLinearColor(0.039f, 0.090f, 0.133f, 0.92f),
			Left, StartY, LeftW, BtnH);
		DrawRect(bSelected ? Emerald : FLinearColor(0.129f, 0.259f, 0.322f, 0.95f),
			Left, StartY, 3.0f, BtnH);
		const float DesiredScale = Scale * 1.02f;
		float Tw = 0.0f, Th = 0.0f;
		GetTextSize(Label, Tw, Th, Font);
		const float FitScale = (Tw > 0.0f && LeftW > 24.0f) ? FMath::Min(DesiredScale, (LeftW - 22.0f) / Tw) : DesiredScale;
		DrawText(Label, bSelected ? Emerald : Primary, Left + 12.0f,
			StartY + (BtnH - Font->GetMaxCharHeight() * FitScale) * 0.45f, Font, FitScale);
		Y += BtnH + 6.0f * Scale;
		FrontendLayout.Add(FBox2D(FVector2D(Left, StartY),
			FVector2D(Left + LeftW, StartY + BtnH)), Action, Index);
	};
	auto DrawSideButton = [this, Width, Height, Font, Scale, &Primary, &Emerald, &Cyan, &Muted](
		const TCHAR* Label, EProximaFrontendHitAction Action, float Vertical, bool bSelected = false,
		bool bEnabled = true, bool bPrimaryCta = false)
	{
		const float X = Width * 0.598f;
		const float YPos = Height * Vertical;
		const float ButtonWidth = Width * 0.334f;
		const float ButtonHeight = FMath::Max(32.0f, Height * 0.052f);
		const FLinearColor BorderCol = !bEnabled ? FLinearColor(0.09f, 0.16f, 0.21f, 0.72f)
			: (bSelected || bPrimaryCta ? Emerald : FLinearColor(0.129f, 0.259f, 0.322f, 0.92f));
		const FLinearColor Bg = !bEnabled ? FLinearColor(0.028f, 0.055f, 0.080f, 0.84f)
			: bSelected ? FLinearColor(0.060f, 0.235f, 0.205f, 0.96f)
			: bPrimaryCta ? FLinearColor(0.055f, 0.210f, 0.165f, 0.96f)
			: FLinearColor(0.039f, 0.090f, 0.133f, 0.94f);
		DrawRect(BorderCol, X - 1.0f, YPos - 1.0f, ButtonWidth + 2.0f, ButtonHeight + 2.0f);
		DrawRect(Bg, X, YPos, ButtonWidth, ButtonHeight);
		DrawRect(!bEnabled ? FLinearColor(0.10f, 0.18f, 0.23f, 0.7f) : (bSelected || bPrimaryCta ? Emerald : Cyan),
			X, YPos, 3.0f, ButtonHeight);
		const float DesiredScale = Scale * 0.98f;
		float Tw = 0.0f, Th = 0.0f;
		GetTextSize(Label, Tw, Th, Font);
		const float FitScale = (Tw > 0.0f && ButtonWidth > 22.0f) ? FMath::Min(DesiredScale, (ButtonWidth - 20.0f) / Tw) : DesiredScale;
		DrawText(Label, !bEnabled ? Muted : (bSelected || bPrimaryCta ? Emerald : Primary),
			X + 12.0f, YPos + (ButtonHeight - Font->GetMaxCharHeight() * FitScale) * 0.45f,
			Font, FitScale);
		if (bEnabled)
		{
			FrontendLayout.Add(FBox2D(FVector2D(X, YPos), FVector2D(X + ButtonWidth, YPos + ButtonHeight)), Action);
		}
	};

	if (!GameState || GameState->FrontendMode == EProximaFrontendMode::AdmissionPending)
	{
		const FString PendingStatus = GameState ? (GameState->FrontendStatusMessage.IsEmpty()
			? FString(TEXT("Raid admission and server startup have not completed.")) : GameState->FrontendStatusMessage)
			: FString(TEXT("Waiting for authoritative session state."));
		DrawLine(TEXT("AWAITING SHIPBOARD ADMISSION"), Accent, 1.25f);
		Y += 4.0f;
		DrawLine(PendingStatus, Primary, 1.00f);
		DrawLine(TEXT("No progress or cancellation is available here."), Muted, 0.96f);
		Y += 8.0f;
		DrawButton(Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"),
			EProximaFrontendHitAction::ExitWhileWaiting, INDEX_NONE, true);
		if (!Frontend.PrimaryMenuFeedback.IsEmpty())
		{
			DrawLine(Frontend.PrimaryMenuFeedback, Accent, 0.96f);
		}
		DrawLine(TEXT("Enter / South or Esc / East: exit game (confirm twice)."), Muted, 0.95f);
		DrawOperationsBriefingRightPanel(*Font, Scale,
			TEXT("ADMISSION HANDSHAKE TELEMETRY"), PendingStatus, false, false);
		DrawMenuFitText(*this, *Font,
			TEXT("Enter / A or Esc / B: exit game (confirm twice)    F1 / Start: Settings & Controls"),
			Muted, Left, Height * 0.952f, Width * 0.88f, Scale * 0.95f);
		return;
	}
	if (Terminal.bVisible)
	{
		DrawLine(Terminal.Title, Terminal.bRejected ? Danger : Accent, 1.25f);
		Y += 4.0f;
		DrawLine(Terminal.Status, Primary, 1.00f);
		if (!Terminal.bRejected)
		{
			DrawLine(Terminal.Outcome, Cyan, 1.00f);
			DrawLine(Terminal.ItemDetails, Muted, 0.96f);
			DrawLine(TEXT("Refresh your profile after returning for current inventory."), Muted, 0.95f);
			DrawLine(TEXT("Refresh security status after returning to verify probation recovery."), Muted, 0.95f);
		}
		Y += 8.0f;
		const bool bWaitingForTravel = Frontend.bFrontendReturnTravelPending ||
			Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading;
		DrawButton(bWaitingForTravel
			? (Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"))
			: TEXT("RETURN TO SHIP HUB"),
			bWaitingForTravel ? EProximaFrontendHitAction::ExitWhileWaiting : EProximaFrontendHitAction::ReturnToTitle,
			INDEX_NONE, true);
		if (!Frontend.PrimaryMenuFeedback.IsEmpty())
		{
			DrawLine(Frontend.PrimaryMenuFeedback.Left(180), Accent, 0.96f);
		}
		DrawOperationsBriefingRightPanel(*Font, Scale,
			Terminal.bRejected ? TEXT("SESSION DIAGNOSTICS & RECOVERY") : TEXT("EXTRACTION SETTLEMENT SUMMARY"),
			Terminal.bRejected
				? FString::Printf(TEXT("%s  Return to Ship Hub to re-stage loadout or verify local game-api."), *Terminal.Status)
				: FString::Printf(TEXT("%s  |  %s"), *Terminal.Outcome, *Terminal.Status),
			Terminal.bRejected, false);
		DrawMenuFitText(*this, *Font,
			TEXT("Enter / A: Return to Ship Hub    F1 / Start: Settings & Controls"),
			Muted, Left, Height * 0.952f, Width * 0.88f, Scale * 0.95f);
		return;
	}
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Main &&
		Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Loading)
	{
		const float BackX = Width * 0.448f;
		const float BackY = Height * 0.124f;
		const float BackW = Width * 0.098f;
		const float BackH = Height * 0.044f;
		DrawRect(FLinearColor(0.055f, 0.090f, 0.118f, 0.94f), BackX, BackY, BackW, BackH);
		DrawRect(Cyan, BackX, BackY + BackH - 2.0f, BackW, 2.0f);
		DrawMenuFitText(*this, *Font, bMissionProviderOverlayOpen ? TEXT("[ CLOSE ]") : TEXT("[ BACK ]"),
			Cyan, BackX + 10.0f, BackY + (BackH - Font->GetMaxCharHeight() * Scale * 0.96f) * 0.44f, BackW - 18.0f, Scale * 0.96f);
		FrontendLayout.Add(FBox2D(FVector2D(BackX, BackY),
			FVector2D(BackX + BackW, BackY + BackH)), EProximaFrontendHitAction::Back);
	}

	switch (Frontend.PrimaryMenuState.Page)
	{
	case EProximaPrimaryMenuPage::Main:
	{
		DrawLine(TEXT("HELIOS ARC OPERATIONS HUB"), Cyan, 1.25f);
		Y += 6.0f;
		const TCHAR* Options[] = {
			TEXT("RAID SELECTION  —  HELIOS ARC (12 SECTORS)"),
			TEXT("LOADOUT & STASH"),
			TEXT("TRADERS & MARKETPLACE"),
			TEXT("HIDEOUT & CRAFTING"),
			TEXT("CONTRACTS & FACTIONS  (12 / 500+)"),
			TEXT("CREW, GUILDS & VOICE"),
			TEXT("SETTINGS, ACCESSIBILITY & CONTROLS"),
			TEXT("QUIT")
		};
		const float PreferredScale = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
		const float LargeFontScale = Scale * 1.02f * PreferredScale;
		const float LargeLineHeight = Font->GetMaxCharHeight() * LargeFontScale + 12.0f * Scale;
		const int32 Capacity = LargeLineHeight > 0.0f ? FMath::FloorToInt((Height * 0.855f - Y) / LargeLineHeight) : 0;
		if (PreferredScale > 1.0f && Capacity > 0)
		{
			int32 First = 0, End = 0;
			ProximaAccessibility::VisibleRange(UE_ARRAY_COUNT(Options), Frontend.PrimaryMenuState.SelectedOption,
				Capacity, First, End);
			for (int32 Index = First; Index < End; ++Index)
			{
				const bool bSelected = Frontend.PrimaryMenuState.SelectedOption == Index;
				const FString Label = bSelected
					? FString::Printf(TEXT("> %s (%d/%d)"), Options[Index], Index + 1, static_cast<int32>(UE_ARRAY_COUNT(Options)))
					: FString::Printf(TEXT("  %s"), Options[Index]);
				float TextWidth = 0.0f, TextHeight = 0.0f;
				GetTextSize(Label, TextWidth, TextHeight, Font);
				const float FitScale = TextWidth > 0.0f ? FMath::Min(LargeFontScale, (LeftW - 22.0f) / TextWidth) : LargeFontScale;
				DrawRect(bSelected ? FLinearColor(0.24f, 0.15f, 0.05f, 0.96f) : FLinearColor(0.042f, 0.066f, 0.088f, 0.92f),
					Left, Y - 2.0f, LeftW, LargeLineHeight);
				DrawRect(bSelected ? Accent : FLinearColor(0.18f, 0.30f, 0.38f, 0.90f), Left, Y - 2.0f, 3.0f, LargeLineHeight);
				DrawText(Label, bSelected ? Accent : Primary, Left + 12.0f, Y + 2.0f, Font, FitScale);
				FrontendLayout.Add(FBox2D(FVector2D(Left, Y - 2.0f),
					FVector2D(Left + LeftW, Y + LargeLineHeight - 2.0f)), EProximaFrontendHitAction::MainOption, Index);
				Y += LargeLineHeight + 2.0f;
			}
		}
		else
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Options); ++Index)
			{
				const bool bSelected = Frontend.PrimaryMenuState.SelectedOption == Index;
				DrawButton(FString::Printf(TEXT("%s %s"), bSelected ? TEXT(">") : TEXT(" "), Options[Index]),
					EProximaFrontendHitAction::MainOption, Index, bSelected);
			}
		}

		// Right-hand Shipboard Operations Briefing & Sector Telemetry panel.
		DrawOperationsBriefingRightPanel(*Font, Scale, nullptr, FString(), false, true);
		break;
	}
	case EProximaPrimaryMenuPage::TradersMarketplace:
	{
		DrawLine(TEXT("TRADERS & PLAYER MARKETPLACE"), Cyan, 1.18f);
		DrawTradersMarketplacePage(*Font, Scale);
		break;
	}
	case EProximaPrimaryMenuPage::HideoutCrafting:
	{
		DrawLine(TEXT("SHIPBOARD HIDEOUT & CRAFTING BENCH"), Cyan, 1.18f);
		DrawHideoutCraftingPage(*Font, Scale);
		break;
	}
	case EProximaPrimaryMenuPage::CharacterLoadout:
	{
		const FString PreviewAccount = Frontend.bFrontendDataAvailable ? Frontend.FrontendProfile.AccountId : FString();
		EnsureFrontendCharacterPreview(PreviewAccount);

		DrawLine(TEXT("CHARACTER & STASH"), Cyan, 1.18f);
		DrawFrontendWalletStrip(*Font, Scale, Left, Height * 0.236f, LeftW);
		if (Frontend.bFrontendProfileEdited)
		{
			DrawRect(FLinearColor(0.28f, 0.15f, 0.04f, 0.95f), Width * 0.422f, Height * 0.204f, Width * 0.118f, Height * 0.030f);
			DrawMenuFitText(*this, *Font, TEXT("UNSAVED EDITS"), Accent, Width * 0.428f, Height * 0.208f, Width * 0.106f, Scale * 0.95f);
		}

		// Right-hand 3D Operator Mannequin Studio Viewport (portrait ratio 512x768).
		const float StudioX = Width * 0.598f;
		const float StudioY = Height * 0.124f;
		const float StudioW = Width * 0.334f;
		const float StudioH = Height * 0.318f;
		DrawRect(FLinearColor(0.018f, 0.028f, 0.040f, 0.94f), StudioX, StudioY, StudioW, StudioH);
		DrawRect(Cyan, StudioX, StudioY, StudioW, 2.0f);
		DrawRect(FLinearColor(0.18f, 0.32f, 0.38f, 0.95f), StudioX, StudioY + StudioH - 2.0f, StudioW, 2.0f);
		DrawMenuFitText(*this, *Font, TEXT("OPERATOR MANNEQUIN"), Cyan, StudioX + 10.0f, StudioY + 6.0f, StudioW * 0.54f, Scale * 0.98f);
		DrawMenuFitText(*this, *Font, TEXT("[Q / E or Drag] Rotate"), Muted, StudioX + StudioW * 0.56f, StudioY + 6.0f, StudioW * 0.42f, Scale * 0.95f);
		FrontendLayout.PreviewViewportBounds = FBox2D(
			FVector2D(StudioX, StudioY), FVector2D(StudioX + StudioW, StudioY + StudioH));

		UTexture2D* OperatorFallbackTex = FrontendIconRegistry
			? FrontendIconRegistry->ResolveOperatorSheetPortrait() : nullptr;
		if (!IsValid(OperatorFallbackTex))
		{
			OperatorFallbackTex = HeliosTextureCache.LoadOrGetFromPaths(
				FName(TEXT("HeliosGear_OperatorFront")),
				{ UProximaFrontendIconRegistry::ResolveOperatorSheetPortraitPath() },
				HeliosHeldTextures);
		}

		if (UTexture* Preview = GetFrontendPreviewTexture(PreviewAccount))
		{
			const float DrawH = StudioH - 30.0f;
			const float DrawW = FMath::Min(StudioW - 16.0f, DrawH * (512.0f / 768.0f));
			const float DrawX = StudioX + (StudioW - DrawW) * 0.5f;
			DrawTexture(Preview, DrawX, StudioY + 26.0f, DrawW, DrawH, 0.0f, 0.0f, 1.0f, 1.0f);
		}
		else if (IsValid(OperatorFallbackTex))
		{
			const float FrameX = StudioX + 8.0f;
			const float FrameY = StudioY + 26.0f;
			const float FrameW = StudioW - 16.0f;
			const float FrameH = StudioH - 48.0f;
			DrawRect(FLinearColor(0.012f, 0.022f, 0.032f, 0.92f), FrameX, FrameY, FrameW, FrameH);
			DrawRect(FLinearColor(0.129f, 0.259f, 0.322f, 0.72f), FrameX, FrameY + FrameH * 0.5f, FrameW, 1.0f);
			const float TexW = static_cast<float>(FMath::Max(1, OperatorFallbackTex->GetSizeX()));
			const float TexH = static_cast<float>(FMath::Max(1, OperatorFallbackTex->GetSizeY()));
			const float Aspect = TexW / TexH;
			const float DrawH = FMath::Max(32.0f, FrameH - 4.0f);
			const float DrawW = FMath::Min(FrameW - 8.0f, DrawH * Aspect);
			const float DrawX = FrameX + (FrameW - DrawW) * 0.5f;
			DrawTexture(OperatorFallbackTex, DrawX, FrameY + 2.0f, DrawW, DrawH,
				0.0f, 0.0f, 1.0f, 1.0f, FLinearColor::White, BLEND_Translucent);
			DrawMenuFitText(*this, *Font, TEXT("HELIOS ARC OPERATOR  |  MK-IV TACTICAL RIG"),
				Cyan, StudioX + 12.0f, StudioY + StudioH - 20.0f * Scale, StudioW - 24.0f, Scale * 0.84f);
		}
		else
		{
			// Stylized tactical silhouette reticle fallback inside glassmorphic frame.
			const float Cx = StudioX + StudioW * 0.5f;
			const float MidY = StudioY + StudioH * 0.52f;
			const float Rad = FMath::Min(StudioW, StudioH) * 0.22f;
			DrawRect(FLinearColor(0.024f, 0.046f, 0.064f, 0.90f), StudioX + 10.0f, StudioY + 28.0f, StudioW - 20.0f, StudioH - 52.0f);
			AHUD::DrawLine(Cx, MidY - Rad * 1.1f, Cx + Rad * 0.85f, MidY, Cyan, 1.5f);
			AHUD::DrawLine(Cx + Rad * 0.85f, MidY, Cx, MidY + Rad * 1.1f, Cyan, 1.5f);
			AHUD::DrawLine(Cx, MidY + Rad * 1.1f, Cx - Rad * 0.85f, MidY, Cyan, 1.5f);
			AHUD::DrawLine(Cx - Rad * 0.85f, MidY, Cx, MidY - Rad * 1.1f, Cyan, 1.5f);
			DrawMenuFitText(*this, *Font, TEXT("HELIOS ARC OPERATOR  |  MK-IV TACTICAL RIG"),
				Cyan, StudioX + 12.0f, StudioY + StudioH - 20.0f * Scale, StudioW - 24.0f, Scale * 0.84f);
		}

		if (Frontend.bFrontendDataAvailable)
		{
			FProximaFrontendLayout::DrawSelectedItem(*this, *Canvas, *Font, Scale, Frontend.FrontendProfile,
				FrontendIconRegistry, Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem);
			const TArray<FString> SlotIds = Frontend.FrontendProfile.EditableSlotIds();
			const bool bSlotSelected = SlotIds.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption);
			const bool bHasBinding = bSlotSelected && Frontend.FrontendProfile.Slots.ContainsByPredicate(
				[&SlotIds, this](const FProximaFrontendSlot& Slot) { return Slot.SlotId == SlotIds[Frontend.PrimaryMenuState.SelectedOption]; });
			const bool bCanEquip = bSlotSelected &&
				Frontend.FrontendProfile.ItemAvailability(Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem)
					== EProximaFrontendItemAvailability::Compatible;

			DrawSideButton(TEXT("[ EQUIP SELECTED ITEM ]"), EProximaFrontendHitAction::EquipSelected, 0.598f,
				false, !Frontend.bFrontendRequestPending && bCanEquip, bCanEquip);
			DrawSideButton(TEXT("[ UNEQUIP SLOT ]"), EProximaFrontendHitAction::SlotClear, 0.654f,
				false, !Frontend.bFrontendRequestPending && bHasBinding);
			if (Beta.Insurance.ClaimableCount > 0)
			{
				const FString ClaimLabel = FString::Printf(TEXT("[ CLAIM INSURED GEAR (%d) ]"), Beta.Insurance.ClaimableCount);
				DrawSideButton(*ClaimLabel, EProximaFrontendHitAction::InsuranceClaim, 0.710f,
					false, !Beta.bBusy, true);
			}
			else
			{
				DrawSideButton(TEXT("[ REFRESH PROFILE ]"), EProximaFrontendHitAction::Refresh, 0.710f,
					Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num(), !Frontend.bFrontendRequestPending);
			}
			DrawSideButton(TEXT("[ SAVE LOADOUT ]"), EProximaFrontendHitAction::Save, 0.766f,
				Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num() + 1,
				!Frontend.bFrontendRequestPending && Frontend.bFrontendProfileEdited, Frontend.bFrontendProfileEdited);

			FrontendLayout.DrawInventory(*this, *Canvas, *Font, Scale, Frontend.FrontendProfile,
				FrontendIconRegistry, Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem,
				Frontend.FrontendItemOffset, Frontend.bFrontendRequestPending);

			if (!Frontend.CatalogStatus.IsEmpty())
			{
				DrawMenuFitText(*this, *Font, Frontend.CatalogStatus, Muted, Width * 0.598f, Height * 0.832f, Width * 0.334f, Scale * 0.95f);
			}
			DrawMenuFitText(*this, *Font, TEXT("Up/Down: Slot  |  Left/Right: Stash  |  Enter/Click: Equip  |  Del: Unequip  |  Q/E: Rotate"),
				Muted, Left, Height * 0.824f, LeftW, Scale * 0.95f);
		}
		else
		{
			Y = Height * 0.310f;
			if (Frontend.bFrontendRequestPending)
			{
				DrawLine(TEXT("Loading authenticated operator profile & stash..."), Muted, 0.98f);
			}
			else
			{
				DrawButton(TEXT("Profile unavailable — Retry"), EProximaFrontendHitAction::Refresh, INDEX_NONE, true);
			}
		}
		break;
	}
	case EProximaPrimaryMenuPage::MissionProviders:
	{
		const bool bIsIvenDaro = ExpectedMissionProviderId == TEXT("proxima.shipboard-operations") ||
			Frontend.FrontendMissions.ProviderId == TEXT("proxima.shipboard-operations") ||
			bMissionProviderOverlayOpen;
		const EProximaShipboardNpcStatus LiveNpcStatus = FProximaRaidHUDStatus::QueryShipboardNpcStatus(
			GetWorld(), ExpectedMissionProviderId);

		const FString ProviderLookup = bIsIvenDaro ? TEXT("proxima.shipboard-operations") : Frontend.FrontendMissions.ProviderId;
		UTexture2D* HeaderNpcPortrait = FrontendIconRegistry
			? FrontendIconRegistry->ResolveNpcPortrait(bIsIvenDaro ? TEXT("iven_daro") : ProviderLookup) : nullptr;
		if (!IsValid(HeaderNpcPortrait))
		{
			FString GiverFallbackName;
			const TArray<FString> FallbackPaths = FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
				ProviderLookup, FString(), FString(), GiverFallbackName);
			HeaderNpcPortrait = HeliosTextureCache.LoadOrGetFromPaths(
				FName(*FString::Printf(TEXT("DispatchGiver_%s"), *ProviderLookup)), FallbackPaths, HeliosHeldTextures);
		}

		if (bMissionProviderOverlayOpen)
		{
			const bool bProbationActive = Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active;
			const float HeaderH = FMath::Clamp(Height * 0.088f, 60.0f, 84.0f);
			const FLinearColor HeaderAccent = bProbationActive ? Danger : Emerald;
			DrawRect(FLinearColor(0.030f, 0.056f, 0.078f, 0.96f), Left, Y, LeftW, HeaderH);
			DrawRect(HeaderAccent, Left, Y, 4.0f, HeaderH);
			DrawRect(FLinearColor(0.129f, 0.259f, 0.322f, 0.92f), Left, Y + HeaderH - 1.0f, LeftW, 1.0f);

			const float PortH = HeaderH - 10.0f;
			const float PortW = FMath::RoundToFloat(PortH * 0.80f);
			const float PortX = Left + 10.0f;
			const float PortY = Y + 5.0f;
			DrawRect(HeaderAccent, PortX - 1.0f, PortY - 1.0f, PortW + 2.0f, PortH + 2.0f);
			if (IsValid(HeaderNpcPortrait))
			{
				DrawMenuPortraitCover(*this, HeaderNpcPortrait, PortX, PortY, PortW, PortH);
			}
			else
			{
				DrawRect(FLinearColor(0.022f, 0.042f, 0.060f, 0.96f), PortX, PortY, PortW, PortH);
				DrawMenuFitText(*this, *Font, TEXT("ID"), HeaderAccent,
					PortX + 6.0f, PortY + PortH * 0.32f, PortW - 12.0f, Scale * 1.05f);
			}

			const float HTextX = PortX + PortW + 12.0f;
			const float HTextW = FMath::Max(60.0f, LeftW - PortW - 30.0f);
			DrawMenuFitText(*this, *Font, bIsIvenDaro
				? TEXT("IVEN DARO — MAINTENANCE DISPATCH COORDINATOR")
				: TEXT("SHIPBOARD MISSION DISPATCH"), Accent, HTextX, Y + 6.0f, HTextW, Scale * 1.04f);
			DrawMenuFitText(*this, *Font, TEXT("Deck 04 Repair Yard  |  Shipboard Operations Dispatch"),
				Muted, HTextX, Y + HeaderH * 0.38f, HTextW, Scale * 0.88f);
			DrawMenuFitText(*this, *Font, bProbationActive
				? TEXT("STATUS: ON STATION — DISPATCH SUSPENDED (PROBATION)")
				: TEXT("STATUS: ON STATION — AVAILABLE"),
				HeaderAccent, HTextX, Y + HeaderH * 0.68f, HTextW, Scale * 0.92f);
			Y += HeaderH + 8.0f;
		}
		else
		{
			DrawLine(TEXT("FACTIONS & QUESTS  (12 FACTIONS / 500+ QUESTS)"), Cyan, 1.15f);
			const float SubX = Left;
			const float SubY = Height * 0.242f;
			const float SubH = Height * 0.038f;
			const float SubW = (LeftW - 10.0f) / 3.0f;
			static const TCHAR* SubTabs[] = { TEXT("[1] DISPATCH"), TEXT("[2] QUESTS (500+)"), TEXT("[3] FACTIONS (12)") };
			for (int32 T = 0; T < 3; ++T)
			{
				const float Tx = SubX + T * (SubW + 5.0f);
				const bool bAct = (Beta.FactionsQuestsSubTab == T);
				DrawRect(bAct ? FLinearColor(0.24f, 0.15f, 0.05f, 0.96f) : FLinearColor(0.045f, 0.072f, 0.098f, 0.92f),
					Tx, SubY, SubW, SubH);
				DrawRect(bAct ? Accent : Cyan, Tx, SubY + SubH - 2.0f, SubW, 2.0f);
				DrawMenuFitText(*this, *Font, SubTabs[T], bAct ? Accent : Primary,
					Tx + 8.0f, SubY + (SubH - Font->GetMaxCharHeight() * Scale * 0.95f) * 0.44f, SubW - 14.0f, Scale * 0.95f);
				FrontendLayout.Add(FBox2D(FVector2D(Tx, SubY), FVector2D(Tx + SubW, SubY + SubH)),
					EProximaFrontendHitAction::FactionsSubTab, T);
			}
			Y = SubY + SubH + 10.0f;
			if (Beta.FactionsQuestsSubTab == 1 || Beta.FactionsQuestsSubTab == 2)
			{
				DrawFactionsQuestsSubPage(*Font, Scale);
				break;
			}

			// Dispatch Coordinator portrait header banner for Iven Daro.
			const float DispH = FMath::Clamp(Height * 0.070f, 48.0f, 68.0f);
			const FLinearColor DispAccent = Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active ? Danger : Emerald;
			DrawRect(FLinearColor(0.030f, 0.054f, 0.074f, 0.95f), Left, Y, LeftW, DispH);
			DrawRect(DispAccent, Left, Y, 3.0f, DispH);
			const float DPortH = DispH - 8.0f;
			const float DPortW = FMath::RoundToFloat(DPortH * 0.80f);
			const float DPortX = Left + 8.0f;
			const float DPortY = Y + 4.0f;
			DrawRect(DispAccent, DPortX - 1.0f, DPortY - 1.0f, DPortW + 2.0f, DPortH + 2.0f);
			if (IsValid(HeaderNpcPortrait))
			{
				DrawMenuPortraitCover(*this, HeaderNpcPortrait, DPortX, DPortY, DPortW, DPortH);
			}
			else
			{
				DrawRect(FLinearColor(0.022f, 0.042f, 0.060f, 0.96f), DPortX, DPortY, DPortW, DPortH);
				DrawMenuFitText(*this, *Font, TEXT("ID"), DispAccent, DPortX + 4.0f, DPortY + DPortH * 0.30f, DPortW - 8.0f, Scale * 0.92f);
			}
			const float DTextX = DPortX + DPortW + 10.0f;
			const float DTextW = FMath::Max(60.0f, LeftW - DPortW - 26.0f);
			DrawMenuFitText(*this, *Font, TEXT("IVEN DARO  //  SHIPBOARD DISPATCH COORDINATOR"),
				Accent, DTextX, Y + 6.0f, DTextW, Scale * 0.96f);
			DrawMenuFitText(*this, *Font, TEXT("Maintenance Bay Deck 04  |  Active Shipboard Work Orders"),
				Muted, DTextX, Y + DispH * 0.54f, DTextW, Scale * 0.86f);
			Y += DispH + 8.0f;
		}

		// Prominent Security Probation banner on the main pane when active.
		if (Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active)
		{
			const float BannerH = Height * 0.105f;
			DrawRect(FLinearColor(0.28f, 0.06f, 0.05f, 0.94f), Left, Y, LeftW, BannerH);
			DrawRect(Danger, Left, Y, 5.0f, BannerH);
			DrawMenuFitText(*this, *Font, TEXT("SECURITY PROBATION ACTIVE — CIVILIAN HARM RECORDED"), Danger,
				Left + 12.0f, Y + 6.0f, LeftW - 22.0f, Scale * 1.02f);
			DrawMenuFitText(*this, *Font, TEXT("Mission acceptance suspended by shipboard security."), Accent,
				Left + 12.0f, Y + BannerH * 0.38f, LeftW - 22.0f, Scale * 0.95f);
			DrawMenuFitText(*this, *Font, TEXT("Recovery: Extract cleanly from a subsequent raid to clear probation."), Primary,
				Left + 12.0f, Y + BannerH * 0.68f, LeftW - 22.0f, Scale * 0.95f);
			Y += BannerH + 10.0f;
		}

		const bool bRetryPending = Frontend.PendingMissionRetry.IsPending();
		const bool bCanRetry = Frontend.CanRetryMissionAcceptance() &&
			(!bMissionProviderOverlayOpen || IsMissionProviderOverlayValid());
		if (bRetryPending)
		{
			DrawLine(TEXT("Prior acceptance unresolved; it may already be complete."), Accent);
			DrawLine(Frontend.bFrontendRequestPending ? TEXT("Waiting for service confirmation.")
				: bCanRetry
				? (Frontend.PendingMissionRetry.bConfirmRetry
					? TEXT("Confirm retry: press Delete / West again.")
					: TEXT("Retry original request: press Delete / West twice."))
				: TEXT("Refresh the original account and provider to retry."), Muted);
		}

		const bool bMission = Frontend.bFrontendDataAvailable && Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset);
		const int32 ObjectiveCount = bMission ? Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].Objectives.Num() : 0;
		DrawSideButton(TEXT("Previous mission"), EProximaFrontendHitAction::MissionPrevious, 0.140f, false,
			!Frontend.bFrontendRequestPending && bMission && Frontend.FrontendItemOffset > 0);
		DrawSideButton(TEXT("Next mission"), EProximaFrontendHitAction::MissionNext, 0.200f, false,
			!Frontend.bFrontendRequestPending && bMission && Frontend.FrontendItemOffset + 1 < Frontend.FrontendMissions.Missions.Num());
		DrawSideButton(TEXT("Previous objective"), EProximaFrontendHitAction::ObjectivePrevious, 0.260f, false,
			!Frontend.bFrontendRequestPending && bMission && Frontend.FrontendObjectiveOffset > 0);
		DrawSideButton(TEXT("Next objective"), EProximaFrontendHitAction::ObjectiveNext, 0.320f, false,
			!Frontend.bFrontendRequestPending && bMission && Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize < ObjectiveCount);
		DrawSideButton(Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active
			? TEXT("ACCEPT BLOCKED (PROBATION)")
			: TEXT("[ ACCEPT SELECTED MISSION ]"),
			EProximaFrontendHitAction::MissionAccept, 0.390f, false,
			Frontend.CanAcceptSelectedMission(), Frontend.CanAcceptSelectedMission());
		DrawSideButton(TEXT("[ REFRESH DISPATCH ]"), EProximaFrontendHitAction::Refresh, 0.452f, false, !Frontend.bFrontendRequestPending);
		if (bRetryPending)
		{
			DrawSideButton(Frontend.PendingMissionRetry.bConfirmRetry ? TEXT("Confirm retry") : TEXT("Retry acceptance"),
				EProximaFrontendHitAction::MissionRetry, 0.514f, Frontend.PendingMissionRetry.bConfirmRetry, bCanRetry);
		}

		// Right-hand Security Probation & Iven Daro Live Status card (with Quest Giver Portrait).
		const float SecX = Width * 0.598f;
		const float SecY = Height * 0.588f;
		const float SecW = Width * 0.334f;
		const float SecH = Height * 0.258f;
		DrawRect(FLinearColor(0.032f, 0.052f, 0.070f, 0.94f), SecX, SecY, SecW, SecH);

		FString DispatchGiverName = bIsIvenDaro ? TEXT("Iven Daro") : TEXT("Shipboard Dispatch");
		UTexture2D* DispatchPortraitTex = HeaderNpcPortrait;
		if (!IsValid(DispatchPortraitTex))
		{
			const TArray<FString> DispatchPortraitPaths = FProximaHeliosMapRegistry::ResolveQuestGiverPortraitPaths(
				ProviderLookup, FString(), FString(), DispatchGiverName);
			const FName DispatchPortKey(*FString::Printf(TEXT("DispatchGiver_%s"), *ProviderLookup));
			DispatchPortraitTex = HeliosTextureCache.LoadOrGetFromPaths(
				DispatchPortKey, DispatchPortraitPaths, HeliosHeldTextures);
		}

		const float PortW = FMath::Clamp(SecW * 0.24f, 68.0f, 112.0f);
		const float PortH = FMath::Clamp(SecH * 0.50f, 72.0f, 128.0f);
		const float PortX = SecX + SecW - PortW - 10.0f;
		const float PortY = SecY + 10.0f;
		const float StatusTextMaxW = FMath::Max(60.0f, SecW - PortW - 32.0f);
		const FLinearColor PortAccent = Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active ? Danger : Emerald;
		DrawRect(PortAccent, PortX - 1.0f, PortY - 1.0f, PortW + 2.0f, PortH + 2.0f);
		if (IsValid(DispatchPortraitTex))
		{
			const float TexW = static_cast<float>(FMath::Max(1, DispatchPortraitTex->GetSizeX()));
			const float TexH = static_cast<float>(FMath::Max(1, DispatchPortraitTex->GetSizeY()));
			const float TexAspect = TexW / TexH;
			const float BoxAspect = PortW / PortH;
			float U = 0.0f, V = 0.0f, UW = 1.0f, VH = 1.0f;
			if (BoxAspect > TexAspect)
			{
				VH = TexAspect / BoxAspect;
				V = (1.0f - VH) * 0.25f;
			}
			else if (BoxAspect < TexAspect)
			{
				UW = BoxAspect / TexAspect;
				U = (1.0f - UW) * 0.5f;
			}
			DrawTexture(DispatchPortraitTex, PortX, PortY, PortW, PortH, U, V, UW, VH, FLinearColor::White, BLEND_Translucent);
		}
		else
		{
			DrawRect(FLinearColor(0.025f, 0.045f, 0.064f, 0.96f), PortX, PortY, PortW, PortH);
			DrawMenuFitText(*this, *Font, DispatchGiverName.Left(12).ToUpper(), PortAccent,
				PortX + 6.0f, PortY + PortH * 0.42f, PortW - 12.0f, Scale * 0.80f);
		}

		switch (Frontend.SecurityStatus.Probation)
		{
		case EProximaFrontendProbation::Active:
			DrawRect(Danger, SecX, SecY, 4.0f, SecH);
			DrawMenuFitText(*this, *Font, TEXT("SECURITY PROBATION: ACTIVE"), Danger, SecX + 12.0f, SecY + 10.0f, StatusTextMaxW, Scale * 1.02f);
			DrawMenuFitText(*this, *Font, TEXT("Effect: Mission acceptance suspended"), Accent, SecX + 12.0f, SecY + SecH * 0.22f, StatusTextMaxW, Scale * 0.92f);
			if (!Frontend.SecurityStatus.ConsequenceId.IsEmpty())
			{
				DrawMenuFitText(*this, *Font, FString::Printf(TEXT("Incident Ref: %s"), *Frontend.SecurityStatus.ConsequenceId.Left(26)),
					Muted, SecX + 12.0f, SecY + SecH * 0.38f, StatusTextMaxW, Scale * 0.90f);
			}
			DrawMenuFitText(*this, *Font, TEXT("Recover: Extract cleanly in a later raid."), Primary, SecX + 12.0f, SecY + SecH * 0.54f, StatusTextMaxW, Scale * 0.90f);
			break;
		case EProximaFrontendProbation::Cleared:
			DrawRect(Emerald, SecX, SecY, 4.0f, SecH);
			DrawMenuFitText(*this, *Font, TEXT("SECURITY STANDING: CLEAR"), Emerald, SecX + 12.0f, SecY + 10.0f, StatusTextMaxW, Scale * 1.02f);
			DrawMenuFitText(*this, *Font, TEXT("No active probation on record."), Muted, SecX + 12.0f, SecY + SecH * 0.26f, StatusTextMaxW, Scale * 0.92f);
			DrawMenuFitText(*this, *Font, TEXT("Harming civilians triggers probation."), Muted, SecX + 12.0f, SecY + SecH * 0.44f, StatusTextMaxW, Scale * 0.90f);
			break;
		default:
			DrawRect(Cyan, SecX, SecY, 4.0f, SecH);
			DrawMenuFitText(*this, *Font, Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Loading
				? TEXT("SECURITY STANDING: CHECKING...")
				: TEXT("SECURITY STANDING: REFRESH (F5)"), Muted, SecX + 12.0f, SecY + 10.0f, StatusTextMaxW, Scale * 0.96f);
			break;
		}

		// Live Shipboard NPC status line (never shows "unknown" if Iven Daro is detected in the world!).
		const FString NpcStatusLine = LiveNpcStatus != EProximaShipboardNpcStatus::Unknown
			? FProximaRaidHUDStatus::ShipboardNpcStatusText(LiveNpcStatus)
			: bMissionProviderOverlayOpen
			? FString(TEXT("Shipboard Dispatch: Iven Daro ON STATION"))
			: FString(TEXT("Shipboard Dispatch: Iven Daro (Maintenance Bay)"));
		const FLinearColor NpcColor = LiveNpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Emerald;
		DrawMenuFitText(*this, *Font, NpcStatusLine, NpcColor, SecX + 12.0f, SecY + SecH - 54.0f * Scale, SecW - 24.0f, Scale * 0.95f);
		DrawMenuFitText(*this, *Font, bMissionProviderOverlayOpen
			? TEXT("[Esc / E] Close  |  [F5] Refresh status")
			: TEXT("[F5 / North] Refresh provider & security"),
			Muted, SecX + 12.0f, SecY + SecH - 26.0f * Scale, SecW - 24.0f, Scale * 0.95f);

		if (Frontend.bFrontendDataAvailable)
		{
			if (Frontend.bMissionViewStale)
			{
				DrawLine(TEXT("Provider status may be stale; press F5 to reconcile."), Accent);
			}
			DrawLine(FString::Printf(TEXT("Coordinator: %s  (%s)"),
				bIsIvenDaro ? TEXT("Iven Daro") : *Frontend.FrontendMissions.ProviderId.Left(48),
				*Frontend.FrontendMissions.ProviderId.Left(48)), Muted);
			if (Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
			{
				const FProximaFrontendMission& Mission = Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset];
				DrawLine(FString::Printf(TEXT("[%d/%d] %s"), Frontend.FrontendItemOffset + 1,
					Frontend.FrontendMissions.Missions.Num(), *Mission.Title.Left(100)), Primary);
				DrawLine(FString::Printf(TEXT("Status: %s"), *Mission.Status.Left(50)), Cyan);
				if (Mission.Availability != EProximaMissionAvailability::Available)
				{
					DrawLine(FString::Printf(TEXT("%s: %s"),
						Mission.Availability == EProximaMissionAvailability::Unknown
							? TEXT("Availability unknown") : TEXT("Blocked"),
						*FormatUnavailableReason(Mission.UnavailableReason).Left(140)), Danger);
				}
				for (int32 Index = Frontend.FrontendObjectiveOffset;
					Index < FMath::Min(Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize, Mission.Objectives.Num()); ++Index)
				{
					DrawLine(FString::Printf(TEXT("  - %s"), *Mission.Objectives[Index].Left(120)), Primary);
				}
				if (Mission.Objectives.Num() > 0)
				{
					DrawLine(FString::Printf(TEXT("Objectives %d-%d of %d"), Frontend.FrontendObjectiveOffset + 1,
						FMath::Min(Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize, Mission.Objectives.Num()),
						Mission.Objectives.Num()), Muted);
				}
			}
			else
			{
				DrawLine(TEXT("No missions returned by this provider."), Muted);
			}
		}
		else
		{
			DrawLine(Frontend.bFrontendRequestPending
				? TEXT("Loading Iven Daro's shipboard mission dispatches...")
				: TEXT("Mission provider unavailable. Enter retries."), Muted);
		}
		break;
	}
	case EProximaPrimaryMenuPage::Social:
	{
		UProximaSocialSubsystem* Social = SynchronizeSocialSession();
		DrawLine(TEXT("CREW, GUILDS & VOICE COMMS"), Cyan, 1.18f);
		DrawLine(SocialView.TabText(), Accent, 1.00f);
		DrawSideButton(TEXT("Previous list"), EProximaFrontendHitAction::SocialPreviousTab, 0.125f, false, !SocialView.bPending);
		DrawSideButton(TEXT("Next list"), EProximaFrontendHitAction::SocialNextTab, 0.185f, false, !SocialView.bPending);
		DrawSideButton(TEXT("Previous entry"), EProximaFrontendHitAction::SocialPreviousEntry, 0.245f, false,
			!SocialView.bPending && SocialView.Selected > 0);
		DrawSideButton(TEXT("Next entry"), EProximaFrontendHitAction::SocialNextEntry, 0.305f, false,
			!SocialView.bPending && SocialView.Selected + 1 < SocialView.Entries.Num());
		EProximaSocialMutation Operation;
		FString SelectedId;
		const bool bCanAccept = Social && Social->IsAuthenticated() && !Social->IsBusy() &&
			!Social->HasPendingMutation() && !Social->IsJournalBlocked() &&
			SocialView.SelectedAcceptOperation(Operation, SelectedId);
		DrawSideButton(TEXT("Accept (confirm twice)"), EProximaFrontendHitAction::SocialAccept, 0.375f, false, bCanAccept);
		DrawSideButton(TEXT("Refresh crew & voice"), EProximaFrontendHitAction::Refresh, 0.435f, false, !SocialView.bPending);
		DrawSideButton(TEXT("[ + ADD SHIPBOARD FRIEND ]"), EProximaFrontendHitAction::SocialAddFriend, 0.495f, false, !Beta.bBusy);
		DrawSideButton(TEXT("[ + CREATE SHIPBOARD GUILD ]"), EProximaFrontendHitAction::SocialCreateGuild, 0.555f, false, !Beta.bBusy);
		DrawSideButton(TEXT("Retry pending operation"), EProximaFrontendHitAction::SocialRetry, 0.615f, false,
			Social && Social->IsAuthenticated() && Social->HasPendingMutation() && !Social->IsBusy() && !SocialView.bPending);
		DrawVoiceCommsSidePanel(*Font, Scale);
		if (Beta.SocialOverview.bLoaded)
		{
			DrawLine(FString::Printf(TEXT("Shipboard Friends (%d): %s"),
				Beta.SocialOverview.Friends.Num(),
				Beta.SocialOverview.Friends.IsEmpty() ? TEXT("None yet — add a crew ally") : *FString::Join(Beta.SocialOverview.Friends, TEXT(", "))),
				Primary, 0.96f);
			DrawLine(FString::Printf(TEXT("Shipboard Guilds (%d): %s"),
				Beta.SocialOverview.Guilds.Num(),
				Beta.SocialOverview.Guilds.IsEmpty() ? TEXT("None yet — charter a guild") : *FString::Join(Beta.SocialOverview.Guilds, TEXT(", "))),
				Cyan, 0.96f);
		}
		if (!Social || !Social->IsAuthenticated())
		{
			if (!Beta.SocialOverview.bLoaded)
			{
				DrawLine(TEXT("Authenticated social session unavailable."), Muted);
			}
		}
		else if (Social->IsJournalBlocked())
		{
			DrawLine(TEXT("Social recovery journal unavailable; operator recovery required."), Accent);
		}
		else if (Social->HasPendingMutation())
		{
			DrawLine(TEXT("A social operation is unresolved; retry the same operation."), Accent);
		}
		if (SocialView.bLoaded)
		{
			if (SocialView.Entries.IsEmpty())
			{
				DrawLine(TEXT("No entries returned."), Muted);
			}
			else
			{
				const float Preferred = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
				const float LargeScale = Scale * 0.82f * Preferred;
				const float LargeLineHeight = Font->GetMaxCharHeight() * LargeScale + 10.0f * Scale;
				if (Preferred > 1.0f && SocialView.Entries.IsValidIndex(SocialView.Selected) &&
					LargeLineHeight > 0.0f && Y + LargeLineHeight <= Height * 0.71f)
				{
					FString Remaining = FString::Printf(TEXT("> %s"), *SocialView.Entries[SocialView.Selected].Label.Left(128))
						.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
					const float MaxWidth = Width * 0.41f;
					while (!Remaining.IsEmpty() && Y + LargeLineHeight <= Height * 0.71f)
					{
						int32 Length = Remaining.Len();
						float TextWidth = 0.0f, TextHeight = 0.0f;
						GetTextSize(Remaining, TextWidth, TextHeight, Font, LargeScale);
						const bool bLastLine = Y + 2.0f * LargeLineHeight > Height * 0.71f;
						if (!bLastLine)
						{
							while (Length > 1 && TextWidth > MaxWidth)
							{
								--Length;
								GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, LargeScale);
							}
							if (Length < Remaining.Len())
							{
								const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
								if (Space > 0) { Length = Space; }
							}
						}
						GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font);
						const float FitScale = TextWidth > 0.0f ? FMath::Min(LargeScale, MaxWidth / TextWidth) : LargeScale;
						DrawText(Remaining.Left(Length), Primary, Width * 0.12f, Y, Font, FitScale);
						Y += LargeLineHeight;
						Remaining = Remaining.Mid(Length).TrimStart();
					}
				}
				else
				{
					const int32 First = (SocialView.Selected / FProximaSocialView::PageSize) * FProximaSocialView::PageSize;
					for (int32 Index = First; Index < FMath::Min(First + FProximaSocialView::PageSize, SocialView.Entries.Num()); ++Index)
					{
						DrawLine(FString::Printf(TEXT("%s %s"), Index == SocialView.Selected ? TEXT(">") : TEXT(" "),
							*SocialView.Entries[Index].Label.Left(128)), Index == SocialView.Selected ? Primary : Muted);
					}
				}
				DrawLine(FString::Printf(TEXT("%d / %d"), SocialView.Selected + 1, SocialView.Entries.Num()), Muted);
			}
		}
		if (!SocialView.Feedback.IsEmpty()) { DrawLine(SocialView.Feedback, Muted); }
		DrawLine(TEXT("Left / Right lists; Up / Down entries; Enter accepts twice."), Muted);
		DrawLine(TEXT("F5 refreshes; Delete / West retries pending; Esc / East returns."), Muted);
		break;
	}
	case EProximaPrimaryMenuPage::RaidSelection:
	{
		DrawHeliosRaidSelectionScreen(*Font, Scale);
		return;
	}
	case EProximaPrimaryMenuPage::Loading:
	{
		FString SectorTitle = TEXT("SHIPBOARD SECTOR TRANSIT");
		FString BriefingLine = TEXT("Travel requested from the local host; waiting for map transition.");
		FString ControlsHint = TEXT("WASD Move  |  Shift Sprint  |  C Crouch  |  Z Prone  |  E Interact  |  LMB Fire  |  R Reload  |  Tab Loot");
		if (UGameInstance* GI = GetGameInstance())
		{
			if (const UProximaLoadingScreenSubsystem* Loading = GI->GetSubsystem<UProximaLoadingScreenSubsystem>())
			{
				Loading->GetActiveFallbackBanner(SectorTitle, BriefingLine, ControlsHint);
			}
		}
		DrawLine(TEXT("DEPLOYING TO SHIP SECTOR"), Accent, 1.25f);
		DrawLine(SectorTitle, Primary, 1.05f);
		DrawLine(BriefingLine, Cyan, 0.98f);
		DrawLine(TEXT("Map loading does not confirm raid admission until the server reports active."), Muted, 0.95f);
		Y += 8.0f;
		DrawButton(Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"),
			EProximaFrontendHitAction::ExitWhileWaiting, INDEX_NONE, true);

		// Right-hand controls briefing during travel.
		const float Rx = Width * 0.598f;
		const float Rw = Width * 0.334f;
		DrawMenuFitText(*this, *Font, TEXT("OPERATOR CONTROLS"), Accent, Rx, Height * 0.145f, Rw, Scale * 1.25f);
		DrawMenuFitText(*this, *Font, TEXT("WASD: Move    Mouse: Look / Aim"), Primary, Rx, Height * 0.210f, Rw, Scale * 1.00f);
		DrawMenuFitText(*this, *Font, TEXT("Shift: Sprint    Alt: Walk    Space: Stand"), Primary, Rx, Height * 0.260f, Rw, Scale * 1.00f);
		DrawMenuFitText(*this, *Font, TEXT("C: Crouch    Z: Prone / Crawl"), Primary, Rx, Height * 0.310f, Rw, Scale * 1.00f);
		DrawMenuFitText(*this, *Font, TEXT("E: Interact / Open Door / Loot / Talk"), Cyan, Rx, Height * 0.370f, Rw, Scale * 1.00f);
		DrawMenuFitText(*this, *Font, TEXT("LMB: Fire    R: Reload    Tab: Loot Panel"), Cyan, Rx, Height * 0.420f, Rw, Scale * 1.00f);
		DrawMenuFitText(*this, *Font, TEXT("L: Handlamp    H: Seal Patch    Esc: Pause"), Primary, Rx, Height * 0.470f, Rw, Scale * 1.00f);
		break;
	}
	default:
		DrawLine(TEXT("Menu state unavailable."), Muted, 0.98f);
		break;
	}

	if (!Frontend.PrimaryMenuFeedback.IsEmpty())
	{
		FString Remaining = Frontend.PrimaryMenuFeedback.Left(360).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		const float FeedbackScale = Scale * 0.96f;
		for (int32 Line = 0; Line < 2 && !Remaining.IsEmpty(); ++Line)
		{
			int32 Length = Remaining.Len();
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			GetTextSize(Remaining, TextWidth, TextHeight, Font, FeedbackScale);
			while (Length > 1 && TextWidth > Width * 0.88f)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, FeedbackScale);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Accent, Width * 0.050f, Height * 0.878f + Line * (Font->GetMaxCharHeight() * FeedbackScale + 4.0f), Font, FeedbackScale);
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	}
	DrawMenuFitText(*this, *Font, Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading
		? TEXT("Enter / A or Esc / B: exit game (confirm twice)    F1 / Start: settings & controls")
		: bMissionProviderOverlayOpen
		? TEXT("Up / Down: mission    Left / Right: objectives    Enter / A: accept    F5 / Y: refresh    Esc / B / E: close")
		: TEXT("Up/Down: Select   Enter / A: Confirm   Esc / B: Back   [ / ] or LB/RB: Hub Tabs   Tab / LT/RT: Sub-Tabs   F1 / Start: Settings"),
		Muted, Width * 0.050f, Height * 0.952f, Width * 0.900f, Scale * 0.95f);
}

