#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaCivilianActor.h"

#include "AI/ProximaNpcHealthComponent.h"
#include "Animation/AnimInstance.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCivilianActorDeathTest, "Proxima.AI.Civilian.AuthoritativeDeathConsequences",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCivilianActorDeathTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaCivilianDeathTestWorld"), UWorld::InitializationValues()
        .AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
        .CreateNavigation(true).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world exists"), World))
    {
        return false;
    }

    UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
    World->SetGameInstance(GameInstance);
    World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
    World->SetGameMode(FURL());
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();

    AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
    AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
    AProximaCivilianActor* Civilian = World->SpawnActor<AProximaCivilianActor>();
    AActor* Instigator = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Game mode exists"), GameMode) || !TestNotNull(TEXT("Raid state exists"), Raid) ||
        !TestNotNull(TEXT("Civilian exists"), Civilian) || !TestNotNull(TEXT("Damage instigator exists"), Instigator))
    {
        World->DestroyWorld(false);
        return false;
    }

    FGuid RaidId;
    if (!TestTrue(TEXT("Raid has a canonical identity"), Raid->RaidInstanceId.TryToGuid(RaidId)))
    {
        World->DestroyWorld(false);
        return false;
    }
    Raid->RaidPhase = EProximaRaidPhase::Active;

    FProximaCivilianActorConfig Config;
    Config.RaidId = RaidId;
    Config.NpcEntityId = FGuid::NewGuid();
    Config.MissionProviderId = TEXT("proxima.test-provider");
    Config.InitialHealth = 5.0f;
    Config.MaxAcceptedDamage = 5.0f;
    Config.CollisionRadius = 20.0f;
    Config.IncomingDamageChannel = ECC_Visibility;
    Config.CharacterMesh = NewObject<USkeletalMesh>(GetTransientPackage());
    Config.AnimationClass = UAnimInstance::StaticClass();
    Config.MeshRelativeTransform = FTransform::Identity;
    Config.Routine.Post = Civilian->GetActorLocation();
    Config.Routine.Waypoints = { FVector(100.0f, 0.0f, 0.0f), FVector(200.0f, 0.0f, 0.0f) };
    Config.Routine.Speed = 100.0f;
    Config.Routine.AcceptanceRadius = 20.0f;
    Config.Routine.WaypointPause = 1.0f;
    Config.Routine.NavSurfaceOffset = 0.0f;
    Config.Routine.ObstacleTraceChannel = ECC_WorldStatic;
    TestTrue(TEXT("Explicit civilian configuration is valid"), Config.IsValid());
    FProximaCivilianActorConfig InvalidProvider = Config;
    InvalidProvider.MissionProviderId = TEXT("not a service identity");
    TestFalse(TEXT("Invalid service provider identity is rejected"), InvalidProvider.IsValid());
    TestFalse(TEXT("Default civilian configuration fails closed"), FProximaCivilianActorConfig().IsValid());
    FProximaCivilianActorConfig MissingPresentation = Config;
    MissingPresentation.CharacterMesh = nullptr;
    TestFalse(TEXT("Civilian configuration without a character asset fails closed"), MissingPresentation.IsValid());
    FProximaCivilianActorConfig DegenerateRoute = Config;
    DegenerateRoute.Routine.Waypoints.Last() = DegenerateRoute.Routine.Waypoints[0];
    TestFalse(TEXT("Civilian routine rejects a degenerate shipboard route"), DegenerateRoute.IsValid());
    TestFalse(TEXT("Invalid provider configuration fails closed"),
        Civilian->ConfigureCivilian(InvalidProvider, FProximaCivilianActorPolicies()));

    int32 DeathEventCount = 0;
    bool bAcceptDeathEvent = false;
    bool bLethalEventMatches = false;
    bool bForgedEventRejected = false;
    FProximaNpcDeathEvent CapturedDeathEvent;
    FProximaNpcDeathReceipt CapturedDeathReceipt;
    FProximaCivilianActorPolicies Policies;
    Policies.ResolveInstigator = FProximaNpcDeathInstigatorResolver::CreateLambda(
        [Instigator](const AActor* Source, FProximaParticipantId& OutParticipantId)
        {
            if (Source != Instigator)
            {
                return false;
            }
            OutParticipantId.Value = TEXT("CivilianTestParticipant");
            return true;
        });
    Policies.NpcDeath = FProximaNpcDeathHandler::CreateLambda(
        [Civilian, &bAcceptDeathEvent, &DeathEventCount, &CapturedDeathEvent, &CapturedDeathReceipt,
            &bLethalEventMatches, &bForgedEventRejected](const FProximaNpcDeathEvent& Event)
        {
            ++DeathEventCount;
            CapturedDeathEvent = Event;
            if (DeathEventCount == 1)
            {
                bLethalEventMatches = Civilian->MatchesLethalEventOnServer(Event);
                FProximaNpcDeathEvent Forged = Event;
                Forged.RaidInstanceId = FGuid::NewGuid();
                bForgedEventRejected = !Civilian->MatchesLethalEventOnServer(Forged);
                Forged = Event;
                Forged.EventId = FGuid::NewGuid();
                bForgedEventRejected &= !Civilian->MatchesLethalEventOnServer(Forged);
                Forged = Event;
                Forged.InstigatorActor = Civilian;
                bForgedEventRejected &= !Civilian->MatchesLethalEventOnServer(Forged);
            }
            FProximaNpcDeathReceipt Receipt;
            if (bAcceptDeathEvent)
            {
                Receipt.EventId = Event.EventId;
                Receipt.bReplayed = DeathEventCount > 1;
                Receipt.ConsequenceId = TEXT("civilian-consequence");
            }
            CapturedDeathReceipt = Receipt;
            return Receipt;
        });
    APawn* Occupant = World->SpawnActor<APawn>();
    if (!TestNotNull(TEXT("Occupying pawn exists"), Occupant))
    {
        World->DestroyWorld(false);
        return false;
    }
    UCapsuleComponent* OccupantCollision = NewObject<UCapsuleComponent>(Occupant);
    Occupant->SetRootComponent(OccupantCollision);
    Occupant->AddInstanceComponent(OccupantCollision);
    OccupantCollision->InitCapsuleSize(20.0f, 50.0f);
    OccupantCollision->SetCollisionObjectType(ECC_Pawn);
    OccupantCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    OccupantCollision->SetCollisionResponseToAllChannels(ECR_Block);
    OccupantCollision->RegisterComponent();
    Occupant->SetActorLocation(Civilian->GetActorLocation());
    TestFalse(TEXT("Provider refuses to enable collision inside a player"),
        Civilian->ConfigureCivilian(Config, Policies));
    Occupant->SetActorLocation(FVector(1000, 0, 0));
    TestTrue(TEXT("Authoritative policies configure civilian health after clearance"),
        Civilian->ConfigureCivilian(Config, MoveTemp(Policies)));
    USphereComponent* CivilianCollision = Cast<USphereComponent>(Civilian->GetRootComponent());
    TestTrue(TEXT("Living civilian blocks player movement and visibility"),
        CivilianCollision && CivilianCollision->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block &&
        CivilianCollision->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block &&
        CivilianCollision->IsQueryCollisionEnabled());
    AProximaCharacter* MovingPlayer = World->SpawnActor<AProximaCharacter>(
        FVector(200, 0, 0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Moving player exists"), MovingPlayer))
    {
        World->DestroyWorld(false);
        return false;
    }
    TestTrue(TEXT("Player placement outside the civilian is safe"),
        MovingPlayer->HasSafeAuthoritativePlacement());
    TestFalse(TEXT("Pre-mutation placement check rejects destination inside civilian"),
        MovingPlayer->HasSafeAuthoritativePlacementAt(Civilian->GetActorLocation(),
            MovingPlayer->GetCapsuleComponent()->GetComponentQuat()));
    TestTrue(TEXT("Destination check does not move the player"),
        MovingPlayer->GetActorLocation().Equals(FVector(200, 0, 0)));
    FHitResult CollisionHit;
    MovingPlayer->SetActorLocation(Civilian->GetActorLocation(), true, &CollisionHit);
    TestTrue(TEXT("Swept player movement is blocked by civilian"),
        CollisionHit.bBlockingHit && CollisionHit.GetActor() == Civilian);
    FVector ViewOrigin;
    TestTrue(TEXT("Player eye origin remains valid outside the civilian"),
        MovingPlayer->ResolveTrustedViewOrigin(ViewOrigin));
    TestTrue(TEXT("Unpossessed player does not disable living civilian collision"),
        CivilianCollision && CivilianCollision->IsQueryCollisionEnabled());
    MovingPlayer->SetActorLocation(Civilian->GetActorLocation(), false);
    TestFalse(TEXT("Current placement check rejects forced civilian overlap"),
        MovingPlayer->HasSafeAuthoritativePlacement());
    TestFalse(TEXT("Forced overlap does not bypass trusted-eye clearance"),
        MovingPlayer->ResolveTrustedViewOrigin(ViewOrigin));
    MovingPlayer->SetActorLocation(FVector(1000, 1000, 0), false);
    TestTrue(TEXT("Configured civilian exposes the supplied character mesh"),
        Civilian->GetCivilianVisualMesh()->GetSkeletalMeshAsset() == Config.CharacterMesh);
    TestTrue(TEXT("Configured civilian presentation is visible"),
        Civilian->GetCivilianVisualMesh()->IsVisible());
    const FFloatProperty* CollisionRadiusProperty = FindFProperty<FFloatProperty>(
        AProximaCivilianActor::StaticClass(), TEXT("ReplicatedCollisionRadius"));
    TestTrue(TEXT("Client interaction collision radius is replicated with presentation notification"),
        CollisionRadiusProperty && CollisionRadiusProperty->HasAnyPropertyFlags(CPF_Net) &&
        CollisionRadiusProperty->HasAnyPropertyFlags(CPF_RepNotify));
    const FProperty* CollisionChannelProperty = FindFProperty<FProperty>(
        AProximaCivilianActor::StaticClass(), TEXT("ReplicatedIncomingDamageChannel"));
    TestTrue(TEXT("Damage collision channel is replicated with presentation notification"),
        CollisionChannelProperty && CollisionChannelProperty->HasAnyPropertyFlags(CPF_Net) &&
        CollisionChannelProperty->HasAnyPropertyFlags(CPF_RepNotify));
    FStrProperty* ProviderProperty = FindFProperty<FStrProperty>(
        AProximaCivilianActor::StaticClass(), TEXT("ReplicatedMissionProviderId"));
    TestTrue(TEXT("Server provider identity is replicated"),
        ProviderProperty && ProviderProperty->HasAnyPropertyFlags(CPF_Net));
    TestEqual(TEXT("Provider exposes the configured service identity"),
        Civilian->GetMissionProviderId(), FString(TEXT("proxima.test-provider")));
    TestFalse(TEXT("An unregistered actor cannot open provider interaction"),
        IProximaInteractable::Execute_CanInteract(Civilian, Instigator));
    TestTrue(TEXT("Configured civilian has an active shipboard routine"),
        Civilian->GetCivilianRoutineComponent()->IsOperational());

    const FGuid DeathTransactionId = FGuid::NewGuid();
    FProximaDamageContext DamageContext;
    DamageContext.WeaponInstanceId = FGuid::NewGuid();
    DamageContext.WeaponDefinitionId = TEXT("TestWeapon");
    DamageContext.FinalDamageSource = TEXT("BallisticHitscan");
    if (CivilianCollision)
    {
        CivilianCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        TestFalse(TEXT("Inactive civilian collision cannot accept direct lethal damage"),
            Civilian->GetCivilianHealthComponent()->ApplyDamageTransaction(
                FGuid::NewGuid(), Instigator, 5.0f, DamageContext));
        TestEqual(TEXT("Rejected inactive damage leaves health intact"),
            Civilian->GetCivilianHealthComponent()->GetHealth(), 5.0f);
        TestEqual(TEXT("Rejected inactive damage emits no death event"), DeathEventCount, 0);
        CivilianCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    }
    AddExpectedError(TEXT("was rejected by the authoritative raid death handler"), EAutomationExpectedErrorFlags::Contains, 1);
    TestTrue(TEXT("Authoritative lethal damage is accepted"),
        Civilian->GetCivilianHealthComponent()->ApplyDamageTransaction(DeathTransactionId, Instigator, 5.0f, DamageContext));
    TestEqual(TEXT("One civilian consequence event is dispatched"), DeathEventCount, 1);
    TestTrue(TEXT("Alert binds to the actual lethal damage transaction"), bLethalEventMatches);
    TestTrue(TEXT("Alert rejects forged raid, transaction or instigator"), bForgedEventRejected);
    TestTrue(TEXT("Civilian death event reuses accepted transaction ID"),
        CapturedDeathEvent.EventId == DeathTransactionId);
    TestTrue(TEXT("Civilian death event carries its raid ID"), CapturedDeathEvent.RaidInstanceId == RaidId);
    TestTrue(TEXT("Civilian death event carries its stable entity ID"),
        CapturedDeathEvent.VictimEntityId == Config.NpcEntityId);
    TestTrue(TEXT("Civilian event has valid authority-side identities and damage"),
        CapturedDeathEvent.IsValid() && CapturedDeathEvent.VictimActor == Civilian &&
        CapturedDeathEvent.InstigatorActor == Instigator && CapturedDeathEvent.Damage == 5.0f);
    TestTrue(TEXT("Civilian death is classified as noncombatant"),
        CapturedDeathEvent.VictimRole == EProximaNpcRole::Civilian);
    TestEqual(TEXT("Civilian death event carries trusted participant identity"),
        CapturedDeathEvent.InstigatorPlayerId.Value, FString(TEXT("CivilianTestParticipant")));
    FProximaNpcDeathReceipt WrongRoleReceipt;
    WrongRoleReceipt.EventId = DeathTransactionId;
    WrongRoleReceipt.CorpseContainerId = TEXT("not-a-civilian-receipt");
    WrongRoleReceipt.LootCustodyId = TEXT("not-a-civilian-receipt");
    TestFalse(TEXT("Civilian event rejects a combatant custody receipt"),
        WrongRoleReceipt.IsValidFor(CapturedDeathEvent));
    TestTrue(TEXT("Civilian actor becomes unavailable after death"), !Civilian->IsConfiguredForRaid(RaidId));
    TestTrue(TEXT("Exact lethal event remains verifiable after civilian deactivation"),
        Civilian->MatchesLethalEventOnServer(CapturedDeathEvent));
    FProximaNpcDeathEvent ForgedParticipant = CapturedDeathEvent;
    ForgedParticipant.InstigatorPlayerId.Value = TEXT("different-participant");
    TestFalse(TEXT("A changed participant cannot reuse the lethal event"),
        Civilian->MatchesLethalEventOnServer(ForgedParticipant));
    FProximaNpcDeathEvent ForgedWeapon = CapturedDeathEvent;
    ForgedWeapon.WeaponInstanceId = FGuid::NewGuid();
    TestFalse(TEXT("A changed weapon cannot reuse the lethal event"),
        Civilian->MatchesLethalEventOnServer(ForgedWeapon));
    TestTrue(TEXT("Dead civilian no longer blocks players or visibility"),
        CivilianCollision && CivilianCollision->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    TestTrue(TEXT("Civilian death removes the provider identity"),
        Civilian->GetMissionProviderId().IsEmpty());
    if (ProviderProperty)
    {
        ProviderProperty->SetPropertyValue_InContainer(Civilian, FString(TEXT("stale-provider")));
        TestTrue(TEXT("Eliminated health hides a stale replicated provider identity"),
            Civilian->GetMissionProviderId().IsEmpty());
        TestTrue(TEXT("Eliminated health hides a stale interaction prompt"),
            IProximaInteractable::Execute_GetInteractionPrompt(Civilian).IsEmpty());
        ProviderProperty->SetPropertyValue_InContainer(Civilian, FString());
    }
    TestFalse(TEXT("Dead civilian cannot open provider interaction"),
        IProximaInteractable::Execute_Interact(Civilian, Instigator));
    TestTrue(TEXT("Civilian body remains visible after elimination"),
        Civilian->GetCivilianVisualMesh()->IsVisible());
    TestTrue(TEXT("Duplicate lethal transaction remains idempotent"),
        Civilian->GetCivilianHealthComponent()->ApplyDamageTransaction(DeathTransactionId, Instigator, 5.0f, DamageContext));
    TestEqual(TEXT("Duplicate lethal transaction emits no second consequence"), DeathEventCount, 1);
    bAcceptDeathEvent = true;
    TestTrue(TEXT("A pending civilian consequence event can be retried"),
        Civilian->RetryPendingDeathEventOnServer());
    TestTrue(TEXT("Civilian retry preserves the event id"), CapturedDeathEvent.EventId == DeathTransactionId);
    TestTrue(TEXT("Civilian retry returns a matching durable consequence receipt"),
        CapturedDeathReceipt.IsValidFor(CapturedDeathEvent) && CapturedDeathReceipt.bReplayed);
    TestEqual(TEXT("Successful consequence retry is accepted once"), DeathEventCount, 2);

    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCivilianWitnessDamageTest,
    "Proxima.AI.Civilian.WitnessedDamageReaction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

class FProximaWitnessReactionLatentCommand : public IAutomationLatentCommand
{
public:
    FProximaWitnessReactionLatentCommand(FProximaCivilianWitnessDamageTest* InTest, UWorld* InWorld,
        AProximaCivilianActor* InWitness, UProximaNpcHealthComponent* InVictimHealth, FGuid InHitId)
        : Test(InTest), World(InWorld), Witness(InWitness), VictimHealth(InVictimHealth), HitId(InHitId)
    {
    }

    virtual ~FProximaWitnessReactionLatentCommand() override
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }

    virtual bool Update() override
    {
        if (Phase == 0)
        {
            World->Tick(LEVELTICK_All, 0.01f);
            ++Phase;
            return false;
        }
        if (Phase == 1)
        {
            World->Tick(LEVELTICK_All, 1.0f);
            Test->TestTrue(TEXT("Replayed damage remains idempotent"), VictimHealth->ApplyDamageTransaction(HitId, nullptr, 2));
            ++Phase;
            return false;
        }

        World->Tick(LEVELTICK_All, 2.1f);
        Test->TestFalse(TEXT("Replayed damage does not extend the reaction"), Witness->IsReactingToViolence());
        AActor* Cover = World->SpawnActor<AActor>();
        if (!Test->TestNotNull(TEXT("Cover exists"), Cover)) return true;
        UBoxComponent* CoverCollision = NewObject<UBoxComponent>(Cover);
        Cover->SetRootComponent(CoverCollision);
        Cover->AddInstanceComponent(CoverCollision);
        CoverCollision->SetBoxExtent(FVector(10, 100, 100));
        CoverCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        CoverCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
        CoverCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        CoverCollision->RegisterComponent();
        Cover->SetActorLocation(FVector(250, 0, 0));
        Test->TestTrue(TEXT("Occluded damage is accepted"), VictimHealth->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 2));
        Test->TestFalse(TEXT("Civilian does not react through cover"), Witness->IsReactingToViolence());
        Cover->Destroy();
        Test->TestTrue(TEXT("Visible lethal damage is accepted"), VictimHealth->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 6));
        Test->TestTrue(TEXT("Visible death pauses the witness"), Witness->IsReactingToViolence());
        Test->TestTrue(TEXT("Witness can be eliminated"), Witness->GetCivilianHealthComponent()->ApplyDamageTransaction(
            FGuid::NewGuid(), nullptr, 10));
        Test->TestFalse(TEXT("Dead civilian no longer reacts"), Witness->IsReactingToViolence());
        return true;
    }

private:
    FProximaCivilianWitnessDamageTest* Test;
    UWorld* World;
    AProximaCivilianActor* Witness;
    UProximaNpcHealthComponent* VictimHealth;
    FGuid HitId;
    int32 Phase = 0;
};

bool FProximaCivilianWitnessDamageTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaCivilianWitnessWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(true).CreateNavigation(true).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World exists"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
    World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
    World->GetWorldSettings()->MaxUndilatedFrameTime = 3.0f;
    World->SetGameMode(FURL());
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
    FGuid RaidId;
    if (!TestNotNull(TEXT("Raid exists"), Raid) ||
        !TestTrue(TEXT("Raid has an identity"), Raid->RaidInstanceId.TryToGuid(RaidId)))
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        return false;
    }
    // Exercise the reaction independently of the still-closed raid activation gate.
    Raid->RaidPhase = EProximaRaidPhase::Active;
    FProximaCivilianActorPolicies Policies;
    Policies.ResolveInstigator = FProximaNpcDeathInstigatorResolver::CreateLambda(
        [](const AActor*, FProximaParticipantId&) { return false; });
    Policies.NpcDeath = FProximaNpcDeathHandler::CreateLambda(
        [](const FProximaNpcDeathEvent& Event)
        {
            FProximaNpcDeathReceipt Receipt;
            Receipt.EventId = Event.EventId;
            Receipt.ConsequenceId = TEXT("test-consequence");
            return Receipt;
        });
    auto MakeWitness = [&](const FVector& Position)
    {
        AProximaCivilianActor* Actor = World->SpawnActor<AProximaCivilianActor>(Position, FRotator::ZeroRotator);
        if (!Actor) return static_cast<AProximaCivilianActor*>(nullptr);
        FProximaCivilianActorConfig Config;
        Config.RaidId = RaidId;
        Config.NpcEntityId = FGuid::NewGuid();
        Config.InitialHealth = Config.MaxAcceptedDamage = 10;
        Config.CollisionRadius = 20;
        Config.IncomingDamageChannel = ECC_Visibility;
        Config.CharacterMesh = NewObject<USkeletalMesh>(GetTransientPackage());
        Config.AnimationClass = UAnimInstance::StaticClass();
        Config.Routine.Post = Position;
        Config.Routine.Waypoints = { Position + FVector(100, 0, 0), Position + FVector(200, 0, 0) };
        Config.Routine.Speed = 100;
        Config.Routine.AcceptanceRadius = 20;
        Config.Routine.WaypointPause = 1;
        Config.Routine.NavSurfaceOffset = 0;
        Config.Routine.ObstacleTraceChannel = ECC_Visibility;
        if (!Actor->ConfigureCivilian(Config, Policies)) return static_cast<AProximaCivilianActor*>(nullptr);
        Actor->GetCivilianRoutineComponent()->SetComponentTickEnabled(false);
        return Actor;
    };
    AProximaCivilianActor* Witness = MakeWitness(FVector::ZeroVector);
    AProximaCivilianActor* Distant = MakeWitness(FVector(3000, 0, 0));
    AActor* Victim = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Witness configured"), Witness) ||
        !TestNotNull(TEXT("Distant civilian configured"), Distant) ||
        !TestNotNull(TEXT("Victim exists"), Victim))
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        return false;
    }
    USphereComponent* VictimCollision = NewObject<USphereComponent>(Victim);
    Victim->SetRootComponent(VictimCollision);
    Victim->AddInstanceComponent(VictimCollision);
    VictimCollision->InitSphereRadius(20);
    VictimCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    VictimCollision->SetCollisionResponseToAllChannels(ECR_Block);
    VictimCollision->RegisterComponent();
    Victim->SetActorLocation(FVector(500, 0, 0));
    UProximaNpcHealthComponent* VictimHealth = NewObject<UProximaNpcHealthComponent>(Victim);
    Victim->AddInstanceComponent(VictimHealth);
    VictimHealth->RegisterComponent();
    TestTrue(TEXT("Victim health is initialized"), VictimHealth->InitializeNpcHealth(10, 10));
    const FGuid HitId = FGuid::NewGuid();
    TestTrue(TEXT("Nearby damage is accepted"), VictimHealth->ApplyDamageTransaction(HitId, nullptr, 2));
    TestTrue(TEXT("Visible nearby civilian pauses on damage"), Witness->IsReactingToViolence());
    TestFalse(TEXT("Distant civilian does not react"), Distant->IsReactingToViolence());
    const FVector WitnessPosition = Witness->GetActorLocation();
    Witness->GetCivilianRoutineComponent()->TickComponent(0.1f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Witness pause prevents routine movement without disabling the routine"),
        Witness->GetActorLocation().Equals(WitnessPosition) &&
        Witness->GetCivilianRoutineComponent()->IsOperational());
    const FBoolProperty* ReactionProperty = FindFProperty<FBoolProperty>(
        AProximaCivilianActor::StaticClass(), TEXT("bReactingToViolence"));
    TestTrue(TEXT("Reaction state replicates"), ReactionProperty && ReactionProperty->HasAnyPropertyFlags(CPF_Net));
    const auto AdvanceWorld = [World](float Seconds)
    {
        while (Seconds > 0.0f)
        {
            const float Step = FMath::Min(Seconds, 0.25f);
            World->Tick(LEVELTICK_All, Step);
            Seconds -= Step;
        }
    };
    AdvanceWorld(1.0f);
    TestTrue(TEXT("Replayed damage remains idempotent"), VictimHealth->ApplyDamageTransaction(HitId, nullptr, 2));
    AdvanceWorld(2.1f);
    TestFalse(TEXT("Replayed damage does not extend the reaction"), Witness->IsReactingToViolence());

    AActor* Cover = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Cover exists"), Cover))
    {
        World->DestroyWorld(false);
        return false;
    }
    UBoxComponent* CoverCollision = NewObject<UBoxComponent>(Cover);
    Cover->SetRootComponent(CoverCollision);
    Cover->AddInstanceComponent(CoverCollision);
    CoverCollision->SetBoxExtent(FVector(10, 100, 100));
    CoverCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    CoverCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    CoverCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    CoverCollision->RegisterComponent();
    Cover->SetActorLocation(FVector(250, 0, 0));
    TestTrue(TEXT("Occluded damage is accepted"), VictimHealth->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 2));
    TestFalse(TEXT("Civilian does not react through cover"), Witness->IsReactingToViolence());
    Cover->Destroy();
    TestTrue(TEXT("Visible lethal damage is accepted"), VictimHealth->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 6));
    TestTrue(TEXT("Visible death pauses the witness"), Witness->IsReactingToViolence());
    TestTrue(TEXT("Witness can be eliminated"), Witness->GetCivilianHealthComponent()->ApplyDamageTransaction(
        FGuid::NewGuid(), nullptr, 10));
    TestFalse(TEXT("Dead civilian no longer reacts"), Witness->IsReactingToViolence());
    World->DestroyWorld(false);
    return true;
}

#endif
