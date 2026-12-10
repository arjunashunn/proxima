#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaHealthComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaHealthChanged, float, NewHealth);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaEliminated, AActor*, DamageSource);

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaDamageResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid TransactionId;

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> DamageSource;

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> Target;

    UPROPERTY(BlueprintReadOnly)
    float Damage = 0.0f;

    UPROPERTY(BlueprintReadOnly)
    float PreviousHealth = 0.0f;

    UPROPERTY(BlueprintReadOnly)
    float ResultingHealth = 0.0f;

    UPROPERTY(BlueprintReadOnly)
    bool bEliminated = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaDamageTransactionApplied, const FProximaDamageResult&, Result);

UCLASS(ClassGroup=(Combat), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaHealthComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaHealthComponent();

    UFUNCTION(BlueprintCallable, Category="Combat|Health")
    bool InitializeHealth(float InitialHealth);

    // Called by the authoritative combat resolver only; client claims are never accepted here.
    bool ApplyDamageTransaction(const FGuid& TransactionId, AActor* DamageSource, float Damage);

    UFUNCTION(BlueprintPure, Category="Combat|Health")
    float GetHealth() const { return Health; }

    UFUNCTION(BlueprintPure, Category="Combat|Health")
    bool IsEliminated() const { return bEliminated; }

    UPROPERTY(BlueprintAssignable, Category="Combat|Health")
    FProximaHealthChanged OnHealthChanged;

    UPROPERTY(BlueprintAssignable, Category="Combat|Health")
    FProximaEliminated OnEliminated;

    UPROPERTY(BlueprintAssignable, Category="Combat|Health")
    FProximaDamageTransactionApplied OnDamageTransactionApplied;

protected:
    UPROPERTY(ReplicatedUsing=OnRep_Health, BlueprintReadOnly, Category="Combat|Health")
    float Health = 0.0f;

    UPROPERTY(ReplicatedUsing=OnRep_Eliminated, BlueprintReadOnly, Category="Combat|Health")
    bool bEliminated = false;

    // Must be configured by approved server-side content. Zero fails closed.
    UPROPERTY(EditDefaultsOnly, Category="Combat|Validation", meta=(ClampMin="0.0"))
    float MaxAcceptedDamage = 0.0f;

private:
    UFUNCTION()
    void OnRep_Health();

    UFUNCTION()
    void OnRep_Eliminated();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    struct FDamageTransactionRecord
    {
        TWeakObjectPtr<AActor> Source;
        float Damage = 0.0f;
        bool bAccepted = false;
    };

    TMap<FGuid, FDamageTransactionRecord> DamageTransactions;
    bool bInitialized = false;
};

