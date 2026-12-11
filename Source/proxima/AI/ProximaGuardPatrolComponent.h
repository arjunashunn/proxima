#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaGuardPatrolComponent.generated.h"

class UProximaGuardComponent;
class UNavigationPath;

DECLARE_DELEGATE_RetVal(bool, FProximaGuardPatrolEligibility);

struct PROXIMA_API FProximaGuardPatrolConfig
{
    bool bHasPost = false;
    FVector Post = FVector::ZeroVector;
    TArray<FVector> Waypoints;
    float Speed = 0.0f;
    float AcceptanceRadius = 0.0f;
    float WaypointPause = 0.0f;
    float NavSurfaceOffset = -1.0f;
    ECollisionChannel ObstacleTraceChannel = ECC_MAX;

    bool IsValid() const;
};

UCLASS(ClassGroup=(AI))
class PROXIMA_API UProximaGuardPatrolComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaGuardPatrolComponent();
    bool ConfigurePatrol(const FProximaGuardPatrolConfig& Config, UProximaGuardComponent* InGuard,
        FProximaGuardPatrolEligibility InEligibility);
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void Deactivate() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    FProximaGuardPatrolConfig Settings;
    FProximaGuardPatrolEligibility Eligibility;
    TWeakObjectPtr<UProximaGuardComponent> Guard;
    UPROPERTY(Transient)
    TObjectPtr<UNavigationPath> ActivePath;
    TArray<FVector> PathPoints;
    int32 PathIndex = 0;
    int32 WaypointIndex = 0;
    double ResumeAt = 0.0;
    bool bConfigured = false;
    bool bReturningToPost = true;
    bool bMovementFailed = false;

    bool BuildPath(const FVector& Goal);
    bool IsPathStillValid() const;
    void ClearPath();
};
