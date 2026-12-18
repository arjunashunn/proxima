#include "UI/ProximaRaidHUD.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaNpcHealthComponent.h"

#include "Accessibility/ProximaCaptionsComponent.h"
#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Accessibility/ProximaAccessibleLayout.h"
#include "Combat/ProximaHealthComponent.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/InputComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Localization/ProximaLocalizationSubsystem.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/App.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaPlayerSettingsSubsystem.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "UI/ProximaGraphicsSettingsMenu.h"
#include "UI/ProximaFrontendIcons.h"
#include "UI/ProximaLoadingScreenSubsystem.h"

namespace
{
	FString GetLocalizedHudText(const UObject* Context, const FString& Key, const FString& SourceText)
	{
		const UWorld* World = IsValid(Context) ? Context->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		const UProximaLocalizationSubsystem* Localization = GameInstance
			? GameInstance->GetSubsystem<UProximaLocalizationSubsystem>() : nullptr;
		if (!Localization)
		{
			return SourceText;
		}

		const FString Localized = Localization->GetLocalizedText(Key).ToString();
		return Localized.Equals(Key, ESearchCase::CaseSensitive) ? SourceText : Localized;
	}

	FString FormatLocalizedHudText(const UObject* Context, const FString& Key, const FString& SourceFormat,
		const FFormatNamedArguments& Arguments)
	{
		const FString Format = GetLocalizedHudText(Context, Key, SourceFormat);
		return FText::Format(FText::FromString(Format), Arguments).ToString();
	}

	FString LocalizeRaidHudText(const UObject* Context, const FString& SourceText)
	{
		static const TMap<FString, FString> SourceKeys = {
			{ TEXT("Raid: awaiting state"), TEXT("hud.raid.awaiting") },
			{ TEXT("Raid: creating"), TEXT("hud.raid.creating") },
			{ TEXT("Raid: waiting for players"), TEXT("hud.raid.waiting_players") },
			{ TEXT("Raid: active"), TEXT("hud.raid.active") },
			{ TEXT("Raid: paused"), TEXT("hud.raid.paused") },
			{ TEXT("Raid: closing"), TEXT("hud.raid.closing") },
			{ TEXT("Raid: complete"), TEXT("hud.raid.complete") },
			{ TEXT("Raid: aborted"), TEXT("hud.raid.aborted") },
			{ TEXT("Raid: unknown"), TEXT("hud.raid.unknown") },
			{ TEXT("Extraction: awaiting state"), TEXT("hud.extraction.awaiting") },
			{ TEXT("Extraction: inactive"), TEXT("hud.extraction.inactive") },
			{ TEXT("Extraction: starting (server state; not yet extracted)"), TEXT("hud.extraction.starting") },
			{ TEXT("Extraction: holding (server state; not yet extracted)"), TEXT("hud.extraction.holding") },
			{ TEXT("Extraction: settlement pending; outcome unconfirmed"), TEXT("hud.extraction.settling") },
			{ TEXT("Extraction: complete (server state)"), TEXT("hud.extraction.complete") },
			{ TEXT("Extraction: stopped; settlement outcome may be unconfirmed"), TEXT("hud.extraction.cancelled") },
			{ TEXT("Extraction: unknown"), TEXT("hud.extraction.unknown") },
			{ TEXT("Interact with the active extraction zone to request cancellation."), TEXT("hud.extraction.cancel_hint") },
			{ TEXT("Health: awaiting state"), TEXT("hud.health.awaiting") },
			{ TEXT("Health: eliminated"), TEXT("hud.health.eliminated") },
			{ TEXT("Weapon: awaiting state"), TEXT("hud.weapon.awaiting") },
			{ TEXT("Weapon: ammo state unavailable"), TEXT("hud.weapon.ammo_unavailable") },
			{ TEXT("Weapon state: empty (0 loaded)"), TEXT("hud.weapon.empty") },
			{ TEXT("Weapon: disabled"), TEXT("hud.weapon.disabled") },
			{ TEXT("Weapon: unknown"), TEXT("hud.weapon.unknown") },
			{ TEXT("Reload: local operation unresolved; no outcome confirmed."), TEXT("hud.reload.unresolved") },
			{ TEXT("Stance: standing (server state)"), TEXT("hud.stance.standing_server") },
			{ TEXT("Stance: standing (local prediction)"), TEXT("hud.stance.standing_predicted") },
			{ TEXT("Stance: crouched (server state)"), TEXT("hud.stance.crouched_server") },
			{ TEXT("Stance: crouched (local prediction)"), TEXT("hud.stance.crouched_predicted") },
			{ TEXT("Stance: prone (server state)"), TEXT("hud.stance.prone_server") },
			{ TEXT("Stance: prone (local prediction)"), TEXT("hud.stance.prone_predicted") },
			{ TEXT("Stance: unknown"), TEXT("hud.stance.unknown") },
			{ TEXT("Local view unavailable. Move clear; interaction or firing may be blocked."), TEXT("hud.view.unavailable") },
			{ TEXT("WARNING: Threat detected"), TEXT("hud.threat.detected") },
			{ TEXT("Interaction: no prompt"), TEXT("hud.interaction.no_prompt") },
			{ TEXT("Interaction: unavailable"), TEXT("hud.interaction.unavailable") },
			{ TEXT("Loot: interact to search; Tab / Back opens view"), TEXT("hud.loot.search_hint") },
			{ TEXT("Shipboard provider: status unknown"), TEXT("hud.provider.unknown") },
			{ TEXT("Shipboard provider: present; access checked on interaction"), TEXT("hud.provider.present") },
			{ TEXT("Shipboard provider: disabled for this raid"), TEXT("hud.provider.disabled") },
			{ TEXT("Shipboard provider: none configured here"), TEXT("hud.provider.not_configured") },
			{ TEXT("Shipboard provider: not active"), TEXT("hud.provider.inactive") },
			{ TEXT("Shipboard provider: unavailable"), TEXT("hud.provider.unavailable") },
			{ TEXT("Last weapon action: accepted"), TEXT("hud.weapon_action.accepted") },
			{ TEXT("Last weapon action: reload started"), TEXT("hud.weapon_action.reload_started") },
			{ TEXT("Last weapon action: reload completed"), TEXT("hud.weapon_action.reload_completed") },
			{ TEXT("Last weapon action: reload cancelled"), TEXT("hud.weapon_action.reload_cancelled") },
			{ TEXT("Last reload action: unresolved; no outcome confirmed."), TEXT("hud.weapon_action.reload_unresolved") },
			{ TEXT("Last weapon action: empty"), TEXT("hud.weapon_action.empty") },
			{ TEXT("Last weapon action: not ready"), TEXT("hud.weapon_action.not_ready") },
			{ TEXT("Last weapon action: reloading"), TEXT("hud.weapon_action.reloading") },
			{ TEXT("Last weapon action: no reserve ammunition"), TEXT("hud.weapon_action.no_reserve") },
			{ TEXT("Weapon unavailable: persistent ammunition authority is unavailable."), TEXT("hud.weapon_action.ammo_authority_unavailable") },
			{ TEXT("Last weapon action: unavailable"), TEXT("hud.weapon_action.unavailable") },
			{ TEXT("Last weapon action: not accepted"), TEXT("hud.weapon_action.not_accepted") },
			{ TEXT("Another loot take is unresolved."), TEXT("hud.loot.another_take_unresolved") },
			{ TEXT("Loot recovery unresolved for this item; awaiting server reconciliation."), TEXT("hud.loot.recovery_unresolved_item") },
			{ TEXT("Take requested; awaiting server."), TEXT("hud.loot.take_requested") },
			{ TEXT("Loot view expired. Close and search again."), TEXT("hud.loot.view_expired") },
			{ TEXT("Loot operation conflict; server reconciliation is required."), TEXT("hud.loot.operation_conflict") },
			{ TEXT("Loot recovery unresolved; awaiting server reconciliation."), TEXT("hud.loot.recovery_unresolved") },
			{ TEXT("Loot take is still pending; awaiting confirmation."), TEXT("hud.loot.take_pending") },
			{ TEXT("Search the original source again to retry the unresolved take."), TEXT("hud.loot.retry_original_source") },
			{ TEXT("Retry requested; awaiting confirmation."), TEXT("hud.loot.retry_requested") },
			{ TEXT("Select a current item first."), TEXT("hud.loot.select_current_item") },
			{ TEXT("Loot take pending; waiting for server confirmation."), TEXT("hud.loot.take_waiting_confirmation") },
			{ TEXT("Fresh view ready; press take to retry the unresolved operation."), TEXT("hud.loot.fresh_view_retry") },
			{ TEXT("Loot take unresolved; retry needs the original source and item."), TEXT("hud.loot.retry_needs_original") },
			{ TEXT("Loot snapshot: server-confirmed; take revalidates"), TEXT("hud.loot.snapshot_confirmed") },
			{ TEXT("Loot view unavailable; the take remains unresolved."), TEXT("hud.loot.view_unavailable") },
			{ TEXT("Last loot search: no current view"), TEXT("hud.loot.search_no_view") },
			{ TEXT("Last loot search: unavailable"), TEXT("hud.loot.search_unavailable") },
			{ TEXT("Loot take pending; waiting for a durable service receipt."), TEXT("hud.loot.durable_receipt_pending") },
			{ TEXT("Loot source unavailable; take outcome remains unresolved."), TEXT("hud.loot.source_unavailable") },
			{ TEXT("Take unresolved; search the original source again before retrying."), TEXT("hud.loot.retry_after_search") },
			{ TEXT("Loot recovery pending; awaiting reconciliation."), TEXT("hud.loot.recovery_pending") },
			{ TEXT("Loot recovery conflict; server reconciliation is required."), TEXT("hud.loot.recovery_conflict") },
			{ TEXT("Last loot take: accepted"), TEXT("hud.loot.take_accepted") },
			{ TEXT("Last loot take: unavailable"), TEXT("hud.loot.take_unavailable") },
			{ TEXT("completed"), TEXT("hud.interaction_result.completed") },
			{ TEXT("no valid target"), TEXT("hud.interaction_result.no_target") },
			{ TEXT("out of range"), TEXT("hud.interaction_result.out_of_range") },
			{ TEXT("blocked"), TEXT("hud.interaction_result.blocked") },
			{ TEXT("door obstructed"), TEXT("hud.interaction_result.door_obstructed") },
			{ TEXT("unavailable"), TEXT("hud.interaction_result.unavailable") },
			{ TEXT("not permitted"), TEXT("hud.interaction_result.not_permitted") },
			{ TEXT("duplicate request"), TEXT("hud.interaction_result.duplicate") },
			{ TEXT("unknown result"), TEXT("hud.interaction_result.unknown") },
			{ TEXT("Last extraction interaction: acknowledged; check server extraction state."), TEXT("hud.interaction_result.extraction_acknowledged") },
			{ TEXT("LOOT - LAST SERVER VIEW"), TEXT("hud.loot.title") },
			{ TEXT("Up/Down or D-pad: select"), TEXT("hud.loot.select_hint") },
			{ TEXT("Enter / South: request take"), TEXT("hud.loot.take_hint") },
			{ TEXT("Tab / Back / Esc / East: close"), TEXT("hud.loot.close_hint") },
			{ TEXT("No current view. Close and search again."), TEXT("hud.loot.no_current_view") },
			{ TEXT("No items in the last server view."), TEXT("hud.loot.no_items") },
			{ TEXT("Select an item before taking."), TEXT("hud.loot.select_before_take") },
			{ TEXT("Enter / South: retry the same operation."), TEXT("hud.loot.retry_same_operation") },
			{ TEXT("Close loot, search the original source, then reopen to retry."), TEXT("hud.loot.retry_steps") },
			{ TEXT("Waiting for server confirmation."), TEXT("hud.loot.server_confirmation_pending") },
			{ TEXT("Take is rechecked by the server."), TEXT("hud.loot.server_rechecks") },
			{ TEXT("pending"), TEXT("hud.loot.recovery.pending") },
			{ TEXT("committed"), TEXT("hud.loot.recovery.committed") },
			{ TEXT("rejected"), TEXT("hud.loot.recovery.rejected") },
			{ TEXT("conflict; reconciliation required"), TEXT("hud.loot.recovery.conflict") },
			{ TEXT("no reason supplied"), TEXT("hud.loot.recovery.no_reason") },
			{ TEXT("DECK 0 — LOWER CONDUIT"), TEXT("hud.deck.0") },
			{ TEXT("DECK 1 — MAIN WORKFLOOR"), TEXT("hud.deck.1") },
			{ TEXT("DECK 2 — UPPER GANTRY"), TEXT("hud.deck.2") },
			{ TEXT("DECK 3 — OVERHEAD SCAFFOLDING"), TEXT("hud.deck.3") },
			{ TEXT("PHASE I"), TEXT("hud.boss.phase_1") },
			{ TEXT("PHASE II"), TEXT("hud.boss.phase_2") },
			{ TEXT("PHASE III"), TEXT("hud.boss.phase_3") },
			{ TEXT("VOICE: PROXIMITY [V]"), TEXT("hud.voice.proximity") },
			{ TEXT("VOICE: SQUAD [V]"), TEXT("hud.voice.squad") },
			{ TEXT("VOICE: GUILD [V]"), TEXT("hud.voice.guild") },
			{ TEXT("VOICE: MUTED [V]"), TEXT("hud.voice.muted") }
		};

		const FString* Key = SourceKeys.Find(SourceText);
		if (Key)
		{
			return GetLocalizedHudText(Context, *Key, SourceText);
		}

		if (SourceText.StartsWith(TEXT("Health: ")))
		{
			const FString Prefix = TEXT("Health: ");
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Value"), FText::FromString(SourceText.RightChop(Prefix.Len())));
			return FormatLocalizedHudText(Context, TEXT("hud.health.current"), TEXT("Health: {Value}"), Arguments);
		}
		if (SourceText.StartsWith(TEXT("Extraction settlement: ")))
		{
			const FString Prefix = TEXT("Extraction settlement: ");
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Reason"), FText::FromString(SourceText.RightChop(Prefix.Len())));
			return FormatLocalizedHudText(Context, TEXT("hud.extraction.settlement"),
				TEXT("Extraction settlement: {Reason}"), Arguments);
		}
		const FString InteractionPrefix = TEXT("Interact: ");
		const FString InteractionSuffix = TEXT(" (local target; server checks)");
		if (SourceText.StartsWith(InteractionPrefix) && SourceText.EndsWith(InteractionSuffix))
		{
			const FString Prompt = SourceText.Mid(InteractionPrefix.Len(),
				SourceText.Len() - InteractionPrefix.Len() - InteractionSuffix.Len());
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Prompt"), FText::FromString(Prompt));
			return FormatLocalizedHudText(Context, TEXT("hud.interaction.prompt"),
				TEXT("Interact: {Prompt} (local target; server checks)"), Arguments);
		}
		if (SourceText.StartsWith(TEXT("Weapon state: ready (")) ||
			SourceText.StartsWith(TEXT("Weapon state: reloading (")))
		{
			const int32 OpenParen = SourceText.Find(TEXT("("));
			const int32 LoadedEnd = SourceText.Find(TEXT(" loaded"), ESearchCase::CaseSensitive,
				ESearchDir::FromStart, OpenParen + 1);
			if (OpenParen != INDEX_NONE && LoadedEnd > OpenParen)
			{
				const FString LoadedCount = SourceText.Mid(OpenParen + 1, LoadedEnd - OpenParen - 1);
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Loaded"), FText::FromString(LoadedCount));
				if (SourceText.StartsWith(TEXT("Weapon state: ready (")))
				{
					return FormatLocalizedHudText(Context, TEXT("hud.weapon.ready_loaded"),
						TEXT("Weapon state: ready ({Loaded} loaded; fire server-checked)"), Arguments);
				}
				return FormatLocalizedHudText(Context, TEXT("hud.weapon.reloading_loaded"),
					TEXT("Weapon state: reloading ({Loaded} loaded)"), Arguments);
			}
		}
		if (SourceText.StartsWith(TEXT("Loot recovery: ")) &&
			SourceText.EndsWith(TEXT(" update(s); open loot to review")))
		{
			const FString Prefix = TEXT("Loot recovery: ");
			const FString Suffix = TEXT(" update(s); open loot to review");
			const FString Count = SourceText.Mid(Prefix.Len(), SourceText.Len() - Prefix.Len() - Suffix.Len());
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Count"), FText::FromString(Count));
			return FormatLocalizedHudText(Context, TEXT("hud.loot.recovery_updates"),
				TEXT("Loot recovery: {Count} update(s); open loot to review"), Arguments);
		}
		if (SourceText.StartsWith(TEXT("Last interaction response [")))
		{
			FString Target;
			FString Result;
			const FString Prefix = TEXT("Last interaction response [");
			if (SourceText.RightChop(Prefix.Len()).Split(TEXT("]: "), &Target, &Result))
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Target"), FText::FromString(Target));
				Arguments.Add(TEXT("Status"), FText::FromString(LocalizeRaidHudText(Context, Result)));
				return FormatLocalizedHudText(Context, TEXT("hud.interaction.last_response"),
					TEXT("Last interaction response [{Target}]: {Status}"), Arguments);
			}
		}
		if (SourceText.StartsWith(TEXT("Last extraction interaction: ")))
		{
			const FString Prefix = TEXT("Last extraction interaction: ");
			const FString Result = SourceText.RightChop(Prefix.Len());
			FFormatNamedArguments Arguments;
			Arguments.Add(TEXT("Status"), FText::FromString(LocalizeRaidHudText(Context, Result)));
			return FormatLocalizedHudText(Context, TEXT("hud.interaction.extraction_status"),
				TEXT("Last extraction interaction: {Status}"), Arguments);
		}
		if (SourceText.StartsWith(TEXT("Items ")))
		{
			const FString Prefix = TEXT("Items ");
			FString Range;
			FString Count;
			FString First;
			FString Last;
			if (SourceText.RightChop(Prefix.Len()).Split(TEXT(" of "), &Range, &Count) &&
				Range.Split(TEXT("-"), &First, &Last))
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("First"), FCString::Atoi(*First));
				Arguments.Add(TEXT("Last"), FCString::Atoi(*Last));
				Arguments.Add(TEXT("Count"), FCString::Atoi(*Count));
				return FormatLocalizedHudText(Context, TEXT("hud.loot.items_range"),
					TEXT("Items {First}-{Last} of {Count}"), Arguments);
			}
		}
		if (SourceText.StartsWith(TEXT("RECOVERY ")))
		{
			const int32 HintIndex = SourceText.Find(TEXT("  (Left/Right: page)"));
			FString Range;
			FString Count;
			FString First;
			FString Last;
			if (HintIndex != INDEX_NONE &&
				SourceText.Left(HintIndex).RightChop(FString(TEXT("RECOVERY ")).Len()).Split(TEXT(" / "), &Range, &Count) &&
				Range.Split(TEXT("-"), &First, &Last))
			{
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("First"), FCString::Atoi(*First));
				Arguments.Add(TEXT("Last"), FCString::Atoi(*Last));
				Arguments.Add(TEXT("Count"), FCString::Atoi(*Count));
				return FormatLocalizedHudText(Context, TEXT("hud.loot.recovery_range"),
					TEXT("RECOVERY {First}-{Last} / {Count}  (Left/Right: page)"), Arguments);
			}
		}
		if (SourceText.StartsWith(TEXT("SHIPBOARD EVENT: ")))
		{
			const FString Prefix = TEXT("SHIPBOARD EVENT: ");
			FString TitlePart;
			FString RestPart;
			if (SourceText.RightChop(Prefix.Len()).Split(TEXT(" ("), &TitlePart, &RestPart) && RestPart.EndsWith(TEXT("s)")))
			{
				const FString SecText = RestPart.LeftChop(2);
				FFormatNamedArguments Arguments;
				Arguments.Add(TEXT("Title"), FText::FromString(TitlePart));
				Arguments.Add(TEXT("Seconds"), FText::FromString(SecText));
				return FormatLocalizedHudText(Context, TEXT("hud.event.active"),
					TEXT("SHIPBOARD EVENT: {Title} ({Seconds}s)"), Arguments);
			}
		}
		return SourceText;
	}
}

