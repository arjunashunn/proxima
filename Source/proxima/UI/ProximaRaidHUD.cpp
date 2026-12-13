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

void AProximaRaidHUD::HandleLootSearchResult(AProximaLootSource* Target, bool bAccepted, const TArray<FProximaInventoryItem>& Items)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	LastLootFeedback = bAccepted ? TEXT("Last loot search: accepted") : TEXT("Last loot search: unavailable");
}

void AProximaRaidHUD::HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason)
{
	if (!BoundInteraction.IsValid() || BoundInteraction.Get() != GetLocalInteraction())
	{
		ClearInteractionBinding();
		return;
	}
	LastLootFeedback = bAccepted ? TEXT("Last loot take: accepted") : TEXT("Last loot take: unavailable");
}

void AProximaRaidHUD::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
}

void AProximaRaidHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearThreatWarningBinding();
	ClearInteractionBinding();
	Super::EndPlay(EndPlayReason);
}

void AProximaRaidHUD::DrawHUD()
{
	Super::DrawHUD();
	RefreshThreatWarningBinding();
	RefreshInteractionBinding();
	if (!Canvas || !GEngine || !GEngine->GetSmallFont() || !PlayerOwner || !PlayerOwner->IsLocalController())
	{
		return;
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
}
