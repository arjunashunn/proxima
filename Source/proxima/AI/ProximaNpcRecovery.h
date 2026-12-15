#pragma once

#include "CoreMinimal.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"

class FJsonObject;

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

    // Both snapshots require independent authentication, fencing and completeness proof.
    // The previous snapshot must be a trusted high-water mark, not a local guess.
    PROXIMA_API bool ValidateIdentitySnapshotTransition(
        const FProximaNpcRecoveryIdentitySnapshot& Previous,
        const FProximaNpcRecoveryIdentitySnapshot& Candidate,
        const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
        const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters);

    // Structural decoder only: caller must authenticate transport and independently
    // establish the expected lease, trusted high-water mark, catalog and roster.
    PROXIMA_API bool DecodeLocalIdentitySnapshot(const TSharedPtr<FJsonObject>& Body,
        const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
        const FString& ExpectedManifestId, uint64 ExpectedLeaseEpoch, uint64 MinimumRevision,
        const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters,
        const TMap<FName, FString>& CanonicalItemIds, const TMap<FName, int32>& ItemLimits,
        FProximaNpcRecoveryIdentitySnapshot& OutSnapshot);

    PROXIMA_API EProximaNpcRecoveryAction GetRequiredAction(const FProximaNpcRecoveryIdentity& Identity);

    // Identity binding is not full live-state restoration and does not authorize composition.
    PROXIMA_API bool BindLivingGuardIdentity(const FProximaNpcRecoveryIdentity& Identity,
        FProximaGuardActorConfig& InOutConfig);
    PROXIMA_API bool BindLivingCivilianIdentity(const FProximaNpcRecoveryIdentity& Identity,
        FProximaCivilianActorConfig& InOutConfig);
}