FProximaRaidHUDStatus FProximaRaidHUDStatus::ReadLocal(const APlayerController* Controller)
{
	FProximaRaidHUDStatus Status;
	if (!IsValid(Controller) || !Controller->IsLocalController())
	{
		return Status;
	}

	const UWorld* World = Controller->GetWorld();
	if (const AProximaGameState* GameState = World ? World->GetGameState<AProximaGameState>() : nullptr)
	{
		Status.bHasRaidState = true;
		Status.RaidPhase = GameState->RaidPhase;
	}

	const APawn* Pawn = Controller->GetPawn();
	if (!IsValid(Pawn) || !Pawn->IsLocallyControlled() || Pawn->GetController() != Controller)
	{
		return Status;
	}

	if (const UProximaExtractionComponent* Extraction = Pawn->FindComponentByClass<UProximaExtractionComponent>())
	{
		if (IsValid(Extraction) && Extraction->GetOwner() == Pawn && Extraction->IsRegistered() && Extraction->HasBegunPlay())
		{
			Status.bHasExtractionState = true;
			Status.ExtractionState = Extraction->ExtractionState;
			if (Extraction->ExtractionState == EProximaExtractionState::Settling ||
				Extraction->ExtractionState == EProximaExtractionState::Complete)
			{
				Status.ExtractionSettlementFeedback = Extraction->CancellationReason.Left(256);
			}
		}
	}

	if (const UProximaHealthComponent* Health = Pawn->FindComponentByClass<UProximaHealthComponent>())
	{
		if (IsValid(Health) && Health->GetOwner() == Pawn && Health->IsRegistered() && Health->HasBegunPlay())
		{
			Status.bHasHealth = true;
			Status.Health = Health->GetHealth();
			Status.MaxHealth = Health->GetMaxHealth() > 0.0f ? Health->GetMaxHealth() : 100.0f;
			Status.bEliminated = Health->IsEliminated();
		}
	}

	if (Pawn->IsLocallyControlled() && Pawn->GetController() == Controller)
	{
		if (const AProximaCharacter* Character = Cast<AProximaCharacter>(Pawn))
		{
			FVector ViewOrigin;
			Status.bLocalViewUnavailable = !Character->ResolveTrustedViewOrigin(ViewOrigin);
			if (Character->HasAuthority() || Character->GetLocalRole() == ROLE_AutonomousProxy)
			{
				Status.StanceStatus = FormatStance(static_cast<uint8>(Character->GetMovementStance()), !Character->HasAuthority());
			}
		}
		if (const UProximaWeaponComponent* Weapon = Pawn->FindComponentByClass<UProximaWeaponComponent>())
		{
			if (IsValid(Weapon) && Weapon->GetOwner() == Pawn && Weapon->IsRegistered() && Weapon->HasBegunPlay())
			{
				Status.bHasUnresolvedReload = Weapon->HasUnresolvedReload();
				const int32 LoadedAmmo = Weapon->GetLoadedAmmo();
				switch (Weapon->GetWeaponState())
				{
				case EProximaWeaponState::Unconfigured:
					Status.WeaponStatus = TEXT("Weapon: awaiting state");
					break;
				case EProximaWeaponState::Ready:
					Status.WeaponStatus = LoadedAmmo < 0 ? TEXT("Weapon: ammo state unavailable")
						: LoadedAmmo > 0 ? FString::Printf(TEXT("Weapon state: ready (%d loaded; fire server-checked)"), LoadedAmmo)
						: TEXT("Weapon state: empty (0 loaded)");
					break;
				case EProximaWeaponState::Reloading:
					Status.WeaponStatus = LoadedAmmo < 0 ? TEXT("Weapon: ammo state unavailable")
						: FString::Printf(TEXT("Weapon state: reloading (%d loaded)"), LoadedAmmo);
					break;
				case EProximaWeaponState::Disabled:
					Status.WeaponStatus = TEXT("Weapon: disabled");
					break;
				default:
					Status.WeaponStatus = TEXT("Weapon: unknown");
					break;
				}
			}
		}
	}
	return Status;
}

FString FProximaRaidHUDStatus::FormatStance(uint8 Stance, bool bPredicted)
{
	const TCHAR* Name = nullptr;
	switch (static_cast<EProximaPlayerStance>(Stance))
	{
	case EProximaPlayerStance::Standing: Name = TEXT("standing"); break;
	case EProximaPlayerStance::Crouched: Name = TEXT("crouched"); break;
	case EProximaPlayerStance::Prone: Name = TEXT("prone"); break;
	default: return TEXT("Stance: unknown");
	}
	return FString::Printf(TEXT("Stance: %s (%s)"), Name, bPredicted ? TEXT("local prediction") : TEXT("server state"));
}

FString FProximaRaidHUDStatus::ReloadResolutionText() const
{
	return bHasUnresolvedReload ? FString(TEXT("Reload: local operation unresolved; no outcome confirmed.")) : FString();
}

FString FProximaRaidHUDStatus::RaidText() const
{
	if (!bHasRaidState)
	{
		return TEXT("Raid: awaiting state");
	}

	switch (RaidPhase)
	{
	case EProximaRaidPhase::Creating: return TEXT("Raid: creating");
	case EProximaRaidPhase::WaitingPlayers: return TEXT("Raid: waiting for players");
	case EProximaRaidPhase::Active: return TEXT("Raid: active");
	case EProximaRaidPhase::Paused: return TEXT("Raid: paused");
	case EProximaRaidPhase::Closing: return TEXT("Raid: closing");
	case EProximaRaidPhase::Complete: return TEXT("Raid: complete");
	case EProximaRaidPhase::Aborted: return TEXT("Raid: aborted");
	default: return TEXT("Raid: unknown");
	}
}

FString FProximaRaidHUDStatus::ExtractionText() const
{
	if (!bHasExtractionState)
	{
		return TEXT("Extraction: awaiting state");
	}

	switch (ExtractionState)
	{
	case EProximaExtractionState::Inactive: return TEXT("Extraction: inactive");
	case EProximaExtractionState::Starting: return TEXT("Extraction: starting (server state; not yet extracted)");
	case EProximaExtractionState::Holding: return TEXT("Extraction: holding (server state; not yet extracted)");
	case EProximaExtractionState::Settling: return TEXT("Extraction: settlement pending; outcome unconfirmed");
	case EProximaExtractionState::Complete: return TEXT("Extraction: complete (server state)");
	case EProximaExtractionState::Cancelled: return TEXT("Extraction: stopped; settlement outcome may be unconfirmed");
	default: return TEXT("Extraction: unknown");
	}
}

FString FProximaRaidHUDStatus::ExtractionHintText() const
{
	if (bHasExtractionState && (ExtractionState == EProximaExtractionState::Starting ||
		ExtractionState == EProximaExtractionState::Holding))
	{
		return TEXT("Interact with the active extraction zone to request cancellation.");
	}
	return FString();
}

FString FProximaRaidHUDStatus::ExtractionSettlementText() const
{
	if (!bHasExtractionState ||
		(ExtractionState != EProximaExtractionState::Settling &&
		 ExtractionState != EProximaExtractionState::Complete) ||
		ExtractionSettlementFeedback.TrimStartAndEnd().IsEmpty())
	{
		return FString();
	}
	return FString::Printf(TEXT("Extraction settlement: %s"), *ExtractionSettlementFeedback.TrimStartAndEnd());
}

FString FProximaRaidHUDStatus::HealthText() const
{
	if (!bHasHealth || !FMath::IsFinite(Health) || (Health <= 0.0f && !bEliminated))
	{
		return TEXT("Health: awaiting state");
	}
	if (bEliminated)
	{
		return TEXT("Health: eliminated");
	}
	return FString::Printf(TEXT("Health: %.1f"), Health);
}

FString FProximaRaidHUDStatus::ProviderReadinessText(const AProximaGameState* State)
{
	if (!IsValid(State) || State->FrontendMode != EProximaFrontendMode::Raid ||
		State->RaidPhase != EProximaRaidPhase::Active || !State->RaidInstanceId.IsValid() ||
		State->ProviderReadiness.RaidInstanceId != State->RaidInstanceId.Value)
	{
		return TEXT("Shipboard provider: status unknown");
	}
	const FProximaProviderReadiness& Provider = State->ProviderReadiness;
	if (Provider.Status == EProximaProviderReadiness::Available && !Provider.ProviderId.TrimStartAndEnd().IsEmpty())
	{
		return TEXT("Shipboard provider: present; access checked on interaction");
	}
	if (Provider.Status == EProximaProviderReadiness::Unavailable)
	{
		if (Provider.Reason == TEXT("ProviderDisabled")) { return TEXT("Shipboard provider: disabled for this raid"); }
		if (Provider.Reason == TEXT("NoProviderForCurrentMap")) { return TEXT("Shipboard provider: none configured here"); }
		if (Provider.Reason == TEXT("ProviderNotActive")) { return TEXT("Shipboard provider: not active"); }
		return TEXT("Shipboard provider: unavailable");
	}
	return TEXT("Shipboard provider: status unknown");
}

EProximaShipboardNpcStatus FProximaRaidHUDStatus::QueryShipboardNpcStatus(
	const UWorld* World, const FString& ExpectedProviderId)
{
	if (!IsValid(World))
	{
		return EProximaShipboardNpcStatus::Unknown;
	}
	bool bFoundEliminated = false;
	for (TActorIterator<AProximaCivilianActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const AProximaCivilianActor* Civilian = *It;
		if (!IsValid(Civilian))
		{
			continue;
		}
		const FString ProviderId = Civilian->GetMissionProviderId();
		if (ProviderId.TrimStartAndEnd().IsEmpty())
		{
			continue;
		}
		if (!ExpectedProviderId.IsEmpty() && ProviderId != ExpectedProviderId)
		{
			continue;
		}
		const UProximaNpcHealthComponent* Health = Civilian->GetCivilianHealthComponent();
		if (IsValid(Health) && Health->IsEliminated())
		{
			bFoundEliminated = true;
		}
		else
		{
			return EProximaShipboardNpcStatus::OnStation;
		}
	}
	return bFoundEliminated ? EProximaShipboardNpcStatus::Eliminated : EProximaShipboardNpcStatus::Unknown;
}

FString FProximaRaidHUDStatus::ShipboardNpcStatusText(EProximaShipboardNpcStatus Status)
{
	switch (Status)
	{
	case EProximaShipboardNpcStatus::OnStation:
		return TEXT("Shipboard Dispatch: Iven Daro ON STATION");
	case EProximaShipboardNpcStatus::Eliminated:
		return TEXT("Shipboard Dispatch: Iven Daro ELIMINATED (Security Probation)");
	default:
		return TEXT("Shipboard Dispatch: Iven Daro (Maintenance Bay)");
	}
}

FString FProximaRaidHUDStatus::FormatDeckIndicator(float PawnZ)
{
	if (PawnZ < 100.0f)
	{
		return TEXT("DECK 0 — LOWER CONDUIT");
	}
	if (PawnZ < 450.0f)
	{
		return TEXT("DECK 1 — MAIN WORKFLOOR");
	}
	if (PawnZ < 800.0f)
	{
		return TEXT("DECK 2 — UPPER GANTRY");
	}
	return TEXT("DECK 3 — OVERHEAD SCAFFOLDING");
}

FString FProximaRaidHUDStatus::FormatBossPhase(float HealthRatio)
{
	if (HealthRatio <= 0.33f)
	{
		return TEXT("PHASE III");
	}
	if (HealthRatio <= 0.66f)
	{
		return TEXT("PHASE II");
	}
	return TEXT("PHASE I");
}

FProximaRaidBossStatus FProximaRaidHUDStatus::QueryActiveBossStatus(const UWorld* World, const FVector& ViewerLocation)
{
	FProximaRaidBossStatus Boss;
	if (!IsValid(World))
	{
		return Boss;
	}
	float BestDistSq = FMath::Square(4500.0f);
	for (TActorIterator<AActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		const bool bTaggedBoss = Actor->Tags.Contains(FName(TEXT("ProximaBoss"))) ||
			Actor->Tags.Contains(FName(TEXT("Boss"))) ||
			Actor->GetName().Contains(TEXT("Boss"), ESearchCase::IgnoreCase) ||
			Actor->GetName().Contains(TEXT("HVT"), ESearchCase::IgnoreCase);
		if (!bTaggedBoss)
		{
			continue;
		}
		const UProximaHealthComponent* Health = Actor->FindComponentByClass<UProximaHealthComponent>();
		if (!IsValid(Health) || Health->IsEliminated() || Health->GetMaxHealth() <= 0.0f)
		{
			continue;
		}
		const float DistSq = FVector::DistSquared(ViewerLocation, Actor->GetActorLocation());
		const bool bDamaged = Health->GetHealth() < Health->GetMaxHealth();
		if (DistSq <= BestDistSq || bDamaged)
		{
			if (DistSq < BestDistSq || !Boss.bActive)
			{
				BestDistSq = FMath::Min(BestDistSq, DistSq);
				Boss.bActive = true;
				Boss.Health = Health->GetHealth();
				Boss.MaxHealth = Health->GetMaxHealth();
				const float Ratio = FMath::Clamp(Boss.Health / Boss.MaxHealth, 0.0f, 1.0f);
				Boss.Phase = Ratio <= 0.33f ? 3 : Ratio <= 0.66f ? 2 : 1;
				Boss.BossName = Actor->GetName().Replace(TEXT("_"), TEXT(" "));
				for (const FName& Tag : Actor->Tags)
				{
					const FString TagStr = Tag.ToString();
					if (TagStr.StartsWith(TEXT("BossName:")))
					{
						Boss.BossName = TagStr.RightChop(9);
						break;
					}
				}
			}
		}
	}
	return Boss;
}

FString FProximaRaidHUDStatus::ResolveCurrentSectorName(const UWorld* World)
{
	if (!IsValid(World))
	{
		return TEXT("SHIPBOARD SECTOR");
	}
	const FString PackageName = World->GetOutermost() ? World->GetOutermost()->GetName() : World->GetMapName();
	FName MapId = NAME_None;
	FProximaRaidMapOption Option;
	if (UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(PackageName, MapId) &&
		UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, Option))
	{
		return Option.DisplayName.ToString().ToUpper();
	}
	FString ShortName = World->GetMapName();
	ShortName.RemoveFromStart(World->StreamingLevelsPrefix);
	ShortName.RemoveFromStart(TEXT("L_"));
	ShortName.ReplaceInline(TEXT("Raid"), TEXT(""));
	ShortName.ReplaceInline(TEXT("_"), TEXT(" "));
	ShortName.TrimStartAndEndInline();
	return ShortName.IsEmpty() ? FString(TEXT("SHIPBOARD SECTOR")) : ShortName.ToUpper();
}

