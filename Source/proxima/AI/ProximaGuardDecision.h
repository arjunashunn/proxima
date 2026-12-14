#pragma once

#include "CoreMinimal.h"

class AActor;

namespace ProximaGuardDecision
{
    constexpr int32 MaxSupportedCandidates = 64;
    constexpr int32 MaxRememberedCivilianAlerts = 256;

    inline bool IsConfigurationValid(float SightRange, float AttackRange, float SenseInterval,
        float AttackInterval, float RetryInterval, float WarningInterval, int32 MaxCandidates)
    {
        return FMath::IsFinite(SightRange) && SightRange > 0.0f &&
            FMath::IsFinite(AttackRange) && AttackRange > 0.0f && AttackRange <= SightRange &&
            FMath::IsFinite(SenseInterval) && SenseInterval > 0.0f &&
            FMath::IsFinite(AttackInterval) && AttackInterval > 0.0f &&
            FMath::IsFinite(RetryInterval) && RetryInterval > 0.0f &&
            FMath::IsFinite(WarningInterval) && WarningInterval > 0.0f &&
            MaxCandidates > 0 && MaxCandidates <= MaxSupportedCandidates;
    }

    inline bool IsWithinRange(const FVector& Origin, const FVector& Target, float Range)
    {
        return !Origin.ContainsNaN() && !Target.ContainsNaN() && FMath::IsFinite(Range) &&
            Range > 0.0f && FVector::DistSquared(Origin, Target) <= FMath::Square(static_cast<double>(Range));
    }

    inline bool ComesBefore(int32 LeftId, const FString& LeftPath, int32 RightId, const FString& RightPath)
    {
        return LeftId < RightId || (LeftId == RightId && LeftPath.Compare(RightPath, ESearchCase::CaseSensitive) < 0);
    }

    inline bool CandidateComesBefore(bool bLeftAlerted, int32 LeftId, const FString& LeftPath,
        bool bRightAlerted, int32 RightId, const FString& RightPath)
    {
        return bLeftAlerted != bRightAlerted ? bLeftAlerted :
            ComesBefore(LeftId, LeftPath, RightId, RightPath);
    }

    inline bool IsAlertPriority(const AActor* Candidate, const AActor* Alerted, double Now, double Until)
    {
        return Candidate && Candidate == Alerted && Now < Until;
    }

    inline double WarningDelay(float NormalDelay, bool bAlerted)
    {
        return NormalDelay * (bAlerted ? 0.5 : 1.0);
    }

    inline bool TryRememberCivilianAlert(TSet<FGuid>& Events, const FGuid& EventId)
    {
        if (!EventId.IsValid() || Events.Contains(EventId) || Events.Num() >= MaxRememberedCivilianAlerts)
        {
            return false;
        }
        Events.Add(EventId);
        return true;
    }

    inline bool CanRequestAttack(double Now, double WarningUntil, double NextAttemptTime,
        const FVector& Origin, const FVector& Target, float AttackRange)
    {
        return Now >= WarningUntil && Now >= NextAttemptTime && IsWithinRange(Origin, Target, AttackRange);
    }

    inline bool IsCurrentActionResolution(const FGuid& PendingRequestId, const FGuid& RequestId)
    {
        return PendingRequestId.IsValid() && RequestId.IsValid() && PendingRequestId == RequestId;
    }
}
