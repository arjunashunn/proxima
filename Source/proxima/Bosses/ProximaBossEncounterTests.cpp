#if WITH_DEV_AUTOMATION_TESTS

#include "Bosses/ProximaBossEncounter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GameFramework/Actor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/AutomationTest.h"

namespace
{
    FProximaBossEncounterDefinition MakeTestDefinition()
    {
        FProximaBossEncounterDefinition Definition;
        Definition.BossId = TEXT("shipboard.boss.automation_test");
        Definition.RoleDescription = TEXT("Automation-test boss role.");
        Definition.Revision = 1;
        Definition.MaxCandidates = 4;

        FProximaBossAbilityDefinition Ability;
        Ability.AbilityId = TEXT("shipboard.boss_profile.test_hold");
        Ability.ActionKind = EProximaBossActionKind::DefensiveAction;
        Ability.TargetPolicy = EProximaBossTargetPolicy::None;
        Ability.TelegraphSeconds = 0.2f;
        Ability.RecoverySeconds = 0.3f;
        Ability.CooldownSeconds = 0.4f;
        Definition.Abilities.Add(Ability);

        FProximaBossPhaseDefinition Opening;
        Opening.PhaseId = TEXT("opening");
        Opening.HealthThreshold = 1.0f;
        Opening.AbilityIds.Add(Ability.AbilityId);
        Definition.Phases.Add(Opening);

        FProximaBossPhaseDefinition Pressure;
        Pressure.PhaseId = TEXT("pressure");
        Pressure.HealthThreshold = 0.5f;
        Pressure.AbilityIds.Add(Ability.AbilityId);
        Definition.Phases.Add(Pressure);
        return Definition;
    }

    FProximaBossEncounterFrame MakeFrame(uint64 Sequence, double Time, float Health)
    {
        FProximaBossEncounterFrame Frame;
        Frame.FrameSequence = Sequence;
        Frame.ServerTimeSeconds = Time;
        Frame.HealthFraction = Health;
        return Frame;
    }

    bool DeserializeCatalog(const FString& Text, TSharedPtr<FJsonObject>& OutCatalog)
    {
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
        return FJsonSerializer::Deserialize(Reader, OutCatalog) && OutCatalog.IsValid();
    }

