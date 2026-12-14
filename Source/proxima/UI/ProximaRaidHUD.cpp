#include "UI/ProximaRaidHUD.h"
#include "AI/ProximaCivilianActor.h"

#include "Combat/ProximaHealthComponent.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Components/InputComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "UI/ProximaGraphicsSettingsMenu.h"
#include "UI/ProximaFrontendIcons.h"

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
		}
	}

	if (const UProximaHealthComponent* Health = Pawn->FindComponentByClass<UProximaHealthComponent>())
	{
		if (IsValid(Health) && Health->GetOwner() == Pawn && Health->IsRegistered() && Health->HasBegunPlay())
		{
			Status.bHasHealth = true;
			Status.Health = Health->GetHealth();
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

AProximaRaidHUD::AProximaRaidHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	GraphicsSettingsMenu = CreateDefaultSubobject<UProximaGraphicsSettingsMenu>(TEXT("GraphicsSettingsMenu"));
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
	if (Result == TEXT("Cadence")) return TEXT("Last weapon action: not ready");
	if (Result == TEXT("Reloading")) return TEXT("Last weapon action: reloading");
	if (Result == TEXT("NoReserve")) return TEXT("Last weapon action: no reserve ammunition");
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
	if (GraphicsSettingsMenu)
	{
		GraphicsSettingsMenu->OnLootViewClosed();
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
}

void AProximaRaidHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshPrimaryMenuInput();
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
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
	RemovePrimaryMenuInput();
	ClearFrontendData();
	CloseLootView();
	Super::EndPlay(EndPlayReason);
}

void AProximaRaidHUD::DrawHUD()
{
	Super::DrawHUD();
	RefreshPrimaryMenuInput();
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	RefreshWeaponBinding();
	if (!Canvas || !GEngine || !GEngine->GetSmallFont() || !PlayerOwner || !PlayerOwner->IsLocalController())
	{
		return;
	}

	if (IsPrimaryMenuContext())
	{
		DrawPrimaryMenu();
		if (GraphicsSettingsMenu && !bLootViewOpen)
		{
			GraphicsSettingsMenu->Draw(*this, *Canvas);
		}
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
	if (!Status.ExtractionHintText().IsEmpty())
	{
		Y += LineHeight;
		DrawText(Status.ExtractionHintText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	Y += LineHeight;
	DrawText(Status.HealthText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	Y += LineHeight;
	DrawText(Status.WeaponText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	if (!Status.ReloadResolutionText().IsEmpty())
	{
		Y += LineHeight;
		DrawText(Status.ReloadResolutionText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
	Y += LineHeight;
	DrawText(Status.StanceText(), FLinearColor::White, X, Y, GEngine->GetSmallFont());
	if (Status.bLocalViewUnavailable)
	{
		Y += LineHeight;
		DrawText(TEXT("Local view unavailable. Move clear; interaction or firing may be blocked."),
			FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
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
			bLootRetrySnapshotReady = false;
		}
		else
		{
			LootSnapshotItems = SnapshotItems;
		}
		const FString Prompt = Interaction->GetInteractionPrompt().ToString();
		if (!Prompt.IsEmpty())
		{
			DrawText(FString::Printf(TEXT("Interact: %s (local target; server checks)"), *Prompt.Left(160)),
				FLinearColor::White, X, Y, GEngine->GetSmallFont());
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
	Y += LineHeight;
	DrawText(FProximaRaidHUDStatus::ProviderReadinessText(GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr),
		FLinearColor::White, X, Y, GEngine->GetSmallFont());
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	if (GetLootRecoveryUpdates(RecoveryUpdates) && !RecoveryUpdates.IsEmpty())
	{
		Y += LineHeight;
		DrawText(FString::Printf(TEXT("Loot recovery: %d update(s); open loot to review"), RecoveryUpdates.Num()),
			FLinearColor::White, X, Y, GEngine->GetSmallFont());
	}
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
	Lines.Add(PendingLootOperationId.IsValid()
		? (bLootRetrySnapshotReady ? TEXT("Enter / South: retry the same operation.")
			: bLootTakeRetryable ? TEXT("Close loot, search the original source, then reopen to retry.")
			: TEXT("Waiting for server confirmation."))
		: TEXT("Take is rechecked by the server."));
	if (!LastLootFeedback.IsEmpty()) { Lines.Add(LastLootFeedback); }
	TArray<FProximaLootRecoveryUpdate> Updates;
	if (GetLootRecoveryUpdates(Updates) && !Updates.IsEmpty())
	{
		const int32 LastPage = FMath::Max(0, (Updates.Num() - 1) / 2);
		LootRecoveryOffset = FMath::Clamp(LootRecoveryOffset, 0, LastPage);
		const int32 First = LootRecoveryOffset * 2;
		Lines.Add(FString::Printf(TEXT("RECOVERY %d-%d / %d  (Left/Right: page)"),
			First + 1, FMath::Min(First + 2, Updates.Num()), Updates.Num()));
		for (int32 Index = First; Index < FMath::Min(First + 2, Updates.Num()); ++Index)
		{
			const FProximaLootRecoveryUpdate& Update = Updates[Index];
			const TCHAR* State = Update.Status == EProximaLootRecoveryStatus::Pending ? TEXT("pending") :
				Update.Status == EProximaLootRecoveryStatus::Committed ? TEXT("committed") :
				Update.Status == EProximaLootRecoveryStatus::Rejected ? TEXT("rejected") : TEXT("conflict; reconciliation required");
			Lines.Add(FString::Printf(TEXT("Operation %s"), *Update.OperationId.ToString()));
			Lines.Add(FString::Printf(TEXT("Item %s: %s (%s)"), *Update.ItemId.ToString(), State,
				Update.Reason.IsNone() ? TEXT("no reason supplied") : *Update.Reason.ToString()));
		}
	}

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
