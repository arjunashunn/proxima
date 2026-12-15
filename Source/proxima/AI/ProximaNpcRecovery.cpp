#include "AI/ProximaNpcRecovery.h"

namespace
{
    bool IsCanonicalKey(const FString& Value)
    {
        if (Value.IsEmpty() || Value.Len() > 128) return false;
        for (const TCHAR Char : Value)
        {
            if (!((Char >= TEXT('a') && Char <= TEXT('z')) ||
                (Char >= TEXT('0') && Char <= TEXT('9')) ||
                Char == TEXT('.') || Char == TEXT('_') || Char == TEXT('-') || Char == TEXT(':')))
                return false;
        }
        return true;
    }

    bool IsCanonicalDigest(const FString& Value)
    {
        if (Value.Len() != 64) return false;
        for (const TCHAR Char : Value)
        {
            if (!((Char >= TEXT('0') && Char <= TEXT('9')) ||
                (Char >= TEXT('a') && Char <= TEXT('f')))) return false;
        }
        return true;
    }

    bool IsValidIdentity(const FProximaNpcRecoveryIdentity& Identity)
    {
        if (!IsCanonicalKey(Identity.EncounterKey) || !Identity.RaidInstanceId.IsValid() ||
            !Identity.NpcEntityId.IsValid() || Identity.OriginalEquipment.Num() > 64 ||
            (Identity.Role != EProximaNpcRole::Combatant && Identity.Role != EProximaNpcRole::Civilian))
            return false;

        TSet<FGuid> ItemIds;
        bool bWeaponFound = false;
        for (const FProximaInventoryItem& Item : Identity.OriginalEquipment)
        {
            if (!Item.InstanceId.IsValid() || Item.InstanceId == Identity.NpcEntityId ||
                Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
                Item.RaidInstanceId != Identity.RaidInstanceId ||
                Item.ProvenanceSource != FName(TEXT("NpcEquipment")) ||
                !Item.TransferHistory.IsEmpty() || ItemIds.Contains(Item.InstanceId)) return false;
            ItemIds.Add(Item.InstanceId);
            if (Item.InstanceId == Identity.WeaponInstanceId)
                bWeaponFound = Item.Quantity == 1;
        }
        if (Identity.Role == EProximaNpcRole::Combatant)
        {
            if (!Identity.WeaponInstanceId.IsValid() || !bWeaponFound) return false;
        }
        else if (Identity.WeaponInstanceId.IsValid() || !Identity.OriginalEquipment.IsEmpty())
            return false;

        switch (Identity.Lifecycle)
        {
        case EProximaNpcRecoveryLifecycle::Alive:
            return !Identity.DeathEventId.IsValid() && !Identity.CorpseContainerId.IsValid() &&
                !Identity.LootCustodyId.IsValid() && Identity.CustodyRevision == 0 &&
                Identity.ConsequenceId.IsEmpty();
        case EProximaNpcRecoveryLifecycle::DeathPending:
            return Identity.DeathEventId.IsValid() && !Identity.CorpseContainerId.IsValid() &&
                !Identity.LootCustodyId.IsValid() && Identity.CustodyRevision == 0 &&
                Identity.ConsequenceId.IsEmpty();
        case EProximaNpcRecoveryLifecycle::DeathCommitted:
            if (!Identity.DeathEventId.IsValid()) return false;
            if (Identity.Role == EProximaNpcRole::Combatant)
                return Identity.CorpseContainerId.IsValid() && Identity.LootCustodyId.IsValid() &&
                    Identity.CorpseContainerId != Identity.LootCustodyId && Identity.CustodyRevision > 0 &&
                    Identity.ConsequenceId.IsEmpty();
            return !Identity.CorpseContainerId.IsValid() && !Identity.LootCustodyId.IsValid() &&
                Identity.CustodyRevision == 0 && !Identity.ConsequenceId.IsEmpty() && Identity.ConsequenceId.Len() <= 128 &&
                Identity.ConsequenceId == Identity.ConsequenceId.TrimStartAndEnd();
        default:
            return false;
        }
    }

    bool HasSameOriginalEquipment(const FProximaNpcRecoveryIdentity& A,
        const FProximaNpcRecoveryIdentity& B)
    {
        if (A.OriginalEquipment.Num() != B.OriginalEquipment.Num()) return false;
        TMap<FGuid, const FProximaInventoryItem*> ById;
        for (const FProximaInventoryItem& Item : A.OriginalEquipment) ById.Add(Item.InstanceId, &Item);
        for (const FProximaInventoryItem& Item : B.OriginalEquipment)
        {
            const FProximaInventoryItem* const* Previous = ById.Find(Item.InstanceId);
            if (!Previous || (*Previous)->DefinitionId != Item.DefinitionId ||
                (*Previous)->Quantity != Item.Quantity || (*Previous)->RaidInstanceId != Item.RaidInstanceId ||
                (*Previous)->ProvenanceSource != Item.ProvenanceSource ||
                (*Previous)->TransferHistory != Item.TransferHistory) return false;
        }
        return true;
    }

