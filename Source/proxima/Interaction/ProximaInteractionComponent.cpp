#include "Interaction/ProximaInteractionComponent.h"

#include "Interaction/ProximaInteractable.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Loot/ProximaLootSource.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

UProximaInteractionComponent::UProximaInteractionComponent()
	: MaxInteractionRange(0.0f)
	, InteractionTraceChannel(ECC_Visibility)
	, NextRequestId(1)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UProximaInteractionComponent::BeginPlay()
{
	Super::BeginPlay();
	LastRequestIds.Reset();
}

void UProximaInteractionComponent::SetInteractionTarget(AActor* Target)
{
	InteractionTarget = Target;
}

void UProximaInteractionComponent::RequestLootSearch()
{
	AProximaLootSource* Target = Cast<AProximaLootSource>(InteractionTarget.Get());
	if (!IsValid(Target) || NextLootRequestId == 0)
	{
		OnLootSearchResult.Broadcast(Target, false, TArray<FProximaInventoryItem>());
		return;
	}
	ServerRequestLootSearch(Target, NextLootRequestId++);
}

void UProximaInteractionComponent::RequestLootTake(FGuid ItemId, FGuid DestinationId, FGuid OperationId)
{
	AProximaLootSource* Target = Cast<AProximaLootSource>(InteractionTarget.Get());
	if (!IsValid(Target) || NextLootRequestId == 0)
	{
		OnLootTakeResult.Broadcast(OperationId, false, FName(TEXT("Unavailable")));
		return;
	}
	ServerRequestLootTake(Target, ItemId, DestinationId, OperationId, NextLootRequestId++);
}

bool UProximaInteractionComponent::AcceptLootRequestId(uint32 RequestId)
{
	if (RequestId == 0 || RequestId <= LastLootRequestId)
	{
		return false;
	}
	LastLootRequestId = RequestId;
	return true;
}

void UProximaInteractionComponent::SetLootRequestValidator(FProximaLootRequestValidator Validator)
{
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		LootRequestValidator = MoveTemp(Validator);
	}
}

bool UProximaInteractionComponent::CanProcessLootRequest(APawn* Pawn, uint32 RequestId)
{
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!AcceptLootRequestId(RequestId) || !GameMode || !GameMode->IsActiveParticipant(Pawn) ||
		!LootRequestValidator.IsBound())
	{
		return false;
	}
	return LootRequestValidator.Execute(Pawn) && IsValid(GameMode) && GameMode->IsActiveParticipant(Pawn);
}

bool UProximaInteractionComponent::IsTargetReachableOnServer(AActor* Target) const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return IsValid(Pawn) && Pawn->HasAuthority() && IsValid(Target) && Target->GetWorld() == Pawn->GetWorld() &&
		IsServerObservedTargetReachable(Target) && HasLineOfSight(Target);
}

void UProximaInteractionComponent::ServerRequestLootSearch_Implementation(AProximaLootSource* Target, uint32 RequestId)
{
	TArray<FProximaInventoryItem> Items;
	APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bAccepted = CanProcessLootRequest(Pawn, RequestId) &&
		IsTargetReachableOnServer(Target) && Target->SearchOnServer(Pawn, this, Items);
	ClientLootSearchResult(Target, bAccepted, Items);
}

void UProximaInteractionComponent::ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId,
	FGuid DestinationId, FGuid OperationId, uint32 RequestId)
{
	FName Reason(TEXT("Unavailable"));
	APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bAccepted = CanProcessLootRequest(Pawn, RequestId) &&
		IsTargetReachableOnServer(Target) && Target->TakeOnServer(Pawn, this, ItemId, DestinationId, OperationId, Reason);
	ClientLootTakeResult(OperationId, bAccepted, Reason);
}

void UProximaInteractionComponent::ClientLootSearchResult_Implementation(AProximaLootSource* Target, bool bAccepted,
	const TArray<FProximaInventoryItem>& Items)
{
	OnLootSearchResult.Broadcast(Target, bAccepted, Items);
}

void UProximaInteractionComponent::ClientLootTakeResult_Implementation(FGuid OperationId, bool bAccepted, FName Reason)
{
	OnLootTakeResult.Broadcast(OperationId, bAccepted, Reason);
}

void UProximaInteractionComponent::RequestInteraction()
{
	AActor* Target = InteractionTarget.Get();
	if (!IsValid(Target))
	{
		OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::InvalidTarget);
		return;
	}

	const uint32 RequestId = NextRequestId++;
	ServerRequestInteraction(Target, RequestId);
}