AProximaRaidHUD::AProximaRaidHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	GraphicsSettingsMenu = CreateDefaultSubobject<UProximaGraphicsSettingsMenu>(TEXT("GraphicsSettingsMenu"));
	Captions = CreateDefaultSubobject<UProximaCaptionsComponent>(TEXT("Captions"));
	FrontendIconRegistry = CreateDefaultSubobject<UProximaFrontendIconRegistry>(TEXT("FrontendIconRegistry"));
}

void AProximaRaidHUD::BeginPlay()
{
	Super::BeginPlay();
	if (GEngine)
	{
		GEngine->OnTravelFailure().AddUObject(this, &AProximaRaidHUD::HandleFrontendTravelFailure);
		GEngine->OnNetworkFailure().AddUObject(this, &AProximaRaidHUD::HandleFrontendNetworkFailure);
	}
	EnsureBetaBootstrapSync(0.0f);
}

UProximaThreatWarningComponent* AProximaRaidHUD::GetLocalThreatWarning() const
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController())
	{
		return nullptr;
	}

	AProximaCharacter* Character = Cast<AProximaCharacter>(PlayerOwner->GetPawn());
	if (!IsValid(Character) || Character->GetController() != PlayerOwner || !Character->IsLocallyControlled())
	{
		return nullptr;
	}

	UProximaThreatWarningComponent* Warning = Character->GetThreatWarningComponent();
	return IsValid(Warning) && Warning->GetOwner() == Character && Warning->IsRegistered() &&
		Warning->IsActive() && Warning->HasBegunPlay() ? Warning : nullptr;
}

void AProximaRaidHUD::RefreshThreatWarningBinding()
{
	UProximaThreatWarningComponent* Current = GetLocalThreatWarning();
	if (!Current)
	{
		ClearThreatWarningBinding();
		return;
	}
	if (BoundThreatWarning.Get() == Current)
	{
		return;
	}

	ClearThreatWarningBinding();
	BoundThreatWarning = Current;
	Current->OnThreatWarningChanged.AddUniqueDynamic(this, &AProximaRaidHUD::HandleThreatWarningChanged);
	bThreatWarningActive = Current->IsThreatWarningActive();
}

void AProximaRaidHUD::ClearThreatWarningBinding()
{
	if (UProximaThreatWarningComponent* Warning = BoundThreatWarning.Get())
	{
		Warning->OnThreatWarningChanged.RemoveDynamic(this, &AProximaRaidHUD::HandleThreatWarningChanged);
	}
	BoundThreatWarning.Reset();
	bThreatWarningActive = false;
}

void AProximaRaidHUD::HandleThreatWarningChanged(bool bActive)
{
	if (!BoundThreatWarning.IsValid() || BoundThreatWarning.Get() != GetLocalThreatWarning())
	{
		ClearThreatWarningBinding();
		return;
	}
	bThreatWarningActive = bActive;
}

UProximaInteractionComponent* AProximaRaidHUD::GetLocalInteraction() const
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController())
	{
		return nullptr;
	}

	AProximaCharacter* Character = Cast<AProximaCharacter>(PlayerOwner->GetPawn());
	if (!IsValid(Character) || Character->GetController() != PlayerOwner || !Character->IsLocallyControlled())
	{
		return nullptr;
	}

	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	return IsValid(Interaction) && Interaction->GetOwner() == Character && Interaction->IsRegistered() &&
		Interaction->IsActive() && Interaction->HasBegunPlay() ? Interaction : nullptr;
}

void AProximaRaidHUD::RefreshInteractionBinding()
{
	UProximaInteractionComponent* Current = GetLocalInteraction();
	if (!Current)
	{
		ClearInteractionBinding();
		return;
	}
	if (BoundInteraction.Get() == Current)
	{
		return;
	}

	ClearInteractionBinding();
	BoundInteraction = Current;
	Current->OnInteractionResult.AddUniqueDynamic(this, &AProximaRaidHUD::HandleInteractionResult);
	Current->OnLootSearchResult.AddUniqueDynamic(this, &AProximaRaidHUD::HandleLootSearchResult);
	Current->OnLootTakeResult.AddUniqueDynamic(this, &AProximaRaidHUD::HandleLootTakeResult);
	Current->OnLootTakeProgress.AddUniqueDynamic(this, &AProximaRaidHUD::HandleLootTakeProgress);
	Current->OnLootRecoveryUpdate.AddUniqueDynamic(this, &AProximaRaidHUD::HandleLootRecoveryUpdate);
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	Current->GetCurrentLootRecoveryUpdates(RecoveryUpdates);
	for (const FProximaLootRecoveryUpdate& Update : RecoveryUpdates)
	{
		HandleLootRecoveryUpdate(Update.OperationId, Update.ItemId, Update.Status, Update.Reason);
	}
}

void AProximaRaidHUD::ClearInteractionBinding()
{
	if (UProximaInteractionComponent* Interaction = BoundInteraction.Get())
	{
		Interaction->OnInteractionResult.RemoveDynamic(this, &AProximaRaidHUD::HandleInteractionResult);
		Interaction->OnLootSearchResult.RemoveDynamic(this, &AProximaRaidHUD::HandleLootSearchResult);
		Interaction->OnLootTakeResult.RemoveDynamic(this, &AProximaRaidHUD::HandleLootTakeResult);
		Interaction->OnLootTakeProgress.RemoveDynamic(this, &AProximaRaidHUD::HandleLootTakeProgress);
		Interaction->OnLootRecoveryUpdate.RemoveDynamic(this, &AProximaRaidHUD::HandleLootRecoveryUpdate);
	}
	BoundInteraction.Reset();
	LastInteractionFeedback.Reset();
	LastLootFeedback.Reset();
	LootSnapshotItems.Reset();
	LootSnapshotTarget.Reset();
	SelectedLootItemId.Invalidate();
	PendingLootOperationId.Invalidate();
	PendingLootItemId.Invalidate();
	PendingLootSource.Reset();
	bLootTakeRetryable = false;
	bLootRetrySnapshotReady = false;
	bLootOperationConflict = false;
	LootRecoveryOffset = 0;
}

UProximaWeaponComponent* AProximaRaidHUD::GetLocalWeapon() const
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController())
	{
		return nullptr;
	}

	AProximaCharacter* Character = Cast<AProximaCharacter>(PlayerOwner->GetPawn());
	if (!IsValid(Character) || Character->GetController() != PlayerOwner || !Character->IsLocallyControlled())
	{
		return nullptr;
	}

	UProximaWeaponComponent* Weapon = Character->GetWeaponComponent();
	return IsValid(Weapon) && Weapon->GetOwner() == Character && Weapon->IsRegistered() &&
		Weapon->IsActive() && Weapon->HasBegunPlay() ? Weapon : nullptr;
}

void AProximaRaidHUD::RefreshWeaponBinding()
{
	UProximaWeaponComponent* Current = GetLocalWeapon();
	if (!Current)
	{
		ClearWeaponBinding();
		return;
	}
	if (BoundWeapon.Get() == Current)
	{
		return;
	}

	ClearWeaponBinding();
	BoundWeapon = Current;
	Current->OnActionResolved.AddUniqueDynamic(this, &AProximaRaidHUD::HandleWeaponActionResolved);
}

void AProximaRaidHUD::ClearWeaponBinding()
{
	if (UProximaWeaponComponent* Weapon = BoundWeapon.Get())
	{
		Weapon->OnActionResolved.RemoveDynamic(this, &AProximaRaidHUD::HandleWeaponActionResolved);
	}
	BoundWeapon.Reset();
	LastWeaponFeedback.Reset();
}

void AProximaRaidHUD::HandleWeaponActionResolved(const FGuid RequestId, const FName Result)
{
	if (!BoundWeapon.IsValid() || BoundWeapon.Get() != GetLocalWeapon())
	{
		ClearWeaponBinding();
		return;
	}

	if (Result == TEXT("Accepted"))
	{
		CrosshairFireImpulse = 1.0f;
		HitConfirmTimer = 0.16f;
	}
	LastWeaponFeedback = FProximaRaidHUDStatus::WeaponActionText(Result);
}

FString FProximaRaidHUDStatus::WeaponActionText(FName Result)
{
	if (Result == TEXT("Accepted")) return TEXT("Last weapon action: accepted");
	if (Result == TEXT("ReloadStarted")) return TEXT("Last weapon action: reload started");
	if (Result == TEXT("ReloadCompleted")) return TEXT("Last weapon action: reload completed");
	if (Result == TEXT("ReloadCancelled")) return TEXT("Last weapon action: reload cancelled");
	if (Result == TEXT("ReloadResolutionPending")) return TEXT("Last reload action: unresolved; no outcome confirmed.");
	if (Result == TEXT("Empty")) return TEXT("Last weapon action: empty");
	if (Result == TEXT("MagazineFull")) return TEXT("Last weapon action: magazine full");
	if (Result == TEXT("Cadence")) return TEXT("Last weapon action: not ready");
	if (Result == TEXT("Reloading")) return TEXT("Last weapon action: reloading");
	if (Result == TEXT("NoReserve") || Result == TEXT("NoReserveAmmo")) return TEXT("Last weapon action: no reserve ammunition");
	if (Result == TEXT("DurableAmmoUnavailable"))
	{
		return TEXT("Weapon unavailable: persistent ammunition authority is unavailable.");
	}
	if (Result == TEXT("Disabled") || Result == TEXT("Unconfigured") || Result == TEXT("AttackerUnavailable"))
	{
		return TEXT("Last weapon action: unavailable");
	}
	return TEXT("Last weapon action: not accepted");
}

bool AProximaRaidHUD::RequestLootSearch()
{
	RefreshInteractionBinding();
	UProximaInteractionComponent* Interaction = BoundInteraction.Get();
	if (!Interaction)
	{
		return false;
	}
	Interaction->RequestLootSearch();
	return true;
}

bool AProximaRaidHUD::RequestLootTake(int32 ItemIndex)
{
	RefreshInteractionBinding();
	if (PendingLootOperationId.IsValid())
	{
		if (!LootSnapshotItems.IsValidIndex(ItemIndex) || LootSnapshotItems[ItemIndex].ItemId != PendingLootItemId)
		{
			LastLootFeedback = TEXT("Another loot take is unresolved.");
			return false;
		}
		return RetryPendingLootTake();
	}
	if (!LootSnapshotTarget.IsValid() || !LootSnapshotItems.IsValidIndex(ItemIndex))
	{
		return false;
	}
	const FGuid ItemId = LootSnapshotItems[ItemIndex].ItemId;
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	if (GetLootRecoveryUpdates(RecoveryUpdates) && RecoveryUpdates.ContainsByPredicate([ItemId](const FProximaLootRecoveryUpdate& Update)
		{
			return Update.ItemId == ItemId &&
				(Update.Status == EProximaLootRecoveryStatus::Pending || Update.Status == EProximaLootRecoveryStatus::Conflict);
		}))
	{
		LastLootFeedback = TEXT("Loot recovery unresolved for this item; awaiting server reconciliation.");
		return false;
	}
	PendingLootOperationId = FGuid::NewGuid();
	PendingLootItemId = ItemId;
	PendingLootSource = LootSnapshotTarget;
	bLootTakeRetryable = false;
	bLootRetrySnapshotReady = false;
	bLootOperationConflict = false;
	const FGuid OperationId = PendingLootOperationId;
	LastLootFeedback = TEXT("Take requested; awaiting server.");
	if (!DispatchLootTake(ItemIndex, OperationId))
	{
		PendingLootOperationId.Invalidate();
		PendingLootItemId.Invalidate();
		PendingLootSource.Reset();
		LastLootFeedback = TEXT("Loot view expired. Close and search again.");
		return false;
	}
	return true;
}

bool AProximaRaidHUD::RetryPendingLootTake()
{
	if (bLootOperationConflict)
	{
		LastLootFeedback = TEXT("Loot operation conflict; server reconciliation is required.");
		return false;
	}
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	if (GetLootRecoveryUpdates(RecoveryUpdates) && RecoveryUpdates.ContainsByPredicate([this](const FProximaLootRecoveryUpdate& Update)
		{
			return Update.OperationId == PendingLootOperationId && Update.ItemId == PendingLootItemId &&
				(Update.Status == EProximaLootRecoveryStatus::Pending || Update.Status == EProximaLootRecoveryStatus::Conflict);
		}))
	{
		bLootTakeRetryable = false;
		bLootRetrySnapshotReady = false;
		LastLootFeedback = TEXT("Loot recovery unresolved; awaiting server reconciliation.");
		return false;
	}
	if (!PendingLootOperationId.IsValid() || !bLootTakeRetryable)
	{
		LastLootFeedback = TEXT("Loot take is still pending; awaiting confirmation.");
		return false;
	}
	UProximaInteractionComponent* Interaction = BoundInteraction.Get();
	if (!Interaction || Interaction != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return false;
	}
	AProximaLootSource* Target = nullptr;
	TArray<FProximaLootViewItem> Items;
	if (!bLootRetrySnapshotReady || !PendingLootSource.IsValid() ||
		!Interaction->GetServerConfirmedLootSnapshot(Target, Items) || Target != PendingLootSource.Get() ||
		!Items.ContainsByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == PendingLootItemId; }))
	{
		bLootRetrySnapshotReady = false;
		LastLootFeedback = TEXT("Search the original source again to retry the unresolved take.");
		return false;
	}
	bLootTakeRetryable = false;
	bLootRetrySnapshotReady = false;
	LastLootFeedback = TEXT("Retry requested; awaiting confirmation.");
	Interaction->RequestLootTake(PendingLootItemId, PendingLootOperationId);
	return true;
}

bool AProximaRaidHUD::DispatchLootTake(int32 ItemIndex, FGuid OperationId)
{
	RefreshInteractionBinding();
	UProximaInteractionComponent* Interaction = BoundInteraction.Get();
	if (!Interaction || !LootSnapshotTarget.IsValid() || !LootSnapshotItems.IsValidIndex(ItemIndex))
	{
		return false;
	}
	AProximaLootSource* CurrentTarget = nullptr;
	TArray<FProximaLootViewItem> CurrentItems;
	if (!Interaction->GetServerConfirmedLootSnapshot(CurrentTarget, CurrentItems) || CurrentTarget != LootSnapshotTarget.Get() ||
		!CurrentItems.IsValidIndex(ItemIndex) || CurrentItems[ItemIndex].ItemId != LootSnapshotItems[ItemIndex].ItemId)
	{
		LootSnapshotItems.Reset();
		LootSnapshotTarget.Reset();
		return false;
	}
	Interaction->RequestLootTake(CurrentItems[ItemIndex].ItemId, OperationId);
	return true;
}

bool AProximaRaidHUD::GetLootSnapshot(TArray<FProximaLootViewItem>& OutItems) const
{
	OutItems.Reset();
	const UProximaInteractionComponent* Interaction = GetLocalInteraction();
	AProximaLootSource* CurrentTarget = nullptr;
	if (!Interaction || !LootSnapshotTarget.IsValid() ||
		!Interaction->GetServerConfirmedLootSnapshot(CurrentTarget, OutItems) || CurrentTarget != LootSnapshotTarget.Get())
	{
		OutItems.Reset();
		return false;
	}
	return true;
}

bool AProximaRaidHUD::GetLootRecoveryUpdates(TArray<FProximaLootRecoveryUpdate>& OutUpdates) const
{
	OutUpdates.Reset();
	const UProximaInteractionComponent* Interaction = GetLocalInteraction();
	if (!Interaction || Interaction != BoundInteraction.Get())
	{
		return false;
	}
	Interaction->GetCurrentLootRecoveryUpdates(OutUpdates);
	OutUpdates.RemoveAll([](const FProximaLootRecoveryUpdate& Update)
	{
		return !Update.OperationId.IsValid() || !Update.ItemId.IsValid() ||
			static_cast<uint8>(Update.Status) > static_cast<uint8>(EProximaLootRecoveryStatus::Conflict);
	});
	OutUpdates.Sort([](const FProximaLootRecoveryUpdate& Left, const FProximaLootRecoveryUpdate& Right)
	{
		return Left.OperationId.ToString(EGuidFormats::DigitsLower) < Right.OperationId.ToString(EGuidFormats::DigitsLower);
	});
	return true;
}

void AProximaRaidHUD::MoveLootRecoveryPage(int32 Direction)
{
	if (!bLootViewOpen || Direction == 0)
	{
		return;
	}
	TArray<FProximaLootRecoveryUpdate> Updates;
	GetLootRecoveryUpdates(Updates);
	const int32 LastPage = FMath::Max(0, (Updates.Num() - 1) / 2);
	LootRecoveryOffset = FMath::Clamp(LootRecoveryOffset + (Direction > 0 ? 1 : -1), 0, LastPage);
}

