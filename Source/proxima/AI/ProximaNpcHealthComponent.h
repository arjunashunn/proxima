#pragma once

#include "Combat/ProximaHealthComponent.h"
#include "ProximaNpcHealthComponent.generated.h"

UCLASS()
class PROXIMA_API UProximaNpcHealthComponent : public UProximaHealthComponent
{
    GENERATED_BODY()

public:
    bool InitializeNpcHealth(float InitialHealth, float DamageLimit);
};
