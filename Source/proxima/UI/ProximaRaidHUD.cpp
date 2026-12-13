#include "UI/ProximaRaidHUD.h"

#include "Combat/ProximaHealthComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "UI/ProximaGraphicsSettingsMenu.h"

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
	if (!IsValid(Pawn))
	{
		return Status;
	}

	if (const UProximaExtractionComponent* Extraction = Pawn->FindComponentByClass<UProximaExtractionComponent>())
	{
		Status.bHasExtractionState = true;
		Status.ExtractionState = Extraction->ExtractionState;
	}

	if (const UProximaHealthComponent* Health = Pawn->FindComponentByClass<UProximaHealthComponent>())
	{
		Status.bHasHealth = true;
		Status.Health = Health->GetHealth();
		Status.bEliminated = Health->IsEliminated();
	}

	if (Pawn->IsLocallyControlled() && Pawn->GetController() == Controller)
	{
		if (const UProximaWeaponComponent* Weapon = Pawn->FindComponentByClass<UProximaWeaponComponent>())
		{
			if (Weapon->GetOwner() == Pawn)
			{
				const int32 LoadedAmmo = FMath::Max(0, Weapon->GetLoadedAmmo());
				switch (Weapon->GetWeaponState())
				{
				case EProximaWeaponState::Unconfigured:
					Status.WeaponStatus = TEXT("Weapon: awaiting state");
					break;
				case EProximaWeaponState::Ready:
					Status.WeaponStatus = LoadedAmmo > 0
						? FString::Printf(TEXT("Weapon: ready (%d loaded)"), LoadedAmmo)
						: TEXT("Weapon: empty (0 loaded)");
					break;
				case EProximaWeaponState::Reloading:
					Status.WeaponStatus = FString::Printf(TEXT("Weapon: reloading (%d loaded)"), LoadedAmmo);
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
	case EProximaExtractionState::Starting: return TEXT("Extraction: starting");
	case EProximaExtractionState::Holding: return TEXT("Extraction: holding");
	case EProximaExtractionState::Complete: return TEXT("Extraction: complete");
	case EProximaExtractionState::Cancelled: return TEXT("Extraction: cancelled");
	default: return TEXT("Extraction: unknown");
	}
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

AProximaRaidHUD::AProximaRaidHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	GraphicsSettingsMenu = CreateDefaultSubobject<UProximaGraphicsSettingsMenu>(TEXT("GraphicsSettingsMenu"));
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
}

void AProximaRaidHUD::ClearInteractionBinding()
{
	if (UProximaInteractionComponent* Interaction = BoundInteraction.Get())
	{
		Interaction->OnInteractionResult.RemoveDynamic(this, &AProximaRaidHUD::HandleInteractionResult);
		Interaction->OnLootSearchResult.RemoveDynamic(this, &AProximaRaidHUD::HandleLootSearchResult);
		Interaction->OnLootTakeResult.RemoveDynamic(this, &AProximaRaidHUD::HandleLootTakeResult);
	}
	BoundInteraction.Reset();
	LastInteractionFeedback.Reset();
	LastLootFeedback.Reset();
	LootSnapshotItems.Reset();
	LootSnapshotTarget.Reset();
	SelectedLootItemId.Invalidate();
	PendingLootOperationId.Invalidate();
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

	if (Result == TEXT("Accepted")) LastWeaponFeedback = TEXT("Last weapon action: accepted");
	else if (Result == TEXT("ReloadStarted")) LastWeaponFeedback = TEXT("Last weapon action: reload started");
	else if (Result == TEXT("ReloadCompleted")) LastWeaponFeedback = TEXT("Last weapon action: reload completed");
	else if (Result == TEXT("ReloadCancelled")) LastWeaponFeedback = TEXT("Last weapon action: reload cancelled");
	else if (Result == TEXT("Empty")) LastWeaponFeedback = TEXT("Last weapon action: empty");
	else if (Result == TEXT("Cadence")) LastWeaponFeedback = TEXT("Last weapon action: not ready");
	else if (Result == TEXT("Reloading")) LastWeaponFeedback = TEXT("Last weapon action: reloading");
	else if (Result == TEXT("NoReserve")) LastWeaponFeedback = TEXT("Last weapon action: no reserve ammunition");
	else if (Result == TEXT("Disabled") || Result == TEXT("Unconfigured") || Result == TEXT("AttackerUnavailable"))
	{
		LastWeaponFeedback = TEXT("Last weapon action: unavailable");
	}
	else
	{
		LastWeaponFeedback = TEXT("Last weapon action: not accepted");
	}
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
	return DispatchLootTake(ItemIndex, FGuid::NewGuid());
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

void AProximaRaidHUD::ToggleLootView()
{
	if (bLootViewOpen)
	{
		CloseLootView();
		return;
	}
	bLootViewOpen = true;
	SelectedLootItemId.Invalidate();
	TArray<FProximaLootViewItem> Items;
	if (GetLootSnapshot(Items) && !Items.IsEmpty())
	{
		SelectedLootItemId = Items[0].ItemId;
	}
}

void AProximaRaidHUD::CloseLootView()
{
	bLootViewOpen = false;
	SelectedLootItemId.Invalidate();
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
	if (!bLootViewOpen || PendingLootOperationId.IsValid())
	{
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
	PendingLootOperationId = FGuid::NewGuid();
	const FGuid OperationId = PendingLootOperationId;
	LastLootFeedback = TEXT("Take requested; awaiting server.");
	if (!DispatchLootTake(Index, OperationId))
	{
		PendingLootOperationId.Invalidate();
		SelectedLootItemId.Invalidate();
		LastLootFeedback = TEXT("Loot view expired. Close and search again.");
	}
}

void AProximaRaidHUD::HandleInteractionResult(AActor* Target, EProximaInteractionResult Result)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	switch (Result)
	{
	case EProximaInteractionResult::Success: LastInteractionFeedback = TEXT("Last interaction: completed"); break;
	case EProximaInteractionResult::InvalidTarget: LastInteractionFeedback = TEXT("Last interaction: no valid target"); break;
	case EProximaInteractionResult::OutOfRange: LastInteractionFeedback = TEXT("Last interaction: out of range"); break;
	case EProximaInteractionResult::LineOfSightBlocked: LastInteractionFeedback = TEXT("Last interaction: blocked"); break;
	case EProximaInteractionResult::Unavailable: LastInteractionFeedback = TEXT("Last interaction: unavailable"); break;
	case EProximaInteractionResult::Unauthorized: LastInteractionFeedback = TEXT("Last interaction: not permitted"); break;
	case EProximaInteractionResult::DuplicateRequest: LastInteractionFeedback = TEXT("Last interaction: duplicate request"); break;
	default: LastInteractionFeedback = TEXT("Last interaction: unknown result"); break;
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
		LastLootFeedback = TEXT("Loot snapshot: server-confirmed; take revalidates");
		return;
	}
	if (!Target || LootSnapshotTarget.Get() == Target || !bCurrentAtServerResponse)
	{
		LootSnapshotItems.Reset();
		LootSnapshotTarget.Reset();
		SelectedLootItemId.Invalidate();
		PendingLootOperationId.Invalidate();
	}
	LastLootFeedback = bAccepted && bCurrentAtServerResponse ? TEXT("Last loot search: no current view") : TEXT("Last loot search: unavailable");
}

void AProximaRaidHUD::HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	if (PendingLootOperationId.IsValid() && PendingLootOperationId != OperationId)
	{
		return;
	}
	if (PendingLootOperationId.IsValid())
	{
		PendingLootOperationId.Invalidate();
	}
	LastLootFeedback = bAccepted ? TEXT("Last loot take: accepted") : TEXT("Last loot take: unavailable");
}

void AProximaRaidHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
}

void AProximaRaidHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearThreatWarningBinding();
	ClearInteractionBinding();
	ClearWeaponBinding();
	CloseLootView();
	Super::EndPlay(EndPlayReason);
}

