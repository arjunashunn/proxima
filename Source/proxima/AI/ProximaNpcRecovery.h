#pragma once

#include "CoreMinimal.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"

// Proposed adapter types only. They are not evidence of an authenticated or durable registry.
enum class EProximaNpcRecoveryLifecycle : uint8
{
    Alive,
    DeathPending,
    DeathCommitted
};

enum class EProximaNpcRecoveryAction : uint8
{
    Invalid,
    RequireLiveCheckpoint,
    RequireDeathOutboxReplay,
    RequireCurrentCustodySnapshot,
    SuppressCommittedCivilian
};

struct PROXIMA_API FProximaNpcRecoveryIdentity
{
    FString EncounterKey;
    FGuid RaidInstanceId;
    FGuid NpcEntityId;
    EProximaNpcRole Role = EProximaNpcRole::Combatant;
    EProximaNpcRecoveryLifecycle Lifecycle = EProximaNpcRecoveryLifecycle::Alive;
    FGuid WeaponInstanceId;
    TArray<FProximaInventoryItem> OriginalEquipment;
    FGuid DeathEventId;
    FGuid CorpseContainerId;
    FGuid LootCustodyId;
    uint64 CustodyRevision = 0;
    FString ConsequenceId;
};

struct PROXIMA_API FProximaNpcRecoveryExpectedEncounter
{
    FString EncounterKey;
    EProximaNpcRole Role = EProximaNpcRole::Combatant;
};

struct PROXIMA_API FProximaNpcRecoveryIdentitySnapshot
{
    FGuid RaidInstanceId;
    FString CatalogDigest;
    uint64 Revision = 0;
    TArray<FProximaNpcRecoveryIdentity> Encounters;
};

namespace ProximaNpcRecovery
{
    // The caller must independently authenticate, fence and prove completeness of the snapshot.
    PROXIMA_API bool ValidateIdentitySnapshot(const FProximaNpcRecoveryIdentitySnapshot& Snapshot,
        const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
        const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters);

    PROXIMA_API EProximaNpcRecoveryAction GetRequiredAction(const FProximaNpcRecoveryIdentity& Identity);

    // Identity binding is not full live-state restoration and does not authorize composition.
    PROXIMA_API bool BindLivingGuardIdentity(const FProximaNpcRecoveryIdentity& Identity,
        FProximaGuardActorConfig& InOutConfig);
    PROXIMA_API bool BindLivingCivilianIdentity(const FProximaNpcRecoveryIdentity& Identity,
        FProximaCivilianActorConfig& InOutConfig);
}
