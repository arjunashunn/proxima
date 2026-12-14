#pragma once

#include "AI/ProximaNpcHealthComponent.h"
#include "ProximaGuardHealthComponent.generated.h"

UCLASS()
class PROXIMA_API UProximaGuardHealthComponent : public UProximaNpcHealthComponent
{
    GENERATED_BODY()

public:
    bool InitializeGuardHealth(float InitialHealth, float DamageLimit);
};
