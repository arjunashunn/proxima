#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AI/ProximaGuardComponent.h"
#include "AI/ProximaGuardPatrolComponent.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "ProximaGuardActor.generated.h"

class UProximaGuardHealthComponent;
class USphereComponent;

struct PROXIMA_API FProximaGuardActorConfig
{
    FGuid RaidId;
    FGuid WeaponId;
    FName WeaponDefinition;
    FName AmmoDefinition;
    FProximaGuardBehaviorConfig Behavior;
    float InitialHealth = 0.0f;
    float MaxAcceptedDamage = 0.0f;
    float CollisionRadius = 0.0f;
    float WeaponFireInterval = 0.0f;
    float ReloadDuration = 0.0f;
    int32 Capacity = 0;
    int32 InitialAmmo = 0;
    float HitscanRange = 0.0f;
    float HitscanDamage = 0.0f;
    ECollisionChannel HitscanChannel = ECC_MAX;
    ECollisionChannel IncomingDamageChannel = ECC_MAX;
    int32 MaxShotTransactions = 0;
    bool bApprovedTracePolicy = false;
    bool bApprovedNoMitigation = false;
    bool bEnablePatrol = false;
    FProximaGuardPatrolConfig Patrol;

    bool IsValid() const;
};

struct PROXIMA_API FProximaGuardActorPolicies
{
    FProximaGuardParticipantCheck Participant;
    FProximaWeaponEligibilityCheck WeaponEligibility;
    FProximaHitscanShotValidator Shot;
    FProximaHitscanTargetValidator Target;

    bool IsBound() const
    {
        return Participant.IsBound() && WeaponEligibility.IsBound() && Shot.IsBound() && Target.IsBound();
    }
};

UCLASS()
class PROXIMA_API AProximaGuardActor : public AActor
{
    GENERATED_BODY()

public:
    AProximaGuardActor();

    // Server-only, after registration and authoritative raid identity assignment.
    bool ConfigureGuard(const FProximaGuardActorConfig& Config, FProximaGuardActorPolicies Policies);

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaGuardComponent* GetGuardComponent() const { return Guard; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaGuardHealthComponent* GetGuardHealthComponent() const { return Health; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaWeaponComponent* GetGuardWeaponComponent() const { return Weapon; }

    bool IsGuardConfigured() const { return bConfigured; }

protected:
    virtual void PostInitializeComponents() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<USphereComponent> Collision;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardComponent> Guard;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardHealthComponent> Health;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaWeaponComponent> Weapon;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaHitscanComponent> Hitscan;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardPatrolComponent> Patrol;

    FGuid RaidId;
    FProximaGuardActorPolicies BoundPolicies;
    bool bConfigured = false;
    bool bConfigurationAttempted = false;

    bool HasActiveRaid() const;
    bool CanAct() const;
    bool IsParticipantEligible(const AActor* Actor) const;
    bool IsWeaponEligible(const AActor* Actor) const;
    bool IsShotEligible(const FProximaAcceptedShot& Shot) const;
    bool IsTargetEligible(const FProximaAcceptedShot& Shot, const AActor* Target) const;
    void DisableGuard();

    UFUNCTION()
    void HandleEliminated(AActor* DamageSource);
};
