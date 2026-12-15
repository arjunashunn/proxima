#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaNpcRecovery.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcRecoverySnapshotDecodeTest,
    "Proxima.AI.Encounter.DecodeLocalSnapshot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcRecoverySnapshotDecodeTest::RunTest(const FString& Parameters)
{
    const FGuid Raid = FGuid::NewGuid();
    const FGuid Npc = FGuid::NewGuid();
    const FGuid Weapon = FGuid::NewGuid();
    const FGuid CivilianNpc = FGuid::NewGuid();
    const FString Digest = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    const TArray<FProximaNpcRecoveryExpectedEncounter> Expected = {
        { TEXT("ship.guard"), EProximaNpcRole::Combatant },
        { TEXT("ship.civilian"), EProximaNpcRole::Civilian }
    };
    const TMap<FName, FString> CanonicalItemIds = { { TEXT("guard.weapon"), TEXT("guard.weapon") } };
    const TMap<FName, int32> ItemLimits = { { TEXT("guard.weapon"), 1 } };
    TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
    Item->SetStringField(TEXT("instance_id"), Weapon.ToString(EGuidFormats::DigitsLower));
    Item->SetStringField(TEXT("definition_id"), TEXT("guard.weapon"));
    Item->SetNumberField(TEXT("quantity"), 1);
    Item->SetStringField(TEXT("raid_instance_id"), Raid.ToString(EGuidFormats::DigitsLower));
    Item->SetStringField(TEXT("provenance_source"), TEXT("NpcEquipment"));
    Item->SetArrayField(TEXT("transfer_history"), {});
    TSharedPtr<FJsonObject> Guard = MakeShared<FJsonObject>();
    Guard->SetStringField(TEXT("encounter_key"), TEXT("ship.guard"));
    Guard->SetStringField(TEXT("npc_entity_id"), Npc.ToString(EGuidFormats::DigitsLower));
    Guard->SetStringField(TEXT("role"), TEXT("GUARD"));
    Guard->SetStringField(TEXT("weapon_instance_id"), Weapon.ToString(EGuidFormats::DigitsLower));
    Guard->SetArrayField(TEXT("original_equipment"), { MakeShared<FJsonValueObject>(Item) });
    Guard->SetStringField(TEXT("lifecycle"), TEXT("ALIVE"));
    Guard->SetField(TEXT("death_event_id"), MakeShared<FJsonValueNull>());
    TSharedPtr<FJsonObject> Civilian = MakeShared<FJsonObject>();
    Civilian->SetStringField(TEXT("encounter_key"), TEXT("ship.civilian"));
    Civilian->SetStringField(TEXT("npc_entity_id"), CivilianNpc.ToString(EGuidFormats::DigitsLower));
    Civilian->SetStringField(TEXT("role"), TEXT("CIVILIAN"));
    Civilian->SetField(TEXT("weapon_instance_id"), MakeShared<FJsonValueNull>());
    Civilian->SetArrayField(TEXT("original_equipment"), {});
    Civilian->SetStringField(TEXT("lifecycle"), TEXT("ALIVE"));
    Civilian->SetField(TEXT("death_event_id"), MakeShared<FJsonValueNull>());
    TSharedPtr<FJsonObject> Snapshot = MakeShared<FJsonObject>();
    Snapshot->SetNumberField(TEXT("schema_version"), 1);
    Snapshot->SetStringField(TEXT("raid_instance_id"), Raid.ToString(EGuidFormats::DigitsLower));
    Snapshot->SetStringField(TEXT("catalog_digest"), Digest);
    Snapshot->SetStringField(TEXT("manifest_id"), TEXT("manifest-1"));
    Snapshot->SetNumberField(TEXT("revision"), 5);
    Snapshot->SetNumberField(TEXT("lease_epoch"), 3);
    Snapshot->SetArrayField(TEXT("encounters"), { MakeShared<FJsonValueObject>(Guard),
        MakeShared<FJsonValueObject>(Civilian) });
    TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetBoolField(TEXT("ok"), true);
    Body->SetObjectField(TEXT("snapshot"), Snapshot);
    FProximaNpcRecoveryIdentitySnapshot Out;
    auto Read = [&]()
    {
        return ProximaNpcRecovery::DecodeLocalIdentitySnapshot(
            Body, Raid, Digest, TEXT("manifest-1"), 3, 5, Expected, CanonicalItemIds, ItemLimits, Out);
    };
    TestTrue(TEXT("Complete matching local registry snapshot decodes"), Read());
    if (TestEqual(TEXT("Both encounters decoded"), Out.Encounters.Num(), 2))
        TestTrue(TEXT("NPC, weapon and equipment IDs are retained"),
            Out.Encounters[0].NpcEntityId == Npc && Out.Encounters[0].WeaponInstanceId == Weapon &&
            Out.Encounters[0].OriginalEquipment[0].InstanceId == Weapon);
    Snapshot->SetNumberField(TEXT("revision"), 4);
    TestFalse(TEXT("Revision below trusted high-water rejected"), Read());
    TestTrue(TEXT("Failed decode does not alter prior output"), Out.Revision == 5);
    Snapshot->SetNumberField(TEXT("revision"), 5);
    Snapshot->SetNumberField(TEXT("lease_epoch"), 4);
    TestFalse(TEXT("Different lease epoch rejected"), Read());
    Snapshot->SetNumberField(TEXT("lease_epoch"), 3);
    Snapshot->SetNumberField(TEXT("revision"), 9007199254740992.0);
    TestFalse(TEXT("Unsafe JSON integer rejected"), Read());
    Snapshot->SetNumberField(TEXT("revision"), 5);
    Body->SetBoolField(TEXT("ok"), false);
    TestFalse(TEXT("Rejected service response is not a snapshot"), Read());
    Body->SetBoolField(TEXT("ok"), true);
    Snapshot->SetStringField(TEXT("manifest_id"), TEXT("replacement"));
    TestFalse(TEXT("Different manifest rejected"), Read());
    Snapshot->SetStringField(TEXT("manifest_id"), TEXT("manifest-1"));
    Item->SetStringField(TEXT("definition_id"), TEXT("Guard.Weapon"));
    TestFalse(TEXT("Noncanonical item-definition case rejected"), Read());
    Item->SetStringField(TEXT("definition_id"), TEXT("guard.weapon"));
    Item->SetNumberField(TEXT("quantity"), 2);
    TestFalse(TEXT("Catalog item quantity limit enforced"), Read());
    Item->SetNumberField(TEXT("quantity"), 1);
    Guard->SetStringField(TEXT("npc_entity_id"), Npc.ToString(EGuidFormats::DigitsWithHyphens));
    TestFalse(TEXT("Noncanonical GUID rejected"), Read());
    Guard->SetStringField(TEXT("npc_entity_id"), Npc.ToString(EGuidFormats::DigitsLower));
    Snapshot->SetArrayField(TEXT("encounters"), { MakeShared<FJsonValueObject>(Guard) });
    TestFalse(TEXT("Incomplete encounter list rejected"), Read());
    Snapshot->SetArrayField(TEXT("encounters"), { MakeShared<FJsonValueObject>(Guard),
        MakeShared<FJsonValueObject>(Civilian) });
    Civilian->SetStringField(TEXT("npc_entity_id"), Weapon.ToString(EGuidFormats::DigitsLower));
    TestFalse(TEXT("NPC and another encounter's equipment cannot share an ID"), Read());
    Civilian->SetStringField(TEXT("npc_entity_id"), CivilianNpc.ToString(EGuidFormats::DigitsLower));
    Guard->SetStringField(TEXT("lifecycle"), TEXT("DEATH_PENDING"));
    TestFalse(TEXT("Pending death without its event rejected"), Read());
    const FGuid Event = FGuid::NewGuid();
    Guard->SetStringField(TEXT("death_event_id"), Event.ToString(EGuidFormats::DigitsLower));
    TestTrue(TEXT("Pending death retains the exact service event"),
        Read() && Out.Encounters[0].DeathEventId == Event &&
        ProximaNpcRecovery::GetRequiredAction(Out.Encounters[0]) ==
            EProximaNpcRecoveryAction::RequireDeathOutboxReplay);
    Guard->SetStringField(TEXT("lifecycle"), TEXT("DEATH_COMMITTED"));
    TestFalse(TEXT("Unimplemented committed lifecycle rejected"), Read());
    return true;
}

#endif
