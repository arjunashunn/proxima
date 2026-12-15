#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaNpcRecovery.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcRecoveryTransitionTest,
    "Proxima.AI.Encounter.RecoverySnapshotTransitions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcRecoveryTransitionTest::RunTest(const FString& Parameters)
{
    const FGuid Raid = FGuid::NewGuid();
    const FString Digest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    const TArray<FProximaNpcRecoveryExpectedEncounter> Expected = {
        { TEXT("ship.guard"), EProximaNpcRole::Combatant },
        { TEXT("ship.civilian"), EProximaNpcRole::Civilian }
    };
    FProximaNpcRecoveryIdentity Guard;
    Guard.EncounterKey = TEXT("ship.guard");
    Guard.RaidInstanceId = Raid;
    Guard.NpcEntityId = FGuid::NewGuid();
    Guard.WeaponInstanceId = FGuid::NewGuid();
    FProximaInventoryItem Weapon;
    Weapon.InstanceId = Guard.WeaponInstanceId;
    Weapon.DefinitionId = TEXT("guard.weapon");
    Weapon.Quantity = 1;
    Weapon.RaidInstanceId = Raid;
    Weapon.ProvenanceSource = TEXT("NpcEquipment");
    FProximaInventoryItem Tool = Weapon;
    Tool.InstanceId = FGuid::NewGuid();
    Tool.DefinitionId = TEXT("guard.tool");
    Guard.OriginalEquipment = { Weapon, Tool };
    FProximaNpcRecoveryIdentity Civilian;
    Civilian.EncounterKey = TEXT("ship.civilian");
    Civilian.RaidInstanceId = Raid;
    Civilian.NpcEntityId = FGuid::NewGuid();
    Civilian.Role = EProximaNpcRole::Civilian;
    FProximaNpcRecoveryIdentitySnapshot Previous;
    Previous.RaidInstanceId = Raid;
    Previous.CatalogDigest = Digest;
    Previous.Revision = 4;
    Previous.Encounters = { Guard, Civilian };
    auto Check = [&](const FProximaNpcRecoveryIdentitySnapshot& Old,
        const FProximaNpcRecoveryIdentitySnapshot& New)
    {
        return ProximaNpcRecovery::ValidateIdentitySnapshotTransition(Old, New, Raid, Digest, Expected);
    };

    FProximaNpcRecoveryIdentitySnapshot Candidate = Previous;
    Candidate.Encounters.Swap(0, 1);
    Candidate.Encounters[1].OriginalEquipment.Swap(0, 1);
    TestTrue(TEXT("Identical revision accepts reordered complete records"), Check(Previous, Candidate));
    Candidate = Previous;
    Candidate.Revision = 3;
    TestFalse(TEXT("Stale revision rejected"), Check(Previous, Candidate));
    Candidate = Previous;
    Candidate.Encounters[0].NpcEntityId = FGuid::NewGuid();
    TestFalse(TEXT("A structurally valid replacement NPC is rejected"), Check(Previous, Candidate));
    Candidate = Previous;
    Candidate.Revision++;
    Candidate.Encounters[0].OriginalEquipment[1].InstanceId = FGuid::NewGuid();
    TestFalse(TEXT("Replacement equipment rejected even in newer revision"), Check(Previous, Candidate));
    Candidate = Previous;
    Candidate.Revision++;
    Candidate.Encounters[0].OriginalEquipment[1].Quantity++;
    TestFalse(TEXT("Original equipment contents cannot change"), Check(Previous, Candidate));
    Candidate = Previous;
    Candidate.Encounters.Pop();
    TestFalse(TEXT("Incomplete candidate cannot be a transition"), Check(Previous, Candidate));
    TestFalse(TEXT("Incomplete previous snapshot is not a trusted anchor"), Check(Candidate, Previous));
    Candidate = Previous;
    Candidate.CatalogDigest = FString::ChrN(64, TEXT('f'));
    TestFalse(TEXT("Changed catalog rejected"), Check(Previous, Candidate));

    FProximaNpcRecoveryIdentitySnapshot Pending = Previous;
    Pending.Revision++;
    Pending.Encounters[0].Lifecycle = EProximaNpcRecoveryLifecycle::DeathPending;
    Pending.Encounters[0].DeathEventId = FGuid::NewGuid();
    TestTrue(TEXT("Newer pending death retains original identities"), Check(Previous, Pending));
    Candidate = Pending;
    Candidate.Revision = Previous.Revision;
    TestFalse(TEXT("Lifecycle change at same revision rejected"), Check(Previous, Candidate));
    Candidate = Pending;
    Candidate.Revision++;
    Candidate.Encounters[0].DeathEventId = FGuid::NewGuid();
    TestFalse(TEXT("Pending death event cannot be replaced"), Check(Pending, Candidate));
    Candidate = Previous;
    Candidate.Revision = Pending.Revision + 1;
    TestFalse(TEXT("Pending death cannot resurrect"), Check(Pending, Candidate));

    FProximaNpcRecoveryIdentitySnapshot Committed = Pending;
    Committed.Revision++;
    Committed.Encounters[0].Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    Committed.Encounters[0].CorpseContainerId = FGuid::NewGuid();
    Committed.Encounters[0].LootCustodyId = FGuid::NewGuid();
    Committed.Encounters[0].CustodyRevision = 5;
    TestTrue(TEXT("Pending death may commit under the same event"), Check(Pending, Committed));
    TestTrue(TEXT("Skipped intermediate revisions may commit"), Check(Previous, Committed));
    Candidate = Committed;
    Candidate.Revision++;
    Candidate.Encounters[0].CustodyRevision++;
    TestTrue(TEXT("Newer custody revision accepted"), Check(Committed, Candidate));
    Candidate.Revision = Committed.Revision;
    TestFalse(TEXT("Custody change requires a new snapshot revision"), Check(Committed, Candidate));
    Candidate = Committed;
    Candidate.Revision++;
    Candidate.Encounters[0].CustodyRevision--;
    TestFalse(TEXT("Custody rollback rejected"), Check(Committed, Candidate));
    Candidate = Committed;
    Candidate.Revision++;
    Candidate.Encounters[0].CorpseContainerId = FGuid::NewGuid();
    TestFalse(TEXT("Committed corpse identity cannot be replaced"), Check(Committed, Candidate));
    Candidate = Committed;
    Candidate.Revision++;
    Candidate.Encounters[0].LootCustodyId = FGuid::NewGuid();
    TestFalse(TEXT("Committed custody identity cannot be replaced"), Check(Committed, Candidate));
    Candidate = Pending;
    Candidate.Revision = Committed.Revision + 1;
    TestFalse(TEXT("Committed death cannot become pending"), Check(Committed, Candidate));

    Candidate = Previous;
    Candidate.Revision++;
    Candidate.Encounters[1].Lifecycle = EProximaNpcRecoveryLifecycle::DeathCommitted;
    Candidate.Encounters[1].DeathEventId = FGuid::NewGuid();
    Candidate.Encounters[1].ConsequenceId = TEXT("consequence");
    TestTrue(TEXT("Civilian may commit with verified consequence identity"), Check(Previous, Candidate));
    FProximaNpcRecoveryIdentitySnapshot ChangedConsequence = Candidate;
    ChangedConsequence.Revision++;
    ChangedConsequence.Encounters[1].ConsequenceId = TEXT("replacement");
    TestFalse(TEXT("Committed civilian consequence cannot be replaced"), Check(Candidate, ChangedConsequence));
    return true;
}

#endif