void AProximaRaidHUD::ToggleLootView()
{
	if (bLootViewOpen)
	{
		CloseLootView();
		return;
	}
	bLootViewOpen = true;
	bLootClaimAllActive = false;
	LootHitRegions.Reset();
	SelectedLootItemId.Invalidate();
	TArray<FProximaLootViewItem> Items;
	if (GetLootSnapshot(Items) && !Items.IsEmpty())
	{
		SelectedLootItemId = Items[0].ItemId;
	}
	if (IsValid(PlayerOwner) && PlayerOwner->IsLocalController())
	{
		bLootPreviousMouseCursor = PlayerOwner->bShowMouseCursor;
		ApplyUiMouseInputMode(PlayerOwner, true);
	}
}

void AProximaRaidHUD::CloseLootView()
{
	const bool bWasOpen = bLootViewOpen;
	bLootViewOpen = false;
	bLootClaimAllActive = false;
	LootHitRegions.Reset();
	SelectedLootItemId.Invalidate();
	if (GraphicsSettingsMenu)
	{
		GraphicsSettingsMenu->OnLootViewClosed();
	}
	if (bWasOpen && IsValid(PlayerOwner) && PlayerOwner->IsLocalController() && !IsAnyUiOverlayOpen())
	{
		PlayerOwner->bShowMouseCursor = bLootPreviousMouseCursor;
		ApplyUiMouseInputMode(PlayerOwner, false);
	}
}

void AProximaRaidHUD::RequestClaimAllLoot()
{
	if (!bLootViewOpen || PendingLootOperationId.IsValid())
	{
		return;
	}
	TArray<FProximaLootViewItem> Items;
	if (!GetLootSnapshot(Items) || Items.IsEmpty())
	{
		bLootClaimAllActive = false;
		LastLootFeedback = TEXT("No items available to claim.");
		return;
	}
	bLootClaimAllActive = true;
	SelectedLootItemId = Items[0].ItemId;
	if (!RequestLootTake(0))
	{
		bLootClaimAllActive = false;
	}
}

void AProximaRaidHUD::HandleLootViewClick()
{
	if (!bLootViewOpen || !IsValid(PlayerOwner) || !PlayerOwner->GetLocalPlayer() ||
		LootCanvasSize.X <= 0.0 || LootCanvasSize.Y <= 0.0)
	{
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	int32 ViewportX = 0;
	int32 ViewportY = 0;
	PlayerOwner->GetViewportSize(ViewportX, ViewportY);
	FVector2D Local;
	if (!PlayerOwner->GetMousePosition(MouseX, MouseY) ||
		!FProximaFrontendLayout::ViewportToCanvas(FVector2D(MouseX, MouseY), FVector2D(ViewportX, ViewportY),
			PlayerOwner->GetLocalPlayer()->Origin, PlayerOwner->GetLocalPlayer()->Size, LootCanvasSize, Local))
	{
		return;
	}
	for (int32 i = LootHitRegions.Num() - 1; i >= 0; --i)
	{
		if (!LootHitRegions[i].Bounds.IsInside(Local))
		{
			continue;
		}
		const FProximaLootHitRegion Hit = LootHitRegions[i];
		switch (Hit.Action)
		{
		case 0: // ItemRow -> select and claim immediately
		{
			bLootClaimAllActive = false;
			TArray<FProximaLootViewItem> Items;
			if (GetLootSnapshot(Items) && Items.IsValidIndex(Hit.Index))
			{
				SelectedLootItemId = Items[Hit.Index].ItemId;
				RequestLootTake(Hit.Index);
			}
			return;
		}
		case 1: // ClaimSelected
			bLootClaimAllActive = false;
			RequestSelectedLootTake();
			return;
		case 2: // ClaimAll
			RequestClaimAllLoot();
			return;
		case 3: // Close
			CloseLootView();
			return;
		case 4: // RecoveryPrev
			MoveLootRecoveryPage(-1);
			return;
		case 5: // RecoveryNext
			MoveLootRecoveryPage(1);
			return;
		default:
			return;
		}
	}
}

void AProximaRaidHUD::MoveLootSelection(int32 Direction)
{
	if (!bLootViewOpen || Direction == 0 || PendingLootOperationId.IsValid())
	{
		return;
	}
	TArray<FProximaLootViewItem> Items;
	if (!GetLootSnapshot(Items) || Items.IsEmpty())
	{
		SelectedLootItemId.Invalidate();
		return;
	}
	int32 Index = Items.IndexOfByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == SelectedLootItemId; });
	if (Index == INDEX_NONE)
	{
		Index = Direction > 0 ? 0 : Items.Num() - 1;
	}
	else
	{
		Index = (Index + (Direction > 0 ? 1 : -1) + Items.Num()) % Items.Num();
	}
	SelectedLootItemId = Items[Index].ItemId;
}

void AProximaRaidHUD::RequestSelectedLootTake()
{
	if (!bLootViewOpen)
	{
		return;
	}
	if (PendingLootOperationId.IsValid())
	{
		RetryPendingLootTake();
		return;
	}
	TArray<FProximaLootViewItem> Items;
	if (!GetLootSnapshot(Items))
	{
		SelectedLootItemId.Invalidate();
		LastLootFeedback = TEXT("Loot view expired. Close and search again.");
		return;
	}
	const int32 Index = Items.IndexOfByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == SelectedLootItemId; });
	if (Index == INDEX_NONE)
	{
		LastLootFeedback = TEXT("Select a current item first.");
		return;
	}
	if (!RequestLootTake(Index))
	{
		SelectedLootItemId.Invalidate();
	}
}

void AProximaRaidHUD::HandleInteractionResult(AActor* Target, EProximaInteractionResult Result)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	const TCHAR* Status = TEXT("unknown result");
	switch (Result)
	{
	case EProximaInteractionResult::Success: Status = TEXT("completed"); break;
	case EProximaInteractionResult::InvalidTarget: Status = TEXT("no valid target"); break;
	case EProximaInteractionResult::OutOfRange: Status = TEXT("out of range"); break;
	case EProximaInteractionResult::LineOfSightBlocked: Status = TEXT("blocked"); break;
	case EProximaInteractionResult::Obstructed: Status = TEXT("door obstructed"); break;
	case EProximaInteractionResult::Unavailable: Status = TEXT("unavailable"); break;
	case EProximaInteractionResult::Unauthorized: Status = TEXT("not permitted"); break;
	case EProximaInteractionResult::DuplicateRequest: Status = TEXT("duplicate request"); break;
	default: break;
	}
	if (IsValid(Target) && Target->IsA<AProximaExtractionZone>())
	{
		LastInteractionFeedback = Result == EProximaInteractionResult::Success
			? TEXT("Last extraction interaction: acknowledged; check server extraction state.")
			: FString::Printf(TEXT("Last extraction interaction: %s"), Status);
		return;
	}
	const FString TargetName = IsValid(Target) ? Target->GetName().Left(80) : FString(TEXT("target unavailable"));
	LastInteractionFeedback = FString::Printf(TEXT("Last interaction response [%s]: %s"), *TargetName, Status);
	if (Result == EProximaInteractionResult::Success)
	{
		if (AProximaCivilianActor* Provider = Cast<AProximaCivilianActor>(Target))
		{
			OpenMissionProviderOverlay(Provider);
		}
	}
}

void AProximaRaidHUD::HandleLootSearchResult(AProximaLootSource* Target, bool bAccepted, bool bCurrentAtServerResponse,
	const TArray<FProximaLootViewItem>& Items)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	AProximaLootSource* CurrentTarget = nullptr;
	TArray<FProximaLootViewItem> CurrentItems;
	if (bAccepted && bCurrentAtServerResponse && IsValid(Target) &&
		BoundInteraction->GetServerConfirmedLootSnapshot(CurrentTarget, CurrentItems) && CurrentTarget == Target)
	{
		if (LootSnapshotTarget.Get() != Target || !CurrentItems.ContainsByPredicate(
			[this](const FProximaLootViewItem& Item) { return Item.ItemId == SelectedLootItemId; }))
		{
			SelectedLootItemId.Invalidate();
		}
		LootSnapshotTarget = Target;
		LootSnapshotItems = CurrentItems;
		if (PendingLootOperationId.IsValid())
		{
			bLootRetrySnapshotReady = bLootTakeRetryable && PendingLootSource.Get() == Target &&
				CurrentItems.ContainsByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == PendingLootItemId; });
			LastLootFeedback = !bLootTakeRetryable
				? TEXT("Loot take pending; waiting for server confirmation.")
				: bLootRetrySnapshotReady ? TEXT("Fresh view ready; press take to retry the unresolved operation.")
				: TEXT("Loot take unresolved; retry needs the original source and item.");
			return;
		}
		LastLootFeedback = TEXT("Loot snapshot: server-confirmed; take revalidates");
		return;
	}
	if (!Target || LootSnapshotTarget.Get() == Target || !bCurrentAtServerResponse)
	{
		LootSnapshotItems.Reset();
		LootSnapshotTarget.Reset();
		SelectedLootItemId.Invalidate();
		bLootRetrySnapshotReady = false;
	}
	if (PendingLootOperationId.IsValid())
	{
		LastLootFeedback = TEXT("Loot view unavailable; the take remains unresolved.");
		return;
	}
	LastLootFeedback = bAccepted && bCurrentAtServerResponse ? TEXT("Last loot search: no current view") : TEXT("Last loot search: unavailable");
}

void AProximaRaidHUD::HandleLootTakeProgress(FGuid OperationId, FName Reason)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	if (!PendingLootOperationId.IsValid() || PendingLootOperationId != OperationId)
	{
		return;
	}
	if (bLootOperationConflict || Reason == FName(TEXT("OperationItemConflict")))
	{
		bLootOperationConflict = true;
		bLootTakeRetryable = false;
		bLootRetrySnapshotReady = false;
		LastLootFeedback = TEXT("Loot operation conflict; server reconciliation is required.");
		return;
	}
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	if (GetLootRecoveryUpdates(RecoveryUpdates))
	{
		const FProximaLootRecoveryUpdate* Recovery = RecoveryUpdates.FindByPredicate([this](const FProximaLootRecoveryUpdate& Update)
		{
			return Update.OperationId == PendingLootOperationId && Update.ItemId == PendingLootItemId &&
				(Update.Status == EProximaLootRecoveryStatus::Pending || Update.Status == EProximaLootRecoveryStatus::Conflict);
		});
		if (Recovery)
		{
			HandleLootRecoveryUpdate(Recovery->OperationId, Recovery->ItemId, Recovery->Status, Recovery->Reason);
			return;
		}
	}
	bLootRetrySnapshotReady = false;
	if (Reason == FName(TEXT("DurableCommitPending")) || Reason == FName(TEXT("RequestPending")))
	{
		bLootTakeRetryable = false;
		LastLootFeedback = TEXT("Loot take pending; waiting for a durable service receipt.");
	}
	else if (Reason == FName(TEXT("SourceUnavailable")))
	{
		bLootTakeRetryable = false;
		LastLootFeedback = TEXT("Loot source unavailable; take outcome remains unresolved.");
	}
	else
	{
		bLootTakeRetryable = true;
		LastLootFeedback = TEXT("Take unresolved; search the original source again before retrying.");
	}
}

void AProximaRaidHUD::HandleLootRecoveryUpdate(
	FGuid OperationId, FGuid ItemId, EProximaLootRecoveryStatus Status, FName Reason)
{
	if (!OperationId.IsValid() || !ItemId.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		return;
	}
	TArray<FProximaLootRecoveryUpdate> Updates;
	if (!GetLootRecoveryUpdates(Updates) || !Updates.ContainsByPredicate(
		[&](const FProximaLootRecoveryUpdate& Update)
		{
			return Update.OperationId == OperationId && Update.ItemId == ItemId &&
				Update.Status == Status && Update.Reason == Reason;
		}))
	{
		return;
	}
	if (PendingLootOperationId != OperationId || PendingLootItemId != ItemId)
	{
		return;
	}
	switch (Status)
	{
	case EProximaLootRecoveryStatus::Pending:
		bLootTakeRetryable = false;
		bLootRetrySnapshotReady = false;
		LastLootFeedback = TEXT("Loot recovery pending; awaiting reconciliation.");
		break;
	case EProximaLootRecoveryStatus::Conflict:
		bLootTakeRetryable = false;
		bLootRetrySnapshotReady = false;
		LastLootFeedback = TEXT("Loot recovery conflict; server reconciliation is required.");
		break;
	case EProximaLootRecoveryStatus::Committed:
		HandleLootTakeResult(OperationId, true, Reason);
		break;
	case EProximaLootRecoveryStatus::Rejected:
		HandleLootTakeResult(OperationId, false, Reason);
		break;
	default:
		break;
	}
}

void AProximaRaidHUD::HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	if (!PendingLootOperationId.IsValid() || PendingLootOperationId != OperationId)
	{
		return;
	}
	PendingLootOperationId.Invalidate();
	PendingLootItemId.Invalidate();
	PendingLootSource.Reset();
	bLootTakeRetryable = false;
	bLootRetrySnapshotReady = false;
	bLootOperationConflict = false;
	LastLootFeedback = bAccepted ? TEXT("Last loot take: accepted") : TEXT("Last loot take: unavailable");
	if (bLootClaimAllActive)
	{
		if (bAccepted && bLootViewOpen)
		{
			TArray<FProximaLootViewItem> Remaining;
			if (GetLootSnapshot(Remaining) && !Remaining.IsEmpty())
			{
				SelectedLootItemId = Remaining[0].ItemId;
				if (!RequestLootTake(0))
				{
					bLootClaimAllActive = false;
				}
			}
			else
			{
				bLootClaimAllActive = false;
			}
		}
		else
		{
			bLootClaimAllActive = false;
		}
	}
}

void AProximaRaidHUD::RefreshRaidScopedStatus(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	const AProximaGameState* GameState = World ? World->GetGameState<AProximaGameState>() : nullptr;
	const FString CurrentRaidId = GameState ? GameState->RaidInstanceId.Value : FString();

	if (TrackedRaidWorld.Get() != World || TrackedRaidInstanceId != CurrentRaidId)
	{
		TrackedRaidWorld = World;
		TrackedRaidInstanceId = CurrentRaidId;
		bCivilianEliminatedThisRaid = false;
		CrosshairFireImpulse = 0.0f;
		HitConfirmTimer = 0.0f;
		ReloadElapsedSeconds = 0.0f;
		bWasWeaponReloading = false;
		Beta.WorldEventsPollElapsed = 999.0f;
		ClosePauseMenu();
		if (World && World->IsGameWorld())
		{
			RequestBetaVoiceSession();
			RequestBetaWorldEvents();
		}
	}

	if (DeltaSeconds > 0.0f && World && World->IsGameWorld())
	{
		const int32 PrevSecond = FMath::FloorToInt(Beta.WorldEventsPollElapsed);
		Beta.WorldEventsPollElapsed += DeltaSeconds;
		const int32 CurSecond = FMath::FloorToInt(Beta.WorldEventsPollElapsed);
		const int32 WholeSecondsElapsed = FMath::Max(0, CurSecond - PrevSecond);
		if (WholeSecondsElapsed > 0)
		{
			for (FProximaBetaWorldEvent& Ev : Beta.WorldEvents)
			{
				if (Ev.RemainingSeconds > 0)
				{
					Ev.RemainingSeconds = FMath::Max(0, Ev.RemainingSeconds - WholeSecondsElapsed);
				}
			}
		}
		if (Beta.WorldEventsPollElapsed >= 15.0f)
		{
			RequestBetaWorldEvents();
		}
	}

	if (!IsPrimaryMenuContext() && World)
	{
		const EProximaShipboardNpcStatus LiveStatus = FProximaRaidHUDStatus::QueryShipboardNpcStatus(World);
		if (LiveStatus == EProximaShipboardNpcStatus::Eliminated)
		{
			bCivilianEliminatedThisRaid = true;
		}
	}

	if (DeltaSeconds > 0.0f)
	{
		CrosshairFireImpulse = FMath::Max(0.0f, CrosshairFireImpulse - DeltaSeconds * 4.5f);
		HitConfirmTimer = FMath::Max(0.0f, HitConfirmTimer - DeltaSeconds);
		const UProximaWeaponComponent* Weapon = BoundWeapon.Get();
		const bool bReloading = IsValid(Weapon) && Weapon->GetWeaponState() == EProximaWeaponState::Reloading;
		if (bReloading)
		{
			ReloadElapsedSeconds = bWasWeaponReloading ? (ReloadElapsedSeconds + DeltaSeconds) : 0.0f;
		}
		else
		{
			ReloadElapsedSeconds = 0.0f;
		}
		bWasWeaponReloading = bReloading;
	}
}

void AProximaRaidHUD::ApplySavedMouseSensitivity()
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController())
	{
		return;
	}
	const int32 DesiredPercent = ProximaAccessibility::ReadMouseSensitivity();
	if (AppliedMouseSensitivityPercent != DesiredPercent)
	{
		AppliedMouseSensitivityPercent = DesiredPercent;
		if (UGameInstance* GI = GetGameInstance())
		{
			if (UProximaPlayerSettingsSubsystem* PlayerSettings = GI->GetSubsystem<UProximaPlayerSettingsSubsystem>())
			{
				PlayerSettings->SetMouseSensitivity(static_cast<float>(DesiredPercent) / 100.0f);
			}
		}
	}
}

