#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaWeaponComponent.generated.h"

class UProximaInventoryComponent;
class UProximaHitscanComponent;
class AProximaCharacter;

DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaWeaponEligibilityCheck, const AActor*);

UENUM(BlueprintType)
enum class EProximaWeaponState : uint8
{
    Unconfigured,
    Ready,
    Reloading,
    Disabled
};

UENUM(BlueprintType)
enum class EProximaBallisticPolicy : uint8
{
    Unconfigured,
    ServerTrace,
    ServerProjectile // Reserved; weapon configuration currently supports ServerTrace only.
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaAcceptedShot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid ShotId;

    UPROPERTY(BlueprintReadOnly)
    FGuid RequestId;

    UPROPERTY(BlueprintReadOnly)
    FGuid RaidInstanceId;

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> Attacker;

    UPROPERTY(BlueprintReadOnly)
    FGuid WeaponInstanceId;

    UPROPERTY(BlueprintReadOnly)
    FName DefinitionId;

    UPROPERTY(BlueprintReadOnly)
    FVector Origin = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly)
    FVector_NetQuantizeNormal AimDirection;

    UPROPERTY(BlueprintReadOnly)
    EProximaBallisticPolicy BallisticPolicy = EProximaBallisticPolicy::Unconfigured;

    UPROPERTY(BlueprintReadOnly)
    int64 ServerSequence = 0;

    UPROPERTY(BlueprintReadOnly)
    double ServerTimeSeconds = 0.0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FProximaWeaponActionResolved, FGuid, RequestId, FName, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaAcceptedShotEvent, const FProximaAcceptedShot&, Shot);

UCLASS(ClassGroup=(Weapons), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaWeaponComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaWeaponComponent();

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    bool SetEligibilityValidator(FProximaWeaponEligibilityCheck Validator);

    bool MatchesConfiguration(const FGuid& InRaidInstanceId, const FGuid& InWeaponInstanceId) const;
    bool HasDurableAmmoAuthority() const;
    void InterruptReload();

    UFUNCTION(BlueprintPure, Category="Weapons")
    EProximaWeaponState GetWeaponState() const { return State; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    int32 GetLoadedAmmo() const { return LoadedAmmo; }

    // Indicates only a retained local operation ID, not service persistence or outcome.
    UFUNCTION(BlueprintPure, Category="Weapons")
    bool HasUnresolvedReload() const { return ActiveReloadOperationId.IsValid(); }

    bool ConfigureWeapon(FGuid RaidInstanceId, FGuid WeaponInstanceId, FName DefinitionId, int32 Capacity, int32 InitialLoadedAmmo,
        float InFireInterval, float InReloadDuration, FName InAmmoDefinitionId, EProximaBallisticPolicy InBallisticPolicy);

    UFUNCTION(BlueprintCallable, Category="Weapons")
    void RequestFire(FGuid RequestId, FVector_NetQuantizeNormal AimDirection);

    UFUNCTION(BlueprintCallable, Category="Weapons")
    void RequestReload(FGuid OperationId);

    UFUNCTION(BlueprintCallable, Category="Weapons")
    void RequestCancelReload(FGuid OperationId);

    UFUNCTION(BlueprintCallable, Category="Weapons")
    void DisableWeapon(FName Reason);

    UPROPERTY(BlueprintAssignable, Category="Weapons")
    FProximaWeaponActionResolved OnActionResolved;

    // Observation only: this delegate is not an authoritative ballistic consumer.
    UPROPERTY(BlueprintAssignable, Category="Weapons")
    FProximaAcceptedShotEvent OnAcceptedShot;

protected:
    UPROPERTY(ReplicatedUsing=OnRep_WeaponState, BlueprintReadOnly, Category="Weapons")
    EProximaWeaponState State = EProximaWeaponState::Unconfigured;

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Weapons")
    int32 LoadedAmmo = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Weapons")
    int64 ServerSequence = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Weapons")
    FGuid ActiveReloadOperationId;

private:
    friend class AProximaCharacter;
    friend class UProximaHitscanComponent;
    friend class FProximaWeaponShotOriginTest;
    friend class FProximaWeaponDurableAmmoTest;

    struct FShotRequestRecord
    {
        FVector AimDirection = FVector::ZeroVector;
        FName Result;
    };

    FGuid RaidInstanceId;
    FGuid WeaponInstanceId;
    FName DefinitionId;
    FName AmmoDefinitionId;
    int32 Capacity = 0;
    float FireInterval = 0.0f;
    float ReloadDuration = 0.0f;
    EProximaBallisticPolicy BallisticPolicy = EProximaBallisticPolicy::Unconfigured;
    double NextFireTime = 0.0;
    FGuid ActiveReloadRequestId;
    TMap<FGuid, FGuid> ReloadRequestByOperation;
    int32 ReservedAmmo = 0;
    TWeakObjectPtr<UProximaInventoryComponent> ReloadInventory;
    TMap<FGuid, FShotRequestRecord> ShotRequests;
    TMap<FGuid, FName> ReloadResults;
    FTimerHandle ReloadTimerHandle;
    FProximaWeaponEligibilityCheck EligibilityValidator;
    FProximaWeaponEligibilityCheck RequiredEligibilityValidator;
    TWeakObjectPtr<UProximaHitscanComponent> HitscanConsumer;
    bool bEligibilityValidatorInstalled = false;
    bool bRequiredEligibilityValidatorInstalled = false;

    bool InstallRequiredEligibilityValidator(FProximaWeaponEligibilityCheck Validator);
    bool EnsureEligibilityValidator(FProximaWeaponEligibilityCheck Validator);
    bool RegisterHitscanConsumer(UProximaHitscanComponent* Consumer);
    void UnregisterHitscanConsumer(const UProximaHitscanComponent* Consumer);
    bool ResolveAuthoritativeShotOrigin(FVector& OutOrigin) const;

    UFUNCTION(Server, Reliable)
    void ServerRequestFire(FGuid RequestId, FVector_NetQuantizeNormal AimDirection);

    UFUNCTION(Server, Reliable)
    void ServerRequestReload(FGuid OperationId);

    UFUNCTION(Server, Reliable)
    void ServerRequestCancelReload(FGuid OperationId);

    UFUNCTION()
    void OnRep_WeaponState();

    UFUNCTION(Client, Reliable)
    void ClientActionResolved(FGuid RequestId, FName Result);

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    void CompleteReload();
    void NotifyActionResolved(FGuid RequestId, FName Result);
    FName GetActionEligibilityFailure() const;
};

