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
}

void AProximaRaidHUD::DrawPrimaryMenu()
{
	if (!Canvas || !GEngine)
	{
		return;
	}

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
	const float Scale = FMath::Clamp(Height / 900.0f, 0.65f, 1.25f);
	const float Left = Width * 0.09f;
	const float Top = Height * 0.12f;
	const float LineHeight = Font->GetMaxCharHeight() * Scale + 10.0f * Scale;
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Accent, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	FrontendLayout.Reset();
	FrontendLayout.CanvasSize = FVector2D(Width, Height);
	FProximaFrontendLayout::DrawShell(*this, *Canvas, *Font, Scale, bMissionProviderOverlayOpen);
	DrawFrontendTopNavBar(*Font, Scale);

	float Y = Top + LineHeight * 2.85f;
	auto DrawLine = [this, Font, Scale, &Y, LineHeight](const FString& Text, const FLinearColor& Color)
	{
		FString Remaining = Text.Left(512).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		const float MaxWidth = Canvas->SizeX * 0.415f;
		while (!Remaining.IsEmpty() && Y < Canvas->SizeY * 0.84f)
		{
			int32 Length = Remaining.Len();
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			GetTextSize(Remaining, TextWidth, TextHeight, Font, Scale * 0.80f);
			while (Length > 1 && TextWidth > MaxWidth)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, Scale * 0.80f);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Color, Canvas->SizeX * 0.115f, Y, Font, Scale * 0.80f);
			Y += LineHeight;
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	};
	auto DrawButton = [this, &DrawLine, &Y, Width, Height, LineHeight, &Primary, &Accent, &Cyan](
		const FString& Label, EProximaFrontendHitAction Action, int32 Index, bool bSelected)
	{
		const float StartY = Y;
		if (StartY >= Height * 0.84f)
		{
			return;
		}
		DrawRect(bSelected ? FLinearColor(0.20f, 0.13f, 0.05f, 0.96f) : FLinearColor(0.050f, 0.076f, 0.090f, 0.94f),
			Width * 0.100f, StartY - 2.0f, Width * 0.425f, LineHeight + 2.0f);
		DrawRect(bSelected ? Accent : FLinearColor(0.16f, 0.28f, 0.34f, 0.9f),
			Width * 0.100f, StartY - 2.0f, 3.0f, LineHeight + 2.0f);
		DrawLine(Label, bSelected ? Accent : Primary);
		Y += 4.0f;
		FrontendLayout.Add(FBox2D(FVector2D(Width * 0.100f, StartY - 2.0f),
			FVector2D(Width * 0.525f, Y - 2.0f)), Action, Index);
	};
	auto DrawSideButton = [this, Width, Height, Font, Scale, &Primary, &Accent, &Muted](
		const TCHAR* Label, EProximaFrontendHitAction Action, float Vertical, bool bSelected = false,
		bool bEnabled = true, bool bPrimaryCta = false)
	{
		const float X = Width * 0.610f;
		const float YPos = Height * Vertical;
		const float ButtonWidth = Width * 0.300f;
		const float ButtonHeight = FMath::Max(28.0f, Height * 0.050f);
		const FLinearColor Bg = !bEnabled ? FLinearColor(0.040f, 0.055f, 0.062f, 0.85f)
			: bSelected ? FLinearColor(0.24f, 0.15f, 0.06f, 1.0f)
			: bPrimaryCta ? FLinearColor(0.16f, 0.11f, 0.05f, 1.0f)
			: FLinearColor(0.055f, 0.088f, 0.102f, 1.0f);
		DrawRect(Bg, X, YPos, ButtonWidth, ButtonHeight);
		DrawRect(!bEnabled ? FLinearColor(0.14f, 0.19f, 0.22f, 0.7f) : (bSelected || bPrimaryCta ? Accent : FLinearColor(0.24f, 0.52f, 0.60f, 0.9f)),
			X, YPos, 3.0f, ButtonHeight);
		DrawText(Label, !bEnabled ? Muted : (bSelected || bPrimaryCta ? Accent : Primary),
			X + 10.0f, YPos + (ButtonHeight - Font->GetMaxCharHeight() * Scale * 0.68f) * 0.45f,
			Font, Scale * 0.68f);
		if (bEnabled)
		{
			FrontendLayout.Add(FBox2D(FVector2D(X, YPos), FVector2D(X + ButtonWidth, YPos + ButtonHeight)), Action);
		}
	};

	const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FrontendLayout.PageTag = static_cast<int32>(Frontend.PrimaryMenuState.Page);
	FrontendLayout.ModeTag = GameState ? static_cast<int32>(GameState->FrontendMode) : INDEX_NONE;
	if (!GameState || GameState->FrontendMode == EProximaFrontendMode::AdmissionPending)
	{
		DrawLine(TEXT("AWAITING SHIPBOARD ADMISSION"), Accent);
		DrawLine(GameState ? (GameState->FrontendStatusMessage.IsEmpty()
			? FString(TEXT("Raid admission and server startup have not completed.")) : GameState->FrontendStatusMessage)
			: FString(TEXT("Waiting for authoritative session state.")), Muted);
		DrawLine(TEXT("No progress or cancellation is available here."), Muted);
		DrawButton(Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"),
			EProximaFrontendHitAction::ExitWhileWaiting, INDEX_NONE, true);
		if (!Frontend.PrimaryMenuFeedback.IsEmpty())
		{
			DrawLine(Frontend.PrimaryMenuFeedback, Accent);
		}
		DrawLine(TEXT("Enter / South or Esc / East: exit game (confirm twice)."), Muted);
		return;
	}
	const APawn* LocalPawn = IsValid(PlayerOwner) && PlayerOwner->IsLocalController() ? PlayerOwner->GetPawn() : nullptr;
	const UProximaExtractionComponent* Extraction = IsValid(LocalPawn) && LocalPawn->IsLocallyControlled() &&
		LocalPawn->GetController() == PlayerOwner ? LocalPawn->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	const FProximaFrontendTerminalView Terminal = FProximaFrontendTerminalView::FromState(
		GameState, IsValid(Extraction) ? &Extraction->FinalizedResult : nullptr);
	if (Terminal.bVisible)
	{
		DrawLine(Terminal.Title, Terminal.bRejected ? Danger : Accent);
		DrawLine(Terminal.Status, Primary);
		if (!Terminal.bRejected)
		{
			DrawLine(Terminal.Outcome, Cyan);
			DrawLine(Terminal.ItemDetails, Muted);
			DrawLine(TEXT("Refresh your profile after returning for current inventory."), Muted);
			DrawLine(TEXT("Refresh security status after returning to verify probation recovery."), Muted);
		}
		const bool bWaitingForTravel = Frontend.bFrontendReturnTravelPending ||
			Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading;
		DrawButton(bWaitingForTravel
			? (Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"))
			: TEXT("RETURN TO SHIP HUB"),
			bWaitingForTravel ? EProximaFrontendHitAction::ExitWhileWaiting : EProximaFrontendHitAction::ReturnToTitle,
			INDEX_NONE, true);
		if (!Frontend.PrimaryMenuFeedback.IsEmpty())
		{
			DrawLine(Frontend.PrimaryMenuFeedback.Left(180), Accent);
		}
		return;
	}
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Main &&
		Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Loading)
	{
		DrawRect(FLinearColor(0.06f, 0.10f, 0.12f, 0.95f), Width * 0.435f, Height * 0.115f, Width * 0.095f, Height * 0.042f);
		DrawText(bMissionProviderOverlayOpen ? TEXT("[ CLOSE ]") : TEXT("[ BACK ]"),
			Cyan, Width * 0.448f, Height * 0.123f, Font, Scale * 0.66f);
		FrontendLayout.Add(FBox2D(FVector2D(Width * 0.435f, Height * 0.115f),
			FVector2D(Width * 0.530f, Height * 0.157f)), EProximaFrontendHitAction::Back);
	}

	switch (Frontend.PrimaryMenuState.Page)
	{
	case EProximaPrimaryMenuPage::Main:
	{
		DrawLine(TEXT("SHIPBOARD OPERATIONS HUB"), Cyan);
		Y += 4.0f;
		const TCHAR* Options[] = {
			TEXT("DEPLOY  —  12 SHIP SECTORS"),
			TEXT("CHARACTER & STASH"),
			TEXT("TRADERS & MARKETPLACE"),
			TEXT("HIDEOUT & CRAFTING"),
			TEXT("FACTIONS & QUESTS  (12 / 500+)"),
			TEXT("CREW, GUILDS & VOICE"),
			TEXT("SETTINGS, ACCESSIBILITY & CONTROLS"),
			TEXT("QUIT")
		};
		const float PreferredScale = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
		const float LargeFontScale = Scale * 0.82f * PreferredScale;
		const float LargeLineHeight = Font->GetMaxCharHeight() * LargeFontScale + 10.0f * Scale;
		const int32 Capacity = LargeLineHeight > 0.0f ? FMath::FloorToInt((Height * 0.84f - Y) / LargeLineHeight) : 0;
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
				const float FitScale = TextWidth > 0.0f ? FMath::Min(LargeFontScale, Width * 0.39f / TextWidth) : LargeFontScale;
				DrawRect(bSelected ? FLinearColor(0.22f, 0.14f, 0.06f, 0.94f) : FLinearColor(0.055f, 0.085f, 0.098f, 0.92f),
					Width * 0.100f, Y - 2.0f, Width * 0.425f, LargeLineHeight);
				DrawText(Label, bSelected ? Accent : Primary, Width * 0.115f, Y, Font, FitScale);
				FrontendLayout.Add(FBox2D(FVector2D(Width * 0.100f, Y - 2.0f),
					FVector2D(Width * 0.525f, Y + LargeLineHeight - 2.0f)), EProximaFrontendHitAction::MainOption, Index);
				Y += LargeLineHeight;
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

		// Right-hand Shipboard Operations Briefing card (fills the right panel cleanly).
		const float Rx = Width * 0.610f;
		const float Rw = Width * 0.300f;
		DrawFrontendWalletStrip(*Font, Scale, Rx, Height * 0.120f, Rw);

		float Ry = Height * 0.175f;
		DrawText(TEXT("VESSEL BRIEFING"), Accent, Rx, Ry, Font, Scale * 0.72f);
		Ry += LineHeight * 1.05f;
		DrawRect(FLinearColor(0.032f, 0.052f, 0.064f, 0.95f), Rx, Ry, Rw, Height * 0.130f);
		DrawRect(Cyan, Rx, Ry, 3.0f, Height * 0.130f);
		DrawText(TEXT("GENERATION SHIP PROXIMA"), Primary, Rx + 10.0f, Ry + 8.0f, Font, Scale * 0.62f);
		DrawText(TEXT("12 Sectors (Beginning / Mid / End)  |  20 Bosses  |  8 Hideout Stations"),
			Muted, Rx + 10.0f, Ry + Height * 0.042f, Font, Scale * 0.46f);
		const EProximaShipboardNpcStatus NpcStatus = FProximaRaidHUDStatus::QueryShipboardNpcStatus(GetWorld());
		const FString DispatchLine = NpcStatus != EProximaShipboardNpcStatus::Unknown
			? FProximaRaidHUDStatus::ShipboardNpcStatusText(NpcStatus)
			: FString(TEXT("Dispatch: Iven Daro — Maintenance Bay Deck 04"));
		DrawText(DispatchLine, NpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Emerald,
			Rx + 10.0f, Ry + Height * 0.080f, Font, Scale * 0.48f);

		Ry += Height * 0.148f;
		if (!Beta.WorldEvents.IsEmpty())
		{
			const FProximaBetaWorldEvent& Ev = Beta.WorldEvents[0];
			DrawRect(FLinearColor(0.24f, 0.13f, 0.04f, 0.95f), Rx, Ry, Rw, Height * 0.072f);
			DrawRect(Accent, Rx, Ry, 4.0f, Height * 0.072f);
			DrawText(FString::Printf(TEXT("ACTIVE EVENT: %s"), *Ev.Title.Left(32)).ToUpper(),
				Accent, Rx + 10.0f, Ry + 6.0f, Font, Scale * 0.50f);
			DrawText(FString::Printf(TEXT("%s  |  %ds remaining"), *Ev.SectorId.Left(24), Ev.RemainingSeconds),
				Primary, Rx + 10.0f, Ry + Height * 0.036f, Font, Scale * 0.44f);
			Ry += Height * 0.084f;
		}

		DrawText(TEXT("OPERATIONAL SECTORS"), Cyan, Rx, Ry, Font, Scale * 0.62f);
		Ry += LineHeight * 0.90f;
		const TArray<FProximaRaidMapOption> NativeMaps = UProximaRaidMapCatalog::GetRaidMapOptions();
		const int32 PreviewCount = FMath::Min(3, NativeMaps.Num());
		for (int32 Idx = 0; Idx < PreviewCount; ++Idx)
		{
			const FProximaRaidMapOption& MapOption = NativeMaps[Idx];
			DrawRect(FLinearColor(0.034f, 0.054f, 0.066f, 0.94f), Rx, Ry, Rw, Height * 0.082f);
			DrawRect(MapOption.bAvailable ? Emerald : Accent, Rx, Ry, 3.0f, Height * 0.082f);
			DrawText(MapOption.DisplayName.ToString().ToUpper(), Primary, Rx + 10.0f, Ry + 6.0f, Font, Scale * 0.56f);
			DrawText(MapOption.bAvailable ? TEXT("READY") : TEXT("UNPACKED"),
				MapOption.bAvailable ? Emerald : Muted, Rx + Rw - 72.0f, Ry + 6.0f, Font, Scale * 0.48f);
			DrawText(FString(GetSectorDescription(MapOption.MapId)).Left(64), Muted,
				Rx + 10.0f, Ry + Height * 0.040f, Font, Scale * 0.44f);
			Ry += Height * 0.092f;
		}
		DrawText(TEXT("[LB/RB or Top Bar] Switch Hub Tabs  |  [Enter] Open Selected"), Muted,
			Rx, Height * 0.805f, Font, Scale * 0.46f);
		break;
	}
	case EProximaPrimaryMenuPage::TradersMarketplace:
	{
		DrawLine(TEXT("TRADERS & PLAYER MARKETPLACE"), Cyan);
		DrawTradersMarketplacePage(*Font, Scale);
		break;
	}
	case EProximaPrimaryMenuPage::HideoutCrafting:
	{
		DrawLine(TEXT("SHIPBOARD HIDEOUT & CRAFTING BENCH"), Cyan);
		DrawHideoutCraftingPage(*Font, Scale);
		break;
	}
	case EProximaPrimaryMenuPage::CharacterLoadout:
	{
		const FString PreviewAccount = Frontend.bFrontendDataAvailable ? Frontend.FrontendProfile.AccountId : FString();
		EnsureFrontendCharacterPreview(PreviewAccount);

		DrawLine(TEXT("CHARACTER & STASH"), Cyan);
		DrawFrontendWalletStrip(*Font, Scale, Width * 0.100f, Height * 0.232f, Width * 0.425f);
		if (Frontend.bFrontendProfileEdited)
		{
			DrawRect(FLinearColor(0.28f, 0.15f, 0.04f, 0.95f), Width * 0.420f, Height * 0.200f, Width * 0.105f, Height * 0.030f);
			DrawText(TEXT("UNSAVED EDITS"), Accent, Width * 0.427f, Height * 0.205f, Font, Scale * 0.48f);
		}

		// Right-hand 3D Operator Mannequin Studio Viewport (portrait ratio 512x768).
		const float StudioX = Width * 0.610f;
		const float StudioY = Height * 0.118f;
		const float StudioW = Width * 0.300f;
		const float StudioH = Height * 0.322f;
		DrawRect(FLinearColor(0.014f, 0.022f, 0.030f, 1.0f), StudioX, StudioY, StudioW, StudioH);
		DrawRect(FLinearColor(0.18f, 0.32f, 0.38f, 0.95f), StudioX, StudioY, StudioW, 2.0f);
		DrawRect(FLinearColor(0.18f, 0.32f, 0.38f, 0.95f), StudioX, StudioY + StudioH - 2.0f, StudioW, 2.0f);
		DrawText(TEXT("OPERATOR MANNEQUIN"), Cyan, StudioX + 8.0f, StudioY + 5.0f, Font, Scale * 0.52f);
		DrawText(TEXT("[Q / E or Drag] Rotate"), Muted, StudioX + StudioW - 140.0f, StudioY + 5.0f, Font, Scale * 0.46f);
		FrontendLayout.PreviewViewportBounds = FBox2D(
			FVector2D(StudioX, StudioY), FVector2D(StudioX + StudioW, StudioY + StudioH));

		if (UTexture* Preview = GetFrontendPreviewTexture(PreviewAccount))
		{
			const float DrawH = StudioH - 28.0f;
			const float DrawW = FMath::Min(StudioW - 16.0f, DrawH * (512.0f / 768.0f));
			const float DrawX = StudioX + (StudioW - DrawW) * 0.5f;
			DrawTexture(Preview, DrawX, StudioY + 24.0f, DrawW, DrawH, 0.0f, 0.0f, 1.0f, 1.0f);
		}
		else
		{
			DrawText(TEXT("3D OPERATOR STUDIO"), Accent, StudioX + 18.0f, StudioY + StudioH * 0.40f, Font, Scale * 0.64f);
			DrawText(TEXT("Mannequin preview initializes with rendering viewport."), Muted,
				StudioX + 18.0f, StudioY + StudioH * 0.52f, Font, Scale * 0.48f);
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

			DrawSideButton(TEXT("[ EQUIP SELECTED ITEM ]"), EProximaFrontendHitAction::EquipSelected, 0.596f,
				false, !Frontend.bFrontendRequestPending && bCanEquip, bCanEquip);
			DrawSideButton(TEXT("[ UNEQUIP SLOT ]"), EProximaFrontendHitAction::SlotClear, 0.650f,
				false, !Frontend.bFrontendRequestPending && bHasBinding);
			if (Beta.Insurance.ClaimableCount > 0)
			{
				const FString ClaimLabel = FString::Printf(TEXT("[ CLAIM INSURED GEAR (%d) ]"), Beta.Insurance.ClaimableCount);
				DrawSideButton(*ClaimLabel, EProximaFrontendHitAction::InsuranceClaim, 0.704f,
					false, !Beta.bBusy, true);
			}
			else
			{
				DrawSideButton(TEXT("[ REFRESH PROFILE ]"), EProximaFrontendHitAction::Refresh, 0.704f,
					Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num(), !Frontend.bFrontendRequestPending);
			}
			DrawSideButton(TEXT("[ SAVE LOADOUT ]"), EProximaFrontendHitAction::Save, 0.758f,
				Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num() + 1,
				!Frontend.bFrontendRequestPending && Frontend.bFrontendProfileEdited, Frontend.bFrontendProfileEdited);

			FrontendLayout.DrawInventory(*this, *Canvas, *Font, Scale, Frontend.FrontendProfile,
				FrontendIconRegistry, Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem,
				Frontend.FrontendItemOffset, Frontend.bFrontendRequestPending);

			if (!Frontend.CatalogStatus.IsEmpty())
			{
				DrawText(Frontend.CatalogStatus, Muted, Width * 0.610f, Height * 0.832f, Font, Scale * 0.46f);
			}
			DrawText(TEXT("Up/Down: Slot  |  Left/Right: Stash  |  Enter/Click: Equip  |  Del: Unequip  |  Q/E: Rotate"),
				Muted, Width * 0.100f, Height * 0.815f, Font, Scale * 0.47f);
		}
		else
		{
			if (Frontend.bFrontendRequestPending)
			{
				DrawLine(TEXT("Loading authenticated operator profile & stash..."), Muted);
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

		if (bMissionProviderOverlayOpen)
		{
			DrawLine(bIsIvenDaro
				? TEXT("IVEN DARO — MAINTENANCE DISPATCH COORDINATOR")
				: TEXT("SHIPBOARD MISSION DISPATCH"), Accent);
			const bool bProbationActive = Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active;
			const FLinearColor PillBg = bProbationActive
				? FLinearColor(0.32f, 0.08f, 0.06f, 0.96f)
				: FLinearColor(0.06f, 0.22f, 0.16f, 0.96f);
			DrawRect(PillBg, Width * 0.100f, Y - 2.0f, Width * 0.425f, LineHeight * 0.95f);
			DrawRect(bProbationActive ? Danger : Emerald, Width * 0.100f, Y - 2.0f, 4.0f, LineHeight * 0.95f);
			DrawText(bProbationActive
				? TEXT("STATUS: ON STATION — DISPATCH SUSPENDED (PROBATION)")
				: TEXT("STATUS: ON STATION — AVAILABLE"),
				bProbationActive ? Danger : Emerald, Width * 0.112f, Y + 2.0f, Font, Scale * 0.64f);
			Y += LineHeight * 1.10f;
		}
		else
		{
			DrawLine(TEXT("FACTIONS & QUESTS  (12 FACTIONS / 500+ QUESTS)"), Cyan);
			const float SubX = Width * 0.100f;
			const float SubY = Height * 0.232f;
			const float SubH = Height * 0.036f;
			const float SubW = (Width * 0.425f - 10.0f) / 3.0f;
			static const TCHAR* SubTabs[] = { TEXT("[1] DISPATCH"), TEXT("[2] QUESTS (500+)"), TEXT("[3] FACTIONS (12)") };
			for (int32 T = 0; T < 3; ++T)
			{
				const float Tx = SubX + T * (SubW + 5.0f);
				const bool bAct = (Beta.FactionsQuestsSubTab == T);
				DrawRect(bAct ? FLinearColor(0.22f, 0.14f, 0.05f, 0.98f) : FLinearColor(0.045f, 0.072f, 0.088f, 0.95f),
					Tx, SubY, SubW, SubH);
				DrawRect(bAct ? Accent : Cyan, Tx, SubY + SubH - 2.0f, SubW, 2.0f);
				DrawText(SubTabs[T], bAct ? Accent : Primary, Tx + 6.0f, SubY + 6.0f, Font, Scale * 0.48f);
				FrontendLayout.Add(FBox2D(FVector2D(Tx, SubY), FVector2D(Tx + SubW, SubY + SubH)),
					EProximaFrontendHitAction::FactionsSubTab, T);
			}
			Y = SubY + SubH + 10.0f;
			if (Beta.FactionsQuestsSubTab == 1 || Beta.FactionsQuestsSubTab == 2)
			{
				DrawFactionsQuestsSubPage(*Font, Scale);
				break;
			}
		}

		// Prominent Security Probation banner on the main pane when active.
		if (Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active)
		{
			const float BannerH = Height * 0.095f;
			DrawRect(FLinearColor(0.28f, 0.06f, 0.05f, 0.96f), Width * 0.100f, Y, Width * 0.425f, BannerH);
			DrawRect(Danger, Width * 0.100f, Y, 5.0f, BannerH);
			DrawText(TEXT("SECURITY PROBATION ACTIVE — CIVILIAN HARM RECORDED"), Danger,
				Width * 0.112f, Y + 5.0f, Font, Scale * 0.60f);
			DrawText(TEXT("Mission acceptance suspended by shipboard security."), Accent,
				Width * 0.112f, Y + BannerH * 0.36f, Font, Scale * 0.52f);
			DrawText(TEXT("Recovery: Extract cleanly from a subsequent raid to clear probation."), Primary,
				Width * 0.112f, Y + BannerH * 0.67f, Font, Scale * 0.50f);
			Y += BannerH + 8.0f;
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

		// Right-hand Security Probation & Iven Daro Live Status card.
		const float SecX = Width * 0.610f;
		const float SecY = Height * 0.590f;
		const float SecW = Width * 0.300f;
		const float SecH = Height * 0.240f;
		DrawRect(FLinearColor(0.030f, 0.048f, 0.058f, 0.96f), SecX, SecY, SecW, SecH);
		switch (Frontend.SecurityStatus.Probation)
		{
		case EProximaFrontendProbation::Active:
			DrawRect(Danger, SecX, SecY, 4.0f, SecH);
			DrawText(TEXT("SECURITY PROBATION: ACTIVE"), Danger, SecX + 10.0f, SecY + 8.0f, Font, Scale * 0.56f);
			DrawText(TEXT("Effect: Mission acceptance suspended"), Accent, SecX + 10.0f, SecY + 32.0f, Font, Scale * 0.48f);
			if (!Frontend.SecurityStatus.ConsequenceId.IsEmpty())
			{
				DrawText(FString::Printf(TEXT("Incident Ref: %s"), *Frontend.SecurityStatus.ConsequenceId.Left(26)),
					Muted, SecX + 10.0f, SecY + 54.0f, Font, Scale * 0.44f);
			}
			DrawText(TEXT("Recover: Extract cleanly in a later raid."), Primary, SecX + 10.0f, SecY + 78.0f, Font, Scale * 0.47f);
			break;
		case EProximaFrontendProbation::Cleared:
			DrawRect(Emerald, SecX, SecY, 4.0f, SecH);
			DrawText(TEXT("SECURITY STANDING: CLEAR"), Emerald, SecX + 10.0f, SecY + 8.0f, Font, Scale * 0.56f);
			DrawText(TEXT("No active probation on record."), Muted, SecX + 10.0f, SecY + 34.0f, Font, Scale * 0.48f);
			DrawText(TEXT("Harming shipboard civilians triggers probation."), Muted, SecX + 10.0f, SecY + 58.0f, Font, Scale * 0.46f);
			break;
		default:
			DrawRect(Cyan, SecX, SecY, 4.0f, SecH);
			DrawText(Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Loading
				? TEXT("SECURITY STANDING: CHECKING...")
				: TEXT("SECURITY STANDING: REFRESH (F5)"), Muted, SecX + 10.0f, SecY + 8.0f, Font, Scale * 0.52f);
			break;
		}

		// Live Shipboard NPC status line (never shows "unknown" if Iven Daro is detected in the world!).
		const FString NpcStatusLine = LiveNpcStatus != EProximaShipboardNpcStatus::Unknown
			? FProximaRaidHUDStatus::ShipboardNpcStatusText(LiveNpcStatus)
			: bMissionProviderOverlayOpen
			? FString(TEXT("Shipboard Dispatch: Iven Daro ON STATION"))
			: FString(TEXT("Shipboard Dispatch: Iven Daro (Maintenance Bay)"));
		const FLinearColor NpcColor = LiveNpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Emerald;
		DrawText(NpcStatusLine, NpcColor, SecX + 10.0f, SecY + SecH - 46.0f, Font, Scale * 0.46f);
		DrawText(bMissionProviderOverlayOpen
			? TEXT("[Esc / E] Close  |  [F5] Refresh status")
			: TEXT("[F5 / North] Refresh provider & security"),
			Muted, SecX + 10.0f, SecY + SecH - 24.0f, Font, Scale * 0.45f);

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
		DrawLine(TEXT("CREW, GUILDS & VOICE COMMS"), Cyan);
		DrawLine(SocialView.TabText(), Accent);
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
		if (!Social || !Social->IsAuthenticated())
		{
			DrawLine(TEXT("Authenticated social session unavailable."), Muted);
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
		DrawLine(TEXT("DEPLOY  —  12 SHIP SECTORS (BEGINNING / MID / END)"), Cyan);
		const bool bLocalModeRequested = FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));
		const bool bUnresolvedTravel = HasUnresolvedLocalRaidTravel();

		// Tier-grouped selector pills (ALL / BEGINNING 1-4 / MID GAME 5-8 / END GAME 9-12)
		const float TierX = Width * 0.100f;
		const float TierY = Height * 0.232f;
		const float TierH = Height * 0.034f;
		const float TierW = (Width * 0.425f - 12.0f) / 4.0f;
		static const TCHAR* TierNames[] = { TEXT("ALL (12)"), TEXT("BEGIN (1-4)"), TEXT("MID (5-8)"), TEXT("END (9-12)") };
		for (int32 T = 0; T < 4; ++T)
		{
			const float Tx = TierX + T * (TierW + 4.0f);
			const bool bAct = (Beta.SectorTierFilter == T);
			DrawRect(bAct ? FLinearColor(0.22f, 0.14f, 0.05f, 0.98f) : FLinearColor(0.045f, 0.072f, 0.088f, 0.95f),
				Tx, TierY, TierW, TierH);
			DrawRect(bAct ? Accent : Cyan, Tx, TierY + TierH - 2.0f, TierW, 2.0f);
			DrawText(TierNames[T], bAct ? Accent : Primary, Tx + 6.0f, TierY + 5.0f, Font, Scale * 0.44f);
			FrontendLayout.Add(FBox2D(FVector2D(Tx, TierY), FVector2D(Tx + TierW, TierY + TierH)),
				EProximaFrontendHitAction::SectorTierFilter, T);
		}
		Y = TierY + TierH + 8.0f;

		const TArray<FProximaBetaSectorInfo> FilteredSectors = Beta.GetFilteredSectors();
		const TArray<FProximaFrontendRaidMapChoice>& Options = Frontend.FrontendRaidMaps.Maps;
		const bool bUsingBetaSectors = !FilteredSectors.IsEmpty();
		const int32 TotalSectorRows = bUsingBetaSectors ? FilteredSectors.Num() : Options.Num();

		FName SelectedMapId = NAME_None;
		if (bUsingBetaSectors && FilteredSectors.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
		{
			SelectedMapId = FilteredSectors[Frontend.PrimaryMenuState.SelectedOption].MapId;
		}
		else if (Options.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
		{
			SelectedMapId = Options[Frontend.PrimaryMenuState.SelectedOption].MapId;
		}

		FProximaRaidMapOption SelectedNative;
		const bool bSelectedKnown = Frontend.bFrontendRaidMapsAvailable && !SelectedMapId.IsNone() &&
			UProximaRaidMapCatalog::TryGetRaidMapOption(SelectedMapId, SelectedNative);
		const bool bCanLaunch = bLocalModeRequested && !bUnresolvedTravel && bSelectedKnown && SelectedNative.bAvailable;

		if (bUnresolvedTravel)
		{
			DrawLine(TEXT("A previous local raid request remains unresolved; another launch is unavailable."), Accent);
		}

		if (!Frontend.bFrontendRaidMapsAvailable && !bUsingBetaSectors)
		{
			DrawLine(Frontend.bFrontendRequestPending ? TEXT("Loading authenticated ship sectors...")
				: TEXT("Authenticated ship sectors unavailable. Enter / F5 retries."), Muted);
		}
		else if (TotalSectorRows == 0)
		{
			DrawLine(TEXT("No shipboard raid sectors available for this tier filter."), Muted);
		}
		else
		{
			const float CardX = Width * 0.100f;
			const float CardW = Width * 0.425f;
			const float CardH = Height * 0.118f;
			const int32 MaxVisible = 4;
			Beta.SectorScrollOffset = FMath::Clamp(Beta.SectorScrollOffset, 0, FMath::Max(0, TotalSectorRows - MaxVisible));
			const int32 EndRow = FMath::Min(Beta.SectorScrollOffset + MaxVisible, TotalSectorRows);

			for (int32 Index = Beta.SectorScrollOffset; Index < EndRow && Y + CardH <= Height * 0.835f; ++Index)
			{
				const FName MapId = bUsingBetaSectors ? FilteredSectors[Index].MapId : Options[Index].MapId;
				const FString DisplayName = bUsingBetaSectors ? FilteredSectors[Index].DisplayName : Options[Index].DisplayName;
				FProximaRaidMapOption NativeOption;
				const bool bKnown = UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, NativeOption);
				const bool bSelected = Frontend.PrimaryMenuState.SelectedOption == Index;
				const bool bReady = bLocalModeRequested && bKnown && NativeOption.bAvailable && !bUnresolvedTravel;

				DrawRect(bSelected ? FLinearColor(0.20f, 0.13f, 0.05f, 0.98f) : FLinearColor(0.045f, 0.072f, 0.086f, 0.95f),
					CardX, Y, CardW, CardH);
				DrawRect(bSelected ? Accent : (bReady ? Cyan : Muted), CardX, Y, 4.0f, CardH);

				const FString SectorName = (bKnown ? NativeOption.DisplayName.ToString() : DisplayName).ToUpper();
				const int32 SecNum = bUsingBetaSectors ? FilteredSectors[Index].SectorNumber : (Index + 1);
				const FString TierTag = bUsingBetaSectors ? FilteredSectors[Index].Tier.ToUpper() : TEXT("BEGINNING");
				DrawText(FString::Printf(TEXT("%s S%02d [%s] %s"), bSelected ? TEXT(">") : TEXT(" "), SecNum, *TierTag.Left(5), *SectorName.Left(26)),
					bSelected ? Accent : Primary, CardX + 10.0f, Y + 6.0f, Font, Scale * 0.62f);

				const TCHAR* ReadyBadge = !bLocalModeRequested ? TEXT("QUEUE/LOCAL")
					: (bKnown && NativeOption.bAvailable ? TEXT("SECTOR READY") : TEXT("SERVER MAP"));
				const FLinearColor BadgeColor = bReady ? Emerald : (!bLocalModeRequested ? Cyan : Accent);
				DrawText(ReadyBadge, BadgeColor, CardX + CardW - 118.0f, Y + 8.0f, Font, Scale * 0.46f);

				const float AreaKm2 = bUsingBetaSectors ? FilteredSectors[Index].AreaKm2 : 0.28f;
				const FString VertLabel = bUsingBetaSectors ? FilteredSectors[Index].VerticalityLabel
					: FString(TEXT("3 Decks / Ramps / Gantries / Vents"));
				const int32 BossCount = bUsingBetaSectors ? FilteredSectors[Index].BossCount : 1;
				const int32 ActiveQuests = bUsingBetaSectors ? FilteredSectors[Index].ActiveQuestCount : 0;

				DrawText(FString::Printf(TEXT("%.2f km2  |  %s"), AreaKm2, *VertLabel.Left(42)),
					Cyan, CardX + 10.0f, Y + CardH * 0.36f, Font, Scale * 0.45f);
				DrawText(FString::Printf(TEXT("Bosses: %d  |  Active Quests: %d  |  %s"),
					BossCount, ActiveQuests,
					bUsingBetaSectors && !FilteredSectors[Index].Description.IsEmpty()
						? *FilteredSectors[Index].Description.Left(36)
						: GetSectorDescription(MapId)),
					Muted, CardX + 10.0f, Y + CardH * 0.66f, Font, Scale * 0.43f);

				FrontendLayout.Add(FBox2D(FVector2D(CardX, Y), FVector2D(CardX + CardW, Y + CardH)),
					EProximaFrontendHitAction::RaidOption, Index);
				Y += CardH + Height * 0.010f;
			}
			DrawText(FString::Printf(TEXT("SHOWING %d-%d OF %d SECTORS  (Up/Down: Scroll  |  Left/Right: Tier)"),
				Beta.SectorScrollOffset + 1, EndRow, TotalSectorRows),
				Muted, CardX, Height * 0.812f, Font, Scale * 0.44f);
		}

		// Right-hand Deployment Readiness, Wallet, Insurance & Matchmaking Panel.
		const float StageX = Width * 0.610f;
		const float StageW = Width * 0.300f;
		DrawFrontendWalletStrip(*Font, Scale, StageX, Height * 0.120f, StageW);

		float StageY = Height * 0.174f;
		DrawText(TEXT("DEPLOYMENT STAGING & COVERAGE"), Accent, StageX, StageY, Font, Scale * 0.62f);
		StageY += Height * 0.036f;

		if (Frontend.bFrontendDataAvailable)
		{
			const bool bHasWeapon = Frontend.FrontendProfile.Slots.ContainsByPredicate(
				[](const FProximaFrontendSlot& Slot) { return Slot.SlotId == TEXT("weapon_primary"); });
			DrawRect(bHasWeapon ? FLinearColor(0.05f, 0.18f, 0.14f, 0.95f) : FLinearColor(0.24f, 0.13f, 0.05f, 0.95f),
				StageX, StageY, StageW, Height * 0.042f);
			DrawRect(bHasWeapon ? Emerald : Accent, StageX, StageY, 4.0f, Height * 0.042f);
			DrawText(bHasWeapon ? TEXT("OPERATOR ARMED & READY") : TEXT("UNARMED — EQUIP WEAPON IN STASH"),
				bHasWeapon ? Emerald : Accent, StageX + 10.0f, StageY + 7.0f, Font, Scale * 0.50f);
			StageY += Height * 0.050f;

			const TArray<FString> SlotIds = Frontend.FrontendProfile.EditableSlotIds();
			const int32 ShownSlots = FMath::Min(3, SlotIds.Num());
			const float RowH = Height * 0.054f;
			for (int32 SlotIdx = 0; SlotIdx < ShownSlots; ++SlotIdx)
			{
				const FString& SlotId = SlotIds[SlotIdx];
				const FProximaFrontendSupportedSlot* Supported = Frontend.FrontendProfile.SupportedSlots.FindByPredicate(
					[&SlotId](const FProximaFrontendSupportedSlot& C) { return C.SlotId == SlotId; });
				const FProximaFrontendSlot* Binding = Frontend.FrontendProfile.Slots.FindByPredicate(
					[&SlotId](const FProximaFrontendSlot& C) { return C.SlotId == SlotId; });
				const FProximaFrontendItem* Item = Binding ? Frontend.FrontendProfile.Stash.FindByPredicate(
					[Binding](const FProximaFrontendItem& C) { return C.InstanceId == Binding->InstanceId; }) : nullptr;
				if (!Item && Binding)
				{
					Item = Frontend.FrontendProfile.LoadoutItems.FindByPredicate(
						[Binding](const FProximaFrontendItem& C) { return C.InstanceId == Binding->InstanceId; });
				}
				DrawRect(FLinearColor(0.032f, 0.052f, 0.064f, 0.94f), StageX, StageY, StageW, RowH);
				const float IconSz = RowH - 8.0f;
				if (Item)
				{
					UTexture2D* Icon = FrontendIconRegistry
						? FrontendIconRegistry->Resolve(Frontend.FrontendProfile, Item->DefinitionId) : nullptr;
					if (!Icon && FrontendIconRegistry)
					{
						Icon = FrontendIconRegistry->ResolveForRaidDefinition(FName(*Item->DefinitionId));
					}
					const FString* Category = Frontend.FrontendProfile.ItemCategories.Find(Item->DefinitionId);
					UProximaFrontendIconRegistry::DrawItemIconOrBadge(*this, *Font, Icon, Item->DefinitionId,
						Category ? *Category : FString(), StageX + 6.0f, StageY + 4.0f, IconSz);
				}
				else
				{
					DrawRect(FLinearColor(0.022f, 0.034f, 0.042f, 0.9f), StageX + 6.0f, StageY + 4.0f, IconSz, IconSz);
				}
				const float TextX = StageX + IconSz + 14.0f;
				DrawText((Supported ? Supported->DisplayName : SlotId).ToUpper(), Cyan, TextX, StageY + 4.0f, Font, Scale * 0.44f);
				const FString NameText = Item ? Frontend.FrontendProfile.ItemDisplayName(Item->DefinitionId) : TEXT("Empty");
				DrawText(NameText.Left(30), Item ? Primary : Muted, TextX, StageY + RowH * 0.46f, Font, Scale * 0.48f);
				StageY += RowH + 5.0f;
			}
		}

		// Insurance Coverage card + toggle ([I] INSURE LOADOUT)
		const float InsY = Height * 0.458f;
		DrawRect(FLinearColor(0.026f, 0.044f, 0.056f, 0.96f), StageX, InsY, StageW, Height * 0.088f);
		DrawRect(Beta.Insurance.bLoadoutInsured ? Emerald : Accent, StageX, InsY, 4.0f, Height * 0.088f);
		const FString InsHeader = Beta.Insurance.bLoadoutInsured
			? FString::Printf(TEXT("INSURANCE: ACTIVE (%d POLICIES)"), Beta.Insurance.ActivePolicyCount)
			: FString::Printf(TEXT("INSURANCE: UNINSURED  (Est. %lld Scrip)"), static_cast<long long>(Beta.Insurance.EstimatedPremiumCredits));
		DrawText(InsHeader, Beta.Insurance.bLoadoutInsured ? Emerald : Accent, StageX + 10.0f, InsY + 6.0f, Font, Scale * 0.46f);
		DrawText(Beta.Insurance.bLoaded
			? FString::Printf(TEXT("Recoverable: %d  |  Press [I] to insure loadout"), Beta.Insurance.ClaimableCount)
			: TEXT("Syncing /v1/insurance/policies..."), Muted, StageX + 10.0f, InsY + Height * 0.042f, Font, Scale * 0.43f);

		DrawSideButton(Beta.Insurance.bLoadoutInsured ? TEXT("[I] LOADOUT INSURED (REFRESH)") : TEXT("[I] INSURE LOADOUT"),
			EProximaFrontendHitAction::InsuranceToggle, 0.556f, Beta.Insurance.bLoadoutInsured, !Beta.bBusy, !Beta.Insurance.bLoadoutInsured);

		// Matchmaking Queue status + button ([M] QUEUE / DEPLOY)
		const FString MmLabel = Beta.Matchmaking.bInQueue
			? FString::Printf(TEXT("[M] IN QUEUE: %s (%d) — CANCEL"), *Beta.Matchmaking.Status.Left(10), Beta.Matchmaking.PlayersQueued)
			: TEXT("[M] MATCHMAKING QUEUE / DEPLOY");
		DrawSideButton(*MmLabel, EProximaFrontendHitAction::MatchmakingToggle, 0.620f, Beta.Matchmaking.bInQueue, !Beta.bBusy, Beta.Matchmaking.bInQueue);

		DrawSideButton(TEXT("[ DEPLOY LOCAL SECTOR ]"), EProximaFrontendHitAction::RaidLaunch, 0.684f, false, bCanLaunch, true);
		DrawSideButton(TEXT("[ REFRESH SECTORS (F5) ]"), EProximaFrontendHitAction::Refresh, 0.748f, false, !Frontend.bFrontendRequestPending);
		DrawText(TEXT("[Enter] Local Deploy  |  [M] Matchmaking  |  [I] Insure"), Muted,
			StageX, Height * 0.812f, Font, Scale * 0.44f);
		break;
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
		DrawLine(TEXT("DEPLOYING TO SHIP SECTOR"), Accent);
		DrawLine(SectorTitle, Primary);
		DrawLine(BriefingLine, Cyan);
		DrawLine(TEXT("Map loading does not confirm raid admission until the server reports active."), Muted);
		DrawButton(Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"),
			EProximaFrontendHitAction::ExitWhileWaiting, INDEX_NONE, true);

		// Right-hand controls briefing during travel.
		const float Rx = Width * 0.610f;
		DrawText(TEXT("OPERATOR CONTROLS"), Accent, Rx, Height * 0.16f, Font, Scale * 0.68f);
		DrawText(TEXT("WASD: Move    Mouse: Look / Aim"), Primary, Rx, Height * 0.22f, Font, Scale * 0.54f);
		DrawText(TEXT("Shift: Sprint    Alt: Walk    Space: Stand"), Primary, Rx, Height * 0.26f, Font, Scale * 0.54f);
		DrawText(TEXT("C: Crouch    Z: Prone / Crawl"), Primary, Rx, Height * 0.30f, Font, Scale * 0.54f);
		DrawText(TEXT("E: Interact / Open Door / Loot / Talk"), Cyan, Rx, Height * 0.35f, Font, Scale * 0.54f);
		DrawText(TEXT("LMB: Fire    R: Reload    Tab: Loot Panel"), Cyan, Rx, Height * 0.39f, Font, Scale * 0.54f);
		DrawText(TEXT("L: Handlamp    H: Seal Patch    Esc: Pause"), Primary, Rx, Height * 0.43f, Font, Scale * 0.54f);
		break;
	}
	default:
		DrawLine(TEXT("Menu state unavailable."), Muted);
		break;
	}

	if (!Frontend.PrimaryMenuFeedback.IsEmpty())
	{
		FString Remaining = Frontend.PrimaryMenuFeedback.Left(360).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		for (int32 Line = 0; Line < 2 && !Remaining.IsEmpty(); ++Line)
		{
			int32 Length = Remaining.Len();
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			GetTextSize(Remaining, TextWidth, TextHeight, Font, Scale * 0.60f);
			while (Length > 1 && TextWidth > Width * 0.82f)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, Scale * 0.60f);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Accent, Left, Height * 0.870f + Line * LineHeight * 0.72f, Font, Scale * 0.60f);
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	}
	DrawText(Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading
		? TEXT("Enter / A or Esc / B: exit game (confirm twice)    F1 / Start: settings & controls")
		: bMissionProviderOverlayOpen
		? TEXT("Up / Down: mission    Left / Right: objectives    Enter / A: accept    F5 / Y: refresh    Esc / B / E: close")
		: TEXT("Up/Down: Select   Enter / A: Confirm   Esc / B: Back   [ / ] or LB/RB: Hub Tabs   Tab / LT/RT: Sub-Tabs   F1 / Start: Settings"),
		Muted, Left, Height * 0.952f, Font, Scale * 0.50f);
}