void AProximaRaidHUD::ApplyUiMouseInputMode(APlayerController* Controller, bool bUiActive)
{
	if (!IsValid(Controller))
	{
		return;
	}
	if (bUiActive)
	{
		Controller->bShowMouseCursor = true;
		Controller->bEnableClickEvents = true;
		Controller->bEnableMouseOverEvents = true;
		if (Controller->IsLocalController() && GetWorld() && GetWorld()->GetGameViewport())
		{
			FInputModeGameAndUI InputMode;
			InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			InputMode.SetHideCursorDuringCapture(false);
			Controller->SetInputMode(InputMode);
			if (UGameViewportClient* VP = GetWorld()->GetGameViewport())
			{
				VP->SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
				VP->SetMouseLockMode(EMouseLockMode::DoNotLock);
			}
		}
		return;
	}
	if (IsAnyUiOverlayOpen())
	{
		ApplyUiMouseInputMode(Controller, true);
		return;
	}
	if (!Controller->bShowMouseCursor && Controller->IsLocalController() && GetWorld() && GetWorld()->GetGameViewport())
	{
		Controller->bEnableClickEvents = false;
		Controller->bEnableMouseOverEvents = false;
		Controller->SetInputMode(FInputModeGameOnly());
		if (UGameViewportClient* VP = GetWorld()->GetGameViewport())
		{
			VP->SetMouseCaptureMode(EMouseCaptureMode::CapturePermanently);
			VP->SetMouseLockMode(EMouseLockMode::LockOnCapture);
		}
	}
}

bool AProximaRaidHUD::IsAnyUiOverlayOpen() const
{
	return IsPrimaryMenuContext() || IsGraphicsSettingsOpen() || bPauseMenuOpen || bLootViewOpen || bMissionProviderOverlayOpen;
}

void AProximaRaidHUD::EnsureUiMouseInputModeActive()
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController() || !IsAnyUiOverlayOpen())
	{
		return;
	}
	bool bNeedsApply = !PlayerOwner->bShowMouseCursor || !PlayerOwner->bEnableClickEvents || !PlayerOwner->bEnableMouseOverEvents;
	if (!bNeedsApply && GetWorld())
	{
		if (UGameViewportClient* VP = GetWorld()->GetGameViewport())
		{
			if (VP->GetMouseCaptureMode() != EMouseCaptureMode::NoCapture ||
				VP->GetMouseLockMode() != EMouseLockMode::DoNotLock)
			{
				bNeedsApply = true;
			}
		}
	}
	if (bNeedsApply)
	{
		ApplyUiMouseInputMode(PlayerOwner, true);
	}
}

void AProximaRaidHUD::UpdateCanvasMousePosition(UCanvas& InCanvas)
{
	if (!IsValid(PlayerOwner) || !PlayerOwner->IsLocalController())
	{
		FrontendLayout.ClearMousePosition();
		return;
	}
	ULocalPlayer* LocalPlayer = PlayerOwner->GetLocalPlayer();
	if (!LocalPlayer)
	{
		FrontendLayout.ClearMousePosition();
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	int32 ViewportX = 0;
	int32 ViewportY = 0;
	PlayerOwner->GetViewportSize(ViewportX, ViewportY);
	FVector2D CanvasPos;
	if (PlayerOwner->GetMousePosition(MouseX, MouseY) &&
		FProximaFrontendLayout::ViewportToCanvas(
			FVector2D(MouseX, MouseY), FVector2D(ViewportX, ViewportY),
			LocalPlayer->Origin, LocalPlayer->Size,
			FVector2D(InCanvas.SizeX, InCanvas.SizeY), CanvasPos))
	{
		FrontendLayout.SetMousePosition(CanvasPos);
	}
	else
	{
		FrontendLayout.ClearMousePosition();
	}
}

bool AProximaRaidHUD::IsCanvasRectHovered(float X, float Y, float W, float H) const
{
	return FrontendLayout.IsHoveredRect(X, Y, W, H);
}

bool AProximaRaidHUD::IsCanvasBoxHovered(const FBox2D& Bounds) const
{
	return FrontendLayout.IsHovered(Bounds);
}

void AProximaRaidHUD::TogglePauseMenu()
{
	if (IsPrimaryMenuContext())
	{
		ClosePauseMenu();
		return;
	}
	if (bPauseMenuOpen)
	{
		ClosePauseMenu();
		return;
	}
	CloseLootView();
	bPauseMenuOpen = true;
	bPauseMenuShowControls = false;
	bPauseReturnConfirm = false;
	PauseMenuSelectedOption = 0;
	PauseMenuFeedback.Reset();
	if (IsValid(PlayerOwner) && PlayerOwner->IsLocalController())
	{
		bPausePreviousMouseCursor = PlayerOwner->bShowMouseCursor;
		ApplyUiMouseInputMode(PlayerOwner, true);
	}
	if (GraphicsSettingsMenu)
	{
		GraphicsSettingsMenu->OnPauseMenuStateChanged(true);
	}
}

void AProximaRaidHUD::ClosePauseMenu()
{
	if (!bPauseMenuOpen)
	{
		return;
	}
	bPauseMenuOpen = false;
	bPauseMenuShowControls = false;
	bPauseReturnConfirm = false;
	PauseMenuFeedback.Reset();
	PauseMenuButtonBounds.Reset();
	if (GraphicsSettingsMenu)
	{
		GraphicsSettingsMenu->OnPauseMenuStateChanged(false);
	}
	if (IsValid(PlayerOwner) && PlayerOwner->IsLocalController() && !IsAnyUiOverlayOpen())
	{
		PlayerOwner->bShowMouseCursor = bPausePreviousMouseCursor;
		ApplyUiMouseInputMode(PlayerOwner, false);
	}
}

void AProximaRaidHUD::MovePauseMenu(int32 Direction)
{
	if (!bPauseMenuOpen || Direction == 0)
	{
		return;
	}
	bPauseReturnConfirm = false;
	PauseMenuFeedback.Reset();
	constexpr int32 PauseOptionCount = 4;
	const int32 Step = Direction > 0 ? 1 : -1;
	PauseMenuSelectedOption = (PauseMenuSelectedOption + Step + PauseOptionCount) % PauseOptionCount;
}

void AProximaRaidHUD::AcceptPauseMenuSelection()
{
	if (!bPauseMenuOpen)
	{
		return;
	}
	switch (PauseMenuSelectedOption)
	{
	case 0: // RESUME RAID
		ClosePauseMenu();
		break;
	case 1: // SETTINGS
		ClosePauseMenu();
		if (GraphicsSettingsMenu)
		{
			GraphicsSettingsMenu->OpenFromMenu();
		}
		break;
	case 2: // CONTROLS
		bPauseReturnConfirm = false;
		bPauseMenuShowControls = !bPauseMenuShowControls;
		break;
	case 3: // RETURN TO SHIP HUB
		if (!bPauseReturnConfirm)
		{
			bPauseReturnConfirm = true;
			PauseMenuFeedback = TEXT("Abort raid and return to Ship Hub? Confirm again to proceed.");
			return;
		}
		bPauseReturnConfirm = false;
		if (AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr)
		{
			FProximaRaidMapOption StartupMap;
			if (UProximaRaidMapCatalog::TryGetRaidMapOption(FName(TEXT("ship_maintenance_bay")), StartupMap))
			{
				if (UGameInstance* GI = GetGameInstance())
				{
					if (UProximaLoadingScreenSubsystem* Loading = GI->GetSubsystem<UProximaLoadingScreenSubsystem>())
					{
						Loading->ArmLocalTravel(GetWorld(), StartupMap.LongPackageName);
					}
				}
			}
			ClosePauseMenu();
			GameMode->RequestReturnToLocalFrontend();
		}
		else
		{
			PauseMenuFeedback = TEXT("Return to Ship Hub requires the local host.");
		}
		break;
	default:
		break;
	}
}

void AProximaRaidHUD::HandlePauseMenuClick()
{
	if (!bPauseMenuOpen || !IsValid(PlayerOwner) || !PlayerOwner->GetLocalPlayer() ||
		PauseMenuCanvasSize.X <= 0.0 || PauseMenuCanvasSize.Y <= 0.0)
	{
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	int32 ViewportX = 0;
	int32 ViewportY = 0;
	PlayerOwner->GetViewportSize(ViewportX, ViewportY);
	FVector2D Local;
	if (!PlayerOwner->GetMousePosition(MouseX, MouseY) ||
		!FProximaFrontendLayout::ViewportToCanvas(FVector2D(MouseX, MouseY), FVector2D(ViewportX, ViewportY),
			PlayerOwner->GetLocalPlayer()->Origin, PlayerOwner->GetLocalPlayer()->Size, PauseMenuCanvasSize, Local))
	{
		return;
	}
	for (int32 Index = 0; Index < PauseMenuButtonBounds.Num(); ++Index)
	{
		if (PauseMenuButtonBounds[Index].IsInside(Local))
		{
			PauseMenuSelectedOption = Index;
			AcceptPauseMenuSelection();
			return;
		}
	}
}

void AProximaRaidHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshPrimaryMenuInput();
	EnsureUiMouseInputModeActive();
	if (IsPrimaryMenuContext())
	{
		EnsureBetaBootstrapSync(DeltaSeconds);
	}
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
	RefreshRaidScopedStatus(DeltaSeconds);
	ApplySavedMouseSensitivity();
	UpdatePreviewPointerDrag();
}

void AProximaRaidHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GEngine)
	{
		GEngine->OnTravelFailure().RemoveAll(this);
		GEngine->OnNetworkFailure().RemoveAll(this);
	}
	ClearThreatWarningBinding();
	ClearInteractionBinding();
	ClearWeaponBinding();
	ClosePauseMenu();
	RemovePrimaryMenuInput();
	ClearFrontendData();
	CloseLootView();
	Super::EndPlay(EndPlayReason);
}

void AProximaRaidHUD::DrawHUD()
{
	Super::DrawHUD();
	RefreshPrimaryMenuInput();
	EnsureUiMouseInputModeActive();
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
	RefreshRaidScopedStatus(0.0f);
	ApplySavedMouseSensitivity();
	if (!Canvas || !GEngine || !GEngine->GetSmallFont() || !PlayerOwner || !PlayerOwner->IsLocalController())
	{
		return;
	}
	UpdateCanvasMousePosition(*Canvas);

	if (IsPrimaryMenuContext())
	{
		ClosePauseMenu();
		DrawPrimaryMenu();
		if (GraphicsSettingsMenu && !bLootViewOpen)
		{
			GraphicsSettingsMenu->Draw(*this, *Canvas);
		}
		if (Captions && !IsGraphicsSettingsOpen())
		{
			float ActionBottom = Canvas->SizeY * 0.84f;
			for (const FProximaFrontendHitRegion& Region : FrontendLayout.HitRegions)
			{
				ActionBottom = FMath::Max(ActionBottom, Region.Bounds.Max.Y);
			}
			Captions->Draw(*this, *Canvas, ActionBottom);
		}
		return;
	}

	const FProximaRaidHUDStatus Status = FProximaRaidHUDStatus::ReadLocal(PlayerOwner);

	// Keep loot snapshot synced cleanly before drawing panels.
	if (const UProximaInteractionComponent* Interaction = BoundInteraction.Get())
	{
		AProximaLootSource* SnapshotTarget = nullptr;
		TArray<FProximaLootViewItem> SnapshotItems;
		if (!Interaction->GetServerConfirmedLootSnapshot(SnapshotTarget, SnapshotItems) || SnapshotTarget != LootSnapshotTarget.Get())
		{
			LootSnapshotItems.Reset();
			LootSnapshotTarget.Reset();
			SelectedLootItemId.Invalidate();
			bLootRetrySnapshotReady = false;
		}
		else
		{
			LootSnapshotItems = SnapshotItems;
		}
	}

	DrawTacticalRaidHud(*Canvas, Status);
	if (!bLootViewOpen && !bPauseMenuOpen && !IsGraphicsSettingsOpen())
	{
		DrawCrosshair(*Canvas, Status);
	}
	if (bLootViewOpen) { DrawLootView(*Canvas); }
	if (bPauseMenuOpen && !IsGraphicsSettingsOpen()) { DrawPauseMenu(*Canvas); }
	if (GraphicsSettingsMenu && !bLootViewOpen) { GraphicsSettingsMenu->Draw(*this, *Canvas); }
	DrawLoadingFallbackBanner(*Canvas);
	if (Captions && !IsGraphicsSettingsOpen()) { Captions->Draw(*this, *Canvas); }
}

void AProximaRaidHUD::DrawCrosshair(UCanvas& InCanvas, const FProximaRaidHUDStatus& Status)
{
	if (Status.bEliminated || Status.bLocalViewUnavailable)
	{
		return;
	}
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	const float Cx = InCanvas.SizeX * 0.5f;
	const float Cy = InCanvas.SizeY * 0.5f;

	float Spread = 6.5f;
	if (const AProximaCharacter* Character = IsValid(PlayerOwner) ? Cast<AProximaCharacter>(PlayerOwner->GetPawn()) : nullptr)
	{
		const float Speed2D = Character->GetVelocity().Size2D();
		Spread += FMath::Clamp(Speed2D / 45.0f, 0.0f, 12.0f);
		if (Character->GetMovementStance() == EProximaPlayerStance::Crouched)
		{
			Spread = FMath::Max(4.0f, Spread - 2.5f);
		}
		else if (Character->GetMovementStance() == EProximaPlayerStance::Prone)
		{
			Spread = FMath::Max(3.0f, Spread - 4.0f);
		}
	}
	Spread += CrosshairFireImpulse * 9.0f;

	const float TickLen = 7.0f;
	const float Thick = 2.0f;
	const FLinearColor ReticleColor(0.86f, 0.96f, 0.95f, 0.88f);
	const FLinearColor ShadowColor(0.0f, 0.0f, 0.0f, 0.65f);

	// 4 minimal tactical ticks + center dot.
	DrawRect(ShadowColor, Cx - Spread - TickLen - 1.0f, Cy - Thick * 0.5f - 1.0f, TickLen + 2.0f, Thick + 2.0f);
	DrawRect(ShadowColor, Cx + Spread - 1.0f, Cy - Thick * 0.5f - 1.0f, TickLen + 2.0f, Thick + 2.0f);
	DrawRect(ShadowColor, Cx - Thick * 0.5f - 1.0f, Cy - Spread - TickLen - 1.0f, Thick + 2.0f, TickLen + 2.0f);
	DrawRect(ShadowColor, Cx - Thick * 0.5f - 1.0f, Cy + Spread - 1.0f, Thick + 2.0f, TickLen + 2.0f);

	DrawRect(ReticleColor, Cx - Spread - TickLen, Cy - Thick * 0.5f, TickLen, Thick);
	DrawRect(ReticleColor, Cx + Spread, Cy - Thick * 0.5f, TickLen, Thick);
	DrawRect(ReticleColor, Cx - Thick * 0.5f, Cy - Spread - TickLen, Thick, TickLen);
	DrawRect(ReticleColor, Cx - Thick * 0.5f, Cy + Spread, Thick, TickLen);
	DrawRect(FLinearColor(0.95f, 0.63f, 0.24f, 0.92f), Cx - 1.5f, Cy - 1.5f, 3.0f, 3.0f);

	// Brief red/amber hit-confirm ticks on confirmed shot.
	if (HitConfirmTimer > 0.0f)
	{
		const float Alpha = FMath::Clamp(HitConfirmTimer / 0.16f, 0.0f, 1.0f);
		const FLinearColor HitColor(0.96f, 0.36f, 0.20f, Alpha);
		const float D = 5.0f;
		const float L = 6.0f;
		DrawLine(Cx - D - L, Cy - D - L, Cx - D, Cy - D, HitColor, 2.0f);
		DrawLine(Cx + D, Cy - D, Cx + D + L, Cy - D - L, HitColor, 2.0f);
		DrawLine(Cx - D - L, Cy + D + L, Cx - D, Cy + D, HitColor, 2.0f);
		DrawLine(Cx + D, Cy + D, Cx + D + L, Cy + D + L, HitColor, 2.0f);
	}

	// Reload progress bar beneath reticle.
	const UProximaWeaponComponent* Weapon = BoundWeapon.Get();
	if (IsValid(Weapon) && Weapon->GetWeaponState() == EProximaWeaponState::Reloading)
	{
		const float BarW = 96.0f;
		const float BarH = 5.0f;
		const float BarX = Cx - BarW * 0.5f;
		const float BarY = Cy + Spread + TickLen + 14.0f;
		const float Progress = FMath::Clamp(ReloadElapsedSeconds / 1.8f, 0.05f, 1.0f);
		DrawRect(FLinearColor(0.015f, 0.025f, 0.032f, 0.88f), BarX - 2.0f, BarY - 2.0f, BarW + 4.0f, BarH + 4.0f);
		DrawRect(FLinearColor(0.95f, 0.63f, 0.24f, 0.96f), BarX, BarY, BarW * Progress, BarH);
		if (Font)
		{
			DrawText(TEXT("RELOADING"), FLinearColor(0.95f, 0.63f, 0.24f, 0.95f), BarX + 16.0f, BarY + 9.0f, Font, 0.92f);
		}
	}
}

