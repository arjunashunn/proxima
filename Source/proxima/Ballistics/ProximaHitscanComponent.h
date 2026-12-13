#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "ProximaHitscanComponent.generated.h"

// Both policies must be synchronous and side-effect-free. The shot policy must validate
// server-observed aim, attacker and active raid state. The target policy must validate
// same-raid membership and combat eligibility.
DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaHitscanShotValidator, const FProximaAcceptedShot&);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaHitscanTargetValidator, const FProximaAcceptedShot&, const AActor*);

enum class EProximaHitscanResult : uint8
{
    Rejected,
    Duplicate,
    Miss,
    Blocked,
    DamageRejected,
    DamageApplied
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FProximaHitscanResolved, const FGuid&, EProximaHitscanResult);

UCLASS(ClassGroup=(Ballistics), meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaHitscanComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaHitscanComponent();

    // Call once on the server before firing. Policy approval covers a current-state,
    // first-blocking line trace and explicitly excludes rewind and mitigation.
    // Reserve enough transactions for the raid: a full ledger fails closed.
    // Exactly one resolver can register with a weapon; public shot observers do not resolve hits.
    bool ConfigureHitscan(UProximaWeaponComponent* InWeapon, FGuid InRaidId, FGuid InWeaponId,
        FName InDefinitionId, float InRange, float InDamage, ECollisionChannel InChannel,
        int32 InMaxTransactions, bool bApprovedTracePolicy, bool bApprovedNoMitigation,
        FProximaHitscanShotValidator InShotValidator, FProximaHitscanTargetValidator InTargetValidator);

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    // Server-only diagnostics; this is not a replicated hit or presentation event.
    FProximaHitscanResolved OnHitscanResolved;

private:
    friend class UProximaWeaponComponent;
    friend class FProximaHitscanTest;
    friend class FProximaHitscanPreconsumptionTest;
    friend class FProximaHitscanDurableAuthorityTest;

    bool CanResolveWeaponShot(const UProximaWeaponComponent* ExpectedWeapon, const FGuid& ExpectedRaidId,
        const FGuid& ExpectedWeaponId, FName ExpectedDefinitionId, EProximaBallisticPolicy ExpectedPolicy) const;
    void OnAcceptedShot(const FProximaAcceptedShot& Shot);

    TWeakObjectPtr<UProximaWeaponComponent> Weapon;
    FGuid RaidId;
    FGuid WeaponId;
    FName DefinitionId;
    float Range = 0.0f;
    float Damage = 0.0f;
    ECollisionChannel Channel = ECC_MAX;
    int32 MaxTransactions = 0;
    int64 LastSequence = 0;
    TSet<FGuid> ProcessedShots;
    FProximaHitscanShotValidator ShotValidator;
    FProximaHitscanTargetValidator TargetValidator;
    bool bConfigured = false;
};
