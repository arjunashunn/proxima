#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AI/ProximaGuardComponent.h"
#include "AI/ProximaGuardPatrolComponent.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Combat/ProximaCombatEvent.h"
#include "ProximaGuardActor.generated.h"

class UProximaGuardHealthComponent;
class USphereComponent;
class UProximaInventoryContainerComponent;
class AProximaLootSource;
class USkeletalMesh;
class USkeletalMeshComponent;
class UAnimInstance;
struct FProximaDamageResult;

struct PROXIMA_API FProximaGuardActorConfig
{
    FGuid RaidId;
    FGuid NpcEntityId;
    FGuid WeaponId;
    FName WeaponDefinition;
    FName AmmoDefinition;
    TArray<FProximaInventoryItem> AdditionalEquipmentItems;
    TObjectPtr<USkeletalMesh> CharacterMesh = nullptr;
    TSubclassOf<UAnimInstance> AnimationClass;
    FTransform MeshRelativeTransform = FTransform::Identity;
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
    FProximaNpcDeathInstigatorResolver ResolveInstigator;
    FProximaNpcDeathHandler NpcDeath;

    bool IsBound() const
    {
        return Participant.IsBound() && WeaponEligibility.IsBound() && Shot.IsBound() && Target.IsBound() &&
            ResolveInstigator.IsBound() && NpcDeath.IsBound();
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
    bool SpawnConfiguredLootSourcesOnServer();
    bool RetryPendingDeathEventOnServer();

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaGuardComponent* GetGuardComponent() const { return Guard; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaGuardHealthComponent* GetGuardHealthComponent() const { return Health; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaWeaponComponent* GetGuardWeaponComponent() const { return Weapon; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    UProximaInventoryContainerComponent* GetNpcEquipmentContainer() const { return Equipment; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    USkeletalMeshComponent* GetGuardVisualMesh() const { return Visual; }

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    AProximaLootSource* GetCommittedLootSource() const { return CommittedLootSource.Get(); }

    bool IsGuardConfigured() const { return bConfigured; }

protected:
    virtual void PostInitializeComponents() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
    friend class FProximaCorpsePlacementTest;
    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<USphereComponent> Collision;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardComponent> Guard;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardHealthComponent> Health;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaWeaponComponent> Weapon;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaInventoryContainerComponent> Equipment;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<USkeletalMeshComponent> Visual;

    UPROPERTY(ReplicatedUsing=OnRep_GuardPresentation)
    TObjectPtr<USkeletalMesh> ReplicatedCharacterMesh;

    UPROPERTY(ReplicatedUsing=OnRep_GuardPresentation)
    TSubclassOf<UAnimInstance> ReplicatedAnimationClass;

    UPROPERTY(ReplicatedUsing=OnRep_GuardPresentation)
    FTransform ReplicatedMeshRelativeTransform = FTransform::Identity;

    UPROPERTY(ReplicatedUsing=OnRep_GuardEliminated)
    bool bReplicatedEliminated = false;

    UPROPERTY(Transient)
    TObjectPtr<AProximaLootSource> CommittedLootSource;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaHitscanComponent> Hitscan;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Guard")
    TObjectPtr<UProximaGuardPatrolComponent> Patrol;

    FGuid RaidId;
    FGuid NpcEntityId;
    FProximaGuardActorPolicies BoundPolicies;
    UPROPERTY(Transient)
    FProximaNpcDeathEvent PendingDeathEvent;
    FProximaNpcDeathReceipt PendingCommittedDeathReceipt;
    FDelegateHandle NpcDeathCommittedHandle;
    bool bConfigured = false;
    bool bConfigurationAttempted = false;
    bool bDeathEventDispatched = false;
    bool bDeathEventAccepted = false;
    bool bHasPendingCommittedReceipt = false;
    bool bCustodyReadInFlight = false;
    FTimerHandle CorpsePlacementRetryTimer;

    bool HasActiveRaid() const;
    bool CanAct() const;
    bool CanReceiveDamageOnServer() const;
    bool IsParticipantEligible(const AActor* Actor) const;
    bool IsWeaponEligible(const AActor* Actor) const;
    bool IsShotEligible(const FProximaAcceptedShot& Shot) const;
    bool IsTargetEligible(const FProximaAcceptedShot& Shot, const AActor* Target) const;
    void HandleNpcDeathCommitted(const FProximaNpcDeathEvent& Event, const FProximaNpcDeathReceipt& Receipt);
    void CommitLethalDamageOnServer(const FProximaDamageResult& Damage);
    static bool ResolveCorpsePlacementCandidateOnServer(const AActor* Guard, const FVector2D& Offset,
        float Radius, FVector& OutCandidate);
    static bool FindCorpsePlacementLocationOnServer(const AActor* Guard, float Radius, FVector& OutLocation);
    bool TryPublishCorpseLootSourceOnServer(const struct FProximaLootCustodyCommitReceipt& CustodyReceipt);
    void RetryCorpsePlacementOnServer();
    void ApplyReplicatedPresentation();
    void ApplyDeathPresentation();
    void DisableGuard();

    UFUNCTION()
    void OnRep_GuardPresentation();

    UFUNCTION()
    void OnRep_GuardEliminated();

    UFUNCTION()
    void HandleEliminated(AActor* DamageSource);
};
