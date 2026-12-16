#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaWeaponComponent.generated.h"

class UProximaInventoryComponent;
class UProximaHitscanComponent;
class AProximaCharacter;
namespace ProximaWeaponAmmoAuthority { struct FSnapshot; }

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
    bool SetDurableAmmoAuthorityVerifiedOnServer(bool bVerified);
    void InterruptReload();

    // Server-only local projection. The caller must authenticate and durably recover the service
    // operation and coordinate the inventory fence; these methods do not establish authority.
    bool BindMagazineProjectionBaselineOnServer(const ProximaWeaponAmmoAuthority::FSnapshot& Snapshot, FName& OutReason);
    bool PrepareMagazineProjectionOnServer(const FGuid& OperationId,
        const ProximaWeaponAmmoAuthority::FSnapshot& Before,
        const ProximaWeaponAmmoAuthority::FSnapshot& After, FName& OutReason);
    bool CommitMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason);
    bool RollbackMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason);
    bool PublishMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason);
    // Staged values are not applied, not replicated, and never evidence for a service ACK.
    bool InspectStagedMagazineProjectionOnServer(const FGuid& OperationId, int32& OutRounds, int64& OutRevision) const;
    // Only the actual published local postimage; still not service or joint-atomicity proof.
    bool InspectPublishedMagazineProjectionOnServer(const FGuid& OperationId, int32& OutRounds, int64& OutRevision) const;

    UFUNCTION(BlueprintPure, Category="Weapons")
    EProximaWeaponState GetWeaponState() const { return State; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    int32 GetLoadedAmmo() const { return LoadedAmmo; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    int32 GetCapacity() const { return Capacity; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    FName GetWeaponDefinitionId() const { return DefinitionId; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    FName GetAmmoDefinitionId() const { return AmmoDefinitionId; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    float GetFireInterval() const { return FireInterval; }

    UFUNCTION(BlueprintPure, Category="Weapons")
    float GetReloadDuration() const { return ReloadDuration; }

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
    friend class FProximaWeaponMagazineProjectionTest;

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
    bool bDurableAmmoAuthorityVerified = false;
    enum class EMagazineProjectionState : uint8 { None, Prepared, Staged, RolledBack, Published };
    EMagazineProjectionState MagazineProjectionState = EMagazineProjectionState::None;
    FGuid MagazineProjectionOperationId;
    int32 MagazineProjectionBeforeRounds = 0;
    int32 MagazineProjectionAfterRounds = 0;
    int64 MagazineProjectionRevision = 0;
    int64 MagazineProjectionAfterRevision = 0;
    int64 MagazineProjectionBeforeSequence = 0;
    int64 MagazineProjectionLeaseEpoch = 0;
    int64 MagazineProjectionCustodyRevision = 0;
    FString MagazineProjectionRaidId;
    FString MagazineProjectionParticipantId;
    FString MagazineProjectionAccountId;
    FString MagazineProjectionCharacterId;
    FString MagazineProjectionDigest;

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

