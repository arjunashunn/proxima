#include "Weapons/ProximaWeaponComponent.h"
#include "Weapons/ProximaWeaponAmmoAuthority.h"
#include "GameFramework/Actor.h"

namespace
{
    constexpr int64 MaxSafeRevision = 9007199254740991LL;

    bool CanAccessProjection(const UProximaWeaponComponent* Weapon)
    {
        return IsInGameThread() && IsValid(Weapon) && Weapon->IsRegistered() &&
            IsValid(Weapon->GetOwner()) && Weapon->GetOwner()->HasAuthority() &&
            !Weapon->GetOwner()->IsActorBeingDestroyed();
    }

    bool IsDigest(const FString& Digest)
    {
        if (Digest.Len() != 64) return false;
        for (const TCHAR Character : Digest)
        {
            if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
                (Character >= TEXT('a') && Character <= TEXT('f')))) return false;
        }
        return true;
    }

    bool HasUniqueWeapon(const ProximaWeaponAmmoAuthority::FSnapshot& Snapshot,
        const FString& WeaponId, const FString& WeaponDefinition,
        const FString& AmmoDefinition, int32 Capacity,
        const ProximaWeaponAmmoAuthority::FMagazine*& OutMagazine)
    {
        using namespace ProximaWeaponAmmoAuthority;
        const FAmmoItem* WeaponItem = nullptr;
        OutMagazine = nullptr;
        for (const FAmmoItem& Item : Snapshot.Items)
        {
            if (Item.InstanceId == WeaponId)
            {
                if (WeaponItem) return false;
                WeaponItem = &Item;
            }
        }
        for (const FMagazine& Magazine : Snapshot.Magazines)
        {
            if (Magazine.WeaponInstanceId == WeaponId)
            {
                if (OutMagazine) return false;
                OutMagazine = &Magazine;
            }
        }
        return WeaponItem && WeaponItem->Quantity == 1 && WeaponItem->DefinitionId == WeaponDefinition &&
            OutMagazine && OutMagazine->AmmoDefinitionId == AmmoDefinition &&
            Capacity > 0 && OutMagazine->Capacity == Capacity &&
            OutMagazine->LoadedRounds >= 0 && OutMagazine->LoadedRounds <= Capacity &&
            OutMagazine->Revision >= 1 && OutMagazine->Revision <= MaxSafeRevision;
    }
}

bool UProximaWeaponComponent::BindMagazineProjectionBaselineOnServer(
    const ProximaWeaponAmmoAuthority::FSnapshot& Snapshot, FName& OutReason)
{
    OutReason = FName(TEXT("MagazineBaselineInvalid"));
    const ProximaWeaponAmmoAuthority::FMagazine* Magazine = nullptr;
    if (!CanAccessProjection(this) || State != EProximaWeaponState::Ready || HasUnresolvedReload() ||
        MagazineProjectionRevision != 0 || MagazineProjectionState != EMagazineProjectionState::None ||
        !RaidInstanceId.IsValid() || !WeaponInstanceId.IsValid() || DefinitionId.IsNone() ||
        AmmoDefinitionId.IsNone() || Snapshot.RaidInstanceId != RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
        Snapshot.RaidId.IsEmpty() || Snapshot.ParticipantId.IsEmpty() || Snapshot.AccountId.IsEmpty() ||
        Snapshot.CharacterId.IsEmpty() || Snapshot.LeaseEpoch < 1 || Snapshot.LeaseEpoch > MaxSafeRevision ||
        Snapshot.CustodyRevision < 0 || Snapshot.CustodyRevision > MaxSafeRevision ||
        !IsDigest(Snapshot.Digest) || !Snapshot.CanStartOperation() ||
        !HasUniqueWeapon(Snapshot, WeaponInstanceId.ToString(EGuidFormats::DigitsLower),
            DefinitionId.ToString(), AmmoDefinitionId.ToString(), Capacity, Magazine) ||
        Magazine->LoadedRounds != LoadedAmmo)
    {
        return false;
    }
    MagazineProjectionRevision = Magazine->Revision;
    MagazineProjectionLeaseEpoch = Snapshot.LeaseEpoch;
    MagazineProjectionCustodyRevision = Snapshot.CustodyRevision;
    MagazineProjectionRaidId = Snapshot.RaidId;
    MagazineProjectionParticipantId = Snapshot.ParticipantId;
    MagazineProjectionAccountId = Snapshot.AccountId;
    MagazineProjectionCharacterId = Snapshot.CharacterId;
    MagazineProjectionDigest = Snapshot.Digest;
    MagazineProjectionBeforeSequence = ServerSequence;
    OutReason = NAME_None;
    return true;
}

