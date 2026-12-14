#include "AI/ProximaNpcHealthComponent.h"

#include "GameFramework/Actor.h"

bool UProximaNpcHealthComponent::InitializeNpcHealth(const float InitialHealth, const float DamageLimit)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !FMath::IsFinite(DamageLimit) || DamageLimit <= 0.0f ||
        !FMath::IsFinite(InitialHealth) || InitialHealth <= 0.0f || GetHealth() > 0.0f || IsEliminated())
    {
        return false;
    }
    MaxAcceptedDamage = DamageLimit;
    return InitializeHealth(InitialHealth);
}