void AProximaRaidHUD::DrawTacticalRaidHud(UCanvas& InCanvas, const FProximaRaidHUDStatus& Status)
{
	UFont* SmallFont = GEngine ? GEngine->GetSmallFont() : nullptr;
	UFont* MedFont = GEngine && GEngine->GetMediumFont() ? GEngine->GetMediumFont() : SmallFont;
	if (!SmallFont || !MedFont)
	{
		return;
	}
	const float W = InCanvas.SizeX;
	const float H = InCanvas.SizeY;
	const float Scale = FMath::Clamp(H / 900.0f, 0.70f, 1.20f);
	const FLinearColor PanelBg(0.016f, 0.026f, 0.034f, 0.86f);
	FLinearColor Primary, Amber, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(
		ProximaAccessibility::ReadColorblindMode(), ProximaAccessibility::ReadHighContrastUI(),
		Primary, Amber, Cyan, Emerald, Danger);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);

	auto DrawLocalizedHudText = [this](const FString& Text, const FLinearColor& Color, float X, float Y, UFont* InFont, float InScale)
	{
		const FString Localized = LocalizeRaidHudText(this, Text);
		DrawText(Localized, Color, X, Y, InFont, InScale);
	};

	const AProximaCharacter* Character = IsValid(PlayerOwner) ? Cast<AProximaCharacter>(PlayerOwner->GetPawn()) : nullptr;

	// ---- TOP-CENTER: EXTRACTION HOLD PROGRESS BAR ----
	float TopCenterY = H * 0.032f;
	if (Status.bHasExtractionState &&
		(Status.ExtractionState == EProximaExtractionState::Starting ||
		 Status.ExtractionState == EProximaExtractionState::Holding ||
		 Status.ExtractionState == EProximaExtractionState::Settling))
	{
		float HoldDuration = 8.0f;
		float RemainingSeconds = HoldDuration;
		float Progress = 0.0f;
		if (const UProximaExtractionComponent* Extraction = Character ? Character->FindComponentByClass<UProximaExtractionComponent>() : nullptr)
		{
			if (UWorld* World = GetWorld())
			{
				for (TActorIterator<AProximaExtractionZone> It(World); It; ++It)
				{
					if (IsValid(*It) && (*It)->EndpointId.Value == Extraction->EndpointId.Value && (*It)->HoldDurationSeconds > 0.0f)
					{
						HoldDuration = (*It)->HoldDurationSeconds;
						break;
					}
				}
				const float RefTime = Extraction->HoldStartedAtServerTime > 0.0f
					? Extraction->HoldStartedAtServerTime : Extraction->StartedAtServerTime;
				const float Elapsed = FMath::Max(0.0f, static_cast<float>(World->GetTimeSeconds()) - RefTime);
				RemainingSeconds = FMath::Max(0.0f, HoldDuration - Elapsed);
				Progress = HoldDuration > 0.0f ? FMath::Clamp(Elapsed / HoldDuration, 0.0f, 1.0f) : 0.0f;
			}
		}
		const float ExtW = FMath::Clamp(W * 0.34f, 300.0f, 460.0f);
		const float ExtH = 56.0f * Scale;
		const float ExtX = (W - ExtW) * 0.5f;
		DrawRect(FLinearColor(0.012f, 0.042f, 0.046f, 0.92f), ExtX, TopCenterY, ExtW, ExtH);
		DrawRect(Emerald, ExtX, TopCenterY, ExtW, 3.0f);

		const FString ExtLabel = Status.ExtractionState == EProximaExtractionState::Settling
			? TEXT("SETTLING EXTRACTION — AWAITING SERVER")
			: FString::Printf(TEXT("EXTRACTING  —  %.1fs"), RemainingSeconds);
		DrawText(ExtLabel, Emerald, ExtX + 14.0f, TopCenterY + 8.0f * Scale, MedFont, Scale * 0.72f);
		DrawText(TEXT("[E] Cancel"), Muted, ExtX + ExtW - 86.0f * Scale, TopCenterY + 11.0f * Scale, SmallFont, Scale * 0.90f);

		const float BarX = ExtX + 14.0f;
		const float BarY = TopCenterY + 34.0f * Scale;
		const float BarW = ExtW - 28.0f;
		const float BarH = 10.0f * Scale;
		DrawRect(FLinearColor(0.04f, 0.10f, 0.12f, 1.0f), BarX, BarY, BarW, BarH);
		DrawRect(Cyan, BarX, BarY, BarW * (Status.ExtractionState == EProximaExtractionState::Settling ? 1.0f : Progress), BarH);
		TopCenterY += ExtH + 10.0f;
	}

	// ---- TOP-CENTER: CIVILIAN CONSEQUENCE / SECURITY ALERT BANNER ----
	if (bCivilianEliminatedThisRaid || Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active)
	{
		const float AlertW = FMath::Clamp(W * 0.56f, 440.0f, 760.0f);
		const float AlertH = 44.0f * Scale;
		const float AlertX = (W - AlertW) * 0.5f;
		DrawRect(FLinearColor(0.32f, 0.05f, 0.04f, 0.94f), AlertX, TopCenterY, AlertW, AlertH);
		DrawRect(Danger, AlertX, TopCenterY, 5.0f, AlertH);
		DrawRect(Amber, AlertX, TopCenterY, AlertW, 2.0f);
		DrawText(TEXT("SECURITY VIOLATION: CIVILIAN HARM — GUARDS ALERTED — MISSION DISPATCH SUSPENDED"),
			FLinearColor(1.0f, 0.82f, 0.72f, 1.0f), AlertX + 14.0f, TopCenterY + 12.0f * Scale, SmallFont, Scale * 0.95f);
		TopCenterY += AlertH + 8.0f;
	}

	// ---- TOP-CENTER: ACTIVE BOSS / HVT HEALTH BAR ----
	{
		FProximaRaidBossStatus Boss;
		const AProximaGameState* RaidGameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
		if (RaidGameState && RaidGameState->HasActiveBoss())
		{
			const FProximaActiveBossStatus PrimaryBoss = RaidGameState->GetPrimaryActiveBoss();
			if (PrimaryBoss.bAlive && PrimaryBoss.MaxHealth > 0.0f)
			{
				Boss.bActive = true;
				Boss.BossName = PrimaryBoss.Title.IsEmpty()
					? PrimaryBoss.DisplayName
					: FString::Printf(TEXT("%s — %s"), *PrimaryBoss.DisplayName, *PrimaryBoss.Title);
				Boss.Health = PrimaryBoss.Health;
				Boss.MaxHealth = PrimaryBoss.MaxHealth;
				const float Ratio = FMath::Clamp(Boss.Health / Boss.MaxHealth, 0.0f, 1.0f);
				Boss.Phase = Ratio <= 0.33f ? 3 : Ratio <= 0.66f ? 2 : 1;
			}
		}
		if (!Boss.bActive && Character)
		{
			Boss = FProximaRaidHUDStatus::QueryActiveBossStatus(GetWorld(), Character->GetActorLocation());
		}
		if (Boss.bActive && Boss.MaxHealth > 0.0f)
		{
			const float BossRatio = FMath::Clamp(Boss.Health / Boss.MaxHealth, 0.0f, 1.0f);
			const float BossW = FMath::Clamp(W * 0.38f, 340.0f, 540.0f);
			const float BossH = 54.0f * Scale;
			const float BossX = (W - BossW) * 0.5f;
			DrawRect(FLinearColor(0.038f, 0.016f, 0.018f, 0.94f), BossX, TopCenterY, BossW, BossH);
			DrawRect(Danger, BossX, TopCenterY, BossW, 3.0f);

			float BossContentX = BossX + 14.0f;
			UTexture2D* BossPortrait = FrontendIconRegistry
				? FrontendIconRegistry->ResolveNpcPortrait(Boss.BossName.IsEmpty() ? TEXT("boss_commander") : (Boss.BossName + TEXT(" boss")))
				: nullptr;
			if (IsValid(BossPortrait))
			{
				const float PortSz = FMath::Max(32.0f, BossH - 12.0f);
				const float PortX = BossX + 8.0f;
				const float PortY = TopCenterY + 7.0f;
				DrawRect(Danger, PortX - 1.0f, PortY - 1.0f, PortSz + 2.0f, PortSz + 2.0f);
				DrawTexture(BossPortrait, PortX, PortY, PortSz, PortSz,
					0.0f, 0.0f, 1.0f, 1.0f, FLinearColor::White, BLEND_Translucent);
				BossContentX = PortX + PortSz + 10.0f;
			}

			DrawText(Boss.BossName.ToUpper().Left(36), Primary, BossContentX, TopCenterY + 7.0f * Scale, MedFont, Scale * 0.66f);
			const FString PhaseText = FProximaRaidHUDStatus::FormatBossPhase(BossRatio);
			DrawLocalizedHudText(PhaseText, Amber, BossX + BossW - 148.0f * Scale, TopCenterY + 9.0f * Scale, SmallFont, Scale * 0.90f);
			DrawText(FString::Printf(TEXT("%d / %d"), FMath::RoundToInt(Boss.Health), FMath::RoundToInt(Boss.MaxHealth)),
				Danger, BossX + BossW - 76.0f * Scale, TopCenterY + 9.0f * Scale, SmallFont, Scale * 0.88f);

			const float BarX = BossContentX;
			const float BarY = TopCenterY + 34.0f * Scale;
			const float BarW = FMath::Max(40.0f, (BossX + BossW - 14.0f) - BarX);
			const float BarH = 11.0f * Scale;
			DrawRect(FLinearColor(0.10f, 0.04f, 0.04f, 1.0f), BarX, BarY, BarW, BarH);
			DrawRect(BossRatio > 0.33f ? Amber : Danger, BarX, BarY, BarW * BossRatio, BarH);
			DrawRect(Danger, BarX, BarY, BarW * FMath::Min(BossRatio, 0.33f), BarH);
			TopCenterY += BossH + 8.0f;
		}
	}

	// ---- TOP-CENTER: DYNAMIC SHIPBOARD EVENT TICKER ----
	{
		FString ActiveEventTitle;
		int32 ActiveEventSeconds = 0;
		const AProximaGameState* RaidGameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
		if (RaidGameState && RaidGameState->GetActiveDynamicEvent().bActive &&
			!RaidGameState->GetActiveDynamicEvent().DisplayName.IsEmpty())
		{
			ActiveEventTitle = RaidGameState->GetActiveDynamicEvent().DisplayName;
			ActiveEventSeconds = FMath::Max(0, FMath::RoundToInt(RaidGameState->GetActiveDynamicEvent().RemainingSeconds));
		}
		else if (!Beta.WorldEvents.IsEmpty())
		{
			ActiveEventTitle = Beta.WorldEvents[0].Title;
			ActiveEventSeconds = Beta.WorldEvents[0].RemainingSeconds;
		}
		if (!ActiveEventTitle.IsEmpty())
		{
			const float EvW = FMath::Clamp(W * 0.42f, 340.0f, 600.0f);
			const float EvH = 30.0f * Scale;
			const float EvX = (W - EvW) * 0.5f;
			DrawRect(FLinearColor(0.020f, 0.036f, 0.048f, 0.90f), EvX, TopCenterY, EvW, EvH);
			DrawRect(Amber, EvX, TopCenterY, 4.0f, EvH);
			DrawRect(Cyan, EvX + EvW - 3.0f, TopCenterY, 3.0f, EvH);
			const FString EventLine = FString::Printf(TEXT("SHIPBOARD EVENT: %s (%ds)"),
				*ActiveEventTitle.Left(42), ActiveEventSeconds);
			DrawLocalizedHudText(EventLine, Amber, EvX + 12.0f, TopCenterY + 7.0f * Scale, SmallFont, Scale * 0.88f);
			TopCenterY += EvH + 6.0f;
		}
	}

	// ---- TOP-LEFT: COMPACT TELEMETRY, VERTICALITY DECK INDICATOR & DISPATCH STATUS ----
	{
		const float Tx = 20.0f;
		float Ty = 18.0f;
		const EProximaShipboardNpcStatus NpcStatus = FProximaRaidHUDStatus::QueryShipboardNpcStatus(GetWorld());
		const FString DispatchStatus = NpcStatus != EProximaShipboardNpcStatus::Unknown
			? FProximaRaidHUDStatus::ShipboardNpcStatusText(NpcStatus)
			: FProximaRaidHUDStatus::ProviderReadinessText(GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr);

		const float BoxW = 352.0f * Scale;
		const float BoxH = 44.0f * Scale;
		DrawRect(PanelBg, Tx, Ty, BoxW, BoxH);
		DrawRect(NpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Cyan, Tx, Ty, 3.0f, BoxH);
		DrawLocalizedHudText(Status.RaidText(), Primary, Tx + 10.0f, Ty + 5.0f * Scale, SmallFont, Scale * 0.90f);
		DrawText(DispatchStatus, NpcStatus == EProximaShipboardNpcStatus::Eliminated ? Danger : Emerald,
			Tx + 10.0f, Ty + 22.0f * Scale, SmallFont, Scale * 0.85f);
		Ty += BoxH + 5.0f;

		// Verticality / Deck Indicator badge (computed directly from player pawn Z + current sector name).
		const FString SectorName = FProximaRaidHUDStatus::ResolveCurrentSectorName(GetWorld());
		const float PawnZ = Character ? Character->GetActorLocation().Z : 0.0f;
		const FString DeckLabel = FProximaRaidHUDStatus::FormatDeckIndicator(PawnZ);
		const float DeckH = 38.0f * Scale;
		DrawRect(PanelBg, Tx, Ty, BoxW, DeckH);
		DrawRect(Amber, Tx, Ty, 3.0f, DeckH);
		DrawText(FString::Printf(TEXT("SECTOR: %s"), *SectorName.Left(30)), Cyan, Tx + 10.0f, Ty + 4.0f * Scale, SmallFont, Scale * 0.84f);
		DrawLocalizedHudText(DeckLabel, Amber, Tx + 10.0f, Ty + 19.0f * Scale, SmallFont, Scale * 0.86f);
		Ty += DeckH + 6.0f;

		if (Status.bLocalViewUnavailable)
		{
			DrawRect(FLinearColor(0.30f, 0.14f, 0.04f, 0.92f), Tx, Ty, BoxW, 22.0f * Scale);
			DrawLocalizedHudText(TEXT("Local view unavailable. Move clear; interaction or firing may be blocked."),
				Amber, Tx + 8.0f, Ty + 3.0f * Scale, SmallFont, Scale * 0.85f);
			Ty += 26.0f * Scale;
		}
		if (!Status.ReloadResolutionText().IsEmpty())
		{
			DrawLocalizedHudText(Status.ReloadResolutionText(), Amber, Tx + 4.0f, Ty, SmallFont, Scale * 0.86f);
			Ty += 18.0f * Scale;
		}
		if (!Status.ExtractionSettlementText().IsEmpty())
		{
			DrawLocalizedHudText(Status.ExtractionSettlementText(), Cyan, Tx + 4.0f, Ty, SmallFont, Scale * 0.86f);
			Ty += 18.0f * Scale;
		}
		if (!LastInteractionFeedback.IsEmpty())
		{
			DrawLocalizedHudText(LastInteractionFeedback, Muted, Tx + 4.0f, Ty, SmallFont, Scale * 0.84f);
			Ty += 17.0f * Scale;
		}
		if (!LastWeaponFeedback.IsEmpty())
		{
			DrawLocalizedHudText(LastWeaponFeedback, Muted, Tx + 4.0f, Ty, SmallFont, Scale * 0.84f);
			Ty += 17.0f * Scale;
		}
		if (!LastLootFeedback.IsEmpty())
		{
			DrawLocalizedHudText(LastLootFeedback, Cyan, Tx + 4.0f, Ty, SmallFont, Scale * 0.84f);
		}
	}

	// ---- BOTTOM-LEFT: VOICE CHANNEL BADGE + VITAL PANEL (HEALTH BAR + STANCE BADGE + THREAT) ----
	{
		const float Vw = 270.0f * Scale;
		const float Vh = 90.0f * Scale;
		const float Vx = 24.0f;
		const float Vy = H - Vh - 24.0f;

		// Compact Voice Channel Indicator badge directly above the vital panel.
		const float VoiceH = 24.0f * Scale;
		const float VoiceY = Vy - VoiceH - 6.0f;
		const bool bVoiceMuted = Beta.Voice.Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) ||
			Beta.Voice.Channel.Equals(TEXT("mute"), ESearchCase::IgnoreCase);
		const FString VoiceBadge = bVoiceMuted ? TEXT("VOICE: MUTED [V]")
			: Beta.Voice.Channel.Equals(TEXT("squad"), ESearchCase::IgnoreCase) ? TEXT("VOICE: SQUAD [V]")
			: Beta.Voice.Channel.Equals(TEXT("guild"), ESearchCase::IgnoreCase) ? TEXT("VOICE: GUILD [V]")
			: TEXT("VOICE: PROXIMITY [V]");
		DrawRect(PanelBg, Vx, VoiceY, Vw, VoiceH);
		DrawRect(bVoiceMuted ? Danger : Emerald, Vx, VoiceY, 4.0f, VoiceH);
		DrawLocalizedHudText(VoiceBadge, bVoiceMuted ? Danger : Emerald, Vx + 12.0f, VoiceY + 5.0f * Scale, SmallFont, Scale * 0.84f);
		DrawText(Beta.Voice.bPushToTalk ? TEXT("PTT") : TEXT("OPEN"), Muted, Vx + Vw - 42.0f * Scale, VoiceY + 5.0f * Scale, SmallFont, Scale * 0.78f);

		DrawRect(PanelBg, Vx, Vy, Vw, Vh);

		const float HealthRatio = (Status.bHasHealth && !Status.bEliminated && Status.MaxHealth > 0.0f)
			? FMath::Clamp(Status.Health / Status.MaxHealth, 0.0f, 1.0f) : 0.0f;
		const FLinearColor HealthColor = Status.bEliminated || HealthRatio < 0.30f ? Danger
			: HealthRatio < 0.65f ? Amber : Emerald;
		DrawRect(HealthColor, Vx, Vy, 4.0f, Vh);

		// Health text + bar.
		const FString HpText = !Status.bHasHealth ? TEXT("HP  -- / --")
			: Status.bEliminated ? TEXT("ELIMINATED")
			: FString::Printf(TEXT("HP  %d / %d"), FMath::RoundToInt(Status.Health), FMath::RoundToInt(Status.MaxHealth));
		DrawText(HpText, HealthColor, Vx + 14.0f, Vy + 10.0f * Scale, MedFont, Scale * 0.72f);

		const float BarX = Vx + 14.0f;
		const float BarY = Vy + 38.0f * Scale;
		const float BarW = Vw - 28.0f;
		const float BarH = 12.0f * Scale;
		DrawRect(FLinearColor(0.05f, 0.08f, 0.10f, 1.0f), BarX, BarY, BarW, BarH);
		if (Status.bHasHealth && !Status.bEliminated)
		{
			DrawRect(HealthColor, BarX, BarY, BarW * HealthRatio, BarH);
		}

		// Stance badge (STANDING / SPRINTING / WALKING / CROUCHED / PRONE / CRAWLING).
		const TCHAR* StanceBadge = TEXT("STANDING");
		if (Character)
		{
			const float Speed2D = Character->GetVelocity().Size2D();
			const bool bMoving = Speed2D > 15.0f;
			switch (Character->GetMovementStance())
			{
			case EProximaPlayerStance::Crouched:
				StanceBadge = TEXT("CROUCHED");
				break;
			case EProximaPlayerStance::Prone:
				StanceBadge = bMoving ? TEXT("CRAWLING") : TEXT("PRONE");
				break;
			case EProximaPlayerStance::Standing:
			default:
				if (bMoving && Character->GetMovementGait() == EProximaPlayerGait::Run)
				{
					StanceBadge = TEXT("SPRINTING");
				}
				else if (bMoving)
				{
					StanceBadge = TEXT("WALKING");
				}
				else
				{
					StanceBadge = TEXT("STANDING");
				}
				break;
			}
		}
		DrawRect(FLinearColor(0.055f, 0.092f, 0.110f, 0.95f), BarX, Vy + 58.0f * Scale, 108.0f * Scale, 22.0f * Scale);
		DrawText(StanceBadge, Cyan, BarX + 8.0f, Vy + 61.0f * Scale, SmallFont, Scale * 0.92f);

		if (bThreatWarningActive)
		{
			DrawRect(FLinearColor(0.35f, 0.07f, 0.05f, 0.96f), BarX + 116.0f * Scale, Vy + 58.0f * Scale, 126.0f * Scale, 22.0f * Scale);
			DrawText(TEXT("THREAT DETECTED"), Danger, BarX + 122.0f * Scale, Vy + 61.0f * Scale, SmallFont, Scale * 0.88f);
		}
	}

	// ---- BOTTOM-RIGHT: WEAPON & GEAR PANEL ----
	{
		const float Gw = 310.0f * Scale;
		const float Gh = 96.0f * Scale;
		const float Gx = W - Gw - 24.0f;
		const float Gy = H - Gh - 24.0f;
		DrawRect(PanelBg, Gx, Gy, Gw, Gh);
		DrawRect(Amber, Gx + Gw - 4.0f, Gy, 4.0f, Gh);

		// Read reserve ammo & medical count from replicated participant inventory.
		int32 ReserveAmmo = 0;
		int32 SealPatches = 0;
		bool bHasHandlamp = false;
		if (Character && IsValid(Character->GetRaidInventoryDestination()))
		{
			for (const FProximaInventoryItem& Item : Character->GetRaidInventoryDestination()->GetItems())
			{
				if (Item.DefinitionId == FName(TEXT("shipboard.ammo.captive_bolt_round")))
				{
					ReserveAmmo += Item.Quantity;
				}
				else if (Item.DefinitionId == FName(TEXT("shipboard.medical.seal_patch")))
				{
					SealPatches += Item.Quantity;
				}
				else if (Item.DefinitionId == FName(TEXT("shipboard.equipment.handlamp")))
				{
					bHasHandlamp = true;
				}
			}
		}

		// Weapon icon tile.
		const float IconSz = 50.0f * Scale;
		UTexture2D* WeaponIcon = FrontendIconRegistry
			? FrontendIconRegistry->ResolveForRaidDefinition(FName(TEXT("shipboard.weapon.pressure_rivet_carbine"))) : nullptr;
		UProximaFrontendIconRegistry::DrawItemIconOrBadge(*this, *SmallFont, WeaponIcon,
			TEXT("shipboard.weapon.pressure_rivet_carbine"), TEXT("weapon"),
			Gx + 10.0f, Gy + 10.0f * Scale, IconSz);

		const UProximaWeaponComponent* Weapon = BoundWeapon.Get();
		const bool bWeaponReady = IsValid(Weapon) &&
			(Weapon->GetWeaponState() == EProximaWeaponState::Ready || Weapon->GetWeaponState() == EProximaWeaponState::Reloading);
		const int32 LoadedAmmo = IsValid(Weapon) ? Weapon->GetLoadedAmmo() : -1;

		const float InfoX = Gx + IconSz + 20.0f;
		DrawText(bWeaponReady ? TEXT("PRESSURE RIVET CARBINE") : TEXT("WEAPON STANDBY"),
			bWeaponReady ? Primary : Muted, InfoX, Gy + 9.0f * Scale, SmallFont, Scale * 0.92f);

		const FString AmmoCounter = (bWeaponReady && LoadedAmmo >= 0)
			? FString::Printf(TEXT("%d  /  %d"), LoadedAmmo, ReserveAmmo)
			: TEXT("--  /  --");
		const FLinearColor AmmoColor = (bWeaponReady && LoadedAmmo == 0) ? Danger : Amber;
		DrawText(AmmoCounter, AmmoColor, InfoX, Gy + 28.0f * Scale, MedFont, Scale * 0.95f);

		// Bottom quick-key cues strip.
		const FString Cues = FString::Printf(TEXT("[R] Reload   [L] Lamp%s   [H] Patch (%d)   [Tab] Loot"),
			bHasHandlamp ? TEXT("") : TEXT(""), SealPatches);
		DrawRect(FLinearColor(0.024f, 0.040f, 0.050f, 0.95f), Gx + 8.0f, Gy + Gh - 24.0f * Scale, Gw - 16.0f, 20.0f * Scale);
		DrawText(Cues, Muted, Gx + 12.0f, Gy + Gh - 21.0f * Scale, SmallFont, Scale * 0.80f);
	}

	// ---- CENTER-BOTTOM: FRAMED INTERACTION PROMPT ----
	if (!bLootViewOpen && !bPauseMenuOpen && !IsGraphicsSettingsOpen())
	{
		if (const UProximaInteractionComponent* Interaction = BoundInteraction.Get())
		{
			const FString RawPrompt = Interaction->GetInteractionPrompt().ToString().TrimStartAndEnd();
			if (!RawPrompt.IsEmpty())
			{
				const FString FormattedPrompt = RawPrompt.StartsWith(TEXT("[E]"))
					? RawPrompt.Left(96)
					: FString::Printf(TEXT("[E]  %s"), *RawPrompt.Left(92));
				float Pw = 0.0f;
				float Ph = 0.0f;
				GetTextSize(FormattedPrompt, Pw, Ph, MedFont, Scale * 0.72f);
				const float BoxW = FMath::Clamp(Pw + 44.0f, 200.0f, W * 0.50f);
				const float BoxH = FMath::Max(Ph + 18.0f, 38.0f * Scale);
				const float BoxX = (W - BoxW) * 0.5f;
				const float BoxY = H * 0.76f;
				DrawRect(FLinearColor(0.016f, 0.030f, 0.038f, 0.92f), BoxX, BoxY, BoxW, BoxH);
				DrawRect(Amber, BoxX, BoxY, 4.0f, BoxH);
				DrawRect(Cyan, BoxX + BoxW - 3.0f, BoxY, 3.0f, BoxH);
				DrawText(FormattedPrompt, Primary, BoxX + (BoxW - Pw) * 0.5f, BoxY + (BoxH - Ph) * 0.5f, MedFont, Scale * 0.72f);
			}
		}
	}
}