bool UProximaWeaponComponent::PrepareMagazineProjectionOnServer(const FGuid& OperationId,
    const ProximaWeaponAmmoAuthority::FSnapshot& Before,
    const ProximaWeaponAmmoAuthority::FSnapshot& After, FName& OutReason)
{
    OutReason = FName(TEXT("MagazineProjectionInvalid"));
    const ProximaWeaponAmmoAuthority::FMagazine* OldMagazine = nullptr;
    const ProximaWeaponAmmoAuthority::FMagazine* NewMagazine = nullptr;
    const FString WeaponId = WeaponInstanceId.ToString(EGuidFormats::DigitsLower);
    const FString Operation = OperationId.ToString(EGuidFormats::DigitsLower);
    if (!CanAccessProjection(this) || State != EProximaWeaponState::Ready || HasUnresolvedReload() ||
        !OperationId.IsValid() || MagazineProjectionState != EMagazineProjectionState::None ||
        MagazineProjectionRevision < 1 || MagazineProjectionRevision >= MaxSafeRevision ||
        MagazineProjectionCustodyRevision >= MaxSafeRevision ||
        ServerSequence != MagazineProjectionBeforeSequence ||
        Before.RaidId != MagazineProjectionRaidId ||
        Before.RaidInstanceId != RaidInstanceId.ToString(EGuidFormats::DigitsLower) ||
        Before.ParticipantId != MagazineProjectionParticipantId ||
        Before.AccountId != MagazineProjectionAccountId || Before.CharacterId != MagazineProjectionCharacterId ||
        Before.LeaseEpoch != MagazineProjectionLeaseEpoch ||
        Before.CustodyRevision != MagazineProjectionCustodyRevision || Before.Digest != MagazineProjectionDigest ||
        !Before.CanStartOperation() || !IsDigest(After.Digest) || Before.Digest == After.Digest ||
        After.RaidId != Before.RaidId || After.RaidInstanceId != Before.RaidInstanceId ||
        After.ParticipantId != Before.ParticipantId || After.AccountId != Before.AccountId ||
        After.CharacterId != Before.CharacterId || After.LeaseEpoch != Before.LeaseEpoch ||
        After.CustodyRevision != Before.CustodyRevision + 1 ||
        !After.PendingLootOperationIds.IsEmpty() || After.PendingProjectionOperationIds.Num() != 1 ||
        After.PendingProjectionOperationIds[0] != Operation ||
        !HasUniqueWeapon(Before, WeaponId, DefinitionId.ToString(), AmmoDefinitionId.ToString(), Capacity, OldMagazine) ||
        !HasUniqueWeapon(After, WeaponId, DefinitionId.ToString(), AmmoDefinitionId.ToString(), Capacity, NewMagazine) ||
        OldMagazine->LoadedRounds != LoadedAmmo || OldMagazine->Revision != MagazineProjectionRevision ||
        NewMagazine->Revision != OldMagazine->Revision + 1)
    {
        return false;
    }
    const int32 Delta = NewMagazine->LoadedRounds - OldMagazine->LoadedRounds;
    if ((Delta > 0 && !After.PendingEffectOperationIds.IsEmpty()) ||
        (Delta == -1 && (After.PendingEffectOperationIds.Num() != 1 ||
            After.PendingEffectOperationIds[0] != Operation)) || (Delta <= 0 && Delta != -1))
    {
        return false;
    }
    MagazineProjectionOperationId = OperationId;
    MagazineProjectionBeforeRounds = OldMagazine->LoadedRounds;
    MagazineProjectionAfterRounds = NewMagazine->LoadedRounds;
    MagazineProjectionAfterRevision = NewMagazine->Revision;
    MagazineProjectionState = EMagazineProjectionState::Prepared;
    OutReason = NAME_None;
    return true;
}

bool UProximaWeaponComponent::CommitMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason)
{
    OutReason = FName(TEXT("MagazineProjectionUnavailable"));
    if (!CanAccessProjection(this) || !OperationId.IsValid() || OperationId != MagazineProjectionOperationId ||
        State != EProximaWeaponState::Ready || HasUnresolvedReload() || LoadedAmmo != MagazineProjectionBeforeRounds ||
        ServerSequence != MagazineProjectionBeforeSequence ||
        MagazineProjectionRevision != MagazineProjectionAfterRevision - 1)
    {
        return false;
    }
    if (MagazineProjectionState == EMagazineProjectionState::Staged)
    {
        OutReason = NAME_None;
        return true;
    }
    if (MagazineProjectionState != EMagazineProjectionState::Prepared) return false;
    MagazineProjectionState = EMagazineProjectionState::Staged;
    OutReason = NAME_None;
    return true;
}

