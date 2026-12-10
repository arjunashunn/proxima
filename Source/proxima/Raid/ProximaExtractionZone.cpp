#include "Raid/ProximaExtractionZone.h"

#include "Components/SphereComponent.h"
#include "Net/UnrealNetwork.h"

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
		TriggerVolume->SetSphereRadius(FMath::Max(ZoneRadius, 0.0f), false);
	}
}

void AProximaExtractionZone::SetAvailable(bool bNewAvailable)
{
	if (HasAuthority())
	{
		bAvailable = bNewAvailable;
	}
}

bool AProximaExtractionZone::IsConfigured() const
{
	return bAvailable && EndpointId.IsValid() && ZoneRadius > 0.0f && HoldDurationSeconds > 0.0f && TriggerVolume;
}

bool AProximaExtractionZone::IsActorInside(const AActor* Actor) const
{
	return HasAuthority() && IsConfigured() && IsValid(Actor) && TriggerVolume->IsOverlappingActor(Actor);
}

void AProximaExtractionZone::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProximaExtractionZone, EndpointId);
	DOREPLIFETIME(AProximaExtractionZone, bAvailable);
}
