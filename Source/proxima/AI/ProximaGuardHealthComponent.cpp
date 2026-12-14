#include "AI/ProximaGuardHealthComponent.h"
bool UProximaGuardHealthComponent::InitializeGuardHealth(float InitialHealth, float DamageLimit)
{
    return InitializeNpcHealth(InitialHealth, DamageLimit);
}