void AProximaRaidHUD::DrawHUD()
{
	Super::DrawHUD();
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
	if (!Canvas || !GEngine || !GEngine->GetSmallFont() || !PlayerOwner || !PlayerOwner->IsLocalController())
	{
		return;
	}

	if (GraphicsSettingsMenu && !bLootViewOpen)
	{
		GraphicsSettingsMenu->Draw(*this, *Canvas);
	}
	const FProximaRaidHUDStatus Status = FProximaRaidHUDStatus::ReadLocal(PlayerOwner);
	const float X = 24.0f;
	float Y = 24.0f;
	const float LineHeight = GEngine->GetSmallFont()->GetMaxCharHeight() + 4.0f;
	DrawText(Status.RaidText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	Y += LineHeight;
	DrawText(Status.ExtractionText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	Y += LineHeight;
	DrawText(Status.HealthText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	Y += LineHeight;
	DrawText(Status.WeaponText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	if (!LastWeaponFeedback.IsEmpty())
	{
		Y += LineHeight;
		DrawText(LastWeaponFeedback, FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	if (bThreatWarningActive)
	{
		Y += LineHeight;
		const FString WarningText(TEXT("WARNING: Threat detected"));
		float Width = 0.0f;
		float Height = 0.0f;
		Canvas->StrLen(GEngine->GetSmallFont(), WarningText, Width, Height);
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.9f), X - 4.0f, Y - 2.0f, Width + 8.0f, Height + 4.0f);
		DrawText(WarningText, FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	Y += LineHeight;
	if (const UProximaInteractionComponent* Interaction = BoundInteraction.Get())
	{
		AProximaLootSource* SnapshotTarget = nullptr;
		TArray<FProximaLootViewItem> SnapshotItems;
		if (!Interaction->GetServerConfirmedLootSnapshot(SnapshotTarget, SnapshotItems) || SnapshotTarget != LootSnapshotTarget.Get())
		{
			LootSnapshotItems.Reset();
			LootSnapshotTarget.Reset();
			SelectedLootItemId.Invalidate();
			PendingLootOperationId.Invalidate();
		}
		else
		{
			LootSnapshotItems = SnapshotItems;
		}
		const FString Prompt = Interaction->GetInteractionPrompt().ToString();
		if (!Prompt.IsEmpty())
		{
			DrawText(FString::Printf(TEXT("Interaction: %s"), *Prompt.Left(160)), FLinearColor::White, X, Y, GEngine->GetSmallFont());
		}
		else
		{
			DrawText(TEXT("Interaction: no prompt"), FLinearColor::White, X, Y, GEngine->GetSmallFont());
		}
	}
	else
	{
		DrawText(TEXT("Interaction: unavailable"), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	Y += LineHeight;
	DrawText(TEXT("Loot: interact to search; Tab / Back opens view"), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	if (!LastInteractionFeedback.IsEmpty())
	{
		Y += LineHeight;
		DrawText(LastInteractionFeedback, FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	if (!LastLootFeedback.IsEmpty())
	{
		Y += LineHeight;
		DrawText(LastLootFeedback, FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	if (bLootViewOpen) { DrawLootView(*Canvas); }
}

void AProximaRaidHUD::DrawLootView(UCanvas& InCanvas)
{
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	if (!Font) { return; }
	TArray<FString> Lines;
	Lines.Add(TEXT("LOOT - LAST SERVER VIEW"));
	Lines.Add(TEXT("Up/Down or D-pad: select"));
	Lines.Add(TEXT("Enter / South: request take"));
	Lines.Add(TEXT("Tab / Back / Esc / East: close"));
	TArray<FProximaLootViewItem> Items;
	if (!GetLootSnapshot(Items))
	{
		SelectedLootItemId.Invalidate();
		Lines.Add(TEXT("No current view. Close and search again."));
	}
	else if (Items.IsEmpty())
	{
		SelectedLootItemId.Invalidate();
		Lines.Add(TEXT("No items in the last server view."));
	}
	else
	{
		const int32 SelectedIndex = Items.IndexOfByPredicate([this](const FProximaLootViewItem& Item) { return Item.ItemId == SelectedLootItemId; });
		const int32 First = SelectedIndex == INDEX_NONE ? 0 : (SelectedIndex / 6) * 6;
		Lines.Add(FString::Printf(TEXT("Items %d-%d of %d"), First + 1, FMath::Min(First + 6, Items.Num()), Items.Num()));
		for (int32 Index = First; Index < FMath::Min(First + 6, Items.Num()); ++Index)
		{
			Lines.Add(FString::Printf(TEXT("%s %d. %s x%d"), Index == SelectedIndex ? TEXT(">") : TEXT(" "),
				Index + 1, *Items[Index].DefinitionId.ToString().Left(48), Items[Index].Quantity));
		}
		if (SelectedIndex == INDEX_NONE) { Lines.Add(TEXT("Select an item before taking.")); }
	}
	Lines.Add(PendingLootOperationId.IsValid() ? TEXT("Waiting for server response.") : TEXT("Take is rechecked by the server."));
	if (!LastLootFeedback.IsEmpty()) { Lines.Add(LastLootFeedback); }

	const float AvailableWidth = InCanvas.SizeX * 0.53f;
	const float AvailableHeight = InCanvas.SizeY * 0.9f;
	float MaxWidth = 0.0f;
	float LineHeight = 0.0f;
	for (const FString& Line : Lines)
	{
		float Width = 0.0f;
		float Height = 0.0f;
		GetTextSize(Line, Width, Height, Font);
		MaxWidth = FMath::Max(MaxWidth, Width);
		LineHeight = FMath::Max(LineHeight, Height);
	}
	if (MaxWidth <= 0.0f || LineHeight <= 0.0f || AvailableWidth <= 16.0f || AvailableHeight <= 16.0f) { return; }
	const float Scale = FMath::Min(1.0f, FMath::Min((AvailableWidth - 16.0f) / MaxWidth,
		(AvailableHeight - 16.0f) / (LineHeight * Lines.Num())));
	const float X = InCanvas.SizeX - AvailableWidth;
	const float Y = InCanvas.SizeY * 0.05f;
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.95f), X, Y, AvailableWidth, LineHeight * Scale * Lines.Num() + 16.0f);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		DrawText(Lines[Index], FLinearColor::White, X + 8.0f, Y + 8.0f + Index * LineHeight * Scale, Font, Scale);
	}
}
