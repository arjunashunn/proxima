#if WITH_DEV_AUTOMATION_TESTS

#include "Weapons/ProximaWeaponComponent.h"
#include "Weapons/ProximaWeaponAmmoAuthority.h"
#include "Weapons/ProximaWeaponTestObserver.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaWeaponMagazineProjectionTest,
    "Proxima.Weapons.MagazineProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWeaponMagazineProjectionTest::RunTest(const FString& Parameters)
{
    using namespace ProximaWeaponAmmoAuthority;
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaMagazineProjectionWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World exists"), World)) return false;
    const FGuid Raid = FGuid::NewGuid();
    const FGuid WeaponId = FGuid::NewGuid();
    const FGuid Operation = FGuid::NewGuid();
    auto MakeWeapon = [World, Raid, WeaponId]() -> UProximaWeaponComponent*
    {
        AActor* Owner = World->SpawnActor<AActor>();
        if (!Owner) return nullptr;
        UProximaWeaponComponent* Weapon = NewObject<UProximaWeaponComponent>(Owner);
        Owner->AddInstanceComponent(Weapon);
        Weapon->RegisterComponent();
        Weapon->State = EProximaWeaponState::Ready;
        Weapon->RaidInstanceId = Raid;
        Weapon->WeaponInstanceId = WeaponId;
        Weapon->DefinitionId = TEXT("weapon");
        Weapon->AmmoDefinitionId = TEXT("ammo");
        Weapon->Capacity = 10;
        Weapon->LoadedAmmo = 3;
        return Weapon;
    };
    UProximaWeaponComponent* Weapon = MakeWeapon();
    if (!TestNotNull(TEXT("Weapon exists"), Weapon))
    {
        World->DestroyWorld(false);
        return false;
    }

    FSnapshot Before;
    Before.RaidId = TEXT("raid");
    Before.RaidInstanceId = Raid.ToString(EGuidFormats::DigitsLower);
    Before.ParticipantId = TEXT("participant");
    Before.AccountId = TEXT("account");
    Before.CharacterId = TEXT("character");
    Before.LeaseEpoch = 5;
    Before.CustodyRevision = 10;
    for (int32 Index = 0; Index < 64; ++Index) Before.Digest.AppendChar(TEXT('a'));
    FAmmoItem Item;
    Item.InstanceId = WeaponId.ToString(EGuidFormats::DigitsLower);
    Item.DefinitionId = TEXT("weapon");
    Item.Quantity = 1;
    Before.Items.Add(Item);
    FMagazine Magazine;
    Magazine.WeaponInstanceId = Item.InstanceId;
    Magazine.AmmoDefinitionId = TEXT("ammo");
    Magazine.Capacity = 10;
    Magazine.LoadedRounds = 3;
    Magazine.Revision = 2;
    Before.Magazines.Add(Magazine);
    FSnapshot After = Before;
    After.CustodyRevision = 11;
    After.Digest[0] = TEXT('b');
    After.Magazines[0].LoadedRounds = 5;
    After.Magazines[0].Revision = 3;
    After.PendingProjectionOperationIds.Add(Operation.ToString(EGuidFormats::DigitsLower));

    FName Reason;
    TestFalse(TEXT("Projection without baseline is rejected"),
        Weapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
    TestTrue(TEXT("Matching current baseline binds"), Weapon->BindMagazineProjectionBaselineOnServer(Before, Reason));
    TestFalse(TEXT("Baseline cannot be rebound"), Weapon->BindMagazineProjectionBaselineOnServer(Before, Reason));
    TStrongObjectPtr<UProximaWeaponTestObserver> Observer(NewObject<UProximaWeaponTestObserver>());
    Weapon->OnActionResolved.AddDynamic(Observer.Get(), &UProximaWeaponTestObserver::HandleActionResolved);
    const FGuid BlockedFire = FGuid::NewGuid();
    Weapon->RequestFire(BlockedFire, FVector(1, 0, 0));
    TestTrue(TEXT("Baseline fences new fire without recording a terminal rejection"),
        Observer->LastRequest == BlockedFire && Observer->LastResult == FName(TEXT("MagazineProjectionPending")) &&
        !Weapon->ShotRequests.Contains(BlockedFire));
    const FGuid BlockedReload = FGuid::NewGuid();
    Weapon->RequestReload(BlockedReload);
    TestTrue(TEXT("Baseline fences new reload without recording a terminal rejection"),
        Observer->LastRequest == BlockedReload && Observer->LastResult == FName(TEXT("MagazineProjectionPending")) &&
        !Weapon->ReloadResults.Contains(BlockedReload));
    ++Weapon->ServerSequence;
    TestFalse(TEXT("Changed sequence after baseline invalidates preparation"),
        Weapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
    --Weapon->ServerSequence;
    FSnapshot Bad = After;
    Bad.LeaseEpoch++;
    TestFalse(TEXT("Changed lease is rejected"), Weapon->PrepareMagazineProjectionOnServer(Operation, Before, Bad, Reason));
    Bad = After;
    Bad.Magazines[0].Revision++;
    TestFalse(TEXT("Skipped magazine revision is rejected"), Weapon->PrepareMagazineProjectionOnServer(Operation, Before, Bad, Reason));
    Bad = After;
    Bad.PendingProjectionOperationIds[0] = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
    TestFalse(TEXT("Foreign operation is rejected"), Weapon->PrepareMagazineProjectionOnServer(Operation, Before, Bad, Reason));
    TestTrue(TEXT("Matching local projection prepares"), Weapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
    TestFalse(TEXT("Duplicate prepare is refused"), Weapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
    TestFalse(TEXT("Wrong operation cannot commit"), Weapon->CommitMagazineProjectionOnServer(FGuid::NewGuid(), Reason));
    TestFalse(TEXT("Publication before commit is refused"), Weapon->PublishMagazineProjectionOnServer(Operation, Reason));
    TestTrue(TEXT("Commit records hidden postimage"), Weapon->CommitMagazineProjectionOnServer(Operation, Reason));
    TestTrue(TEXT("Exact commit replay succeeds"), Weapon->CommitMagazineProjectionOnServer(Operation, Reason));
    TestEqual(TEXT("Committed postimage is not visible or replicated yet"), Weapon->GetLoadedAmmo(), 3);
    int32 Rounds = -1;
    int64 Revision = -1;
    TestFalse(TEXT("Staged postimage is not a published postimage"),
        Weapon->InspectPublishedMagazineProjectionOnServer(Operation, Rounds, Revision));
    TestTrue(TEXT("Trusted inspection sees staged postimage"),
        Weapon->InspectStagedMagazineProjectionOnServer(Operation, Rounds, Revision));
    TestTrue(TEXT("Staged postimage includes exact rounds and revision"), Rounds == 5 && Revision == 3);
    Weapon->LoadedAmmo = 4;
    TestFalse(TEXT("Changed visible preimage invalidates inspection"),
        Weapon->InspectStagedMagazineProjectionOnServer(Operation, Rounds, Revision));
    TestFalse(TEXT("Changed visible preimage blocks publish"), Weapon->PublishMagazineProjectionOnServer(Operation, Reason));
    Weapon->LoadedAmmo = 3;
    TestTrue(TEXT("Rollback drops hidden postimage"), Weapon->RollbackMagazineProjectionOnServer(Operation, Reason));
    TestTrue(TEXT("Rollback replay is idempotent"), Weapon->RollbackMagazineProjectionOnServer(Operation, Reason));
    TestFalse(TEXT("Rolled back projection has no staged postimage"),
        Weapon->InspectStagedMagazineProjectionOnServer(Operation, Rounds, Revision));
    TestFalse(TEXT("Rolled back projection has no published postimage"),
        Weapon->InspectPublishedMagazineProjectionOnServer(Operation, Rounds, Revision));
    TestFalse(TEXT("Rolled back projection cannot commit"), Weapon->CommitMagazineProjectionOnServer(Operation, Reason));
    TestFalse(TEXT("Rolled back projection cannot publish"), Weapon->PublishMagazineProjectionOnServer(Operation, Reason));
    TestEqual(TEXT("Rollback preserves published rounds"), Weapon->GetLoadedAmmo(), 3);
    TestFalse(TEXT("A rolled-back submitted operation retains its fence"),
        Weapon->PrepareMagazineProjectionOnServer(FGuid::NewGuid(), Before, After, Reason));

    UProximaWeaponComponent* PublishedWeapon = MakeWeapon();
    if (TestNotNull(TEXT("Second weapon exists"), PublishedWeapon))
    {
        TestTrue(TEXT("Second baseline binds"), PublishedWeapon->BindMagazineProjectionBaselineOnServer(Before, Reason));
        TestTrue(TEXT("Second projection prepares"), PublishedWeapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
        TestTrue(TEXT("Second projection commits"), PublishedWeapon->CommitMagazineProjectionOnServer(Operation, Reason));
        TestTrue(TEXT("Coordinator can explicitly publish"), PublishedWeapon->PublishMagazineProjectionOnServer(Operation, Reason));
        TestEqual(TEXT("Published rounds become visible"), PublishedWeapon->GetLoadedAmmo(), 5);
        TestFalse(TEXT("Published projection is no longer staged"),
            PublishedWeapon->InspectStagedMagazineProjectionOnServer(Operation, Rounds, Revision));
        TestTrue(TEXT("Published inspection reads actual rounds and revision"),
            PublishedWeapon->InspectPublishedMagazineProjectionOnServer(Operation, Rounds, Revision) &&
            Rounds == 5 && Revision == 3);
        TestTrue(TEXT("Exact publish replay succeeds"), PublishedWeapon->PublishMagazineProjectionOnServer(Operation, Reason));
        TestFalse(TEXT("Published projection cannot be rolled back"), PublishedWeapon->RollbackMagazineProjectionOnServer(Operation, Reason));
        TestFalse(TEXT("Publication does not release the fence"),
            PublishedWeapon->PrepareMagazineProjectionOnServer(FGuid::NewGuid(), Before, After, Reason));
        TestFalse(TEXT("Local projection does not grant durable authority"), PublishedWeapon->HasDurableAmmoAuthority());
        PublishedWeapon->DisableWeapon(TEXT("Test"));
        TestFalse(TEXT("Disabled published weapon does not claim a current postimage"),
            PublishedWeapon->InspectPublishedMagazineProjectionOnServer(Operation, Rounds, Revision));
        TestFalse(TEXT("Disabled published weapon cannot replay publication"),
            PublishedWeapon->PublishMagazineProjectionOnServer(Operation, Reason));
    }

    UProximaWeaponComponent* DisabledWeapon = MakeWeapon();
    if (TestNotNull(TEXT("Third weapon exists"), DisabledWeapon))
    {
        TestTrue(TEXT("Third baseline binds"), DisabledWeapon->BindMagazineProjectionBaselineOnServer(Before, Reason));
        TestTrue(TEXT("Third projection prepares"), DisabledWeapon->PrepareMagazineProjectionOnServer(Operation, Before, After, Reason));
        DisabledWeapon->DisableWeapon(TEXT("Test"));
        TestFalse(TEXT("Disabled weapon cannot commit"), DisabledWeapon->CommitMagazineProjectionOnServer(Operation, Reason));
        TestTrue(TEXT("Disabled weapon retains rollback"), DisabledWeapon->RollbackMagazineProjectionOnServer(Operation, Reason));
        TestEqual(TEXT("Disable and rollback do not expose staged rounds"), DisabledWeapon->GetLoadedAmmo(), 3);
    }

    UProximaWeaponComponent* FireWeapon = MakeWeapon();
    if (TestNotNull(TEXT("Fire projection weapon exists"), FireWeapon))
    {
        FSnapshot FireAfter = After;
        FireAfter.Magazines[0].LoadedRounds = 2;
        TestTrue(TEXT("Fire baseline binds"), FireWeapon->BindMagazineProjectionBaselineOnServer(Before, Reason));
        TestFalse(TEXT("Fire without matching pending effect is rejected"),
            FireWeapon->PrepareMagazineProjectionOnServer(Operation, Before, FireAfter, Reason));
        FireAfter.PendingEffectOperationIds.Add(Operation.ToString(EGuidFormats::DigitsLower));
        TestTrue(TEXT("One-round fire with pending effect prepares"),
            FireWeapon->PrepareMagazineProjectionOnServer(Operation, Before, FireAfter, Reason));
        TestTrue(TEXT("Fire magazine commits privately"), FireWeapon->CommitMagazineProjectionOnServer(Operation, Reason));
        TestEqual(TEXT("Fire postimage is not published by commit"), FireWeapon->GetLoadedAmmo(), 3);
        TestTrue(TEXT("Fire local projection rolls back"), FireWeapon->RollbackMagazineProjectionOnServer(Operation, Reason));
    }

    UProximaWeaponComponent* JointWeapon = MakeWeapon();
    if (TestNotNull(TEXT("Joint test weapon exists"), JointWeapon))
    {
        AActor* Owner = JointWeapon->GetOwner();
        UProximaInventoryComponent* Inventory = NewObject<UProximaInventoryComponent>(Owner);
        Owner->AddInstanceComponent(Inventory);
        Inventory->RegisterComponent();
        UProximaInventoryContainerComponent* Container = NewObject<UProximaInventoryContainerComponent>(Owner);
        Owner->AddInstanceComponent(Container);
        Container->RegisterComponent();
        FProximaParticipantId Participant;
        Participant.Value = Before.ParticipantId;
        TestTrue(TEXT("Joint inventory initializes"), Inventory->InitializeInventory(Raid));
        TestTrue(TEXT("Joint participant binds"), Inventory->SetAuthenticatedParticipantIdOnServer(Participant));
        TestTrue(TEXT("Joint container initializes"), Container->InitializeContainer(FGuid::NewGuid(), Raid, Owner));
        TestTrue(TEXT("Joint container registers"), Inventory->RegisterContainer(Container));
        TestTrue(TEXT("Joint destination assigned"), Inventory->AssignPrimaryDestination(Container));
        FProximaInventoryItem Gun;
        Gun.InstanceId = WeaponId;
        Gun.DefinitionId = TEXT("weapon");
        Gun.Quantity = 1;
        Gun.RaidInstanceId = Raid;
        Gun.ProvenanceSource = TEXT("test");
        FProximaInventoryItem Ammo;
        Ammo.InstanceId = FGuid::NewGuid();
        Ammo.DefinitionId = TEXT("ammo");
        Ammo.Quantity = 2;
        Ammo.RaidInstanceId = Raid;
        Ammo.ProvenanceSource = TEXT("test");
        TestTrue(TEXT("Joint weapon in container"), Container->AddItem(Gun));
        TestTrue(TEXT("Joint reserve in container"), Container->AddItem(Ammo));
        FSnapshot JointBefore = Before;
        FAmmoItem Reserve;
        Reserve.InstanceId = Ammo.InstanceId.ToString(EGuidFormats::DigitsLower);
        Reserve.DefinitionId = TEXT("ammo");
        Reserve.Quantity = 2;
        JointBefore.Items.Add(Reserve);
        FSnapshot JointAfter = After;
        TArray<FProximaInventoryItem> Preimage;
        const TArray<uint8> Request = { 1, 2, 3 };
        TestTrue(TEXT("Joint weapon baseline binds"),
            JointWeapon->BindMagazineProjectionBaselineOnServer(JointBefore, Reason));
        TestTrue(TEXT("Joint inventory fence acquired"),
            Inventory->BeginInventoryMutationFenceOnServer(Operation, Preimage, Reason));
        TestTrue(TEXT("Joint request bytes bound"),
            Inventory->BindInventoryMutationFenceRequestOnServer(Operation, Request));
        TestTrue(TEXT("Joint inventory fence marked submitted"),
            Inventory->MarkInventoryMutationFenceSubmittedOnServer(Operation));
        TestTrue(TEXT("Joint magazine prepared"),
            JointWeapon->PrepareMagazineProjectionOnServer(Operation, JointBefore, JointAfter, Reason));
        TestTrue(TEXT("Joint inventory prepared"),
            Inventory->PrepareAmmoProjectionOnServer(Operation, JointBefore, JointAfter, WeaponId, Reason));
        FProximaInventoryJointAmmoView JointView;
        JointView.OperationId = Operation;
        JointView.RaidInstanceId = Raid;
        JointView.ParticipantId = TEXT("stale");
        JointView.WeaponInstanceId = WeaponId;
        JointView.LoadedRounds = 9;
        JointView.MagazineRevision = 9;
        JointView.LeaseEpoch = 9;
        JointView.CustodyRevision = 9;
        JointView.SnapshotDigest = TEXT("stale");
        JointView.Items.Add(Gun);
        TestFalse(TEXT("Prepared components have no coherent published view"),
            Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, JointWeapon, JointView, Reason));
        TestTrue(TEXT("Failed prepared read clears output"),
            !JointView.OperationId.IsValid() && !JointView.RaidInstanceId.IsValid() &&
            JointView.ParticipantId.IsEmpty() && !JointView.WeaponInstanceId.IsValid() &&
            JointView.LoadedRounds == 0 && JointView.MagazineRevision == 0 &&
            JointView.LeaseEpoch == 0 && JointView.CustodyRevision == 0 &&
            JointView.SnapshotDigest.IsEmpty() && JointView.Items.IsEmpty());
        int32 Notifications = 0;
        Container->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent*, uint64)
        {
            ++Notifications;
            TestEqual(TEXT("Batched inventory notification sees published magazine"), JointWeapon->GetLoadedAmmo(), 5);
        });
        {
            FProximaInventoryNotificationBatch Batch(Inventory);
            const bool bMagazineCommitted = JointWeapon->CommitMagazineProjectionOnServer(Operation, Reason);
            TestTrue(TEXT("Joint magazine commits hidden"), bMagazineCommitted);
            const bool bInventoryCommitted = Inventory->CommitAmmoProjectionOnServer(Operation, Reason);
            TestTrue(TEXT("Joint inventory commits"), bInventoryCommitted);
            TestEqual(TEXT("Joint notification is deferred"), Notifications, 0);
            TestEqual(TEXT("Joint magazine remains hidden before publish"), JointWeapon->GetLoadedAmmo(), 3);
            JointView.OperationId = Operation;
            JointView.Items.Add(Gun);
            TestFalse(TEXT("Applied inventory and staged magazine have no coherent published view"),
                Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, JointWeapon, JointView, Reason));
            TestTrue(TEXT("Failed staged read clears output"),
                !JointView.OperationId.IsValid() && JointView.Items.IsEmpty());
            TArray<FProximaInventoryItem> AppliedItems;
            const bool bCopiedPostimage = Inventory->CopyAppliedAmmoProjectionItemsOnServer(Operation, AppliedItems, Reason);
            TestTrue(TEXT("Committed inventory postimage is inspectable under its fence"), bCopiedPostimage);
            const bool bMatchingItems = AppliedItems.Num() == 1 &&
                AppliedItems[0].InstanceId == WeaponId && AppliedItems[0].DefinitionId == Gun.DefinitionId &&
                AppliedItems[0].Quantity == 1;
            TestTrue(TEXT("Local item postimage matches fixture"), bMatchingItems);
            int32 JointRounds = -1;
            int64 JointRevision = -1;
            const bool bInspectedMagazine = JointWeapon->InspectStagedMagazineProjectionOnServer(
                Operation, JointRounds, JointRevision);
            TestTrue(TEXT("Staged magazine postimage is inspectable under its fence"),
                bInspectedMagazine && JointRounds == 5 && JointRevision == 3);
            if (bInventoryCommitted && bMagazineCommitted && bCopiedPostimage && bMatchingItems &&
                bInspectedMagazine && JointRounds == 5 && JointRevision == 3)
            {
                TestTrue(TEXT("Coordinator publishes magazine before callbacks"),
                    JointWeapon->PublishMagazineProjectionOnServer(Operation, Reason));
                TestTrue(TEXT("Actual published magazine matches fixture"),
                    JointWeapon->InspectPublishedMagazineProjectionOnServer(Operation, JointRounds, JointRevision) &&
                    JointRounds == 5 && JointRevision == 3);
                TestTrue(TEXT("Published local pair can be read coherently"),
                    Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, JointWeapon, JointView, Reason));
                TestTrue(TEXT("Coherent view contains the actual local postimages"),
                    JointView.OperationId == Operation && JointView.RaidInstanceId == Raid &&
                    JointView.ParticipantId == Participant.Value && JointView.WeaponInstanceId == WeaponId &&
                    JointView.LoadedRounds == 5 && JointView.MagazineRevision == 3 &&
                    JointView.LeaseEpoch == JointAfter.LeaseEpoch &&
                    JointView.CustodyRevision == JointAfter.CustodyRevision &&
                    JointView.SnapshotDigest == JointAfter.Digest && JointView.Items.Num() == 1 &&
                    JointView.Items[0].InstanceId == WeaponId && JointView.Items[0].Quantity == 1);
                TestFalse(TEXT("Wrong operation cannot read the coherent view"),
                    Inventory->ReadCoherentAmmoProjectionOnServer(FGuid::NewGuid(), JointAfter, JointWeapon, JointView, Reason));
                TestTrue(TEXT("Wrong operation clears output"), !JointView.OperationId.IsValid() && JointView.Items.IsEmpty());
                TestTrue(TEXT("Correct operation can reread local postimages"),
                    Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, JointWeapon, JointView, Reason));
                FSnapshot StaleSnapshot = JointAfter;
                ++StaleSnapshot.CustodyRevision;
                TestFalse(TEXT("Different snapshot cannot read the coherent view"),
                    Inventory->ReadCoherentAmmoProjectionOnServer(Operation, StaleSnapshot, JointWeapon, JointView, Reason));
                TestTrue(TEXT("Mismatched snapshot clears output"), !JointView.OperationId.IsValid() && JointView.Items.IsEmpty());
                TestFalse(TEXT("Weapon from a different owner cannot read the coherent view"),
                    Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, Weapon, JointView, Reason));
            }
        }
        TestEqual(TEXT("Joint inventory callback delivered once"), Notifications, 1);
        TestTrue(TEXT("Joint inventory fence remains held"), Inventory->HasInventoryMutationFenceOnServer());
        TestFalse(TEXT("Joint projection does not enable durable authority"), JointWeapon->HasDurableAmmoAuthority());
        Container->OnContentChanged().Clear();
        JointView.OperationId = Operation;
        JointView.Items.Add(Gun);
        JointWeapon->DisableWeapon(TEXT("Test"));
        TestFalse(TEXT("Disabled weapon invalidates the coherent view"),
            Inventory->ReadCoherentAmmoProjectionOnServer(Operation, JointAfter, JointWeapon, JointView, Reason));
        TestTrue(TEXT("Disabled weapon clears output"), !JointView.OperationId.IsValid() && JointView.Items.IsEmpty());
    }
    World->DestroyWorld(false);
    return true;
}

#endif
