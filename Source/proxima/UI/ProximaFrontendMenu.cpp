#include "UI/ProximaRaidHUD.h"

#include "Accessibility/ProximaAccessibleLayout.h"
#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaRaidMapCatalog.h"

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
	const FLinearColor Primary(0.92f, 0.95f, 0.94f, 1.0f);
	const FLinearColor Muted(0.66f, 0.73f, 0.74f, 1.0f);
	const FLinearColor Accent(0.95f, 0.63f, 0.24f, 1.0f);

	FrontendLayout.Reset();
	FrontendLayout.CanvasSize = FVector2D(Width, Height);
	FProximaFrontendLayout::DrawShell(*this, *Canvas, *Font, Scale);

	float Y = Top + LineHeight * 3.0f;
	auto DrawLine = [this, Font, Scale, &Y, LineHeight](const FString& Text, const FLinearColor& Color)
	{
		FString Remaining = Text.Left(512).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		const float MaxWidth = Canvas->SizeX * 0.41f;
		while (!Remaining.IsEmpty() && Y < Canvas->SizeY * 0.84f)
		{
			int32 Length = Remaining.Len();
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			GetTextSize(Remaining, TextWidth, TextHeight, Font, Scale * 0.82f);
			while (Length > 1 && TextWidth > MaxWidth)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, Scale * 0.82f);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Color, Canvas->SizeX * 0.12f, Y, Font, Scale * 0.82f);
			Y += LineHeight;
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	};
	auto DrawButton = [this, &DrawLine, &Y, Width, Height, LineHeight, &Primary, &Accent](
		const FString& Label, EProximaFrontendHitAction Action, int32 Index, bool bSelected)
	{
		const float StartY = Y;
		if (StartY >= Height * 0.84f)
		{
			return;
		}
		DrawRect(bSelected ? FLinearColor(0.22f, 0.14f, 0.06f, 0.9f) : FLinearColor(0.07f, 0.10f, 0.11f, 0.9f),
			Width * 0.105f, StartY - 2.0f, Width * 0.415f, LineHeight);
		DrawLine(Label, bSelected ? Accent : Primary);
		FrontendLayout.Add(FBox2D(FVector2D(Width * 0.105f, StartY - 2.0f),
			FVector2D(Width * 0.52f, Y - 2.0f)), Action, Index);
	};
	auto DrawSideButton = [this, Width, Height, Font, Scale, &Primary, &Accent, &Muted](
		const TCHAR* Label, EProximaFrontendHitAction Action, float Vertical, bool bSelected = false, bool bEnabled = true)
	{
		const float X = Width * 0.615f;
		const float YPos = Height * Vertical;
		const float ButtonWidth = Width * 0.29f;
		const float ButtonHeight = FMath::Max(28.0f, Height * 0.052f);
		DrawRect(bSelected ? FLinearColor(0.22f, 0.14f, 0.06f, 1.0f) : FLinearColor(0.08f, 0.12f, 0.13f, 1.0f), X, YPos, ButtonWidth, ButtonHeight);
		DrawText(Label, !bEnabled ? Muted : bSelected ? Accent : Primary, X + 7.0f, YPos + 5.0f, Font, Scale * 0.7f);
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
		DrawLine(TEXT("WAITING FOR SERVER"), Primary);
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
		DrawLine(Terminal.Title, Accent);
		DrawLine(Terminal.Status, Muted);
		if (!Terminal.bRejected)
		{
			DrawLine(Terminal.Outcome, Muted);
			DrawLine(Terminal.ItemDetails, Muted);
			DrawLine(TEXT("Refresh your profile after returning for current inventory."), Muted);
			DrawLine(TEXT("Refresh security status after returning to verify probation recovery."), Muted);
		}
		const bool bWaitingForTravel = Frontend.bFrontendReturnTravelPending ||
			Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading;
		DrawButton(bWaitingForTravel
			? (Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"))
			: TEXT("RETURN TO TITLE"),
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
		DrawText(TEXT("[ BACK ]"), Muted, Width * 0.44f, Height * 0.12f, Font, Scale * 0.70f);
		FrontendLayout.Add(FBox2D(FVector2D(Width * 0.43f, Height * 0.11f),
			FVector2D(Width * 0.53f, Height * 0.16f)), EProximaFrontendHitAction::Back);
	}

	switch (Frontend.PrimaryMenuState.Page)
	{
	case EProximaPrimaryMenuPage::Main:
	{
		DrawLine(TEXT("MAIN MENU"), Primary);
		const TCHAR* Options[] = {
			TEXT("Character and loadout"),
			TEXT("Mission providers"),
			TEXT("Select ship raid"),
			TEXT("Graphics settings"),
			TEXT("Exit"),
			TEXT("Friends and guilds")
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
				DrawRect(bSelected ? FLinearColor(0.22f, 0.14f, 0.06f, 0.9f) : FLinearColor(0.07f, 0.10f, 0.11f, 0.9f),
					Width * 0.105f, Y - 2.0f, Width * 0.415f, LargeLineHeight);
				DrawText(Label, bSelected ? Accent : Primary, Width * 0.12f, Y, Font, FitScale);
				FrontendLayout.Add(FBox2D(FVector2D(Width * 0.105f, Y - 2.0f),
					FVector2D(Width * 0.52f, Y + LargeLineHeight - 2.0f)), EProximaFrontendHitAction::MainOption, Index);
				Y += LargeLineHeight;
			}
			break;
		}
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Options); ++Index)
		{
			const bool bSelected = Frontend.PrimaryMenuState.SelectedOption == Index;
			DrawButton(FString::Printf(TEXT("%s %s"), bSelected ? TEXT(">") : TEXT(" "), Options[Index]),
				EProximaFrontendHitAction::MainOption, Index, bSelected);
		}
		break;
	}
	case EProximaPrimaryMenuPage::CharacterLoadout:
	{
		DrawLine(TEXT("CHARACTER / LOADOUT"), Primary);
		if (Frontend.bFrontendProfileEdited)
		{
			DrawText(TEXT("UNSAVED"), Accent, Width * 0.44f, Height * 0.245f, Font, Scale * 0.58f);
		}
		if (UTexture* Preview = GetFrontendPreviewTexture(Frontend.bFrontendDataAvailable ? Frontend.FrontendProfile.AccountId : FString()))
		{
			DrawTexture(Preview, Width * 0.66f, Height * 0.17f, Width * 0.20f, Height * 0.20f,
				0.0f, 0.0f, 1.0f, 1.0f);
		}
		else
		{
			DrawText(TEXT("CHARACTER PREVIEW UNAVAILABLE"), Muted, Width * 0.61f, Height * 0.25f, Font, Scale * 0.60f);
			DrawText(TEXT("Awaiting approved appearance."), Muted, Width * 0.61f, Height * 0.29f, Font, Scale * 0.60f);
		}
		if (!Frontend.CatalogStatus.IsEmpty())
		{
			DrawText(Frontend.CatalogStatus, Muted, Width * 0.61f, Height * 0.56f, Font, Scale * 0.50f);
		}
		if (Frontend.bFrontendDataAvailable)
		{
			FProximaFrontendLayout::DrawSelectedItem(*this, *Canvas, *Font, Scale, Frontend.FrontendProfile,
				Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem);
			const TArray<FString> SlotIds = Frontend.FrontendProfile.EditableSlotIds();
			const bool bSlotSelected = SlotIds.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption);
			const bool bHasBinding = bSlotSelected && Frontend.FrontendProfile.Slots.ContainsByPredicate(
				[&SlotIds, this](const FProximaFrontendSlot& Slot) { return Slot.SlotId == SlotIds[Frontend.PrimaryMenuState.SelectedOption]; });
			DrawSideButton(TEXT("Clear selected slot"), EProximaFrontendHitAction::SlotClear, 0.60f, false, !Frontend.bFrontendRequestPending && bHasBinding);
			DrawSideButton(TEXT("Refresh profile"), EProximaFrontendHitAction::Refresh, 0.67f, Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num(), !Frontend.bFrontendRequestPending);
			DrawSideButton(TEXT("Save loadout"), EProximaFrontendHitAction::Save, 0.74f, Frontend.PrimaryMenuState.SelectedOption == SlotIds.Num() + 1, !Frontend.bFrontendRequestPending && Frontend.bFrontendProfileEdited);
			FrontendLayout.DrawInventory(*this, *Canvas, *Font, Scale, Frontend.FrontendProfile,
				FrontendIconRegistry, Frontend.PrimaryMenuState.SelectedOption, Frontend.SelectedStashItem,
				Frontend.FrontendItemOffset, Frontend.bFrontendRequestPending);
			DrawText(TEXT("Catalog text does not imply an available item use."), Muted,
				Width * 0.615f, Height * 0.585f, Font, Scale * 0.47f);
			DrawText(TEXT("Up / Down: slot; Left / Right: inspect stash; Enter: assign."),
				Muted, Width * 0.105f, Height * 0.80f, Font, Scale * 0.49f);
			DrawText(TEXT("Delete / West: clear selected slot. Select Save to submit."),
				Muted, Width * 0.105f, Height * 0.825f, Font, Scale * 0.49f);
		}
		else
		{
			if (Frontend.bFrontendRequestPending)
			{
				DrawLine(TEXT("Loading profile..."), Muted);
			}
			else
			{
				DrawButton(TEXT("Profile unavailable - retry"), EProximaFrontendHitAction::Refresh, INDEX_NONE, true);
			}
		}
		break;
	}
	case EProximaPrimaryMenuPage::MissionProviders:
	{
		DrawLine(TEXT("MISSION PROVIDERS"), Primary);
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
		DrawSideButton(TEXT("Previous mission"), EProximaFrontendHitAction::MissionPrevious, 0.20f, false, !Frontend.bFrontendRequestPending && bMission && Frontend.FrontendItemOffset > 0);
		DrawSideButton(TEXT("Next mission"), EProximaFrontendHitAction::MissionNext, 0.27f, false, !Frontend.bFrontendRequestPending && bMission && Frontend.FrontendItemOffset + 1 < Frontend.FrontendMissions.Missions.Num());
		DrawSideButton(TEXT("Previous objective"), EProximaFrontendHitAction::ObjectivePrevious, 0.34f, false, !Frontend.bFrontendRequestPending && bMission && Frontend.FrontendObjectiveOffset > 0);
		DrawSideButton(TEXT("Next objective"), EProximaFrontendHitAction::ObjectiveNext, 0.41f, false, !Frontend.bFrontendRequestPending && bMission && Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize < ObjectiveCount);
		DrawSideButton(TEXT("Accept selected mission"), EProximaFrontendHitAction::MissionAccept, 0.48f, false,
			Frontend.CanAcceptSelectedMission());
		DrawSideButton(TEXT("Refresh provider"), EProximaFrontendHitAction::Refresh, 0.55f, false, !Frontend.bFrontendRequestPending);
		if (bRetryPending)
		{
			DrawSideButton(Frontend.PendingMissionRetry.bConfirmRetry ? TEXT("Confirm retry") : TEXT("Retry acceptance"),
				EProximaFrontendHitAction::MissionRetry, 0.62f, Frontend.PendingMissionRetry.bConfirmRetry, bCanRetry);
		}
		switch (Frontend.SecurityStatus.Probation)
		{
		case EProximaFrontendProbation::Active:
			DrawText(TEXT("PROBATION ACTIVE (last check)"), Accent, Width * 0.615f, Height * 0.70f, Font, Scale * 0.50f);
			DrawText(TEXT("Mission acceptance suspended."), Muted, Width * 0.615f, Height * 0.73f, Font, Scale * 0.50f);
			DrawText(TEXT("Recover: extract in a later-started raid."), Muted, Width * 0.615f, Height * 0.76f, Font, Scale * 0.50f);
			break;
		case EProximaFrontendProbation::Cleared:
			DrawText(TEXT("Probation not active (last check)"), Muted, Width * 0.615f, Height * 0.70f, Font, Scale * 0.50f);
			DrawText(TEXT("Acceptance is server-checked."), Muted, Width * 0.615f, Height * 0.73f, Font, Scale * 0.50f);
			break;
		default:
			DrawText(Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Loading
				? TEXT("Checking security status...") : TEXT("Security status unavailable; refresh."), Muted,
				Width * 0.615f, Height * 0.70f, Font, Scale * 0.50f);
			break;
		}
		DrawText(TEXT("F5 / North refreshes status."), Muted, Width * 0.615f, Height * 0.80f, Font, Scale * 0.48f);
		if (!bMissionProviderOverlayOpen)
		{
			DrawText(TEXT("Shipboard NPC status unknown."), Muted, Width * 0.615f, Height * 0.83f, Font, Scale * 0.48f);
		}
		if (Frontend.bFrontendDataAvailable)
		{
			if (Frontend.bMissionViewStale)
			{
				DrawLine(TEXT("Provider status may be stale; refresh to reconcile."), Accent);
			}
			DrawLine(FString::Printf(TEXT("Provider: %s"), *Frontend.FrontendMissions.ProviderId.Left(100)), Muted);
			if (Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
			{
				const FProximaFrontendMission& Mission = Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset];
				DrawLine(FString::Printf(TEXT("%d / %d  %s"), Frontend.FrontendItemOffset + 1,
					Frontend.FrontendMissions.Missions.Num(), *Mission.Title.Left(100)), Primary);
				DrawLine(FString::Printf(TEXT("Status: %s   Provider: %s"),
					*Mission.Status.Left(50), *Mission.ProviderId.Left(60)), Muted);
				if (Mission.Availability != EProximaMissionAvailability::Available)
				{
					DrawLine(FString::Printf(TEXT("%s: %s"),
						Mission.Availability == EProximaMissionAvailability::Unknown
							? TEXT("Availability unknown") : TEXT("Unavailable"),
						*Mission.UnavailableReason.Left(128)), Accent);
				}
				for (int32 Index = Frontend.FrontendObjectiveOffset;
					Index < FMath::Min(Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize, Mission.Objectives.Num()); ++Index)
				{
					DrawLine(FString::Printf(TEXT("- %s"), *Mission.Objectives[Index].Left(120)), Primary);
				}
				if (Mission.Objectives.Num() > 0)
				{
					DrawLine(FString::Printf(TEXT("Objectives: %d-%d of %d"), Frontend.FrontendObjectiveOffset + 1,
						FMath::Min(Frontend.FrontendObjectiveOffset + FProximaFrontendLayout::ObjectivePageSize, Mission.Objectives.Num()), Mission.Objectives.Num()), Muted);
				}
			}
			else
			{
				DrawLine(TEXT("No missions returned by this provider."), Muted);
			}
			DrawLine(TEXT("Up / Down mission; Left / Right objectives; Enter accepts; F5 / North refreshes."), Muted);
		}
		else
		{
			DrawLine(Frontend.bFrontendRequestPending ? TEXT("Loading provider views...") : TEXT("Mission provider unavailable. Enter retries."), Muted);
		}
		DrawLine(TEXT("Esc / East returns."), Muted);
		break;
	}
	case EProximaPrimaryMenuPage::Social:
	{
		UProximaSocialSubsystem* Social = SynchronizeSocialSession();
		DrawLine(TEXT("FRIENDS / GUILDS"), Primary);
		DrawLine(SocialView.TabText(), Accent);
		DrawSideButton(TEXT("Previous list"), EProximaFrontendHitAction::SocialPreviousTab, 0.24f, false, !SocialView.bPending);
		DrawSideButton(TEXT("Next list"), EProximaFrontendHitAction::SocialNextTab, 0.31f, false, !SocialView.bPending);
		DrawSideButton(TEXT("Previous entry"), EProximaFrontendHitAction::SocialPreviousEntry, 0.38f, false,
			!SocialView.bPending && SocialView.Selected > 0);
		DrawSideButton(TEXT("Next entry"), EProximaFrontendHitAction::SocialNextEntry, 0.45f, false,
			!SocialView.bPending && SocialView.Selected + 1 < SocialView.Entries.Num());
		EProximaSocialMutation Operation;
		FString SelectedId;
		const bool bCanAccept = Social && Social->IsAuthenticated() && !Social->IsBusy() &&
			!Social->HasPendingMutation() && !Social->IsJournalBlocked() &&
			SocialView.SelectedAcceptOperation(Operation, SelectedId);
		DrawSideButton(TEXT("Accept (confirm twice)"), EProximaFrontendHitAction::SocialAccept, 0.54f, false, bCanAccept);
		DrawSideButton(TEXT("Refresh list"), EProximaFrontendHitAction::Refresh, 0.61f, false, !SocialView.bPending);
		DrawSideButton(TEXT("Retry pending operation"), EProximaFrontendHitAction::SocialRetry, 0.68f, false,
			Social && Social->IsAuthenticated() && Social->HasPendingMutation() && !Social->IsBusy() && !SocialView.bPending);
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
		DrawLine(TEXT("SELECT SHIP RAID"), Primary);
		const bool bLocalModeRequested = FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));
		const bool bUnresolvedTravel = HasUnresolvedLocalRaidTravel();
		const TArray<FProximaFrontendRaidMapChoice>& Options = Frontend.FrontendRaidMaps.Maps;
		FProximaRaidMapOption SelectedNative;
		const bool bSelectedKnown = Frontend.bFrontendRaidMapsAvailable &&
			Options.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption) &&
			UProximaRaidMapCatalog::TryGetRaidMapOption(Options[Frontend.PrimaryMenuState.SelectedOption].MapId, SelectedNative);
		const bool bCanLaunch = bLocalModeRequested && !bUnresolvedTravel && bSelectedKnown && SelectedNative.bAvailable;
		DrawSideButton(TEXT("Request local deployment"), EProximaFrontendHitAction::RaidLaunch, 0.31f, false, bCanLaunch);
		DrawSideButton(TEXT("Refresh destinations"), EProximaFrontendHitAction::Refresh, 0.39f, false, !Frontend.bFrontendRequestPending);
		DrawLine(bLocalModeRequested
			? TEXT("Local mode requested. The host still validates every map.")
			: TEXT("Online admission unavailable. Local map travel requires -ProximaLocalRaid."),
			Muted);
		DrawLine(TEXT("Catalog entries do not prove admission or mission acceptance."), Muted);
		if (bUnresolvedTravel)
		{
			DrawLine(TEXT("A previous local raid request remains unresolved; another launch is unavailable."), Accent);
		}
		if (!Frontend.bFrontendRaidMapsAvailable)
		{
			DrawLine(Frontend.bFrontendRequestPending ? TEXT("Loading authenticated destinations...")
				: TEXT("Authenticated destinations unavailable. Enter / F5 retries."), Muted);
		}
		else if (Options.IsEmpty())
		{
			DrawLine(TEXT("The authenticated catalog has no ship raid destinations."), Muted);
		}
		else
		{
			const float Preferred = ProximaAccessibility::ReadMenuTextScale() / 100.0f;
			const float LargeScale = Scale * 0.82f * Preferred;
			const float LargeLineHeight = Font->GetMaxCharHeight() * LargeScale + 10.0f * Scale;
			const int32 Capacity = LargeLineHeight > 0.0f ? FMath::FloorToInt((Height * 0.70f - Y) / LargeLineHeight) : 0;
			const bool bLargeOptions = Preferred > 1.0f && Capacity > 0;
			int32 First = 0, End = Options.Num();
			if (bLargeOptions)
			{
				ProximaAccessibility::VisibleRange(Options.Num(), Frontend.PrimaryMenuState.SelectedOption, Capacity, First, End);
			}
			for (int32 Index = First; Index < End; ++Index)
			{
				const FProximaFrontendRaidMapChoice& Option = Options[Index];
				FProximaRaidMapOption NativeOption;
				const bool bKnown = UProximaRaidMapCatalog::TryGetRaidMapOption(Option.MapId, NativeOption);
				const bool bSelected = Frontend.PrimaryMenuState.SelectedOption == Index;
				const bool bSelectable = bLocalModeRequested && bKnown && NativeOption.bAvailable && !bUnresolvedTravel;
				const FString Availability = !bLocalModeRequested
					? TEXT(" (local mode only)")
					: bKnown && NativeOption.bAvailable ? TEXT(" (asset present)") : TEXT(" (asset unavailable)");
				const FString Label = FString::Printf(TEXT("%s %s%s"),
					bSelected ? TEXT(">") : TEXT(" "),
					bKnown ? *NativeOption.DisplayName.ToString() : *Option.DisplayName, *Availability);
				if (bLargeOptions)
				{
					float TextWidth = 0.0f, TextHeight = 0.0f;
					GetTextSize(Label, TextWidth, TextHeight, Font);
					const float FitScale = TextWidth > 0.0f ? FMath::Min(LargeScale, Width * 0.39f / TextWidth) : LargeScale;
					DrawRect(bSelected && bSelectable ? FLinearColor(0.22f, 0.14f, 0.06f, 0.9f) : FLinearColor(0.07f, 0.10f, 0.11f, 0.9f),
						Width * 0.105f, Y - 2.0f, Width * 0.415f, LargeLineHeight);
					DrawText(Label, bSelected && bSelectable ? Accent : Primary, Width * 0.12f, Y, Font, FitScale);
					FrontendLayout.Add(FBox2D(FVector2D(Width * 0.105f, Y - 2.0f),
						FVector2D(Width * 0.52f, Y + LargeLineHeight - 2.0f)), EProximaFrontendHitAction::RaidOption, Index);
					Y += LargeLineHeight;
				}
				else
				{
					DrawButton(Label, EProximaFrontendHitAction::RaidOption, Index, bSelected && bSelectable);
				}
			}
			if (Options.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
			{
				DrawLine(FString::Printf(TEXT("Catalog entry: %s"), *Options[Frontend.PrimaryMenuState.SelectedOption].DisplayName), Muted);
				if (bSelectedKnown && !SelectedNative.bAvailable && !SelectedNative.AvailabilityError.IsEmpty())
				{
					DrawLine(SelectedNative.AvailabilityError.ToString(), Muted);
				}
			}
		}
		const float StageX = Width * 0.615f;
		const float StageMaxWidth = Width * 0.29f;
		float StageY = Height * 0.205f;
		auto DrawStageLine = [this, Font, Scale, StageX, StageMaxWidth, Height, &StageY](
			const FString& Text, const FLinearColor& Color)
		{
			if (StageY >= Height * 0.78f) { return; }
			float TextWidth = 0.0f;
			float TextHeight = 0.0f;
			const float PreferredScale = Scale * 0.56f;
			GetTextSize(Text, TextWidth, TextHeight, Font, PreferredScale);
			const float FitScale = TextWidth > 0.0f
				? FMath::Min(PreferredScale, StageMaxWidth / TextWidth)
				: PreferredScale;
			DrawText(Text.Left(192), Color, StageX, StageY, Font, FitScale);
			StageY += Height * 0.036f;
		};
		DrawStageLine(TEXT("STAGING SNAPSHOT"), Accent);
		if (Frontend.bFrontendDataAvailable)
		{
			DrawStageLine(TEXT("Authenticated saved profile"), Primary);
			for (const FString& SummaryLine : Frontend.FrontendProfile.StagingSummaryLines())
			{
				DrawStageLine(SummaryLine, Muted);
			}
			if (!Frontend.CatalogStatus.IsEmpty())
			{
				DrawStageLine(Frontend.CatalogStatus, Muted);
			}
		}
		else
		{
			DrawStageLine(Frontend.bFrontendRequestPending
				? TEXT("Loading authenticated profile...")
				: TEXT("Saved profile unavailable; no loadout is shown."), Muted);
		}
		DrawStageLine(TEXT("Profile snapshot only; local travel does not bind this loadout."), Accent);
		DrawStageLine(TEXT("Online raid admission is unavailable."), Muted);
		DrawLine(TEXT("Enter requests local host travel; F5 refreshes; Esc / East returns."), Primary);
		break;
	}
	case EProximaPrimaryMenuPage::Loading:
		DrawLine(TEXT("WAITING FOR SHIP TRAVEL"), Primary);
		DrawLine(TEXT("Travel was requested from the local host; its outcome is unconfirmed."), Muted);
		DrawLine(TEXT("The destination is not considered loaded until the map transition completes."), Muted);
		DrawLine(TEXT("No travel progress or cancellation is available."), Muted);
		DrawButton(Frontend.bWaitingExitConfirmation ? TEXT("CONFIRM EXIT GAME") : TEXT("EXIT GAME"),
			EProximaFrontendHitAction::ExitWhileWaiting, INDEX_NONE, true);
		break;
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
			GetTextSize(Remaining, TextWidth, TextHeight, Font, Scale * 0.62f);
			while (Length > 1 && TextWidth > Width * 0.82f)
			{
				--Length;
				GetTextSize(Remaining.Left(Length), TextWidth, TextHeight, Font, Scale * 0.62f);
			}
			if (Length < Remaining.Len())
			{
				const int32 Space = Remaining.Left(Length).Find(TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (Space > 0) { Length = Space; }
			}
			DrawText(Remaining.Left(Length), Accent, Left, Height * 0.865f + Line * LineHeight * 0.75f, Font, Scale * 0.62f);
			Remaining = Remaining.Mid(Length).TrimStart();
		}
	}
	DrawText(Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading
		? TEXT("Enter / South or Esc / East: exit game (confirm twice)    F1: graphics settings")
		: TEXT("Up / Down or D-pad: select    Enter / South: confirm    Esc / East: back    F1: graphics settings"),
		Muted, Left, Height * 0.95f, Font, Scale * 0.58f);
}

