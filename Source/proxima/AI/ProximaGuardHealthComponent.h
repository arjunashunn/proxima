#pragma once

#include "Combat/ProximaHealthComponent.h"
#include "ProximaGuardHealthComponent.generated.h"

UCLASS()
class PROXIMA_API UProximaGuardHealthComponent : public UProximaHealthComponent
{
    GENERATED_BODY()

public:
    bool InitializeGuardHealth(float InitialHealth, float DamageLimit);
};
