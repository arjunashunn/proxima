#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Combat/ProximaCombatEvent.h"
#include "ProximaNpcDeathRecoverySubsystem.generated.h"

enum class EProximaNpcDeathRecoveryState : uint8
{
    NotJournaled,
    OutboxUnavailable,
    OutcomeUnknown,
    ReceiptPersisted
};

struct PROXIMA_API FProximaNpcDeathRecoveryStatus
{
    FGuid EventId;
    FGuid RaidInstanceId;
    FGuid NpcEntityId;
    EProximaNpcRole Role = EProximaNpcRole::Combatant;
    EProximaNpcDeathRecoveryState State = EProximaNpcDeathRecoveryState::NotJournaled;
    bool bActorLost = false;
    FString Failure;
};

// Process-local monitoring only. Persistent replay data belongs to Core's outbox.
UCLASS()
class PROXIMA_API UProximaNpcDeathRecoverySubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Deinitialize() override;
    bool TrackDeathOnServer(const FProximaNpcDeathEvent& Event);
    void NotifyActorLostOnServer(const FGuid& EventId, const AActor* Actor);
    void NotifyCustodyFailureOnServer(const FGuid& EventId, const FString& Failure);
    void RefreshOnServer();
    // This process-local list is not proof of complete raid-wide discovery or restart safety.
    void GetStatusesOnServer(TArray<FProximaNpcDeathRecoveryStatus>& OutStatuses) const;
    bool HasUnresolvedDeathsOnServer() const;

private:
    struct FTrackedDeath
    {
        FProximaNpcDeathRecoveryStatus Status;
        FString MapId;
        TWeakObjectPtr<AActor> Victim;
        FString CustodyFailure;
        FString RetryFailure;
        int32 RetryAttempts = 0;
        bool bRetryInFlight = false;
        bool bRetryStopped = false;
        bool bConflict = false;
    };

    TMap<FGuid, FTrackedDeath> Tracked;
    FTimerHandle RefreshTimer;
};
