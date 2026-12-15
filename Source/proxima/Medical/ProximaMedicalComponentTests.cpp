#if WITH_DEV_AUTOMATION_TESTS

#include "Medical/ProximaMedicalComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaMedicalAuthorityTest,
    "Proxima.Medical.AuthorityRecoveryAndInterruption",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaMedicalAuthorityTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaMedicalTestWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World"), World)) return false;
    AActor* Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Owner"), Owner))
    {
        World->DestroyWorld(false);
        return false;
    }
    UProximaHealthComponent* Health = NewObject<UProximaHealthComponent>(Owner);
    Owner->AddInstanceComponent(Health);
    Health->RegisterComponent();
    UProximaMedicalComponent* Medical = NewObject<UProximaMedicalComponent>(Owner);
    Owner->AddInstanceComponent(Medical);
    Medical->RegisterComponent();

    FProximaMedicalRequest Request;
    Request.ActionId = FGuid::NewGuid();
    Request.RaidId = TEXT("raid-fixture");
    Request.ParticipantId = TEXT("participant-fixture");
    Request.ItemInstanceId = FGuid::NewGuid();
    Request.ItemDefinitionId = TEXT("fixture-item");
    Request.ReservationId = FGuid::NewGuid();
    const FGuid Receipt = FGuid::NewGuid();
    const FGuid Item = Request.ItemInstanceId;
    const FGuid Reservation = Request.ReservationId;
    bool bEligible = true;
    bool bDamageDuringEligibility = false;
    float Duration = 0.0f;
    TestTrue(TEXT("Health policy"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f));
    TestTrue(TEXT("Initial injury"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 40.0f));
    TestFalse(TEXT("Unconfigured boundary is closed"), Medical->StartOnServer(Request));
    TestFalse(TEXT("Incomplete boundary cannot be installed"),
        Medical->ConfigureOnServer(Health, FProximaResolveMedicalEffect(), FProximaMedicalEligibility(),
            FProximaVerifyMedicalReservation(), FProximaVerifyMedicalCommit()));
    TestTrue(TEXT("Install server-owned policies"),
        Medical->ConfigureOnServer(Health,
            FProximaResolveMedicalEffect::CreateLambda([&](const FProximaMedicalRequest& R, FProximaMedicalEffect& Effect)
            {
                if (R.ItemDefinitionId != FName(TEXT("fixture-item"))) return false;
                Effect.DefinitionId = TEXT("fixture-recovery");
                Effect.Version = TEXT("v1");
                Effect.HealthRecovery = 100.0f;
                Effect.DurationSeconds = Duration;
                return true;
            }),
            FProximaMedicalEligibility::CreateLambda([&](const FProximaMedicalRequest& R)
            {
                if (bDamageDuringEligibility)
                {
                    bDamageDuringEligibility = false;
                    Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 1.0f);
                }
                return bEligible && R.RaidId == TEXT("raid-fixture") && R.ParticipantId == TEXT("participant-fixture");
            }),
            FProximaVerifyMedicalReservation::CreateLambda([&](const FProximaMedicalRequest& R, const FProximaMedicalEffect&)
            {
                return R.ItemInstanceId == Item && R.ReservationId == Reservation;
            }),
            FProximaVerifyMedicalCommit::CreateLambda([&](const FProximaMedicalRequest& R,
                const FProximaMedicalEffect&, const FGuid& Id)
            {
                return R.ItemInstanceId == Item && R.ReservationId == Reservation && Id == Receipt;
            })));

    FProximaMedicalRequest Invalid = Request;
    Invalid.ItemDefinitionId = TEXT("unknown");
    TestFalse(TEXT("Unknown item has no implicit healing effect"), Medical->StartOnServer(Invalid));
    Invalid = Request;
    Invalid.ReservationId = FGuid::NewGuid();
    TestFalse(TEXT("Reservation must be verified"), Medical->StartOnServer(Invalid));
    Invalid = Request;
    Invalid.RaidId = TEXT("another-raid");
    TestFalse(TEXT("Mismatched raid denied"), Medical->StartOnServer(Invalid));
    bEligible = false;
    TestFalse(TEXT("Ineligible participant denied"), Medical->StartOnServer(Request));
    bEligible = true;
    Duration = std::numeric_limits<float>::quiet_NaN();
    TestFalse(TEXT("Non-finite duration denied"), Medical->StartOnServer(Request));
    Duration = 0.0f;
    TestTrue(TEXT("Start"), Medical->StartOnServer(Request));
    TestTrue(TEXT("Exact start replay"), Medical->StartOnServer(Request));
    Invalid = Request;
    Invalid.ItemInstanceId = FGuid::NewGuid();
    TestFalse(TEXT("Conflicting action replay"), Medical->StartOnServer(Invalid));
    TestFalse(TEXT("Missing commit denied"), Medical->CompleteOnServer(Request.ActionId, FGuid()));
    TestFalse(TEXT("Unverified commit denied"), Medical->CompleteOnServer(Request.ActionId, FGuid::NewGuid()));
    TestEqual(TEXT("No health before verified receipt"), Health->GetHealth(), 60.0f);
    TestTrue(TEXT("Verified completion"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    TestEqual(TEXT("Recovery capped at maximum"), Health->GetHealth(), 100.0f);
    TestTrue(TEXT("Completion replay"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    TestFalse(TEXT("Conflicting completion replay"), Medical->CompleteOnServer(Request.ActionId, FGuid::NewGuid()));
    TestEqual(TEXT("Replay does not heal again"), Health->GetHealth(), 100.0f);

    TestTrue(TEXT("Damage again"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 20.0f));
    TestTrue(TEXT("Completed action remains replayable"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    TestEqual(TEXT("Replay after damage cannot heal twice"), Health->GetHealth(), 80.0f);
    Request.ActionId = FGuid::NewGuid();
    TestTrue(TEXT("Second action starts"), Medical->StartOnServer(Request));
    TestFalse(TEXT("Committed receipt cannot be reused"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    TestTrue(TEXT("Damage interrupts"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 5.0f));
    FProximaMedicalAction Observed;
    TestTrue(TEXT("Interrupted action available on server"), Medical->GetActionOnServer(Request.ActionId, Observed));
    TestTrue(TEXT("Action interrupted by damage"), Observed.Status == EProximaMedicalActionStatus::Interrupted);
    TestFalse(TEXT("Interrupted action cannot complete"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    TestEqual(TEXT("Damage remains"), Health->GetHealth(), 75.0f);

    Request.ActionId = FGuid::NewGuid();
    Duration = 1000.0f;
    TestTrue(TEXT("Timed action starts"), Medical->StartOnServer(Request));
    TestFalse(TEXT("Cannot complete before server time"), Medical->CompleteOnServer(Request.ActionId, FGuid::NewGuid()));
    TestTrue(TEXT("Movement can interrupt"), Medical->InterruptOnServer(Request.ActionId, TEXT("Movement")));
    TestTrue(TEXT("Interruption replay"), Medical->InterruptOnServer(Request.ActionId, TEXT("Movement")));
    TestFalse(TEXT("Conflicting interruption"), Medical->InterruptOnServer(Request.ActionId, TEXT("Disconnect")));

    Request.ActionId = FGuid::NewGuid();
    Duration = 0.0f;
    TestTrue(TEXT("Action before race starts"), Medical->StartOnServer(Request));
    bDamageDuringEligibility = true;
    TestFalse(TEXT("Damage inside eligibility callback prevents completion"),
        Medical->CompleteOnServer(Request.ActionId, FGuid::NewGuid()));
    TestTrue(TEXT("Race action is interrupted"), Medical->GetActionOnServer(Request.ActionId, Observed) &&
        Observed.Status == EProximaMedicalActionStatus::Interrupted);
    TestEqual(TEXT("No healing during damage race"), Health->GetHealth(), 74.0f);

    Request.ActionId = FGuid::NewGuid();
    TestTrue(TEXT("Action before lethal damage starts"), Medical->StartOnServer(Request));
    TestTrue(TEXT("Lethal damage"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 100.0f));
    TestFalse(TEXT("No recovery after elimination"), Medical->CompleteOnServer(Request.ActionId, Receipt));
    Request.ActionId = FGuid::NewGuid();
    TestFalse(TEXT("No treatment after elimination"), Medical->StartOnServer(Request));
    TestEqual(TEXT("Elimination remains terminal"), Health->GetHealth(), 0.0f);
    World->DestroyWorld(false);
    return true;
}

#endif
