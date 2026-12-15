#include "ProximaHealthComponent.h"
#include "AI/ProximaCivilianActor.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Actor.h"
#include "UObject/StrongObjectPtr.h"

UProximaHealthComponent::UProximaHealthComponent()
{
    SetIsReplicatedByDefault(true);
}

bool UProximaHealthComponent::InitializeHealth(const float InitialHealth)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !FMath::IsFinite(InitialHealth) || InitialHealth <= 0.0f ||
        bInitialized || bHealthTransactionInProgress)
    {
        return false;
    }

    TStrongObjectPtr<UProximaHealthComponent> KeepAlive(this);
    TStrongObjectPtr<AActor> KeepOwnerAlive(GetOwner());
    TGuardValue<bool> TransactionGuard(bHealthTransactionInProgress, true);
    if (MaxHealth <= 0.0f)
    {
        MaxHealth = InitialHealth;
    }
    Health = InitialHealth;
    bEliminated = false;
    bInitialized = true;
    OnHealthChanged.Broadcast(Health);
    if (IsValid(this) && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed())
    {
        GetOwner()->ForceNetUpdate();
    }
    return true;
}

bool UProximaHealthComponent::InitializeHealthFromPolicyOnServer(const float InitialHealth,
    const float MaximumHealth, const float DamageLimit)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || GetWorld()->GetNetMode() == NM_Client ||
        bInitialized || bHealthTransactionInProgress || !FMath::IsFinite(InitialHealth) || InitialHealth <= 0.0f ||
        !FMath::IsFinite(MaximumHealth) || MaximumHealth <= 0.0f || InitialHealth > MaximumHealth ||
        !FMath::IsFinite(DamageLimit) || DamageLimit <= 0.0f)
    {
        return false;
    }
    const float PreviousMaximum = MaxHealth;
    const float PreviousLimit = MaxAcceptedDamage;
    MaxHealth = MaximumHealth;
    MaxAcceptedDamage = DamageLimit;
    bHealthPolicyConfigured = true;
    if (InitializeHealth(InitialHealth))
    {
        return true;
    }
    MaxHealth = PreviousMaximum;
    MaxAcceptedDamage = PreviousLimit;
    bHealthPolicyConfigured = false;
    return false;
}

bool UProximaHealthComponent::HasAuthoritativeHealthPolicy() const
{
    return GetOwner() && GetOwner()->HasAuthority() && bInitialized && bHealthPolicyConfigured &&
        FMath::IsFinite(MaxHealth) && MaxHealth > 0.0f &&
        FMath::IsFinite(MaxAcceptedDamage) && MaxAcceptedDamage > 0.0f;
}

bool UProximaHealthComponent::BindLethalDamageCommitOnServer(FProximaLethalDamageCommit Handler)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || GetWorld()->GetNetMode() == NM_Client ||
        bInitialized || bHealthTransactionInProgress || LethalDamageCommit.IsBound() || !Handler.IsBound())
    {
        return false;
    }
    LethalDamageCommit = MoveTemp(Handler);
    return true;
}

bool UProximaHealthComponent::BindDamageEligibilityOnServer(FProximaDamageEligibilityCheck Handler)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || GetWorld()->GetNetMode() == NM_Client ||
        bInitialized || bHealthTransactionInProgress || bDamageEligibilityRequired || !Handler.IsBound())
    {
        return false;
    }
    DamageEligibility = MoveTemp(Handler);
    bDamageEligibilityRequired = true;
    return true;
}

