#include "AI/ProximaCivilianRoutineComponent.h"

#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

bool FProximaCivilianRoutineConfig::IsValid() const
{
    if (Post.ContainsNaN() || Waypoints.Num() < 2 ||
        !FMath::IsFinite(Speed) || Speed <= 0.0f ||
        !FMath::IsFinite(AcceptanceRadius) || AcceptanceRadius <= 0.0f ||
        !FMath::IsFinite(WaypointPause) || WaypointPause <= 0.0f ||
        !FMath::IsFinite(NavSurfaceOffset) || NavSurfaceOffset < 0.0f ||
        static_cast<int32>(ObstacleTraceChannel) < 0 || ObstacleTraceChannel >= ECC_MAX)
    {
        return false;
    }

    const double MinimumLegSquared = FMath::Square(static_cast<double>(AcceptanceRadius));
    FVector PreviousPoint = Post;
    for (const FVector& Waypoint : Waypoints)
    {
        if (Waypoint.ContainsNaN() ||
            FVector::DistSquared(PreviousPoint, Waypoint) <= MinimumLegSquared)
        {
            return false;
        }
        PreviousPoint = Waypoint;
    }
    if (FVector::DistSquared(PreviousPoint, Post) <= MinimumLegSquared)
    {
        return false;
    }
    return true;
}

UProximaCivilianRoutineComponent::UProximaCivilianRoutineComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetAutoActivate(false);
    SetIsReplicatedByDefault(false);
}

bool UProximaCivilianRoutineComponent::ConfigureRoutine(const FProximaCivilianRoutineConfig& Config,
    USphereComponent* InCollision, FProximaCivilianRoutineEligibility InEligibility)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (bConfigured || IsActive() || !IsValid(Owner) || !Owner->HasAuthority() || !World ||
        World->GetNetMode() == NM_Client || !Config.IsValid() || !IsValid(InCollision) ||
        InCollision->GetOwner() != Owner || InCollision != Owner->GetRootComponent() ||
        !InCollision->IsRegistered() || !InEligibility.IsBound() ||
        !FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
    {
        return false;
    }

    Settings = Config;
    Collision = InCollision;
    Eligibility = MoveTemp(InEligibility);
    bConfigured = true;
    AddTickPrerequisiteComponent(InCollision);
    Activate(true);
    return true;
}

bool UProximaCivilianRoutineComponent::BuildPath(const FVector& Goal)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (!IsValid(Owner) || !World || !FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) ||
        UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(World))
    {
        return false;
    }

    const FVector Offset(0.0, 0.0, Settings.NavSurfaceOffset);
    const FVector Start = Owner->GetActorLocation() - Offset;
    const FVector End = Goal - Offset;
    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Start, End, Owner);
    if (!IsValid(Path) || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.IsEmpty() ||
        FVector::DistSquared(Path->PathPoints[0], Start) > FMath::Square(static_cast<double>(Settings.AcceptanceRadius)) ||
        FVector::DistSquared(Path->PathPoints.Last(), End) > FMath::Square(static_cast<double>(Settings.AcceptanceRadius)))
    {
        return false;
    }

    ClearPath();
    for (const FVector& Point : Path->PathPoints)
    {
        const FVector Center = Point + Offset;
        if (Center.ContainsNaN())
        {
            ClearPath();
            return false;
        }
        PathPoints.Add(Center);
    }
    ActivePath = Path;
    return true;
}

bool UProximaCivilianRoutineComponent::PauseForViolenceOnServer(const float Duration)
{
    const AActor* Owner = GetOwner();
    const UWorld* World = GetWorld();
    if (!IsValid(Owner) || !Owner->HasAuthority() || !World || World->GetNetMode() == NM_Client ||
        !IsOperational() || !Eligibility.IsBound() || !Eligibility.Execute() ||
        !FMath::IsFinite(Duration) || Duration <= 0.0f) return false;
    ResumeAt = FMath::Max(ResumeAt, static_cast<double>(World->GetTimeSeconds()) + Duration);
    ClearPath();
    return true;
}

bool UProximaCivilianRoutineComponent::IsTransientPawnObstacleHit(const FHitResult& Hit)
{
    return Hit.bBlockingHit && IsValid(Cast<APawn>(Hit.GetActor()));
}

bool UProximaCivilianRoutineComponent::IsPathStillValid() const
{
    if (!GetWorld() || !FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) ||
        !IsValid(ActivePath) || !ActivePath->IsValid() || ActivePath->IsPartial() ||
        ActivePath->PathPoints.Num() != PathPoints.Num())
    {
        return false;
    }

    const FVector Offset(0.0, 0.0, Settings.NavSurfaceOffset);
    for (int32 Index = 0; Index < PathPoints.Num(); ++Index)
    {
        if (!PathPoints[Index].Equals(ActivePath->PathPoints[Index] + Offset, 0.0))
        {
            return false;
        }
    }
    return true;
}

