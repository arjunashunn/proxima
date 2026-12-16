#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Player/ProximaThreatSources.h"
#include "ProximaThreatWarningComponent.generated.h"

class UProximaGuardComponent;
class AProximaCharacter;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FProximaThreatWarningChanged, bool, bActive);

UCLASS(ClassGroup=(Proxima), BlueprintType, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaThreatWarningComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaThreatWarningComponent();
    virtual void Deactivate() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    UFUNCTION(BlueprintPure, Category="Proxima|Threat")
    bool IsThreatWarningActive() const { return bThreatWarningActive; }

    UPROPERTY(BlueprintAssignable, Category="Proxima|Threat")
    FProximaThreatWarningChanged OnThreatWarningChanged;

private:
    friend class UProximaGuardComponent;
    friend class AProximaCharacter;
    friend class FProximaGuardUnavailableWeaponTest;

    UPROPERTY(ReplicatedUsing=OnRep_ThreatWarning)
    bool bThreatWarningActive = false;

    FProximaThreatSources ThreatSources;

    bool AddThreatSource(UProximaGuardComponent* Source);
    void RemoveThreatSource(UProximaGuardComponent* Source);
    bool HasThreatSource(UProximaGuardComponent* Source) const;
    void ResetThreatSources();
    void RefreshWarning();

    UFUNCTION()
    void OnRep_ThreatWarning();

};
