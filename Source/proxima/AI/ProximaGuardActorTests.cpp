#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "Animation/AnimInstance.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "UObject/UnrealType.h"

namespace
{
    struct FGuardActorTestWorld
    {
        UWorld* World = nullptr;

        bool Initialize()
        {
            World = ProximaAutomation::CreateTestWorld(TEXT("ProximaGuardActorTestWorld"), UWorld::InitializationValues()
                .AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
            if (!World)
            {
                return false;
            }
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
            World->SetGameInstance(GameInstance);
            World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
            World->SetGameMode(FURL());
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            return true;
        }

        ~FGuardActorTestWorld()
        {
            if (World)
            {
                World->DestroyWorld(false);
                GEngine->DestroyWorldContext(World);
            }
        }
    };

    FProximaGuardActorConfig MakeTestConfig(FGuid RaidId)
    {
        FProximaGuardActorConfig Config;
        Config.RaidId = RaidId;
        Config.NpcEntityId = FGuid::NewGuid();
        Config.WeaponId = FGuid::NewGuid();
        Config.WeaponDefinition = TEXT("TestGuardWeapon");
        Config.AmmoDefinition = TEXT("TestAmmo");
        Config.CharacterMesh = NewObject<USkeletalMesh>(GetTransientPackage());
        Config.AnimationClass = UAnimInstance::StaticClass();
        Config.Behavior.SightRange = 300.0f;
        Config.Behavior.AttackRange = 200.0f;
        Config.Behavior.SenseInterval = 0.1f;
        Config.Behavior.AttackInterval = 1.0f;
        Config.Behavior.RetryInterval = 1.0f;
        Config.Behavior.WarningInterval = 0.2f;
        Config.Behavior.MaxCandidates = 2;
        Config.InitialHealth = 10.0f;
        Config.MaxAcceptedDamage = 10.0f;
        Config.CollisionRadius = 10.0f;
        Config.WeaponFireInterval = 1.0f;
        Config.ReloadDuration = 1.0f;
        Config.Capacity = 2;
        Config.InitialAmmo = 2;
        Config.HitscanRange = 200.0f;
        Config.HitscanDamage = 3.0f;
        Config.HitscanChannel = ECC_Visibility;
        Config.IncomingDamageChannel = ECC_Visibility;
        Config.MaxShotTransactions = 2;
        Config.bApprovedTracePolicy = true;
        Config.bApprovedNoMitigation = true;
        return Config;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCorpsePlacementTest, "Proxima.AI.Guard.CorpsePlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCorpsePlacementTest::RunTest(const FString& Parameters)
{
    FGuardActorTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AProximaGuardActor* Guard = TestWorld.World->SpawnActor<AProximaGuardActor>(
        FVector(0, 0, 100), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("Guard exists"), Guard)) return false;
    FVector Candidate(1, 2, 3);
    TestFalse(TEXT("No floor leaves placement pending"),
        AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, 35, Candidate));
    TestTrue(TEXT("Failure does not publish an invalid position"), Candidate.Equals(FVector(1, 2, 3)));

    AActor* FloorActor = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Floor actor exists"), FloorActor)) return false;
    UBoxComponent* Floor = NewObject<UBoxComponent>(FloorActor);
    FloorActor->SetRootComponent(Floor);
    FloorActor->AddInstanceComponent(Floor);
    Floor->SetBoxExtent(FVector(500, 500, 10));
    Floor->SetCollisionObjectType(ECC_WorldStatic);
    Floor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Floor->SetCollisionResponseToAllChannels(ECR_Block);
    Floor->RegisterComponent();
    FloorActor->SetActorLocation(FVector(0, 0, -10));
    TestTrue(TEXT("Clear floor produces an elevated candidate"),
        AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, 35, Candidate));
    TestTrue(TEXT("Source sphere has floor clearance"), FMath::IsNearlyEqual(Candidate.Z, 37.0, 0.1));

