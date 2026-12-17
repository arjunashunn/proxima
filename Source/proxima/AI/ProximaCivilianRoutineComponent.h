#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaCivilianRoutineComponent.generated.h"

class USphereComponent;
class UNavigationPath;

DECLARE_DELEGATE_RetVal(bool, FProximaCivilianRoutineEligibility);

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaCivilianRoutineConfig
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FVector Post = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TArray<FVector> Waypoints;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float Speed = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float AcceptanceRadius = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float WaypointPause = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float NavSurfaceOffset = -1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TEnumAsByte<ECollisionChannel> ObstacleTraceChannel = ECC_MAX;

    bool IsValid() const;
};

UCLASS(ClassGroup=(AI))
class PROXIMA_API UProximaCivilianRoutineComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaCivilianRoutineComponent();

    bool ConfigureRoutine(const FProximaCivilianRoutineConfig& Config, USphereComponent* InCollision,
        FProximaCivilianRoutineEligibility InEligibility);
    bool IsOperational() const { return bConfigured && !bMovementFailed && IsActive(); }
    static bool IsTransientPawnObstacleHit(const FHitResult& Hit);
    bool PauseForViolenceOnServer(float Duration);
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    virtual void Deactivate() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    FProximaCivilianRoutineConfig Settings;
    FProximaCivilianRoutineEligibility Eligibility;
    TWeakObjectPtr<USphereComponent> Collision;

    UPROPERTY(Transient)
    TObjectPtr<UNavigationPath> ActivePath;

    TArray<FVector> PathPoints;
    int32 PathIndex = 0;
    int32 WaypointIndex = 0;
    double ResumeAt = 0.0;
    bool bConfigured = false;
    bool bReturningToPost = false;
    bool bMovementFailed = false;

    static constexpr double NavRetryDelaySeconds = 3.0;

    bool BuildPath(const FVector& Goal);
    bool IsPathStillValid() const;
    void HoldForNavigationRetry(const UWorld* World);
    void ClearPath();
    void FailMovement();
    void ArriveAtGoal();
};