bool UProximaWeaponComponent::RollbackMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason)
{
    OutReason = FName(TEXT("MagazineProjectionUnavailable"));
    if (!CanAccessProjection(this) || !OperationId.IsValid() || OperationId != MagazineProjectionOperationId ||
        LoadedAmmo != MagazineProjectionBeforeRounds ||
        MagazineProjectionRevision != MagazineProjectionAfterRevision - 1)
    {
        return false;
    }
    if (MagazineProjectionState == EMagazineProjectionState::RolledBack)
    {
        OutReason = NAME_None;
        return true;
    }
    if (MagazineProjectionState != EMagazineProjectionState::Prepared &&
        MagazineProjectionState != EMagazineProjectionState::Staged) return false;
    MagazineProjectionState = EMagazineProjectionState::RolledBack;
    OutReason = NAME_None;
    return true;
}

bool UProximaWeaponComponent::PublishMagazineProjectionOnServer(const FGuid& OperationId, FName& OutReason)
{
    OutReason = FName(TEXT("MagazineProjectionUnavailable"));
    if (!CanAccessProjection(this) || !OperationId.IsValid() || OperationId != MagazineProjectionOperationId)
    {
        return false;
    }
    if (MagazineProjectionState == EMagazineProjectionState::Published)
    {
        if (State != EProximaWeaponState::Ready || HasUnresolvedReload() ||
            ServerSequence != MagazineProjectionBeforeSequence ||
            LoadedAmmo != MagazineProjectionAfterRounds ||
            MagazineProjectionRevision != MagazineProjectionAfterRevision) return false;
        OutReason = NAME_None;
        return true;
    }
    if (MagazineProjectionState != EMagazineProjectionState::Staged ||
        State != EProximaWeaponState::Ready || HasUnresolvedReload() || LoadedAmmo != MagazineProjectionBeforeRounds ||
        ServerSequence != MagazineProjectionBeforeSequence ||
        MagazineProjectionRevision != MagazineProjectionAfterRevision - 1)
    {
        return false;
    }
    LoadedAmmo = MagazineProjectionAfterRounds;
    MagazineProjectionRevision = MagazineProjectionAfterRevision;
    MagazineProjectionState = EMagazineProjectionState::Published;
    GetOwner()->ForceNetUpdate();
    OutReason = NAME_None;
    return true;
}

bool UProximaWeaponComponent::InspectStagedMagazineProjectionOnServer(
    const FGuid& OperationId, int32& OutRounds, int64& OutRevision) const
{
    OutRounds = 0;
    OutRevision = 0;
    if (!CanAccessProjection(this) || !OperationId.IsValid() || OperationId != MagazineProjectionOperationId ||
        MagazineProjectionState != EMagazineProjectionState::Staged ||
        LoadedAmmo != MagazineProjectionBeforeRounds ||
        MagazineProjectionRevision != MagazineProjectionAfterRevision - 1 ||
        State != EProximaWeaponState::Ready || HasUnresolvedReload() ||
        ServerSequence != MagazineProjectionBeforeSequence)
    {
        return false;
    }
    OutRounds = MagazineProjectionAfterRounds;
    OutRevision = MagazineProjectionAfterRevision;
    return true;
}

bool UProximaWeaponComponent::InspectPublishedMagazineProjectionOnServer(
    const FGuid& OperationId, int32& OutRounds, int64& OutRevision) const
{
    OutRounds = 0;
    OutRevision = 0;
    if (!CanAccessProjection(this) || !OperationId.IsValid() || OperationId != MagazineProjectionOperationId ||
        MagazineProjectionState != EMagazineProjectionState::Published ||
        State != EProximaWeaponState::Ready || HasUnresolvedReload() ||
        ServerSequence != MagazineProjectionBeforeSequence ||
        LoadedAmmo != MagazineProjectionAfterRounds || MagazineProjectionRevision != MagazineProjectionAfterRevision)
    {
        return false;
    }
    OutRounds = LoadedAmmo;
    OutRevision = MagazineProjectionRevision;
    return true;
}