void AProximaRaidHUD::DrawPauseMenu(UCanvas& InCanvas)
{
	UFont* Font = GEngine && GEngine->GetMediumFont() ? GEngine->GetMediumFont() : (GEngine ? GEngine->GetSmallFont() : nullptr);
	UFont* SmallFont = GEngine ? GEngine->GetSmallFont() : Font;
	if (!Font || !SmallFont)
	{
		return;
	}
	const float W = InCanvas.SizeX;
	const float H = InCanvas.SizeY;
	const float Scale = FMath::Clamp(H / 900.0f, 0.72f, 1.25f);
	const FLinearColor Primary(0.945f, 0.961f, 0.976f, 1.0f);
	const FLinearColor Muted(0.580f, 0.680f, 0.745f, 1.0f);
	const FLinearColor Emerald(0.220f, 0.878f, 0.557f, 1.0f);
	const FLinearColor Cyan(0.294f, 0.886f, 0.961f, 1.0f);
	const FLinearColor Amber(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor Danger(0.94f, 0.28f, 0.24f, 1.0f);
	const FLinearColor GlassBg(0.039f, 0.090f, 0.133f, 0.95f);
	const FLinearColor Hairline(0.129f, 0.259f, 0.322f, 0.92f);

	PauseMenuButtonBounds.Reset();
	PauseMenuCanvasSize = FVector2D(W, H);

	// Deep space frosted vignette backdrop
	DrawRect(FLinearColor(0.014f, 0.032f, 0.052f, 0.78f), 0.0f, 0.0f, W, H);

	const float CardW = bPauseMenuShowControls ? W * 0.34f : FMath::Clamp(W * 0.33f, 340.0f, 470.0f);
	const float CardH = FMath::Clamp(H * 0.50f, 360.0f, 520.0f);
	const float CardX = bPauseMenuShowControls ? W * 0.13f : (W - CardW) * 0.5f;
	const float CardY = (H - CardH) * 0.5f;

	FProximaFrontendLayout::DrawHeliosPanel(*this, CardX, CardY, CardW, CardH, GlassBg, Hairline, Emerald, true);
	DrawRect(Emerald, CardX, CardY, 3.0f, CardH);
	DrawText(TEXT("RAID PAUSED"), Primary, CardX + 22.0f, CardY + 18.0f * Scale, Font, Scale * 0.96f);
	DrawText(TEXT("HELIOS ARC  //  LIVE OPERATIONS SESSION"), Cyan, CardX + 22.0f, CardY + 48.0f * Scale, SmallFont, Scale * 0.88f);
	DrawRect(Hairline, CardX + 18.0f, CardY + 72.0f * Scale, CardW - 36.0f, 1.0f);

	const TCHAR* Options[] = {
		TEXT("RESUME RAID"),
		TEXT("SETTINGS & ACCESSIBILITY"),
		TEXT("CONTROLS REFERENCE"),
		bPauseReturnConfirm ? TEXT("CONFIRM RETURN TO SHIP HUB") : TEXT("RETURN TO SHIP HUB")
	};
	float By = CardY + 90.0f * Scale;
	const float Bh = FMath::Max(40.0f, 46.0f * Scale);
	const float Bx = CardX + 20.0f;
	const float Bw = CardW - 40.0f;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Options); ++Index)
	{
		const FBox2D Bounds(FVector2D(Bx, By), FVector2D(Bx + Bw, By + Bh));
		const bool bHovered = IsCanvasBoxHovered(Bounds);
		const bool bSelected = PauseMenuSelectedOption == Index;
		const bool bConfirmWarn = (Index == 3 && bPauseReturnConfirm);
		if (bConfirmWarn)
		{
			if (bHovered || bSelected)
			{
				DrawRect(FLinearColor(Danger.R, Danger.G, Danger.B, 0.28f), Bx - 2.0f, By - 2.0f, Bw + 4.0f, Bh + 4.0f);
			}
			DrawRect(bHovered ? FLinearColor(0.42f, 0.10f, 0.08f, 0.98f) : FLinearColor(0.32f, 0.08f, 0.06f, 0.96f), Bx, By, Bw, Bh);
			DrawRect(Danger, Bx, By, 3.5f, Bh);
			DrawRect(Danger, Bx, By, Bw, 1.0f);
			DrawRect(Danger, Bx, By + Bh - 1.0f, Bw, 1.0f);
			DrawText(Options[Index], Primary, Bx + 14.0f, By + (Bh - Font->GetMaxCharHeight() * Scale * 0.72f) * 0.45f, Font, Scale * 0.72f);
		}
		else
		{
			FProximaFrontendLayout::DrawHeliosButton(*this, *Font, Bx, By, Bw, Bh,
				Options[Index], Scale * 0.72f, bSelected, bHovered, Index == 0, true, false);
		}
		PauseMenuButtonBounds.Add(Bounds);
		By += Bh + 10.0f * Scale;
	}
	if (!PauseMenuFeedback.IsEmpty())
	{
		DrawText(PauseMenuFeedback, Amber, CardX + 22.0f, By + 4.0f, SmallFont, Scale * 0.88f);
	}
	DrawText(TEXT("Click or [Enter] Confirm   |   [Esc] Resume Raid"),
		Muted, CardX + 22.0f, CardY + CardH - 28.0f * Scale, SmallFont, Scale * 0.82f);

	if (bPauseMenuShowControls)
	{
		const float CtrlX = CardX + CardW + W * 0.025f;
		const float CtrlW = W * 0.37f;
		FProximaFrontendLayout::DrawHeliosPanel(*this, CtrlX, CardY, CtrlW, CardH, GlassBg, Hairline, Cyan, true);
		DrawText(TEXT("CONTROLS REFERENCE"), Cyan, CtrlX + 20.0f, CardY + 18.0f * Scale, Font, Scale * 0.84f);
		DrawRect(Hairline, CtrlX + 18.0f, CardY + 50.0f * Scale, CtrlW - 36.0f, 1.0f);
		const TCHAR* BindLines[] = {
			TEXT("WASD / L-Stick  —  Move   |   Mouse / R-Stick  —  Look"),
			TEXT("Shift / L3  —  Run        |   Alt  —  Walk"),
			TEXT("C / B  —  Crouch          |   Z / Ctrl  —  Prone / Crawl"),
			TEXT("Space / A  —  Stand       |   E / X  —  Interact / Talk"),
			TEXT("LMB / RT  —  Fire         |   R / Hold X  —  Reload"),
			TEXT("L / D-Up  —  Handlamp     |   H / D-Down  —  Seal Patch"),
			TEXT("V  —  Voice Channel       |   Tab / View  —  Loot"),
			TEXT("F1 / Start  —  Settings   |   Esc / B  —  Pause / Back")
		};
		float Cy = CardY + 64.0f * Scale;
		const float Step = FMath::Min(34.0f * Scale, (CardH - 80.0f * Scale) / static_cast<float>(UE_ARRAY_COUNT(BindLines)));
		for (int32 i = 0; i < UE_ARRAY_COUNT(BindLines); ++i)
		{
			if (i % 2 == 0)
			{
				DrawRect(FLinearColor(0.024f, 0.055f, 0.082f, 0.72f), CtrlX + 14.0f, Cy - 3.0f, CtrlW - 28.0f, Step - 2.0f);
			}
			DrawText(BindLines[i], Primary, CtrlX + 20.0f, Cy + 2.0f, SmallFont, Scale * 0.86f);
			Cy += Step;
		}
	}
}

