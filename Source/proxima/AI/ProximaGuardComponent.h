#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaGuardComponent.generated.h"

class UProximaWeaponComponent;
class UProximaThreatWarningComponent;
class APawn;
struct FProximaNpcDeathEvent;

// The raid integration must bind this on the server for both guard and target.
DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaGuardParticipantCheck, const AActor*);

struct PROXIMA_API FProximaGuardBehaviorConfig
{
    float SightRange = 0.0f;
    float AttackRange = 0.0f;
    float SenseInterval = 0.0f;
    float AttackInterval = 0.0f;
    float RetryInterval = 0.0f;
    float WarningInterval = 0.0f;
    int32 MaxCandidates = 0;
};

UENUM(BlueprintType)
enum class EProximaGuardState : uint8
{
    Inactive,
    Idle,
    Engage,
    Recover,
    Terminal
};

UCLASS(ClassGroup=(AI), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaGuardComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaGuardComponent();
    virtual void Deactivate() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    void SetParticipantValidator(FProximaGuardParticipantCheck Validator);
    bool ConfigureBehavior(const FProximaGuardBehaviorConfig& Config);
    bool AlertCivilianDeathOnServer(const FProximaNpcDeathEvent& Event);

    UFUNCTION(BlueprintPure, Category="Proxima|Guard")
    EProximaGuardState GetGuardState() const { return State; }

protected:
    // Prototype-only values: zero disables the guard until explicitly configured.
    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float SightRange = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float AttackRange = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float SenseInterval = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float AttackInterval = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float RetryInterval = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0.0"))
    float WarningInterval = 0.0f;

    UPROPERTY(EditAnywhere, Category="Proxima|Guard|Prototype", meta=(ClampMin="0", ClampMax="64"))
    int32 MaxCandidates = 0;

private:
    friend class FProximaGuardUnavailableWeaponTest;
    EProximaGuardState State = EProximaGuardState::Inactive;
    FProximaGuardParticipantCheck ParticipantValidator;
    TWeakObjectPtr<UProximaWeaponComponent> BoundWeapon;
    TWeakObjectPtr<AActor> ObservedTarget;
    TWeakObjectPtr<UProximaThreatWarningComponent> ObservedWarning;
    TWeakObjectPtr<APawn> AlertedTarget;
    TSet<FGuid> ProcessedCivilianAlerts;
    double AlertUntil = 0.0;
    FGuid PendingRequestId;
    double NextSenseTime = 0.0;
    double NextAttemptTime = 0.0;
    double RecoverUntil = 0.0;
    double WarningUntil = 0.0;

    void UnbindWeapon();
    void SenseAndAct(double Now);
    void ClearObservedTarget();

    UFUNCTION()
    void OnWeaponActionResolved(FGuid RequestId, FName Result);
};
