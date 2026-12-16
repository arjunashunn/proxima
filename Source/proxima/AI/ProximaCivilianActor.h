#pragma once

#include "CoreMinimal.h"
#include "AI/ProximaCivilianRoutineComponent.h"
#include "Combat/ProximaCombatEvent.h"
#include "GameFramework/Actor.h"
#include "Interaction/ProximaInteractable.h"
#include "ProximaCivilianActor.generated.h"

class USphereComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UAnimInstance;
class UProximaNpcHealthComponent;
class UProximaHealthComponent;
struct FProximaDamageResult;

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaCivilianActorConfig
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FGuid RaidId;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FGuid NpcEntityId;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString MissionProviderId;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float InitialHealth = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float MaxAcceptedDamage = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float CollisionRadius = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TEnumAsByte<ECollisionChannel> IncomingDamageChannel = ECC_MAX;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TObjectPtr<USkeletalMesh> CharacterMesh;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TSubclassOf<UAnimInstance> AnimationClass;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FTransform MeshRelativeTransform = FTransform::Identity;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FProximaCivilianRoutineConfig Routine;

    bool IsValid() const;
};

struct PROXIMA_API FProximaCivilianActorPolicies
{
    FProximaNpcDeathInstigatorResolver ResolveInstigator;
    FProximaNpcDeathHandler NpcDeath;

    bool IsBound() const
    {
        return ResolveInstigator.IsBound() && NpcDeath.IsBound();
    }
};

UCLASS()
class PROXIMA_API AProximaCivilianActor : public AActor, public IProximaInteractable
{
    GENERATED_BODY()

public:
    AProximaCivilianActor();
    virtual void Tick(float DeltaSeconds) override;

    bool ConfigureCivilian(const FProximaCivilianActorConfig& Config, FProximaCivilianActorPolicies Policies);
    bool RetryPendingDeathEventOnServer();
    bool MatchesLethalEventOnServer(const FProximaNpcDeathEvent& Event) const;

    UFUNCTION(BlueprintPure, Category="Proxima|Civilian")
    bool IsReactingToViolence() const;

    UFUNCTION(BlueprintPure, Category="Proxima|Civilian")
    FString GetMissionProviderId() const;

    virtual FText GetInteractionPrompt_Implementation() const override;
    virtual bool CanInteract_Implementation(AActor* InteractingActor) const override;
    virtual bool Interact_Implementation(AActor* InteractingActor) override;

    UFUNCTION(BlueprintPure, Category="Proxima|Civilian")
    UProximaNpcHealthComponent* GetCivilianHealthComponent() const { return Health; }

    UFUNCTION(BlueprintPure, Category="Proxima|Civilian")
    USkeletalMeshComponent* GetCivilianVisualMesh() const { return Visual; }

    UFUNCTION(BlueprintPure, Category="Proxima|Civilian")
    UProximaCivilianRoutineComponent* GetCivilianRoutineComponent() const { return Routine; }

    bool IsConfiguredForRaid(const FGuid& RaidId) const;

protected:
    virtual void PostInitializeComponents() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
    friend class UProximaHealthComponent;
    static void NotifyNearbyDamageOnServer(const FProximaDamageResult& Damage);
    UPROPERTY(VisibleAnywhere, Category="Proxima|Civilian")
    TObjectPtr<USphereComponent> Collision;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Civilian")
    TObjectPtr<UProximaNpcHealthComponent> Health;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Civilian")
    TObjectPtr<USkeletalMeshComponent> Visual;

    UPROPERTY(VisibleAnywhere, Category="Proxima|Civilian")
    TObjectPtr<UProximaCivilianRoutineComponent> Routine;

    UPROPERTY(Replicated)
    FString ReplicatedMissionProviderId;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianPresentation)
    TObjectPtr<USkeletalMesh> ReplicatedCharacterMesh;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianPresentation)
    TSubclassOf<UAnimInstance> ReplicatedAnimationClass;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianPresentation)
    FTransform ReplicatedMeshRelativeTransform = FTransform::Identity;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianPresentation)
    float ReplicatedCollisionRadius = 0.0f;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianPresentation)
    TEnumAsByte<ECollisionChannel> ReplicatedIncomingDamageChannel = ECC_MAX;

    UPROPERTY(Replicated)
    bool bReactingToViolence = false;

    UPROPERTY(ReplicatedUsing=OnRep_CivilianEliminated)
    bool bReplicatedEliminated = false;

    FGuid RaidId;
    FGuid NpcEntityId;
    FProximaCivilianActorPolicies BoundPolicies;
    UPROPERTY(Transient)
    FProximaNpcDeathEvent PendingDeathEvent;
    bool bConfigured = false;
    bool bConfigurationAttempted = false;
    bool bDeathEventDispatched = false;
    bool bDeathEventAccepted = false;
    FTimerHandle ViolenceReactionTimer;

    void CommitLethalDamageOnServer(const FProximaDamageResult& Damage);
    void HandleEliminated(AActor* DamageSource);
    bool CanReceiveDamageOnServer() const;
    bool CanFollowRoutine() const;
    void ApplyReplicatedPresentation();
    void ApplyDeathPresentation();
    bool ObserveDamageOnServer(const FProximaDamageResult& Damage);
    void EndViolenceReactionOnServer();

    UFUNCTION()
    void OnEliminated(AActor* DamageSource);

    UFUNCTION()
    void OnRep_CivilianPresentation();

    UFUNCTION()
    void OnRep_CivilianEliminated();
};
