#pragma once

#include "CoreMinimal.h"
#include "Combat/ProximaHealthComponent.h"
#include "UObject/Object.h"
#include "ProximaHealthTestObserver.generated.h"

class AActor;

UCLASS(Transient, NotBlueprintable)
class UProximaHealthTestObserver : public UObject
{
    GENERATED_BODY()

public:
    TFunction<void(float)> HealthCallback;
    TFunction<void(AActor*)> EliminationCallback;
    TFunction<void(const FProximaDamageResult&)> DamageCallback;

    UFUNCTION()
    void HandleHealthChanged(float NewHealth)
    {
        if (HealthCallback) HealthCallback(NewHealth);
    }

    UFUNCTION()
    void HandleEliminated(AActor* Source)
    {
        if (EliminationCallback) EliminationCallback(Source);
    }

    UFUNCTION()
    void HandleDamageApplied(const FProximaDamageResult& Result)
    {
        if (DamageCallback) DamageCallback(Result);
    }
};
