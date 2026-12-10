#include "Interaction/ProximaInteractionComponent.h"

#include "Interaction/ProximaInteractable.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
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








