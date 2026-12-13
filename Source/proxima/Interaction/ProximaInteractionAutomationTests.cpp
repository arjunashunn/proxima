#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInteractionAcquisitionTest,
	"Proxima.Interaction.LocalSuggestion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInteractionAcquisitionTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInteractionSuggestionTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(true)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("World created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Loot = World->SpawnActor<AProximaLootSource>();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Character created"), Character) || !TestNotNull(TEXT("Loot created"), Loot) ||
		!TestNotNull(TEXT("Controller created"), Controller))
	{
		World->DestroyWorld(false);
		return false;
	}
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	Controller->Possess(Character);
	UBoxComponent* LootCollision = NewObject<UBoxComponent>(Loot);
	Loot->AddInstanceComponent(LootCollision);
	LootCollision->SetupAttachment(Loot->GetRootComponent());
	LootCollision->SetBoxExtent(FVector(10.0f));
	LootCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	LootCollision->SetCollisionResponseToAllChannels(ECR_Block);
	LootCollision->RegisterComponent();
	Loot->SetActorLocation(FVector(100.0f, 0.0f, 0.0f));
	const FVector Start = FVector::ZeroVector;
	const FVector Forward = FVector::ForwardVector;
	TestNull(TEXT("Unconfigured range cannot suggest loot"), Interaction->FindSuggestedTarget(Start, Forward));
	Interaction->MaxInteractionRange = 200.0f;
	TestTrue(TEXT("Camera-direction trace suggests the hit loot"), Interaction->FindSuggestedTarget(Start, Forward) == Loot);
	TestNull(TEXT("Looking away clears the suggestion"), Interaction->FindSuggestedTarget(Start, -Forward));
	Interaction->MaxInteractionRange = 50.0f;
	TestNull(TEXT("Loot outside the configured range is not suggested"), Interaction->FindSuggestedTarget(Start, Forward));
	Interaction->MaxInteractionRange = 200.0f;

	AActor* Blocker = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Obstacle created"), Blocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	UBoxComponent* Obstacle = NewObject<UBoxComponent>(Blocker);
	Blocker->AddInstanceComponent(Obstacle);
	Blocker->SetRootComponent(Obstacle);
	Obstacle->SetBoxExtent(FVector(5.0f));
	Obstacle->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Obstacle->SetCollisionResponseToAllChannels(ECR_Block);
	Obstacle->RegisterComponent();
	Blocker->SetActorLocation(FVector(50.0f, 0.0f, 0.0f));
	TestNull(TEXT("A nearer obstacle blocks the suggestion"), Interaction->FindSuggestedTarget(Start, Forward));
	Interaction->SetInteractionTarget(Loot);
	Interaction->SetAutomaticTarget(Blocker);
	TestTrue(TEXT("Explicit selection wins over the automatic target"), Interaction->ResolveTarget(false) == Loot);
	TestTrue(TEXT("Native camera path uses the automatic target"), Interaction->ResolveTarget(true) == Blocker);
	Interaction->SetAutomaticTarget(nullptr);
	TestTrue(TEXT("Changing the camera suggestion preserves explicit selection"), Interaction->ResolveTarget(false) == Loot);
	Interaction->SetAutomaticTarget(Blocker);
	Interaction->SetInteractionTarget(nullptr);
	TestNull(TEXT("Explicitly clearing the target does not select camera loot"), Interaction->ResolveTarget(false));
	Interaction->UseAutomaticInteractionTarget();
	TestTrue(TEXT("Automatic mode restores the camera selection"), Interaction->ResolveTarget(false) == Blocker);
	Interaction->CurrentLootSnapshotTarget = Blocker;
	Interaction->CurrentLootSnapshotId = FGuid::NewGuid();
	FProximaLootViewItem CachedViewItem;
	CachedViewItem.ItemId = FGuid::NewGuid();
	Interaction->CurrentLootSnapshotItems.Add(CachedViewItem);
	Interaction->SetInteractionTarget(Loot);
	Interaction->SetInteractionTarget(Blocker);
	TestFalse(TEXT("Changing the selected target clears the server snapshot token"), Interaction->CurrentLootSnapshotId.IsValid());
	TestTrue(TEXT("Changing the selected target clears cached item views"), Interaction->CurrentLootSnapshotItems.IsEmpty());
	Interaction->SynchronizeAuthoritySession();
	Interaction->SetInteractionTarget(Blocker);
	Interaction->SetAutomaticTarget(Loot);
	TestTrue(TEXT("Native prompt follows camera loot rather than explicit non-loot"),
		Interaction->PromptForTarget(Interaction->ResolveTarget(true)).EqualTo(NSLOCTEXT("ProximaInteraction", "SearchLoot", "Search")));
	TestTrue(TEXT("Explicit non-loot selection has no loot prompt"),
		Interaction->PromptForTarget(Interaction->ResolveTarget(false)).IsEmpty());
	TestTrue(TEXT("Native prompt is hidden without viewport focus"), Interaction->GetInteractionPrompt().IsEmpty());
	TestTrue(TEXT("Explicit prompt is hidden without viewport focus"), Interaction->GetSelectedInteractionPrompt().IsEmpty());
	Interaction->DispatchInteractionForTarget(false);
	TestEqual(TEXT("Explicit interaction dispatches the selected actor"), Interaction->LastInteractionRequestId, 1u);
	TestEqual(TEXT("Explicit interaction does not search the camera loot"), Interaction->LastLootRequestId, 0u);
	Interaction->SetInteractionTarget(Blocker);
	Interaction->SetAutomaticTarget(Loot);
	Interaction->DispatchInteractionForTarget(true);
	TestEqual(TEXT("Native interaction dispatches the camera loot search"), Interaction->LastLootRequestId, 1u);
	Interaction->SetInteractionTarget(Loot);
	Interaction->bPendingSearchAutomatic = false;
	Interaction->PendingLootSearchRequestId = 7;
	Interaction->SetInteractionTarget(Loot);
	TestEqual(TEXT("Unchanged selection keeps its pending search"), Interaction->PendingLootSearchRequestId, 7u);
	Interaction->SetInteractionTarget(Blocker);
	TestEqual(TEXT("Changing selection invalidates the pending search"), Interaction->PendingLootSearchRequestId, 0u);
	Interaction->SetInteractionTarget(Loot);
	Interaction->PendingLootSearchRequestId = 8;
	Interaction->RefreshLocalInteractionTarget();
	TestNull(TEXT("Missing local viewport focus clears a target"), Interaction->InteractionTarget.Get());
	TestEqual(TEXT("Losing focus invalidates pending search results"), Interaction->PendingLootSearchRequestId, 0u);
	Interaction->ServerRequestInteraction_Implementation(Loot, 5);
	TestEqual(TEXT("An unauthorized request still consumes its ID"), Interaction->LastInteractionRequestId, 5u);
	Interaction->ServerRequestInteraction_Implementation(Blocker, 2);
	TestEqual(TEXT("Older request does not replace the high-water mark"), Interaction->LastInteractionRequestId, 5u);
	Interaction->SetInteractionTarget(Loot);
	Controller->UnPossess();
	TestNull(TEXT("Unpossession clears the local target"), Interaction->InteractionTarget.Get());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInteractionOwnershipTest,
	"Proxima.Interaction.OwnershipSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInteractionOwnershipTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInteractionOwnershipTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("World created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Loot = World->SpawnActor<AProximaLootSource>();
	APlayerController* First = World->SpawnActor<APlayerController>();
	APlayerController* Second = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Character created"), Character) || !TestNotNull(TEXT("Loot created"), Loot) ||
		!TestNotNull(TEXT("First controller created"), First) || !TestNotNull(TEXT("Second controller created"), Second))
	{
		World->DestroyWorld(false);
		return false;
	}
	First->PlayerInput = NewObject<UPlayerInput>(First);
	Second->PlayerInput = NewObject<UPlayerInput>(Second);
	First->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Interaction->SynchronizeAuthoritySession();
	const FGuid OldSession = Interaction->InteractionSessionId;
	TestTrue(TEXT("First possession gets a session"), OldSession.IsValid());
	Interaction->ServerRequestInteraction_Implementation(Loot, OldSession, 8);
	Interaction->ServerRequestLootSearch_Implementation(Loot, OldSession, 8);
	TestEqual(TEXT("First interaction ID consumed"), Interaction->LastInteractionRequestId, 8u);
	TestEqual(TEXT("First loot ID consumed"), Interaction->LastLootRequestId, 8u);
	Interaction->SessionSearchedSources.Add(TWeakObjectPtr<AProximaLootSource>(Loot));
	Interaction->SessionLootSnapshotIds.Add(TWeakObjectPtr<AProximaLootSource>(Loot), FGuid::NewGuid());
	First->UnPossess();
	TestFalse(TEXT("Unpossession immediately invalidates the session"), Interaction->InteractionSessionId.IsValid());
	TestTrue(TEXT("Unpossession clears server browse capabilities"), Interaction->SessionLootSnapshotIds.IsEmpty());
	Second->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	const FGuid NewSession = Interaction->InteractionSessionId;
	TestTrue(TEXT("New owner gets a fresh session"), NewSession.IsValid() && NewSession != OldSession);
	TestTrue(TEXT("New owner does not inherit loot search approval"), Interaction->SessionSearchedSources.IsEmpty());
	Interaction->ActiveLootTransactionSession = OldSession;
	TestFalse(TEXT("An old in-flight loot transaction fails its precommit session check"),
		Interaction->IsTargetReachableOnServer(Loot));
	Interaction->ActiveLootTransactionSession.Invalidate();
	Interaction->ServerRequestInteraction_Implementation(Loot, OldSession, 100);
	Interaction->ServerRequestLootSearch_Implementation(Loot, OldSession, 100);
	Interaction->ServerRequestLootTake_Implementation(Loot, FGuid::NewGuid(), FGuid::NewGuid(), FGuid::NewGuid(), OldSession, 101);
	TestEqual(TEXT("Queued old-owner interaction cannot advance the new watermark"), Interaction->LastInteractionRequestId, 0u);
	TestEqual(TEXT("Queued old-owner search cannot advance the new watermark"), Interaction->LastLootRequestId, 0u);
	Interaction->ServerRequestInteraction_Implementation(Loot, NewSession, 1);
	Interaction->ServerRequestLootSearch_Implementation(Loot, NewSession, 1);
	TestEqual(TEXT("New owner can use first interaction ID"), Interaction->LastInteractionRequestId, 1u);
	TestEqual(TEXT("New owner can use first loot ID"), Interaction->LastLootRequestId, 1u);
	Interaction->ServerRequestInteraction_Implementation(Loot, NewSession, 1);
	Interaction->ServerRequestLootSearch_Implementation(Loot, NewSession, 1);
	TestEqual(TEXT("New session still rejects interaction replay"), Interaction->LastInteractionRequestId, 1u);
	TestEqual(TEXT("New session still rejects loot replay"), Interaction->LastLootRequestId, 1u);

	Interaction->PendingLootSearchRequestId = 1;
	Interaction->PendingInteractionRequestId = 1;
	const FGuid OperationId = FGuid::NewGuid();
	Interaction->TrackLootTakeRequest(2, OperationId, Second);
	Interaction->ClientLootSearchResult_Implementation(Loot, OldSession, 1, true, true, FGuid::NewGuid(), TArray<FProximaLootViewItem>());
	Interaction->ClientInteractionResult_Implementation(Loot, OldSession, 1, EProximaInteractionResult::Success);
	Interaction->ClientLootTakeResult_Implementation(OldSession, 2, OperationId, true, NAME_None);
	TestEqual(TEXT("Old search response cannot clear new pending request"), Interaction->PendingLootSearchRequestId, 1u);
	TestEqual(TEXT("Old interaction response cannot clear new pending request"), Interaction->PendingInteractionRequestId, 1u);
	TestTrue(TEXT("Old take response cannot clear new pending request"), Interaction->PendingLootTakes.Contains(2));
	Second->UnPossess();
	Second->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	TestTrue(TEXT("Repossessing with the same controller rotates the session"),
		Interaction->InteractionSessionId.IsValid() && Interaction->InteractionSessionId != NewSession);
	const FGuid RepossessedSession = Interaction->InteractionSessionId;
	Interaction->ServerRequestInteraction_Implementation(Loot, NewSession, 100);
	Interaction->ServerRequestLootSearch_Implementation(Loot, NewSession, 100);
	TestEqual(TEXT("Same-controller old interaction is rejected"), Interaction->LastInteractionRequestId, 0u);
	TestEqual(TEXT("Same-controller old loot request is rejected"), Interaction->LastLootRequestId, 0u);
	Interaction->ServerRequestInteraction_Implementation(Loot, RepossessedSession, 1);
	Interaction->ServerRequestLootSearch_Implementation(Loot, RepossessedSession, 1);
	TestEqual(TEXT("Repossessed controller starts a new interaction sequence"), Interaction->LastInteractionRequestId, 1u);
	TestEqual(TEXT("Repossessed controller starts a new loot sequence"), Interaction->LastLootRequestId, 1u);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInteractionTakeResultsTest,
	"Proxima.Interaction.OverlappingTakeResults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInteractionTakeResultsTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInteractionTakeResultsTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("World created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Loot = World->SpawnActor<AProximaLootSource>();
	APlayerController* First = World->SpawnActor<APlayerController>();
	APlayerController* Second = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Character created"), Character) || !TestNotNull(TEXT("Loot created"), Loot) ||
		!TestNotNull(TEXT("First controller created"), First) || !TestNotNull(TEXT("Second controller created"), Second))
	{
		World->DestroyWorld(false);
		return false;
	}
	First->PlayerInput = NewObject<UPlayerInput>(First);
	Second->PlayerInput = NewObject<UPlayerInput>(Second);
	First->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Interaction->SynchronizeAuthoritySession();
	const FGuid OldSession = Interaction->InteractionSessionId;
	const FGuid FirstOperation = FGuid::NewGuid();
	const FGuid SecondOperation = FGuid::NewGuid();
	Interaction->SetInteractionTarget(Loot);
	Interaction->TrackLootTakeRequest(1, FirstOperation, First);
	Interaction->TrackLootTakeRequest(2, SecondOperation, First);
	TestEqual(TEXT("Two overlapping requests remain tracked"), Interaction->PendingLootTakes.Num(), 2);
	Interaction->SetInteractionTarget(nullptr);
	Interaction->RefreshLocalInteractionTarget();
	TestEqual(TEXT("Selection and focus loss preserve in-flight take results"), Interaction->PendingLootTakes.Num(), 2);
	Interaction->ClientLootTakeResult_Implementation(OldSession, 2, SecondOperation, true, NAME_None);
	TestTrue(TEXT("Second committed result is processed despite focus loss"), !Interaction->PendingLootTakes.Contains(2));
	TestTrue(TEXT("Earlier take remains pending"), Interaction->PendingLootTakes.Contains(1));
	Interaction->ClientLootTakeResult_Implementation(OldSession, 2, SecondOperation, true, NAME_None);
	TestTrue(TEXT("Duplicate response leaves other pending operations intact"), Interaction->PendingLootTakes.Contains(1));
	Interaction->ClientLootTakeResult_Implementation(OldSession, 1, SecondOperation, true, NAME_None);
	TestTrue(TEXT("Mismatched operation cannot consume a pending response"), Interaction->PendingLootTakes.Contains(1));
	Interaction->ClientLootTakeResult_Implementation(OldSession, 1, FirstOperation, true, NAME_None);
	TestTrue(TEXT("First committed result is processed after the later result"), Interaction->PendingLootTakes.IsEmpty());
	Interaction->TrackLootTakeRequest(3, FirstOperation, First);
	First->UnPossess();
	TestTrue(TEXT("Ownership loss discards the old owner's pending take"), Interaction->PendingLootTakes.IsEmpty());
	Second->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	const FGuid NewSession = Interaction->InteractionSessionId;
	Interaction->TrackLootTakeRequest(3, SecondOperation, Second);
	Interaction->ClientLootTakeResult_Implementation(OldSession, 3, SecondOperation, true, NAME_None);
	TestTrue(TEXT("Old-session result cannot consume the new owner's request"), Interaction->PendingLootTakes.Contains(3));
	Interaction->ClientLootTakeResult_Implementation(NewSession, 3, SecondOperation, true, NAME_None);
	TestTrue(TEXT("New owner's own result remains deliverable"), Interaction->PendingLootTakes.IsEmpty());
	Interaction->TrackLootTakeRequest(4, FirstOperation, First);
	Interaction->ClientLootTakeResult_Implementation(NewSession, 4, FirstOperation, true, NAME_None);
	TestTrue(TEXT("Result for a different local controller is not delivered"), Interaction->PendingLootTakes.IsEmpty());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInteractionReplayTest,
	"Proxima.Interaction.RequestReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInteractionReplayTest::RunTest(const FString& Parameters)
{
	UProximaInteractionComponent* Interaction = NewObject<UProximaInteractionComponent>();
	TestFalse(TEXT("Zero request ID rejected"), Interaction->AcceptInteractionRequestId(0));
	TestTrue(TEXT("First request accepted"), Interaction->AcceptInteractionRequestId(1));
	TestTrue(TEXT("Newer request accepted"), Interaction->AcceptInteractionRequestId(3));
	TestFalse(TEXT("Immediate duplicate rejected"), Interaction->AcceptInteractionRequestId(3));
	TestFalse(TEXT("Older request rejected after a newer one"), Interaction->AcceptInteractionRequestId(1));
	TestFalse(TEXT("Skipped older ID cannot be replayed"), Interaction->AcceptInteractionRequestId(2));
	TestTrue(TEXT("Last representable ID accepted once"), Interaction->AcceptInteractionRequestId(MAX_uint32));
	TestFalse(TEXT("Wrapped IDs fail closed"), Interaction->AcceptInteractionRequestId(1));
	TestTrue(TEXT("Loot request first ID accepted"), Interaction->AcceptLootRequestId(1));
	TestTrue(TEXT("Loot request later ID accepted"), Interaction->AcceptLootRequestId(3));
	TestFalse(TEXT("Older loot request rejected"), Interaction->AcceptLootRequestId(1));
	return true;
}

#endif
