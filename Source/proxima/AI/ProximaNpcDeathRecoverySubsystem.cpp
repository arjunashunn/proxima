#include "AI/ProximaNpcDeathRecoverySubsystem.h"

#include "Core/ProximaGameApiSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "TimerManager.h"

void UProximaNpcDeathRecoverySubsystem::Deinitialize()
{
    if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(RefreshTimer);
    Super::Deinitialize();
}

bool UProximaNpcDeathRecoverySubsystem::TrackDeathOnServer(const FProximaNpcDeathEvent& Event)
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client || !Event.EventId.IsValid() ||
        !Event.RaidInstanceId.IsValid() || !Event.VictimEntityId.IsValid() ||
        !IsValid(Event.VictimActor.Get()) || Event.VictimActor->GetWorld() != World ||
        !Event.VictimActor->HasAuthority())
    {
        return false;
    }

    if (FTrackedDeath* Existing = Tracked.Find(Event.EventId))
    {
        const bool bMatches = Existing->Status.RaidInstanceId == Event.RaidInstanceId &&
            Existing->Status.NpcEntityId == Event.VictimEntityId && Existing->Status.Role == Event.VictimRole &&
            Existing->Victim.Get() == Event.VictimActor.Get();
        if (!bMatches)
        {
            Existing->Status.State = EProximaNpcDeathRecoveryState::OutboxUnavailable;
            Existing->Status.Failure = TEXT("Conflicting local NPC death identity requires manual reconciliation.");
            Existing->bRetryStopped = true;
            Existing->bConflict = true;
        }
        return bMatches;
    }

    FTrackedDeath& Entry = Tracked.Add(Event.EventId);
    Entry.Status.EventId = Event.EventId;
    Entry.Status.RaidInstanceId = Event.RaidInstanceId;
    Entry.Status.NpcEntityId = Event.VictimEntityId;
    Entry.Status.Role = Event.VictimRole;
    Entry.Status.Failure = TEXT("Death event has not been verified in the local outbox.");
    Entry.Victim = Event.VictimActor.Get();
    FName MapId;
    if (World->GetOutermost() &&
        UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), MapId))
    {
        Entry.MapId = MapId.ToString();
    }
    if (!World->GetTimerManager().IsTimerActive(RefreshTimer))
    {
        World->GetTimerManager().SetTimer(RefreshTimer, this,
            &UProximaNpcDeathRecoverySubsystem::RefreshOnServer, 2.0f, true);
    }
    return true;
}

void UProximaNpcDeathRecoverySubsystem::NotifyActorLostOnServer(const FGuid& EventId, const AActor* Actor)
{
    if (FTrackedDeath* Entry = Tracked.Find(EventId))
    {
        if (Entry->Victim.GetEvenIfUnreachable() == Actor)
        {
            Entry->Status.bActorLost = true;
            Entry->Victim.Reset();
        }
    }
}

void UProximaNpcDeathRecoverySubsystem::NotifyCustodyFailureOnServer(const FGuid& EventId, const FString& Failure)
{
    if (FTrackedDeath* Entry = Tracked.Find(EventId))
    {
        Entry->CustodyFailure = Failure;
        Entry->Status.Failure = Failure;
    }
}