    bool IsCompatibleTransition(const FProximaNpcRecoveryIdentity& Previous,
        const FProximaNpcRecoveryIdentity& Candidate, bool bSameRevision)
    {
        if (Previous.NpcEntityId != Candidate.NpcEntityId ||
            Previous.Role != Candidate.Role || Previous.WeaponInstanceId != Candidate.WeaponInstanceId ||
            !HasSameOriginalEquipment(Previous, Candidate))
            return false;
        if ((Previous.Lifecycle == EProximaNpcRecoveryLifecycle::DeathPending &&
             Candidate.Lifecycle == EProximaNpcRecoveryLifecycle::Alive) ||
            (Previous.Lifecycle == EProximaNpcRecoveryLifecycle::DeathCommitted &&
             Candidate.Lifecycle != EProximaNpcRecoveryLifecycle::DeathCommitted)) return false;
        if (Previous.DeathEventId.IsValid() && Previous.DeathEventId != Candidate.DeathEventId)
            return false;
        if (Previous.Lifecycle == EProximaNpcRecoveryLifecycle::DeathCommitted &&
            (Previous.CorpseContainerId != Candidate.CorpseContainerId ||
             Previous.LootCustodyId != Candidate.LootCustodyId ||
             Previous.ConsequenceId != Candidate.ConsequenceId ||
             Candidate.CustodyRevision < Previous.CustodyRevision))
            return false;
        if (bSameRevision &&
            (Previous.Lifecycle != Candidate.Lifecycle || Previous.DeathEventId != Candidate.DeathEventId ||
             Previous.CorpseContainerId != Candidate.CorpseContainerId ||
             Previous.LootCustodyId != Candidate.LootCustodyId ||
             Previous.CustodyRevision != Candidate.CustodyRevision ||
             Previous.ConsequenceId != Candidate.ConsequenceId))
            return false;
        return true;
    }
}

bool ProximaNpcRecovery::ValidateIdentitySnapshot(const FProximaNpcRecoveryIdentitySnapshot& Snapshot,
    const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
    const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters)
{
    if (!ExpectedRaidId.IsValid() || Snapshot.RaidInstanceId != ExpectedRaidId ||
        !IsCanonicalDigest(ExpectedCatalogDigest) || Snapshot.CatalogDigest != ExpectedCatalogDigest ||
        Snapshot.Revision == 0 || ExpectedEncounters.Num() > 4096 ||
        Snapshot.Encounters.Num() != ExpectedEncounters.Num()) return false;

    TMap<FString, EProximaNpcRole> Expected;
    for (const FProximaNpcRecoveryExpectedEncounter& Encounter : ExpectedEncounters)
    {
        if (!IsCanonicalKey(Encounter.EncounterKey) ||
            (Encounter.Role != EProximaNpcRole::Combatant && Encounter.Role != EProximaNpcRole::Civilian) ||
            Expected.Contains(Encounter.EncounterKey)) return false;
        Expected.Add(Encounter.EncounterKey, Encounter.Role);
    }
    TSet<FString> EncounterKeys;
    TSet<FGuid> NpcIds, ItemIds, DeathIds, CustodyIds, ContainerIds;
    for (const FProximaNpcRecoveryIdentity& Identity : Snapshot.Encounters)
    {
        const EProximaNpcRole* ExpectedRole = Expected.Find(Identity.EncounterKey);
        if (!IsValidIdentity(Identity) || Identity.RaidInstanceId != ExpectedRaidId ||
            !ExpectedRole || *ExpectedRole != Identity.Role || EncounterKeys.Contains(Identity.EncounterKey) ||
            NpcIds.Contains(Identity.NpcEntityId) ||
            (Identity.DeathEventId.IsValid() && DeathIds.Contains(Identity.DeathEventId)) ||
            (Identity.LootCustodyId.IsValid() && CustodyIds.Contains(Identity.LootCustodyId)) ||
            (Identity.CorpseContainerId.IsValid() && ContainerIds.Contains(Identity.CorpseContainerId)))
            return false;
        EncounterKeys.Add(Identity.EncounterKey);
        NpcIds.Add(Identity.NpcEntityId);
        if (Identity.DeathEventId.IsValid()) DeathIds.Add(Identity.DeathEventId);
        if (Identity.LootCustodyId.IsValid()) CustodyIds.Add(Identity.LootCustodyId);
        if (Identity.CorpseContainerId.IsValid()) ContainerIds.Add(Identity.CorpseContainerId);
        for (const FProximaInventoryItem& Item : Identity.OriginalEquipment)
        {
            if (ItemIds.Contains(Item.InstanceId)) return false;
            ItemIds.Add(Item.InstanceId);
        }
    }
    for (const FGuid& NpcId : NpcIds)
        if (ItemIds.Contains(NpcId)) return false;
    return true;
}