void UProximaCivilianRoutineComponent::TickComponent(float DeltaTime, ELevelTick TickType,
    FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    USphereComponent* Sphere = Collision.Get();
    if (!bConfigured)
    {
        return;
    }
    if (!IsValid(Owner) || !IsValid(Sphere))
    {
        FailMovement();
        return;
    }
    if (!Owner->HasAuthority() || !World || World->GetNetMode() == NM_Client)
    {
        return;
    }
    if (!Eligibility.IsBound() || !Eligibility.Execute())
    {
        ClearPath();
        return;
    }
    if (bMovementFailed || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0.0f || World->GetTimeSeconds() < ResumeAt)
    {
        return;
    }
    if (!Settings.IsValid() || (!bReturningToPost && !Settings.Waypoints.IsValidIndex(WaypointIndex)))
    {
        FailMovement();
        return;
    }

    const FVector Goal = bReturningToPost ? Settings.Post : Settings.Waypoints[WaypointIndex];
    if (FVector::DistSquared(Owner->GetActorLocation(), Goal) <=
        FMath::Square(static_cast<double>(Settings.AcceptanceRadius)))
    {
        ArriveAtGoal();
        return;
    }
    if (!FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
    {
        FailMovement();
        return;
    }
    if (UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(World))
    {
        HoldForNavigationRetry(World);
        return;
    }
    if (PathPoints.IsEmpty() && !BuildPath(Goal))
    {
        HoldForNavigationRetry(World);
        return;
    }
    if (!IsPathStillValid())
    {
        HoldForNavigationRetry(World);
        return;
    }

    const double AcceptanceSquared = FMath::Square(static_cast<double>(Settings.AcceptanceRadius));
    while (PathIndex < PathPoints.Num() &&
        FVector::DistSquared(Owner->GetActorLocation(), PathPoints[PathIndex]) <= AcceptanceSquared)
    {
        ++PathIndex;
    }
    if (PathIndex >= PathPoints.Num())
    {
        ArriveAtGoal();
        return;
    }

    const FVector Start = Owner->GetActorLocation();
    const FVector ToPoint = PathPoints[PathIndex] - Start;
    const double Distance = ToPoint.Size();
    const double MaxStep = static_cast<double>(Settings.Speed) * DeltaTime;
    const float Radius = Sphere->GetScaledSphereRadius();
    if (Sphere->GetCollisionEnabled() == ECollisionEnabled::NoCollision ||
        !FMath::IsFinite(Radius) || Radius <= 0.0f || !FMath::IsFinite(Distance) || Distance <= 0.0 ||
        !FMath::IsFinite(MaxStep) || MaxStep <= 0.0)
    {
        FailMovement();
        return;
    }

    const FVector Delta = ToPoint * (FMath::Min(Distance, MaxStep) / Distance);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaCivilianRoutine), false, Owner);
    FHitResult Hit;
    if (World->SweepSingleByChannel(Hit, Start, Start + Delta, FQuat::Identity, Settings.ObstacleTraceChannel,
        FCollisionShape::MakeSphere(Radius), Params))
    {
        if (IsTransientPawnObstacleHit(Hit))
        {
            ResumeAt = World->GetTimeSeconds() + 0.5;
            return;
        }
        FailMovement();
        return;
    }

    Sphere->MoveComponent(Delta, Sphere->GetComponentQuat(), true, &Hit, MOVECOMP_NoFlags, ETeleportType::None);
    if (IsTransientPawnObstacleHit(Hit))
    {
        ResumeAt = World->GetTimeSeconds() + 0.5;
        return;
    }
    if (Hit.bBlockingHit || !Owner->GetActorLocation().Equals(Start + Delta, KINDA_SMALL_NUMBER))
    {
        FailMovement();
        return;
    }

    const FVector Direction = Delta.GetSafeNormal2D();
    if (!Direction.IsNearlyZero())
    {
        Owner->SetActorRotation(FRotator(0.0f, Direction.Rotation().Yaw, 0.0f));
    }
}

void UProximaCivilianRoutineComponent::ArriveAtGoal()
{
    ClearPath();
    if (bReturningToPost)
    {
        bReturningToPost = false;
    }
    else if (++WaypointIndex >= Settings.Waypoints.Num())
    {
        WaypointIndex = 0;
        bReturningToPost = true;
    }
    ResumeAt = GetWorld() ? GetWorld()->GetTimeSeconds() + Settings.WaypointPause : 0.0;
}

void UProximaCivilianRoutineComponent::FailMovement()
{
    bMovementFailed = true;
    ClearPath();
    Deactivate();
    UE_LOG(LogTemp, Error, TEXT("Civilian routine stopped: navigation path or swept movement was invalid."));
}

void UProximaCivilianRoutineComponent::HoldForNavigationRetry(const UWorld* World)
{
    ClearPath();
    if (World)
    {
        ResumeAt = FMath::Max(ResumeAt, static_cast<double>(World->GetTimeSeconds()) + NavRetryDelaySeconds);
    }
}

void UProximaCivilianRoutineComponent::ClearPath()
{
    PathPoints.Reset();
    ActivePath = nullptr;
    PathIndex = 0;
}

void UProximaCivilianRoutineComponent::Deactivate()
{
    bConfigured = false;
    ClearPath();
    Super::Deactivate();
}

void UProximaCivilianRoutineComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ClearPath();
    Eligibility.Unbind();
    Super::EndPlay(EndPlayReason);
}