void AProximaRaidHUD::DrawLoadingFallbackBanner(UCanvas& InCanvas)
{
	UGameInstance* GI = GetGameInstance();
	const UProximaLoadingScreenSubsystem* Loading = GI ? GI->GetSubsystem<UProximaLoadingScreenSubsystem>() : nullptr;
	FString SectorTitle;
	FString Briefing;
	FString ControlsHint;
	if (!Loading || !Loading->GetActiveFallbackBanner(SectorTitle, Briefing, ControlsHint))
	{
		return;
	}
	UFont* MedFont = GEngine && GEngine->GetMediumFont() ? GEngine->GetMediumFont() : (GEngine ? GEngine->GetSmallFont() : nullptr);
	UFont* SmallFont = GEngine ? GEngine->GetSmallFont() : MedFont;
	if (!MedFont || !SmallFont)
	{
		return;
	}
	const float W = InCanvas.SizeX;
	const float H = InCanvas.SizeY;
	const float Scale = FMath::Clamp(H / 900.0f, 0.68f, 1.15f);
	const float BannerH = 104.0f * Scale;
	const float BannerY = H * 0.42f;
	DrawRect(FLinearColor(0.010f, 0.016f, 0.022f, 0.94f), 0.0f, BannerY, W, BannerH);
	DrawRect(FLinearColor(0.95f, 0.63f, 0.24f, 1.0f), 0.0f, BannerY, W, 3.0f);
	DrawRect(FLinearColor(0.32f, 0.78f, 0.90f, 1.0f), 0.0f, BannerY + BannerH - 2.0f, W, 2.0f);
	DrawText(FString::Printf(TEXT("TRANSIT  //  %s"), *SectorTitle), FLinearColor(0.95f, 0.63f, 0.24f, 1.0f),
		W * 0.08f, BannerY + 12.0f * Scale, MedFont, Scale * 0.85f);
	DrawText(Briefing, FLinearColor(0.92f, 0.96f, 0.96f, 1.0f), W * 0.08f, BannerY + 46.0f * Scale, SmallFont, Scale * 0.95f);
	DrawText(ControlsHint, FLinearColor(0.45f, 0.80f, 0.88f, 1.0f), W * 0.08f, BannerY + 72.0f * Scale, SmallFont, Scale * 0.85f);
}

void AProximaRaidHUD::DrawLootView(UCanvas& InCanvas)
{
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	UFont* MedFont = GEngine && GEngine->GetMediumFont() ? GEngine->GetMediumFont() : Font;
	if (!Font || !MedFont) { return; }

	const float W = InCanvas.SizeX;
	const float H = InCanvas.SizeY;
	const float Scale = FMath::Clamp(H / 900.0f, 0.72f, 1.18f);
	const FLinearColor Primary(0.945f, 0.961f, 0.976f, 1.0f);
	const FLinearColor Muted(0.580f, 0.680f, 0.745f, 1.0f);
	const FLinearColor Emerald(0.220f, 0.878f, 0.557f, 1.0f);
	const FLinearColor Cyan(0.294f, 0.886f, 0.961f, 1.0f);
	const FLinearColor Amber(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor GlassBg(0.039f, 0.090f, 0.133f, 0.95f);
	const FLinearColor Hairline(0.129f, 0.259f, 0.322f, 0.92f);

	LootHitRegions.Reset();
	LootCanvasSize = FVector2D(W, H);

	const float PanelW = FMath::Clamp(W * 0.45f, 400.0f, 600.0f);
	const float MaxPanelH = FMath::Min(H * 0.88f,
		H * 0.92f - (Captions ? Captions->GetReservedHeight(InCanvas) : 0.0f));
	const float PanelX = W - PanelW - 24.0f;
	const float PanelY = H * 0.05f;

	FProximaFrontendLayout::DrawHeliosPanel(*this, PanelX, PanelY, PanelW, MaxPanelH, GlassBg, Hairline, Emerald, true);

	float Cy = PanelY + 14.0f * Scale;
	auto DrawLocalizedLootLine = [this](FString Line, const FLinearColor& Color, float X, float YPos, UFont* InFont, float InScale)
	{
		Line = LocalizeRaidHudText(this, Line);
		DrawText(Line, Color, X, YPos, InFont, InScale);
	};
	DrawLocalizedLootLine(TEXT("LOOT - LAST SERVER VIEW"), Emerald, PanelX + 16.0f, Cy, MedFont, Scale * 0.78f);

	// Top-right sleek CLOSE button
	const float TopCloseW = 92.0f * Scale;
	const float TopCloseH = 28.0f * Scale;
	const float TopCloseX = PanelX + PanelW - TopCloseW - 14.0f;
	const float TopCloseY = Cy - 2.0f;
	const FBox2D TopCloseBox(FVector2D(TopCloseX, TopCloseY), FVector2D(TopCloseX + TopCloseW, TopCloseY + TopCloseH));
	FProximaFrontendLayout::DrawHeliosButton(*this, *Font, TopCloseX, TopCloseY, TopCloseW, TopCloseH,
		TEXT("CLOSE"), Scale * 0.84f, false, IsCanvasBoxHovered(TopCloseBox), false, true, true);
	LootHitRegions.Add({ TopCloseBox, 3, INDEX_NONE });

	Cy += 30.0f * Scale;
	DrawText(TEXT("Click any item to claim  |  Scroll / Arrows: Select  |  Tab / Esc: Close"), Muted, PanelX + 16.0f, Cy, Font, Scale * 0.82f);
	Cy += 22.0f * Scale;
	DrawRect(Hairline, PanelX + 14.0f, Cy, PanelW - 28.0f, 1.0f);
	Cy += 8.0f * Scale;

	TArray<FProximaLootViewItem> Items;
	const bool bHasSnapshot = GetLootSnapshot(Items);
	int32 SelectedIndex = INDEX_NONE;
	if (!bHasSnapshot)
	{
		SelectedLootItemId.Invalidate();
		DrawLocalizedLootLine(TEXT("No current view. Close and search again."), Muted, PanelX + 16.0f, Cy, Font, Scale * 0.95f);
		Cy += 28.0f * Scale;
	}
	else if (Items.IsEmpty())
	{
		SelectedLootItemId.Invalidate();
		DrawLocalizedLootLine(TEXT("No items in the last server view."), Muted, PanelX + 16.0f, Cy, Font, Scale * 0.95f);
		Cy += 28.0f * Scale;
	}
	else
	{
		SelectedIndex = Items.IndexOfByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == SelectedLootItemId; });
		const int32 First = SelectedIndex == INDEX_NONE ? 0 : (SelectedIndex / 6) * 6;
		const int32 End = FMath::Min(First + 6, Items.Num());
		DrawLocalizedLootLine(FString::Printf(TEXT("Items %d-%d of %d"), First + 1, End, Items.Num()),
			Cyan, PanelX + 16.0f, Cy, Font, Scale * 0.90f);
		Cy += 22.0f * Scale;

		const float RowH = 54.0f * Scale;
		const float RowX = PanelX + 14.0f;
		const float RowW = PanelW - 28.0f;
		const float BottomReserve = 152.0f * Scale;
		for (int32 Index = First; Index < End && Cy + RowH < PanelY + MaxPanelH - BottomReserve; ++Index)
		{
			const FProximaLootViewItem& Item = Items[Index];
			const bool bSelected = Index == SelectedIndex;
			const FBox2D RowBox(FVector2D(RowX, Cy), FVector2D(RowX + RowW, Cy + RowH));
			const bool bHovered = IsCanvasBoxHovered(RowBox);

			if (bHovered || bSelected)
			{
				const FLinearColor GlowCol = bSelected
					? FLinearColor(Emerald.R, Emerald.G, Emerald.B, bHovered ? 0.28f : 0.16f)
					: FLinearColor(Cyan.R, Cyan.G, Cyan.B, 0.20f);
				DrawRect(GlowCol, RowX - 2.0f, Cy - 2.0f, RowW + 4.0f, RowH + 4.0f);
			}
			DrawRect(bSelected ? FLinearColor(0.055f, 0.215f, 0.195f, 0.96f)
				: bHovered ? FLinearColor(0.070f, 0.175f, 0.240f, 0.96f)
				: FLinearColor(0.032f, 0.068f, 0.098f, 0.94f),
				RowX, Cy, RowW, RowH);
			DrawRect(bSelected ? Emerald : (bHovered ? Cyan : Hairline), RowX, Cy, RowW, 1.0f);
			DrawRect(bSelected ? Emerald : (bHovered ? Cyan : Hairline), RowX, Cy + RowH - 1.0f, RowW, 1.0f);
			DrawRect(bSelected ? Emerald : (bHovered ? Cyan : Hairline), RowX, Cy, bSelected || bHovered ? 3.5f : 2.5f, RowH);

			const FString DefText = Item.DefinitionId.ToString();
			UTexture2D* Icon = FrontendIconRegistry
				? FrontendIconRegistry->ResolveForRaidDefinition(Item.DefinitionId) : nullptr;
			if (!Icon && FrontendIconRegistry)
			{
				Icon = FrontendIconRegistry->ResolveExtendedItemIcon(DefText);
			}
			const float IconH = RowH - 10.0f;
			const float TexAspect = (IsValid(Icon) && Icon->GetSizeY() > 0)
				? FMath::Clamp(static_cast<float>(Icon->GetSizeX()) / static_cast<float>(Icon->GetSizeY()), 1.0f, 1.85f)
				: 1.0f;
			const float IconW = FMath::Min(RowW * 0.24f, IconH * TexAspect);
			FProximaFrontendLayout::DrawAspectFitItemIcon(*this, *Font, Icon, DefText, FString(),
				RowX + 8.0f, Cy + 5.0f, IconW, IconH);

			const float TextX = RowX + 16.0f + IconW;
			const FString FriendlyName = UProximaFrontendIconRegistry::FriendlyShipboardDisplayName(Item.DefinitionId);
			DrawText(FriendlyName.Left(40),
				bSelected ? Emerald : Primary, TextX, Cy + 7.0f * Scale, MedFont, Scale * 0.62f);
			const FString Cat = UProximaFrontendIconRegistry::FriendlyShipboardCategory(DefText).ToUpper();
			DrawText(FString::Printf(TEXT("QTY x%d   |   %s"), Item.Quantity, Cat.IsEmpty() ? TEXT("ITEM") : *Cat),
				bSelected || bHovered ? Cyan : Muted, TextX, Cy + 30.0f * Scale, Font, Scale * 0.84f);

			if (bHovered || bSelected)
			{
				DrawText(TEXT("CLAIM ->"), Emerald, RowX + RowW - 76.0f * Scale, Cy + 18.0f * Scale, Font, Scale * 0.84f);
			}

			LootHitRegions.Add({ RowBox, 0, Index });
			Cy += RowH + 6.0f * Scale;
		}
		if (SelectedIndex == INDEX_NONE)
		{
			DrawText(LocalizeRaidHudText(this, TEXT("Select an item before taking.")), Amber, PanelX + 16.0f, Cy, Font, Scale * 0.88f);
			Cy += 20.0f * Scale;
		}
	}

	// Action buttons bar: CLAIM SELECTED | CLAIM ALL | CLOSE
	const float ActionH = FMath::Max(34.0f, 38.0f * Scale);
	const float ActionY = PanelY + MaxPanelH - ActionH - 14.0f * Scale;
	const float ActionGap = 8.0f;
	const float ActionTotalW = PanelW - 28.0f;
	const float ClaimSelW = ActionTotalW * 0.42f;
	const float ClaimAllW = ActionTotalW * 0.34f;
	const float CloseBtnW = ActionTotalW - ClaimSelW - ClaimAllW - ActionGap * 2.0f;
	const float BtnStartX = PanelX + 14.0f;

	const bool bCanClaimSelected = bHasSnapshot && SelectedIndex != INDEX_NONE && !PendingLootOperationId.IsValid();
	const bool bCanClaimAll = bHasSnapshot && !Items.IsEmpty() && !PendingLootOperationId.IsValid();

	const FBox2D ClaimSelBox(FVector2D(BtnStartX, ActionY), FVector2D(BtnStartX + ClaimSelW, ActionY + ActionH));
	FProximaFrontendLayout::DrawHeliosButton(*this, *Font, BtnStartX, ActionY, ClaimSelW, ActionH,
		TEXT("CLAIM SELECTED"), Scale * 0.86f, false, bCanClaimSelected && IsCanvasBoxHovered(ClaimSelBox),
		bCanClaimSelected, bCanClaimSelected, true);
	if (bCanClaimSelected)
	{
		LootHitRegions.Add({ ClaimSelBox, 1, INDEX_NONE });
	}

	const float ClaimAllX = BtnStartX + ClaimSelW + ActionGap;
	const FBox2D ClaimAllBox(FVector2D(ClaimAllX, ActionY), FVector2D(ClaimAllX + ClaimAllW, ActionY + ActionH));
	FProximaFrontendLayout::DrawHeliosButton(*this, *Font, ClaimAllX, ActionY, ClaimAllW, ActionH,
		TEXT("CLAIM ALL"), Scale * 0.86f, false, bCanClaimAll && IsCanvasBoxHovered(ClaimAllBox),
		false, bCanClaimAll, true);
	if (bCanClaimAll)
	{
		LootHitRegions.Add({ ClaimAllBox, 2, INDEX_NONE });
	}

	const float CloseX = ClaimAllX + ClaimAllW + ActionGap;
	const FBox2D CloseBox(FVector2D(CloseX, ActionY), FVector2D(CloseX + CloseBtnW, ActionY + ActionH));
	FProximaFrontendLayout::DrawHeliosButton(*this, *Font, CloseX, ActionY, CloseBtnW, ActionH,
		TEXT("CLOSE"), Scale * 0.86f, false, IsCanvasBoxHovered(CloseBox), false, true, true);
	LootHitRegions.Add({ CloseBox, 3, INDEX_NONE });

	const FString FooterState = PendingLootOperationId.IsValid()
		? (bLootRetrySnapshotReady ? TEXT("Enter / South: retry the same operation.")
			: bLootTakeRetryable ? TEXT("Close loot, search the original source, then reopen to retry.")
			: TEXT("Waiting for server confirmation."))
		: TEXT("Take is rechecked by the server.");
	DrawText(LocalizeRaidHudText(this, FooterState), Cyan, PanelX + 16.0f, Cy + 4.0f, Font, Scale * 0.86f);
	Cy += 22.0f * Scale;
	if (!LastLootFeedback.IsEmpty())
	{
		DrawText(LocalizeRaidHudText(this, LastLootFeedback), Amber, PanelX + 16.0f, Cy, Font, Scale * 0.86f);
		Cy += 22.0f * Scale;
	}

	TArray<FProximaLootRecoveryUpdate> Updates;
	if (GetLootRecoveryUpdates(Updates) && !Updates.IsEmpty() && Cy + 48.0f < ActionY - 6.0f)
	{
		const int32 LastPage = FMath::Max(0, (Updates.Num() - 1) / 2);
		LootRecoveryOffset = FMath::Clamp(LootRecoveryOffset, 0, LastPage);
		const int32 First = LootRecoveryOffset * 2;
		DrawText(LocalizeRaidHudText(this, FString::Printf(TEXT("RECOVERY %d-%d / %d  (Left/Right: page)"),
			First + 1, FMath::Min(First + 2, Updates.Num()), Updates.Num())),
			Amber, PanelX + 16.0f, Cy, Font, Scale * 0.84f);
		if (LastPage > 0)
		{
			const float PBtnW = 54.0f * Scale;
			const float PBtnH = 20.0f * Scale;
			const float NextX = PanelX + PanelW - PBtnW - 14.0f;
			const float PrevX = NextX - PBtnW - 6.0f;
			const FBox2D PrevBox(FVector2D(PrevX, Cy - 2.0f), FVector2D(PrevX + PBtnW, Cy - 2.0f + PBtnH));
			const FBox2D NextBox(FVector2D(NextX, Cy - 2.0f), FVector2D(NextX + PBtnW, Cy - 2.0f + PBtnH));
			FProximaFrontendLayout::DrawHeliosButton(*this, *Font, PrevX, Cy - 2.0f, PBtnW, PBtnH,
				TEXT("<"), Scale * 0.80f, false, LootRecoveryOffset > 0 && IsCanvasBoxHovered(PrevBox), false, LootRecoveryOffset > 0, true);
			FProximaFrontendLayout::DrawHeliosButton(*this, *Font, NextX, Cy - 2.0f, PBtnW, PBtnH,
				TEXT(">"), Scale * 0.80f, false, LootRecoveryOffset < LastPage && IsCanvasBoxHovered(NextBox), false, LootRecoveryOffset < LastPage, true);
			if (LootRecoveryOffset > 0) { LootHitRegions.Add({ PrevBox, 4, INDEX_NONE }); }
			if (LootRecoveryOffset < LastPage) { LootHitRegions.Add({ NextBox, 5, INDEX_NONE }); }
		}
		Cy += 20.0f * Scale;
		for (int32 Index = First; Index < FMath::Min(First + 2, Updates.Num()) && Cy + 20.0f < ActionY - 6.0f; ++Index)
		{
			const FProximaLootRecoveryUpdate& Update = Updates[Index];
			const TCHAR* State = Update.Status == EProximaLootRecoveryStatus::Pending ? TEXT("pending") :
				Update.Status == EProximaLootRecoveryStatus::Committed ? TEXT("committed") :
				Update.Status == EProximaLootRecoveryStatus::Rejected ? TEXT("rejected") : TEXT("conflict; reconciliation required");
			DrawText(FString::Printf(TEXT("Op %s: %s (%s)"),
				*Update.OperationId.ToString().Left(8), State,
				Update.Reason.IsNone() ? TEXT("no reason") : *Update.Reason.ToString()),
				Muted, PanelX + 16.0f, Cy, Font, Scale * 0.80f);
			Cy += 18.0f * Scale;
		}
	}
}