bool UProximaHealthComponent::ApplyDamageTransaction(const FGuid& TransactionId, AActor* DamageSource, const float Damage,
    const FProximaDamageContext& DamageContext)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !TransactionId.IsValid())
    {
        return false;
    }

    if (const FDamageTransactionRecord* Existing = DamageTransactions.Find(TransactionId))
    {
        return Existing->bAccepted && Existing->Source.Get() == DamageSource && Existing->Damage == Damage &&
            Existing->DamageContext.WeaponInstanceId == DamageContext.WeaponInstanceId &&
            Existing->DamageContext.WeaponDefinitionId == DamageContext.WeaponDefinitionId &&
            Existing->DamageContext.FinalDamageSource == DamageContext.FinalDamageSource;
    }

    if (bHealthTransactionInProgress)
    {
        return false;
    }
    TStrongObjectPtr<UProximaHealthComponent> KeepAlive(this);
    TStrongObjectPtr<AActor> KeepOwnerAlive(GetOwner());
    TStrongObjectPtr<AActor> KeepSourceAlive(DamageSource);
    const TWeakObjectPtr<AActor> WeakDamageSource(DamageSource);
    TGuardValue<bool> TransactionGuard(bHealthTransactionInProgress, true);
    FDamageTransactionRecord Record;
    Record.Source = DamageSource;
    Record.Damage = Damage;
    Record.DamageContext = DamageContext;
    Record.bAccepted = bInitialized && !bEliminated && FMath::IsFinite(Damage) && Damage > 0.0f &&
        FMath::IsFinite(MaxAcceptedDamage) && MaxAcceptedDamage > 0.0f && Damage <= MaxAcceptedDamage &&
        (!bDamageEligibilityRequired || (DamageEligibility.IsBound() && DamageEligibility.Execute())) &&
        IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed();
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

    FProximaDamageResult Result;
    Result.TransactionId = TransactionId;
    Result.DamageSource = DamageSource;
    Result.Target = GetOwner();
    Result.Damage = Damage;
    Result.PreviousHealth = PreviousHealth;
    Result.ResultingHealth = Health;
    Result.DamageContext = DamageContext;
    Result.bEliminated = bEliminated;
    LastAppliedDamageResult = Result;
    const TWeakObjectPtr<UProximaHealthComponent> WeakSelf(this);
    if (Result.bEliminated && LethalDamageCommit.IsBound())
    {
        LethalDamageCommit.Execute(Result);
        if (!WeakSelf.IsValid() || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed()) return true;
    }
    OnHealthChanged.Broadcast(Result.ResultingHealth);
    if (!WeakSelf.IsValid() || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed())
    {
        return true;
    }
    AProximaCivilianActor::NotifyNearbyDamageOnServer(Result);
    if (!WeakSelf.IsValid() || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed()) return true;
    OnDamageTransactionApplied.Broadcast(Result);
    if (!WeakSelf.IsValid() || !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed()) return true;
    if (Result.bEliminated)
    {
        OnEliminated.Broadcast(WeakDamageSource.Get());
    }
    if (WeakSelf.IsValid() && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed()) GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaHealthComponent::ApplyMedicalRecoveryOnServer(const FGuid& ActionId, const float Amount)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() ||
        GetWorld()->GetNetMode() == NM_Client || !ActionId.IsValid() ||
        !FMath::IsFinite(Amount) || Amount <= 0.0f)
    {
        return false;
    }
    if (const float* Existing = MedicalRecoveryTransactions.Find(ActionId))
    {
        return *Existing == Amount;
    }
    if (bHealthTransactionInProgress || !HasAuthoritativeHealthPolicy() || bEliminated ||
        !IsValid(GetOwner()) || GetOwner()->IsActorBeingDestroyed() ||
        !FMath::IsFinite(Health) || Health <= 0.0f || Health >= MaxHealth)
    {
        return false;
    }

    TStrongObjectPtr<UProximaHealthComponent> KeepAlive(this);
    TStrongObjectPtr<AActor> KeepOwnerAlive(GetOwner());
    TGuardValue<bool> TransactionGuard(bHealthTransactionInProgress, true);
    Health = FMath::Min(MaxHealth, Health + FMath::Min(Amount, MaxHealth - Health));
    MedicalRecoveryTransactions.Add(ActionId, Amount);
    OnHealthChanged.Broadcast(Health);
    if (IsValid(this) && IsValid(GetOwner()) && !GetOwner()->IsActorBeingDestroyed())
    {
        GetOwner()->ForceNetUpdate();
    }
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
    DOREPLIFETIME(UProximaHealthComponent, MaxHealth);
    DOREPLIFETIME(UProximaHealthComponent, bEliminated);
}
