#include "AI/ProximaGuardPatrolComponent.h"

#include "AI/ProximaGuardComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

bool FProximaGuardPatrolConfig::IsValid() const
{
    if (!bHasPost || Post.ContainsNaN() || Waypoints.IsEmpty() ||
        !FMath::IsFinite(Speed) || Speed <= 0.0f ||
        !FMath::IsFinite(AcceptanceRadius) || AcceptanceRadius <= 0.0f ||
        !FMath::IsFinite(WaypointPause) || WaypointPause <= 0.0f ||
        !FMath::IsFinite(NavSurfaceOffset) || NavSurfaceOffset < 0.0f ||
        static_cast<int32>(ObstacleTraceChannel) < 0 || ObstacleTraceChannel >= ECC_MAX)
    {
        return false;
    }
    for (const FVector& Waypoint : Waypoints)
    {
        if (Waypoint.ContainsNaN())
        {
            return false;
        }
    }
    return true;
}

UProximaGuardPatrolComponent::UProximaGuardPatrolComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    SetAutoActivate(false);
    SetIsReplicatedByDefault(false);
}

bool UProximaGuardPatrolComponent::ConfigurePatrol(const FProximaGuardPatrolConfig& Config,
    UProximaGuardComponent* InGuard, FProximaGuardPatrolEligibility InEligibility)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (bConfigured || IsActive() || !IsValid(Owner) || !Owner->HasAuthority() || !World ||
        World->GetNetMode() == NM_Client || !Config.IsValid() || !IsValid(InGuard) ||
        InGuard->GetOwner() != Owner || !InGuard->IsRegistered() || !InEligibility.IsBound() ||
        !Cast<USphereComponent>(Owner->GetRootComponent()) ||
        !FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
    {
        return false;
    }
    Settings = Config;
    Guard = InGuard;
    Eligibility = MoveTemp(InEligibility);
    bConfigured = true;
    AddTickPrerequisiteComponent(InGuard);
    return true;
}

bool UProximaGuardPatrolComponent::BuildPath(const FVector& Goal)
{
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    if (!IsValid(Owner) || !World || !FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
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

bool UProximaGuardPatrolComponent::IsPathStillValid() const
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

void UProximaGuardPatrolComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    AActor* Owner = GetOwner();
    UWorld* World = GetWorld();
    UProximaGuardComponent* Behavior = Guard.Get();
    if (!bConfigured || !IsValid(Owner) || !Owner->HasAuthority() || !World || World->GetNetMode() == NM_Client)
    {
        return;
    }
    if (!IsValid(Behavior) || !Behavior->IsActive() || Behavior->GetGuardState() != EProximaGuardState::Idle ||
        !Eligibility.IsBound() || !Eligibility.Execute())
    {
        ClearPath();
        bReturningToPost = true;
        return;
    }
    if (bMovementFailed || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0.0f || World->GetTimeSeconds() < ResumeAt)
    {
        return;
    }

    const FVector Goal = bReturningToPost ? Settings.Post : Settings.Waypoints[WaypointIndex];
    if (FVector::DistSquared(Owner->GetActorLocation(), Goal) <= FMath::Square(static_cast<double>(Settings.AcceptanceRadius)))
    {
        ClearPath();
        if (bReturningToPost)
        {
            bReturningToPost = false;
        }
        else
        {
            WaypointIndex = (WaypointIndex + 1) % Settings.Waypoints.Num();
        }
        ResumeAt = World->GetTimeSeconds() + Settings.WaypointPause;
        return;
    }
    if (PathPoints.IsEmpty() && !BuildPath(Goal))
    {
        bMovementFailed = true;
        return;
    }
    if (!IsPathStillValid())
    {
        bMovementFailed = true;
        ClearPath();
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
        ClearPath();
        bMovementFailed = true;
        return;
    }

    USphereComponent* Sphere = Cast<USphereComponent>(Owner->GetRootComponent());
    const FVector Start = Owner->GetActorLocation();
    const FVector ToPoint = PathPoints[PathIndex] - Start;
    const double Distance = ToPoint.Size();
    const double MaxStep = static_cast<double>(Settings.Speed) * DeltaTime;
    const float Radius = IsValid(Sphere) ? Sphere->GetScaledSphereRadius() : 0.0f;
    if (!IsValid(Sphere) || Sphere->GetCollisionEnabled() == ECollisionEnabled::NoCollision ||
        !FMath::IsFinite(Radius) || Radius <= 0.0f || !FMath::IsFinite(Distance) || Distance <= 0.0 ||
        !FMath::IsFinite(MaxStep) || MaxStep <= 0.0)
    {
        bMovementFailed = true;
        ClearPath();
        return;
    }
    const FVector Delta = ToPoint * (FMath::Min(Distance, MaxStep) / Distance);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaGuardPatrol), false, Owner);
    FHitResult Hit;
    if (World->SweepSingleByChannel(Hit, Start, Start + Delta, FQuat::Identity, Settings.ObstacleTraceChannel,
        FCollisionShape::MakeSphere(Radius), Params))
    {
        bMovementFailed = true;
        ClearPath();
        return;
    }
    Sphere->MoveComponent(Delta, Sphere->GetComponentQuat(), true, &Hit, MOVECOMP_NoFlags, ETeleportType::None);
    if (Hit.bBlockingHit || !Owner->GetActorLocation().Equals(Start + Delta, KINDA_SMALL_NUMBER))
    {
        bMovementFailed = true;
        ClearPath();
    }
}

void UProximaGuardPatrolComponent::ClearPath()
{
    PathPoints.Reset();
    ActivePath = nullptr;
    PathIndex = 0;
}

void UProximaGuardPatrolComponent::Deactivate()
{
    ClearPath();
    bReturningToPost = true;
    Super::Deactivate();
}

void UProximaGuardPatrolComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ClearPath();
    Eligibility.Unbind();
    Super::EndPlay(EndPlayReason);
}