    void AddTestBosses(const TSharedPtr<FJsonObject>& Catalog)
    {
        TArray<TSharedPtr<FJsonValue>> Bosses;
        for (int32 Index = 0; Index < 20; ++Index)
        {
            const TSharedPtr<FJsonObject> Boss = MakeShared<FJsonObject>();
            Boss->SetStringField(TEXT("boss_id"),
                FString::Printf(TEXT("shipboard.boss.test_%02d"), Index));
            Boss->SetStringField(TEXT("role"),
                FString::Printf(TEXT("Automation test role %02d."), Index));
            Boss->SetNumberField(TEXT("revision"), 1);
            TArray<TSharedPtr<FJsonValue>> Phases;
            const TCHAR* PhaseIds[] = { TEXT("opening"), TEXT("pressure") };
            const double Thresholds[] = { 1.0, 0.5 };
            for (int32 PhaseIndex = 0; PhaseIndex < 2; ++PhaseIndex)
            {
                const TSharedPtr<FJsonObject> Phase = MakeShared<FJsonObject>();
                Phase->SetStringField(TEXT("phase_id"),
                    FString::Printf(TEXT("%s_%02d"), PhaseIds[PhaseIndex], Index));
                Phase->SetNumberField(TEXT("health_threshold"), Thresholds[PhaseIndex]);
                TArray<TSharedPtr<FJsonValue>> AbilityIds;
                AbilityIds.Add(MakeShared<FJsonValueString>(TEXT("shipboard.boss_profile.hold")));
                Phase->SetArrayField(TEXT("ability_profile_ids"), MoveTemp(AbilityIds));
                Phases.Add(MakeShared<FJsonValueObject>(Phase));
            }
            Boss->SetArrayField(TEXT("phases"), MoveTemp(Phases));
            Bosses.Add(MakeShared<FJsonValueObject>(Boss));
        }
        Catalog->SetArrayField(TEXT("bosses"), MoveTemp(Bosses));
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaBossEncounterAuthorityTest,
    "Proxima.Bosses.Machine.RequiresServerAndStableIdentity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaBossEncounterAuthorityTest::RunTest(const FString& Parameters)
{
    const FProximaBossEncounterDefinition Definition = MakeTestDefinition();
    FProximaBossEncounterMachine Machine;
    TestFalse(TEXT("Client cannot configure an encounter"),
        Machine.ConfigureOnServer(Definition, FGuid::NewGuid(), FGuid::NewGuid(), false));
    TestFalse(TEXT("Invalid raid identity is rejected"),
        Machine.ConfigureOnServer(Definition, FGuid(), FGuid::NewGuid(), true));
    TestTrue(TEXT("Server configuration requires valid supplied identities"),
        Machine.ConfigureOnServer(Definition, FGuid::NewGuid(), FGuid::NewGuid(), true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaBossEncounterPhaseAndActionTest,
    "Proxima.Bosses.Machine.TelegraphResolutionAndPhaseChange",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaBossEncounterPhaseAndActionTest::RunTest(const FString& Parameters)
{
    FProximaBossEncounterMachine Machine;
    const FGuid RaidId = FGuid::NewGuid();
    const FGuid EntityId = FGuid::NewGuid();
    TestTrue(TEXT("Encounter configures on authority"),
        Machine.ConfigureOnServer(MakeTestDefinition(), RaidId, EntityId, true));

    FProximaBossEncounterOutput Output;
    TestTrue(TEXT("First server frame selects the opening phase"),
        Machine.AdvanceOnServer(MakeFrame(1, 1.0, 1.0f), true, Output));
    TestTrue(TEXT("Initial phase is announced"), Output.bPhaseChanged);
    TestEqual(TEXT("Opening phase index"), Machine.GetPhaseIndex(), 0);

    TestTrue(TEXT("Next frame starts a warning window"),
        Machine.AdvanceOnServer(MakeFrame(2, 1.1, 1.0f), true, Output));
    TestTrue(TEXT("Action is telegraphed before execution"), Output.bTelegraphStarted);
    TestFalse(TEXT("Warning alone does not request gameplay action"), Output.bActionRequested);
    const FGuid RequestId = Output.Event.RequestId;

    TestTrue(TEXT("Action is requested after the authored windup"),
        Machine.AdvanceOnServer(MakeFrame(3, 1.31, 1.0f), true, Output));
    TestTrue(TEXT("Action request is emitted exactly once"), Output.bActionRequested);
    TestTrue(TEXT("Action carries server raid identity"), Output.ActionIntent.RaidId == RaidId);
    const uint64 ActionSequence = Output.ActionIntent.ActionSequence;
    TestFalse(TEXT("Forged request ID cannot resolve pending action"),
        Machine.ResolveActionOnServer(FGuid::NewGuid(), ActionSequence, true, 1.32, true, Output));
    TestFalse(TEXT("Wrong action sequence cannot resolve pending action"),
        Machine.ResolveActionOnServer(RequestId, ActionSequence + 1, true, 1.32, true, Output));
    TestTrue(TEXT("Exact server action receipt resolves once"),
        Machine.ResolveActionOnServer(RequestId, ActionSequence, true, 1.32, true, Output));
    TestFalse(TEXT("Duplicate action receipt is rejected"),
        Machine.ResolveActionOnServer(RequestId, ActionSequence, true, 1.32, true, Output));

    TestTrue(TEXT("Health threshold advances to the next phase"),
        Machine.AdvanceOnServer(MakeFrame(4, 1.4, 0.5f), true, Output));
    TestTrue(TEXT("Phase change is observable"), Output.bPhaseChanged);
    TestEqual(TEXT("Pressure phase index"), Machine.GetPhaseIndex(), 1);
    TestTrue(TEXT("Healing does not roll the encounter back to an earlier phase"),
        Machine.AdvanceOnServer(MakeFrame(5, 1.5, 0.9f), true, Output));
    TestFalse(TEXT("Higher health cannot regress phase"), Output.bPhaseChanged);
    TestEqual(TEXT("Pressure phase remains active"), Machine.GetPhaseIndex(), 1);
    TestFalse(TEXT("Client cannot advance server encounter state"),
        Machine.AdvanceOnServer(MakeFrame(6, 1.6, 0.5f), false, Output));
    TestFalse(TEXT("Duplicate server frame cannot replay a decision"),
        Machine.AdvanceOnServer(MakeFrame(5, 1.7, 0.5f), true, Output));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaBossEncounterFailClosedTest,
    "Proxima.Bosses.Machine.TargetLossAndTerminalStateFailClosed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaBossEncounterFailClosedTest::RunTest(const FString& Parameters)
{
    FProximaBossEncounterDefinition Definition = MakeTestDefinition();
    Definition.Abilities[0].TargetPolicy = EProximaBossTargetPolicy::Required;
    Definition.Abilities[0].MinimumRangeCm = 100.0f;
    Definition.Abilities[0].MaximumRangeCm = 1000.0f;

    FProximaBossEncounterMachine Machine;
    TestTrue(TEXT("Encounter configures"),
        Machine.ConfigureOnServer(Definition, FGuid::NewGuid(), FGuid::NewGuid(), true));
    FProximaBossEncounterOutput Output;
    TestTrue(TEXT("Opening phase is selected"),
        Machine.AdvanceOnServer(MakeFrame(1, 1.0, 1.0f), true, Output));
    FProximaBossEncounterFrame VisibleTargetFrame = MakeFrame(2, 1.1, 1.0f);
    FProximaBossTargetCandidate VisibleTarget;
    VisibleTarget.Actor = GetMutableDefault<AActor>();
    VisibleTarget.DistanceCm = 500.0f;
    VisibleTarget.bServerVisible = true;
    VisibleTargetFrame.Targets.Add(VisibleTarget);
    TestTrue(TEXT("Visible in-range target starts a telegraph"),
        Machine.AdvanceOnServer(VisibleTargetFrame, true, Output));
    TestTrue(TEXT("Attack warns before execution"), Output.bTelegraphStarted);
    const FGuid TelegraphRequestId = Output.Event.RequestId;
    TestTrue(TEXT("Target loss cancels the telegraph"),
        Machine.AdvanceOnServer(MakeFrame(3, 1.15, 1.0f), true, Output));
    TestTrue(TEXT("Lost target cancels without emitting an attack"),
        Output.bTelegraphCancelled && !Output.bActionRequested);
    TestTrue(TEXT("Cancellation identifies the exact volatile request"),
        Output.Event.RequestId == TelegraphRequestId);

    TestTrue(TEXT("Authoritative lethal health reaches terminal state"),
        Machine.AdvanceOnServer(MakeFrame(4, 1.2, 0.0f), true, Output));
    TestTrue(TEXT("Defeated state is terminal"), Output.bDefeated);
    TestEqual(TEXT("Machine records defeated state"), Machine.GetState(),
        EProximaBossEncounterState::Defeated);
    TestFalse(TEXT("Defeated encounter never requests another action"),
        Machine.AdvanceOnServer(MakeFrame(5, 2.0, 0.5f), true, Output));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaBossEncounterCatalogParserTest,
    "Proxima.Bosses.CatalogParser.RejectsUnresolvedProfiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaBossEncounterCatalogParserTest::RunTest(const FString& Parameters)
{
    const FString ValidCatalog = TEXT(R"({
        "schema_version": 1,
        "catalog_id": "proxima.shipboard.boss_roster",
        "catalog_version": "test",
        "content_status": "approved",
        "setting_scope": "generation_ship",
        "max_candidates": 4,
        "ability_profiles": [{
            "ability_id": "shipboard.boss_profile.hold",
            "action_kind": "defensive_action",
            "target_policy": "none",
            "minimum_range_cm": 0,
            "maximum_range_cm": 0,
            "telegraph_seconds": 0.2,
            "recovery_seconds": 0.3,
            "cooldown_seconds": 0.4
        }],
        "bosses": []
    })");
    TSharedPtr<FJsonObject> Root;
    TestTrue(TEXT("Test catalog JSON parses"), DeserializeCatalog(ValidCatalog, Root));
    AddTestBosses(Root);
    TArray<FProximaBossEncounterDefinition> Definitions;
    FString Failure;
    TestTrue(TEXT("Valid catalog builds data-driven definition objects"),
        FProximaBossEncounterDefinition::ParseCatalog(Root, Definitions, Failure));
    TestEqual(TEXT("Complete beta roster is parsed"), Definitions.Num(), 20);

    const FString MissingProfileCatalog = ValidCatalog.Replace(
        TEXT("shipboard.boss_profile.hold"), TEXT("shipboard.boss_profile.missing"),
        ESearchCase::CaseSensitive);
    TestTrue(TEXT("Invalid reference test JSON parses"),
        DeserializeCatalog(MissingProfileCatalog, Root));
    AddTestBosses(Root);
    TestFalse(TEXT("Unknown ability profile fails closed"),
        FProximaBossEncounterDefinition::ParseCatalog(Root, Definitions, Failure));
    return true;
}

#endif