bool ProximaNpcRecovery::ValidateIdentitySnapshotTransition(
    const FProximaNpcRecoveryIdentitySnapshot& Previous,
    const FProximaNpcRecoveryIdentitySnapshot& Candidate,
    const FGuid& ExpectedRaidId, const FString& ExpectedCatalogDigest,
    const TArray<FProximaNpcRecoveryExpectedEncounter>& ExpectedEncounters)
{
    if (!ValidateIdentitySnapshot(Previous, ExpectedRaidId, ExpectedCatalogDigest, ExpectedEncounters) ||
        !ValidateIdentitySnapshot(Candidate, ExpectedRaidId, ExpectedCatalogDigest, ExpectedEncounters) ||
        Candidate.Revision < Previous.Revision) return false;

    TMap<FString, const FProximaNpcRecoveryIdentity*> PreviousByKey;
    for (const FProximaNpcRecoveryIdentity& Identity : Previous.Encounters)
        PreviousByKey.Add(Identity.EncounterKey, &Identity);
    for (const FProximaNpcRecoveryIdentity& Identity : Candidate.Encounters)
    {
        const FProximaNpcRecoveryIdentity* const* Earlier = PreviousByKey.Find(Identity.EncounterKey);
        if (!Earlier || !IsCompatibleTransition(**Earlier, Identity, Candidate.Revision == Previous.Revision))
            return false;
    }
    return true;
}

bool ProximaNpcRecovery::BindLivingGuardIdentity(const FProximaNpcRecoveryIdentity& Identity,
    FProximaGuardActorConfig& InOutConfig)
{
    if (!IsValidIdentity(Identity) || Identity.Role != EProximaNpcRole::Combatant ||
        Identity.Lifecycle != EProximaNpcRecoveryLifecycle::Alive ||
        Identity.RaidInstanceId != InOutConfig.RaidId || InOutConfig.WeaponDefinition.IsNone() ||
        Identity.OriginalEquipment.Num() != InOutConfig.AdditionalEquipmentItems.Num() + 1) return false;

    const FProximaInventoryItem* Weapon = Identity.OriginalEquipment.FindByPredicate(
        [&Identity](const FProximaInventoryItem& Item) { return Item.InstanceId == Identity.WeaponInstanceId; });
    if (!Weapon || Weapon->DefinitionId != InOutConfig.WeaponDefinition) return false;

    TSet<FGuid> Matched;
    Matched.Add(Identity.WeaponInstanceId);
    TArray<FProximaInventoryItem> Equipment;
    for (const FProximaInventoryItem& Expected : InOutConfig.AdditionalEquipmentItems)
    {
        const FProximaInventoryItem* Item = Identity.OriginalEquipment.FindByPredicate(
            [&Expected, &Matched](const FProximaInventoryItem& Candidate)
            {
                return !Matched.Contains(Candidate.InstanceId) && Candidate.DefinitionId == Expected.DefinitionId &&
                    Candidate.Quantity == Expected.Quantity;
            });
        if (!Item) return false;
        Matched.Add(Item->InstanceId);
        Equipment.Add(*Item);
    }
    InOutConfig.NpcEntityId = Identity.NpcEntityId;
    InOutConfig.WeaponId = Identity.WeaponInstanceId;
    InOutConfig.AdditionalEquipmentItems = MoveTemp(Equipment);
    return true;
}

EProximaNpcRecoveryAction ProximaNpcRecovery::GetRequiredAction(const FProximaNpcRecoveryIdentity& Identity)
{
    if (!IsValidIdentity(Identity)) return EProximaNpcRecoveryAction::Invalid;
    switch (Identity.Lifecycle)
    {
    case EProximaNpcRecoveryLifecycle::Alive:
        return EProximaNpcRecoveryAction::RequireLiveCheckpoint;
    case EProximaNpcRecoveryLifecycle::DeathPending:
        return EProximaNpcRecoveryAction::RequireDeathOutboxReplay;
    case EProximaNpcRecoveryLifecycle::DeathCommitted:
        return Identity.Role == EProximaNpcRole::Combatant
            ? EProximaNpcRecoveryAction::RequireCurrentCustodySnapshot
            : EProximaNpcRecoveryAction::SuppressCommittedCivilian;
    default:
        return EProximaNpcRecoveryAction::Invalid;
    }
}

bool ProximaNpcRecovery::BindLivingCivilianIdentity(const FProximaNpcRecoveryIdentity& Identity,
    FProximaCivilianActorConfig& InOutConfig)
{
    if (!IsValidIdentity(Identity) || Identity.Role != EProximaNpcRole::Civilian ||
        Identity.Lifecycle != EProximaNpcRecoveryLifecycle::Alive ||
        Identity.RaidInstanceId != InOutConfig.RaidId) return false;
    InOutConfig.NpcEntityId = Identity.NpcEntityId;
    return true;
}
