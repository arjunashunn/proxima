#include "Raid/ProximaExtractionZone.h"

#include "Components/SphereComponent.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "Raid/ProximaExtractionComponent.h"

AProximaExtractionZone::AProximaExtractionZone()
{
	bReplicates = true;
	SetReplicateMovement(false);

	TriggerVolume = CreateDefaultSubobject<USphereComponent>(TEXT("TriggerVolume"));
	SetRootComponent(TriggerVolume);
	TriggerVolume->InitSphereRadius(0.0f);
	TriggerVolume->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TriggerVolume->SetCollisionObjectType(ECC_WorldDynamic);
	TriggerVolume->SetCollisionResponseToAllChannels(ECR_Ignore);
	TriggerVolume->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	TriggerVolume->SetGenerateOverlapEvents(true);
}

void AProximaExtractionZone::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (TriggerVolume)
	{
		TriggerVolume->SetSphereRadius(FMath::IsFinite(ZoneRadius) ? FMath::Max(ZoneRadius, 0.0f) : 0.0f, false);
	}
}

void AProximaExtractionZone::SetAvailable(bool bNewAvailable)
{
	if (HasAuthority())
	{
		bAvailable = bNewAvailable;
		ForceNetUpdate();
	}
}

bool AProximaExtractionZone::IsConfigured() const
{
	return bAvailable && EndpointId.IsValid() && FMath::IsFinite(ZoneRadius) && ZoneRadius > 0.0f &&
		FMath::IsFinite(HoldDurationSeconds) && HoldDurationSeconds > 0.0f && IsValid(TriggerVolume);
}

bool AProximaExtractionZone::IsActorInside(const AActor* Actor) const
{
	return HasAuthority() && IsConfigured() && IsValid(Actor) && TriggerVolume->IsOverlappingActor(Actor);
}

void AProximaExtractionZone::OnRep_ZoneRadius()
{
	if (IsValid(TriggerVolume))
	{
		TriggerVolume->SetSphereRadius(FMath::IsFinite(ZoneRadius) ? FMath::Max(ZoneRadius, 0.0f) : 0.0f, true);
	}
}

FText AProximaExtractionZone::GetInteractionPrompt_Implementation() const
{
	return IsConfigured() ? NSLOCTEXT("ProximaExtraction", "InteractPrompt", "Extract / cancel extraction") : FText::GetEmpty();
}

bool AProximaExtractionZone::CanInteract_Implementation(AActor* InteractingActor) const
{
	const APawn* Pawn = Cast<APawn>(InteractingActor);
	const UProximaExtractionComponent* Extraction = IsValid(Pawn) ? Pawn->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	return HasAuthority() && IsValid(Extraction) && Extraction->CanInteractWithZoneOnServer(this);
}

bool AProximaExtractionZone::Interact_Implementation(AActor* InteractingActor)
{
	APawn* Pawn = Cast<APawn>(InteractingActor);
	UProximaExtractionComponent* Extraction = IsValid(Pawn) ? Pawn->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	return HasAuthority() && IsValid(Extraction) && Extraction->InteractWithZoneOnServer(this);
}

void AProximaExtractionZone::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProximaExtractionZone, EndpointId);
	DOREPLIFETIME(AProximaExtractionZone, bAvailable);
	DOREPLIFETIME(AProximaExtractionZone, ZoneRadius);
	DOREPLIFETIME(AProximaExtractionZone, HoldDurationSeconds);
}