void UProximaNpcDeathRecoverySubsystem::RefreshOnServer()
{
    UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) return;
    UGameInstance* GameInstance = World->GetGameInstance();
    UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;

    for (TPair<FGuid, FTrackedDeath>& Pair : Tracked)
    {
        FTrackedDeath& Entry = Pair.Value;
        if (!Entry.Victim.IsValid()) Entry.Status.bActorLost = true;
        if (Entry.bConflict) continue;
        if (!Api || Entry.MapId.IsEmpty())
        {
            Entry.Status.State = EProximaNpcDeathRecoveryState::OutboxUnavailable;
            Entry.Status.Failure = TEXT("Death outbox or canonical raid map is unavailable.");
            continue;
        }

        TArray<FGuid> EventIds;
        FString Failure;
        if (!Api->GetNpcDeathOutboxEvents(Entry.MapId, Entry.Status.RaidInstanceId, EventIds, Failure))
        {
            Entry.Status.State = EProximaNpcDeathRecoveryState::OutboxUnavailable;
            Entry.Status.Failure = Failure;
            continue;
        }
        if (!EventIds.Contains(Pair.Key))
        {
            Entry.Status.State = EProximaNpcDeathRecoveryState::NotJournaled;
            Entry.Status.Failure = TEXT("Death event is absent from the outbox; exact replay cannot be assumed.");
            continue;
        }
        TSharedPtr<FJsonObject> Receipt;
        if (Api->GetNpcDeathOutboxReceipt(Entry.MapId, Entry.Status.RaidInstanceId, Pair.Key, Receipt, Failure))
        {
            Entry.Status.State = EProximaNpcDeathRecoveryState::ReceiptPersisted;
            Entry.Status.Failure = Entry.Status.Role == EProximaNpcRole::Combatant
                ? (Entry.CustodyFailure.IsEmpty()
                    ? TEXT("Historical receipt requires current custody and unique corpse placement.")
                    : Entry.CustodyFailure)
                : FString();
            continue;
        }

        Entry.Status.State = EProximaNpcDeathRecoveryState::OutcomeUnknown;
        Entry.Status.Failure = Entry.RetryFailure.IsEmpty() ? Failure : Entry.RetryFailure;
        if (!Entry.Status.bActorLost || Entry.bRetryInFlight || Entry.bRetryStopped || Entry.RetryAttempts >= 4)
            continue;
        if (Api->IsNpcDeathRequestInFlight(Pair.Key)) continue;

        Entry.bRetryInFlight = true;
        ++Entry.RetryAttempts;
        const FGuid EventId = Pair.Key;
        const TWeakObjectPtr<UProximaNpcDeathRecoverySubsystem> WeakThis(this);
        const bool bQueued = Api->RetryNpcDeathOutbox(Entry.MapId, Entry.Status.RaidInstanceId, EventId,
            FProximaGameApiCompletion::CreateLambda([WeakThis, EventId](const FProximaGameApiResponse& Response)
            {
                UProximaNpcDeathRecoverySubsystem* Self = WeakThis.Get();
                FTrackedDeath* Current = Self ? Self->Tracked.Find(EventId) : nullptr;
                if (!Current) return;
                Current->bRetryInFlight = false;
                if (!Response.bSucceeded)
                {
                    Current->RetryFailure = Response.ErrorMessage.IsEmpty()
                        ? Response.ErrorCode.ToString() : Response.ErrorMessage;
                    Current->Status.Failure = Current->RetryFailure;
                    if (!Response.bRetryable) Current->bRetryStopped = true;
                }
            }), Failure);
        if (!bQueued)
        {
            Entry.bRetryInFlight = false;
            Entry.RetryFailure = Failure;
            Entry.Status.Failure = Failure;
        }
    }
}

void UProximaNpcDeathRecoverySubsystem::GetStatusesOnServer(TArray<FProximaNpcDeathRecoveryStatus>& OutStatuses) const
{
    OutStatuses.Reset();
    const UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) return;
    for (const TPair<FGuid, FTrackedDeath>& Entry : Tracked) OutStatuses.Add(Entry.Value.Status);
}

bool UProximaNpcDeathRecoverySubsystem::HasUnresolvedDeathsOnServer() const
{
    const UWorld* World = GetWorld();
    if (!World || World->GetNetMode() == NM_Client) return true;
    for (const TPair<FGuid, FTrackedDeath>& Entry : Tracked)
    {
        if (!(Entry.Value.Status.Role == EProximaNpcRole::Civilian &&
              Entry.Value.Status.State == EProximaNpcDeathRecoveryState::ReceiptPersisted))
            return true;
    }
    return false;
}