FText UProximaInteractionComponent::GetInteractionPrompt() const
{
	AActor* Target = InteractionTarget.Get();
	if (!IsValid(Target) || !Target->GetClass()->ImplementsInterface(UProximaInteractable::StaticClass()))
	{
		return FText::GetEmpty();
	}

	return IProximaInteractable::Execute_GetInteractionPrompt(Target);
}

bool UProximaInteractionComponent::ServerRequestInteraction_Validate(AActor* Target, uint32 RequestId)
{
	return IsValid(Target) && RequestId != 0;
}

void UProximaInteractionComponent::ServerRequestInteraction_Implementation(AActor* Target, uint32 RequestId)
{
	APawn* OwningPawn = Cast<APawn>(GetOwner());
	APlayerController* PlayerController = OwningPawn ? Cast<APlayerController>(OwningPawn->GetController()) : nullptr;
	if (!OwningPawn || !PlayerController)
	{
		ClientInteractionResult(Target, EProximaInteractionResult::Unauthorized);
		return;
	}

	const AProximaGameState* RaidGameState = OwningPawn->GetWorld() ? OwningPawn->GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	if (!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Active)
	{
		ClientInteractionResult(Target, EProximaInteractionResult::Unauthorized);
		return;
	}


	const uint32* PreviousRequestId = LastRequestIds.Find(Target);
	if (PreviousRequestId && *PreviousRequestId == RequestId)
	{
		ClientInteractionResult(Target, EProximaInteractionResult::DuplicateRequest);
		return;
	}

	if (!Target || !Target->GetClass()->ImplementsInterface(UProximaInteractable::StaticClass()))
	{
		ClientInteractionResult(Target, EProximaInteractionResult::InvalidTarget);
		return;
	}

	IProximaInteractable* Interactable = Cast<IProximaInteractable>(Target);
	if (!Interactable)
	{
		ClientInteractionResult(Target, EProximaInteractionResult::InvalidTarget);
		return;
	}

	if (!IProximaInteractable::Execute_CanInteract(Target, OwningPawn))
	{
		ClientInteractionResult(Target, EProximaInteractionResult::Unavailable);
		return;
	}

	if (!IsServerObservedTargetReachable(Target))
	{
		ClientInteractionResult(Target, EProximaInteractionResult::OutOfRange);
		return;
	}

	if (!HasLineOfSight(Target))
	{
		ClientInteractionResult(Target, EProximaInteractionResult::LineOfSightBlocked);
		return;
	}

	if (!IProximaInteractable::Execute_Interact(Target, OwningPawn))
	{
		ClientInteractionResult(Target, EProximaInteractionResult::Unavailable);
		return;
	}

	LastRequestIds.Add(Target, RequestId);
	ClientInteractionResult(Target, EProximaInteractionResult::Success);
}

void UProximaInteractionComponent::ClientInteractionResult_Implementation(AActor* Target, EProximaInteractionResult Result)
{
	OnInteractionResult.Broadcast(Target, Result);
}

bool UProximaInteractionComponent::IsServerObservedTargetReachable(AActor* Target) const
{
	const APawn* OwningPawn = Cast<APawn>(GetOwner());
	if (!OwningPawn || !Target || MaxInteractionRange <= 0.0f)
	{
		return false;
	}

	return FVector::Dist(OwningPawn->GetActorLocation(), Target->GetActorLocation()) <= MaxInteractionRange;
}

bool UProximaInteractionComponent::HasLineOfSight(AActor* Target) const
{
	const APawn* OwningPawn = Cast<APawn>(GetOwner());
	if (!OwningPawn || !Target)
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaInteractionLineOfSight), true, OwningPawn);
	FHitResult Hit;
	const FVector Start = OwningPawn->GetActorLocation();
	const FVector End = Target->GetActorLocation();

	const bool bHit = OwningPawn->GetWorld()->LineTraceSingleByChannel(Hit, Start, End, InteractionTraceChannel, QueryParams);
	if (!bHit)
	{
		return true;
	}

	AActor* HitActor = Hit.GetActor();
	if (HitActor == Target)
	{
		return true;
	}

	for (AActor* Attachment = HitActor; Attachment; Attachment = Attachment->GetAttachParentActor())
	{
		if (Attachment == Target)
		{
			return true;
		}
	}

	return false;
}








