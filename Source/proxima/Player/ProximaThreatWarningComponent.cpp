#include "Player/ProximaThreatWarningComponent.h"

#include "AI/ProximaGuardComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

UProximaThreatWarningComponent::UProximaThreatWarningComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    bAutoActivate = true;
    SetIsReplicatedByDefault(true);
    bAutoActivate = true;
}

bool UProximaThreatWarningComponent::AddThreatSource(UProximaGuardComponent* Source)
{
    AActor* Owner = GetOwner();
    const APawn* Pawn = Cast<APawn>(Owner);
    const APlayerController* Controller = IsValid(Pawn) ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
    if (!IsValid(Owner) || !Owner->HasAuthority() || !IsRegistered() || !IsActive() || !GetIsReplicated() ||
        !IsValid(Controller) || Controller->GetPawn() != Pawn || Pawn->GetOwner() != Controller || !Pawn->GetIsReplicated() ||
        !IsValid(Source) || !IsValid(Source->GetOwner()) || !Source->GetOwner()->HasAuthority() ||
        Source->GetWorld() != GetWorld())
    {
        return false;
    }
    ThreatSources.PruneInvalid();
    ThreatSources.Add(Source);
    RefreshWarning();
    return ThreatSources.Contains(Source);
}

void UProximaThreatWarningComponent::Deactivate()
{
    ResetThreatSources();
    Super::Deactivate();
}

void UProximaThreatWarningComponent::RemoveThreatSource(UProximaGuardComponent* Source)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ThreatSources.Remove(Source);
        ThreatSources.PruneInvalid();
        RefreshWarning();
    }
}

bool UProximaThreatWarningComponent::HasThreatSource(UProximaGuardComponent* Source) const
{
    return ThreatSources.Contains(Source);
}

void UProximaThreatWarningComponent::ResetThreatSources()
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ThreatSources.Reset();
        RefreshWarning();
    }
}

void UProximaThreatWarningComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (GetOwner() && GetOwner()->HasAuthority() && bThreatWarningActive)
    {
        ThreatSources.PruneInvalid();
        RefreshWarning();
    }
}

void UProximaThreatWarningComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ResetThreatSources();
    }
    else if (bThreatWarningActive)
    {
        bThreatWarningActive = false;
        OnThreatWarningChanged.Broadcast(false);
    }
    Super::EndPlay(EndPlayReason);
}

void UProximaThreatWarningComponent::RefreshWarning()
{
    const bool bActive = !ThreatSources.IsEmpty();
    if (bThreatWarningActive != bActive)
    {
        bThreatWarningActive = bActive;
        GetOwner()->ForceNetUpdate();
        OnThreatWarningChanged.Broadcast(bActive);
    }
}

void UProximaThreatWarningComponent::OnRep_ThreatWarning()
{
    OnThreatWarningChanged.Broadcast(bThreatWarningActive);
}

void UProximaThreatWarningComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UProximaThreatWarningComponent, bThreatWarningActive, COND_OwnerOnly);
}