    AActor* BlockerActor = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Blocker actor exists"), BlockerActor)) return false;
    UBoxComponent* Blocker = NewObject<UBoxComponent>(BlockerActor);
    BlockerActor->SetRootComponent(Blocker);
    BlockerActor->AddInstanceComponent(Blocker);
    Blocker->SetBoxExtent(FVector(10, 10, 10));
    Blocker->SetCollisionObjectType(ECC_WorldDynamic);
    Blocker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Blocker->SetCollisionResponseToAllChannels(ECR_Block);
    Blocker->RegisterComponent();
    BlockerActor->SetActorLocation(Candidate);
    TestFalse(TEXT("Overlapping cover rejects source placement"),
        AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, 35, Candidate));
    Blocker->SetBoxExtent(FVector(5, 5, 5));
    BlockerActor->SetActorLocation(FVector(0, 0, 85));
    TestFalse(TEXT("Cover between guard and clear candidate rejects placement"),
        AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, 35, Candidate));
    BlockerActor->Destroy();
    TestTrue(TEXT("Removing cover permits the same placement on retry"),
        AProximaGuardActor::ResolveCorpsePlacementCandidateOnServer(Guard, FVector2D::ZeroVector, 35, Candidate));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardActorTest, "Proxima.AI.Guard.NativeActor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardActorTest::RunTest(const FString& Parameters)
{
    FGuardActorTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize test world"));
        return false;
    }
    AProximaGameState* Raid = TestWorld.World->GetGameState<AProximaGameState>();
    AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
    AProximaGuardActor* Guard = TestWorld.World->SpawnActor<AProximaGuardActor>();
    AProximaCharacter* Player = TestWorld.World->SpawnActor<AProximaCharacter>();
    APlayerController* Controller = TestWorld.World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Raid state exists"), Raid) || !TestNotNull(TEXT("Game mode exists"), GameMode) ||
        !TestNotNull(TEXT("Native guard exists"), Guard) || !TestNotNull(TEXT("Player exists"), Player) ||
        !TestNotNull(TEXT("Controller exists"), Controller))
    {
        return false;
    }
    FGuid RaidId;
    if (!TestTrue(TEXT("Raid has a canonical identity"), Raid->RaidInstanceId.TryToGuid(RaidId)))
    {
        return false;
    }
    FProximaGuardActorConfig Config = MakeTestConfig(RaidId);
    FProximaInventoryItem TestGuardEquipment;
    TestGuardEquipment.InstanceId = FGuid::NewGuid();
    TestGuardEquipment.DefinitionId = TEXT("TestGuardTool");
    TestGuardEquipment.Quantity = 1;
    TestGuardEquipment.RaidInstanceId = RaidId;
    TestGuardEquipment.ProvenanceSource = FName(TEXT("NpcEquipment"));
    Config.AdditionalEquipmentItems.Add(TestGuardEquipment);
    TestFalse(TEXT("Default config fails closed"), FProximaGuardActorConfig().IsValid());
    FProximaGuardActorConfig MissingPresentation = Config;
    MissingPresentation.CharacterMesh = nullptr;
    TestFalse(TEXT("Guard configuration without presentation fails closed"), MissingPresentation.IsValid());
    TestFalse(TEXT("Unconfigured guard remains invisible"), Guard->GetGuardVisualMesh()->IsVisible());
    TestFalse(TEXT("Missing server policies fail closed"), Guard->ConfigureGuard(Config, FProximaGuardActorPolicies()));
    TestFalse(TEXT("Guard remains unconfigured"), Guard->IsGuardConfigured());
    FProximaGuardActorConfig WrongRaid = Config;
    WrongRaid.RaidId = FGuid::NewGuid();
    WrongRaid.AdditionalEquipmentItems[0].RaidInstanceId = WrongRaid.RaidId;
    bool bParticipantsEligible = true;
    bool bAcceptDeathEvent = false;
    int32 DeathEventCount = 0;
    FProximaNpcDeathEvent CapturedDeathEvent;
    FProximaNpcDeathReceipt CapturedDeathReceipt;
    const FString CorpseContainerId = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
    const FString LootCustodyId = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
    FProximaGuardActorPolicies Policies;
    Policies.Participant = FProximaGuardParticipantCheck::CreateLambda([&](const AActor* Actor)
    {
        return bParticipantsEligible && (Actor == Guard || Actor == Player);
    });
    Policies.WeaponEligibility = FProximaWeaponEligibilityCheck::CreateLambda(
        [Guard](const AActor* Actor) { return Actor == Guard; });
    Policies.Shot = FProximaHitscanShotValidator::CreateLambda(
        [Guard](const FProximaAcceptedShot& Shot) { return Shot.Attacker == Guard; });
    Policies.Target = FProximaHitscanTargetValidator::CreateLambda(
        [Player](const FProximaAcceptedShot&, const AActor* Target) { return Target == Player; });
    Policies.ResolveInstigator = FProximaNpcDeathInstigatorResolver::CreateLambda(
        [Player](const AActor* Source, FProximaParticipantId& OutParticipantId)
        {
            if (Source != Player)
            {
                return false;
            }
            OutParticipantId.Value = TEXT("GuardTestParticipant");
            return true;
        });
    Policies.NpcDeath = FProximaNpcDeathHandler::CreateLambda(
        [&bAcceptDeathEvent, &DeathEventCount, &CapturedDeathEvent, &CapturedDeathReceipt,
            CorpseContainerId, LootCustodyId](const FProximaNpcDeathEvent& Event)
        {
            ++DeathEventCount;
            CapturedDeathEvent = Event;
            FProximaNpcDeathReceipt Receipt;
            if (bAcceptDeathEvent)
            {
                Receipt.EventId = Event.EventId;
                Receipt.bReplayed = DeathEventCount > 1;
                Receipt.CorpseContainerId = CorpseContainerId;
                Receipt.LootCustodyId = LootCustodyId;
                Receipt.SnapshotRevision = 1;
                Receipt.Items = Event.EquipmentItems;
                Receipt.bClaimAvailable = true;
            }
            CapturedDeathReceipt = Receipt;
            return Receipt;
        });
    TestFalse(TEXT("Guard cannot provision unapproved NPC equipment"),
        Guard->ConfigureGuard(Config, Policies));
    FProximaLootItemDefinition ApprovedNpcWeapon;
    ApprovedNpcWeapon.DefinitionId = Config.WeaponDefinition;
    ApprovedNpcWeapon.MaxStackQuantity = 1;
    GameMode->LootItemDefinitions.Add(ApprovedNpcWeapon);
    TestFalse(TEXT("Guard cannot provision an unapproved additional NPC item"),
        Guard->ConfigureGuard(Config, Policies));
    FProximaLootItemDefinition ApprovedNpcTool;
    ApprovedNpcTool.DefinitionId = TestGuardEquipment.DefinitionId;
    ApprovedNpcTool.MaxStackQuantity = 1;
    GameMode->LootItemDefinitions.Add(ApprovedNpcTool);
    TestFalse(TEXT("Wrong raid identity fails closed"), Guard->ConfigureGuard(WrongRaid, Policies));
    FProximaGuardActorConfig DuplicateEquipment = Config;
    DuplicateEquipment.AdditionalEquipmentItems[0].InstanceId = Config.WeaponId;
    TestFalse(TEXT("Duplicate NPC equipment instance IDs are rejected"), DuplicateEquipment.IsValid());
    TestTrue(TEXT("Explicit policies configure guard"), Guard->ConfigureGuard(Config, Policies));
    TestTrue(TEXT("Configured guard uses the supplied presentation"), Guard->GetGuardVisualMesh()->IsVisible() &&
        Guard->GetGuardVisualMesh()->GetSkeletalMeshAsset() == Config.CharacterMesh);
    TestFalse(TEXT("A configured guard cannot be reconfigured"), Guard->ConfigureGuard(Config, Policies));

    Controller->InitPlayerState();
    if (!TestNotNull(TEXT("Player state exists"), Controller->GetPlayerState<APlayerState>()))
    {
        return false;
    }
    Controller->GetPlayerState<APlayerState>()->SetPlayerId(1);
    Controller->Possess(Player);
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("GuardTestParticipant");
    TestTrue(TEXT("Player joins raid"), Player->BindRaidParticipantIdentity(ParticipantId));
    Player->SetActorLocation(FVector(100, 0, 0));
    Player->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    UProximaHealthComponent* PlayerHealth = Player->GetHealthComponent();
    FFloatProperty* DamageLimit = FindFProperty<FFloatProperty>(UProximaHealthComponent::StaticClass(), TEXT("MaxAcceptedDamage"));
    if (!TestNotNull(TEXT("Player damage limit exists"), DamageLimit))
    {
        return false;
    }
    DamageLimit->SetPropertyValue_InContainer(PlayerHealth, 10.0f);
    TestTrue(TEXT("Player health initialized"), PlayerHealth->InitializeHealth(10.0f));
    TestTrue(TEXT("Raid activated"), GameMode->ActivateRaid());

    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Only target receives a warning before firing"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Warning precedes damage"), PlayerHealth->GetHealth(), 10.0f);

    AActor* Occluder = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Visibility blocker spawned"), Occluder))
    {
        return false;
    }
    UBoxComponent* OccluderCollision = NewObject<UBoxComponent>(Occluder, TEXT("GuardSightOccluder"));
    if (!TestNotNull(TEXT("Visibility blocker collision created"), OccluderCollision))
    {
        return false;
    }
    Occluder->SetRootComponent(OccluderCollision);
    OccluderCollision->SetBoxExtent(FVector(10.0f, 100.0f, 100.0f));
    OccluderCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    OccluderCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    OccluderCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    OccluderCollision->RegisterComponent();
    Occluder->SetActorLocation(FVector(50.0f, 0.0f, 0.0f));
    TestWorld.World->Tick(LEVELTICK_All, 0.11f);
    TestFalse(TEXT("Occlusion clears awareness on the next sensing sample"),
        Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Occlusion prevents the guard from applying damage"), PlayerHealth->GetHealth(), 10.0f);
    Occluder->Destroy();

    TestWorld.World->Tick(LEVELTICK_All, 0.11f);
    TestTrue(TEXT("Visible target is reacquired after cover is removed"),
        Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Reacquisition restarts warning before damage"), PlayerHealth->GetHealth(), 10.0f);

    bParticipantsEligible = false;
    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Ineligibility clears warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    bParticipantsEligible = true;
    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Reacquisition restores warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestWorld.World->Tick(LEVELTICK_All, 0.3f);
    TestEqual(TEXT("Server hitscan applies configured damage after warning"), PlayerHealth->GetHealth(), 7.0f);

    const FGuid DeathTransactionId = FGuid::NewGuid();
    FProximaDamageContext DamageContext;
    DamageContext.WeaponInstanceId = FGuid::NewGuid();
    DamageContext.WeaponDefinitionId = TEXT("TestPlayerWeapon");
    DamageContext.FinalDamageSource = TEXT("BallisticHitscan");
    TestTrue(TEXT("Lethal server damage accepted"),
        Guard->GetGuardHealthComponent()->ApplyDamageTransaction(DeathTransactionId, Player, 10.0f, DamageContext));
    TestEqual(TEXT("One authoritative NPC death event is reported"), DeathEventCount, 1);
    TestTrue(TEXT("Death event reuses the accepted damage transaction id"),
        CapturedDeathEvent.EventId == DeathTransactionId);
    TestTrue(TEXT("Death event carries the canonical raid id"),
        CapturedDeathEvent.RaidInstanceId == RaidId);
    TestTrue(TEXT("Death event carries the configured victim id"),
        CapturedDeathEvent.VictimEntityId == Config.NpcEntityId);
    TestTrue(TEXT("Death event has complete authoritative identities and damage"),
        CapturedDeathEvent.IsValid() && CapturedDeathEvent.VictimActor == Guard &&
        CapturedDeathEvent.InstigatorActor == Player && CapturedDeathEvent.Damage == 10.0f);
    TestTrue(TEXT("Guard death is classified as a combatant"),
        CapturedDeathEvent.VictimRole == EProximaNpcRole::Combatant);
    TestEqual(TEXT("Death event carries the server-resolved participant"),
        CapturedDeathEvent.InstigatorPlayerId.Value, FString(TEXT("GuardTestParticipant")));
    TestTrue(TEXT("Death event carries the accepted weapon instance id"),
        CapturedDeathEvent.WeaponInstanceId == DamageContext.WeaponInstanceId);
    TestEqual(TEXT("Death event carries the accepted weapon definition"),
        CapturedDeathEvent.WeaponDefinitionId, DamageContext.WeaponDefinitionId);
    TestEqual(TEXT("Death event carries the final damage source"),
        CapturedDeathEvent.FinalDamageSource, DamageContext.FinalDamageSource);
    if (!TestEqual(TEXT("NPC equipment snapshot contains all server-configured victim items"),
        CapturedDeathEvent.EquipmentItems.Num(), 2))
    {
        return false;
    }
    TestTrue(TEXT("NPC equipment identity is the victim weapon, not the killer weapon"),
        CapturedDeathEvent.EquipmentItems[0].InstanceId == Config.WeaponId &&
        CapturedDeathEvent.EquipmentItems[0].InstanceId != DamageContext.WeaponInstanceId);
    TestEqual(TEXT("NPC equipment snapshot uses the configured weapon definition"),
        CapturedDeathEvent.EquipmentItems[0].DefinitionId, Config.WeaponDefinition);
    TestEqual(TEXT("NPC equipment snapshot preserves its authoritative provenance"),
        CapturedDeathEvent.EquipmentItems[0].ProvenanceSource, FName(TEXT("NpcEquipment")));
    TestTrue(TEXT("NPC equipment snapshot includes the second approved item"),
        CapturedDeathEvent.EquipmentItems.ContainsByPredicate([&TestGuardEquipment](const FProximaInventoryItem& Item)
        {
            return Item.InstanceId == TestGuardEquipment.InstanceId &&
                Item.DefinitionId == TestGuardEquipment.DefinitionId;
        }));
    TestFalse(TEXT("NPC corpse loot cannot be created without verified custody receipt"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    TestNull(TEXT("NPC corpse source is absent before custody commit"), Guard->GetCommittedLootSource());
    FProximaNpcDeathReceipt WrongRoleReceipt;
    WrongRoleReceipt.EventId = DeathTransactionId;
    WrongRoleReceipt.ConsequenceId = TEXT("not-a-corpse-receipt");
    TestFalse(TEXT("Combatant event rejects a civilian consequence receipt"),
        WrongRoleReceipt.IsValidFor(CapturedDeathEvent));
    FProximaNpcDeathReceipt MismatchedItemReceipt;
    MismatchedItemReceipt.EventId = DeathTransactionId;
    MismatchedItemReceipt.CorpseContainerId = CorpseContainerId;
    MismatchedItemReceipt.LootCustodyId = LootCustodyId;
    MismatchedItemReceipt.SnapshotRevision = 1;
    MismatchedItemReceipt.bClaimAvailable = true;
    MismatchedItemReceipt.Items = CapturedDeathEvent.EquipmentItems;
    if (!TestEqual(TEXT("Test receipt begins with both equipment items"), MismatchedItemReceipt.Items.Num(), 2))
    {
        return false;
    }
    MismatchedItemReceipt.Items[0].InstanceId = FGuid::NewGuid();
    TestFalse(TEXT("Combatant receipt rejects item identity not in the committed equipment snapshot"),
        MismatchedItemReceipt.IsValidFor(CapturedDeathEvent));
    TestTrue(TEXT("Duplicate lethal transaction is idempotent"),
        Guard->GetGuardHealthComponent()->ApplyDamageTransaction(DeathTransactionId, Player, 10.0f, DamageContext));
    TestEqual(TEXT("Duplicate lethal transaction does not dispatch another death event"), DeathEventCount, 1);
    FProximaDamageContext MismatchedContext = DamageContext;
    MismatchedContext.FinalDamageSource = TEXT("ForgedDamageSource");
    TestFalse(TEXT("Replayed transaction with changed damage provenance is rejected"),
        Guard->GetGuardHealthComponent()->ApplyDamageTransaction(DeathTransactionId, Player, 10.0f, MismatchedContext));
    bAcceptDeathEvent = true;
    TestTrue(TEXT("A pending NPC death event can be retried after the provider becomes available"),
        Guard->RetryPendingDeathEventOnServer());
    TestTrue(TEXT("Retry reuses the event without changing the lethal transaction identity"),
        CapturedDeathEvent.EventId == DeathTransactionId);
    TestTrue(TEXT("Guard retry accepts a matching committed custody receipt"),
        CapturedDeathReceipt.IsValidFor(CapturedDeathEvent) && CapturedDeathReceipt.bReplayed);
    TestTrue(TEXT("Combatant receipt carries the event's exact multi-item equipment snapshot"),
        CapturedDeathReceipt.Items.Num() == 2 &&
        CapturedDeathReceipt.Items.ContainsByPredicate([&TestGuardEquipment](const FProximaInventoryItem& Item)
        {
            return Item.InstanceId == TestGuardEquipment.InstanceId &&
                Item.DefinitionId == TestGuardEquipment.DefinitionId;
        }));
    TestFalse(TEXT("Handler receipt alone does not expose corpse equipment"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    FProximaNpcDeathReceipt MissingRevisionReceipt = CapturedDeathReceipt;
    MissingRevisionReceipt.SnapshotRevision = 0;
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, MissingRevisionReceipt);
    TestFalse(TEXT("Custody source is not created without a committed snapshot revision"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    TestEqual(TEXT("Rejected receipt leaves NPC equipment untouched"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, MismatchedItemReceipt);
    TestFalse(TEXT("Custody source is not created for a mismatched item replay"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    TestEqual(TEXT("Mismatched replay cannot consume NPC equipment"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    FProximaNpcDeathReceipt NoncanonicalIdsReceipt = CapturedDeathReceipt;
    NoncanonicalIdsReceipt.LootCustodyId = TEXT("local_custody_not-a-guid");
    TestFalse(TEXT("Combatant receipt rejects noncanonical custody identifiers"),
        NoncanonicalIdsReceipt.IsValidFor(CapturedDeathEvent));
    FProximaNpcDeathReceipt ZeroIdReceipt = CapturedDeathReceipt;
    ZeroIdReceipt.CorpseContainerId = FGuid().ToString(EGuidFormats::DigitsLower);
    TestFalse(TEXT("Combatant receipt rejects a zero corpse container ID"),
        ZeroIdReceipt.IsValidFor(CapturedDeathEvent));
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, NoncanonicalIdsReceipt);
    TestFalse(TEXT("Noncanonical service custody identifiers do not create or poison a source"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    TestEqual(TEXT("Noncanonical receipt leaves NPC equipment untouched"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    FProximaNpcDeathEvent ForgedEquipmentEvent = CapturedDeathEvent;
    ForgedEquipmentEvent.EquipmentItems = MismatchedItemReceipt.Items;
    GameMode->OnNpcDeathCommitted().Broadcast(ForgedEquipmentEvent, MismatchedItemReceipt);
    TestNull(TEXT("Receipt matching a forged event cannot poison pending custody"), Guard->GetCommittedLootSource());
    TestEqual(TEXT("Forged event cannot consume original equipment"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, CapturedDeathReceipt);
    TestFalse(TEXT("Committed custody does not create inaccessible loot without a floor"),
        Guard->SpawnConfiguredLootSourcesOnServer());
    TestNull(TEXT("Unavailable placement publishes no corpse source"), Guard->GetCommittedLootSource());
    TestEqual(TEXT("Unavailable placement retains the exact NPC equipment for retry"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, CapturedDeathReceipt);
    TestNull(TEXT("Committed receipt replay does not publish inaccessible loot"), Guard->GetCommittedLootSource());
    FProximaNpcDeathReceipt ConflictingCustodyReceipt = CapturedDeathReceipt;
    ConflictingCustodyReceipt.LootCustodyId = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
    GameMode->OnNpcDeathCommitted().Broadcast(CapturedDeathEvent, ConflictingCustodyReceipt);
    TestNull(TEXT("Conflicting custody replay cannot publish a corpse source"), Guard->GetCommittedLootSource());
    TestEqual(TEXT("Conflicting replay cannot consume NPC equipment"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 2);
    AActor* FloorActor = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Corpse placement floor exists"), FloorActor)) return false;
    UBoxComponent* Floor = NewObject<UBoxComponent>(FloorActor);
    FloorActor->SetRootComponent(Floor);
    FloorActor->AddInstanceComponent(Floor);
    Floor->SetBoxExtent(FVector(500, 500, 10));
    Floor->SetCollisionObjectType(ECC_WorldStatic);
    Floor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Floor->SetCollisionResponseToAllChannels(ECR_Block);
    Floor->RegisterComponent();
    FloorActor->SetActorLocation(FVector(0, 0, -110));
    Player->SetActorLocation(FVector(100, 0, 0), false);
    TestTrue(TEXT("Retry has an active participant"), GameMode->IsActiveParticipant(Player));
    UProximaInteractionComponent* Interaction = Player->FindComponentByClass<UProximaInteractionComponent>();
    if (!TestNotNull(TEXT("Participant interaction exists"), Interaction)) return false;
    TestTrue(TEXT("Participant has an authoritative interaction range"),
        Interaction->ConfigureLootInteractionOnServer(250.0f, 4.0f, 1.0f));
    TestWorld.World->Tick(LEVELTICK_All, 1.1f);
    TestTrue(TEXT("Committed custody spawns corpse loot source once floor placement is available"),
        Guard->SpawnConfiguredLootSourcesOnServer() && Guard->GetCommittedLootSource() != nullptr);
    TestEqual(TEXT("Committed corpse loot retires NPC equipment cleanly"),
        Guard->GetNpcEquipmentContainer()->GetItems().Num(), 0);
    TestEqual(TEXT("Successful pending event retry is accepted once"), DeathEventCount, 2);
    TestFalse(TEXT("Guard death clears target warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestFalse(TEXT("Guard death disables configured actor"), Guard->IsGuardConfigured());
    return true;
}

#endif
