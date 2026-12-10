#include "ProximaHealthComponent.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Actor.h"
UProximaHealthComponent::UProximaHealthComponent()
{
    SetIsReplicatedByDefault(true);
}

bool UProximaHealthComponent::InitializeHealth(const float InitialHealth)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !FMath::IsFinite(InitialHealth) || InitialHealth <= 0.0f || bInitialized)
    {
        return false;
    }

    Health = InitialHealth;
    bEliminated = false;
    bInitialized = true;
    OnHealthChanged.Broadcast(Health);
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaHealthComponent::ApplyDamageTransaction(const FGuid& TransactionId, AActor* DamageSource, const float Damage)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !TransactionId.IsValid())
    {
        return false;
    }

    if (const FDamageTransactionRecord* Existing = DamageTransactions.Find(TransactionId))
    {
        return Existing->bAccepted && Existing->Source.Get() == DamageSource && Existing->Damage == Damage;
    }

    FDamageTransactionRecord Record;
    Record.Source = DamageSource;
    Record.Damage = Damage;
    Record.bAccepted = bInitialized && !bEliminated && FMath::IsFinite(Damage) && Damage > 0.0f &&
        FMath::IsFinite(MaxAcceptedDamage) && MaxAcceptedDamage > 0.0f && Damage <= MaxAcceptedDamage;
    DamageTransactions.Add(TransactionId, Record);

    if (!Record.bAccepted)
    {
        return false;
    }

    const float PreviousHealth = Health;
    Health = FMath::Max(0.0f, Health - Damage);
    if (Health <= 0.0f)
    {
        Health = 0.0f;
        bEliminated = true;
    }

    OnHealthChanged.Broadcast(Health);
    FProximaDamageResult Result;
    Result.TransactionId = TransactionId;
    Result.DamageSource = DamageSource;
    Result.Target = GetOwner();
    Result.Damage = Damage;
    Result.PreviousHealth = PreviousHealth;
    Result.ResultingHealth = Health;
    Result.bEliminated = bEliminated;
    OnDamageTransactionApplied.Broadcast(Result);
    if (bEliminated)
    {
        OnEliminated.Broadcast(DamageSource);
    }
    GetOwner()->ForceNetUpdate();
    return true;
}

void UProximaHealthComponent::OnRep_Health()
{
    OnHealthChanged.Broadcast(Health);
}

void UProximaHealthComponent::OnRep_Eliminated()
{
    if (bEliminated)
    {
        OnEliminated.Broadcast(nullptr);
    }
}

void UProximaHealthComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UProximaHealthComponent, Health);
    DOREPLIFETIME(UProximaHealthComponent, bEliminated);
}
