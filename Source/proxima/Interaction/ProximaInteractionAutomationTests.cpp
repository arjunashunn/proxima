#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/WorldSettings.h"
#include "Interaction/ProximaDoor.h"
#include "Interaction/ProximaInteractable.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Loot/ProximaLootSource.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Null.h"
#include "NavModifierComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"

namespace
{
	struct FScopedInteractionWorldContext
	{
		explicit FScopedInteractionWorldContext(UWorld* InWorld) : World(InWorld) {}
		UWorld* World;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaDoorInteractionTest,
	"Proxima.Interaction.Door.ServerAuthorityAndCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaDoorInteractionTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaDoorInteractionTest"), UWorld::InitializationValues()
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
	FScopedInteractionWorldContext WorldContext(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	AProximaDoor* Door = World->SpawnActor<AProximaDoor>();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>(FVector(600.0f, 600.0f, 200.0f), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Door created"), Door) || !TestNotNull(TEXT("Character created"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}

	UStaticMeshComponent* DoorFrameMesh = Door->GetDoorFrameMesh();
	UStaticMeshComponent* DoorMesh = Door->GetDoorLeafMesh();
	UBoxComponent* LeafCollision = Door->GetLeafCollision();
	USceneComponent* Hinge = Door->GetDoorHinge();
	UNavModifierComponent* NavigationModifier = Door->FindComponentByClass<UNavModifierComponent>();
	if (!TestNotNull(TEXT("Door frame mesh component exists"), DoorFrameMesh) ||
		!TestNotNull(TEXT("Door leaf mesh component exists"), DoorMesh) ||
		!TestNotNull(TEXT("Dedicated door leaf collision exists"), LeafCollision) ||
		!TestNotNull(TEXT("Door hinge exists"), Hinge) ||
		!TestNotNull(TEXT("Door navigation modifier exists"), NavigationModifier))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestEqual(TEXT("Frame mesh uses dedicated collision boxes"), DoorFrameMesh->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestEqual(TEXT("Leaf box blocks pawn movement"), LeafCollision->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
	TestEqual(TEXT("Leaf box blocks interaction visibility traces"), LeafCollision->GetCollisionResponseToChannel(ECC_Visibility), ECR_Block);
	TestEqual(TEXT("Leaf collision uses query-only simple geometry"), LeafCollision->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("Leaf mesh does not duplicate simple-box collision"), DoorMesh->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	FString DoorBindingFailure;
	TestFalse(TEXT("Unassigned door assets and dynamic navigation fail closed"),
		Door->ValidateDoorRuntimeBindingsOnServer(DoorBindingFailure));
	TestFalse(TEXT("Failed door binding validation explains the blocker"), DoorBindingFailure.IsEmpty());
	TestTrue(TEXT("Leaf box participates in nav export"), LeafCollision->CanEverAffectNavigation());
	TArray<UBoxComponent*> DoorBoxes;
	Door->GetComponents<UBoxComponent>(DoorBoxes);
	const auto CheckFrameBox = [this, Door, &DoorBoxes](const FName Name, const FVector Center, const FVector Extent)
	{
		UBoxComponent* Found = nullptr;
		for (UBoxComponent* Box : DoorBoxes)
		{
			if (Box && Box->GetFName() == Name)
			{
				Found = Box;
				break;
			}
		}
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), *Name.ToString()), Found))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("%s is root-attached"), *Name.ToString()), Found->GetAttachParent() == Door->GetRootComponent());
		TestTrue(FString::Printf(TEXT("%s has the expected center"), *Name.ToString()), Found->GetRelativeLocation().Equals(Center));
		TestTrue(FString::Printf(TEXT("%s is not rotated out of alignment"), *Name.ToString()), Found->GetRelativeRotation().IsNearlyZero(1.0f));
		TestTrue(FString::Printf(TEXT("%s has the expected extent"), *Name.ToString()), Found->GetUnscaledBoxExtent().Equals(Extent));
		TestEqual(FString::Printf(TEXT("%s blocks pawn"), *Name.ToString()), Found->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
		TestEqual(FString::Printf(TEXT("%s blocks visibility"), *Name.ToString()), Found->GetCollisionResponseToChannel(ECC_Visibility), ECR_Block);
		TestTrue(FString::Printf(TEXT("%s participates in navigation"), *Name.ToString()), Found->CanEverAffectNavigation());
	};
	CheckFrameBox(TEXT("FrameLeftCollision"), FVector(0.0f, -8.0f, 200.0f), FVector(12.0f, 8.0f, 200.0f));
	CheckFrameBox(TEXT("FrameRightCollision"), FVector(0.0f, 308.0f, 200.0f), FVector(12.0f, 8.0f, 200.0f));
	CheckFrameBox(TEXT("FrameHeaderCollision"), FVector(0.0f, 150.0f, 408.0f), FVector(12.0f, 166.0f, 8.0f));
	TestTrue(TEXT("Leaf collision matches the approved mesh bounds"),
		LeafCollision->GetUnscaledBoxExtent().Equals(FVector(4.0f, 148.0f, 198.0f)));
	TestTrue(TEXT("Leaf collision center matches the hinge-origin mesh"),
		LeafCollision->GetRelativeLocation().Equals(FVector(0.0f, 148.0f, 198.0f)));
	TestTrue(TEXT("Closed door marks its bounds non-navigable"), NavigationModifier->AreaClass == UNavArea_Null::StaticClass());
	TestTrue(TEXT("Door begins in its authored closed rotation"), FMath::IsNearlyZero(Hinge->GetRelativeRotation().Yaw));
	TestTrue(TEXT("Door hinge retains its authored origin pivot"),
		Hinge->GetRelativeLocation().Equals(FVector::ZeroVector, 0.1f));
	TestFalse(TEXT("Non-pawn actors cannot interact"), Door->CanInteract_Implementation(nullptr));
	TestTrue(TEXT("A server pawn can interact with an unlocked door"), Door->CanInteract_Implementation(Character));
	TestTrue(TEXT("Door interaction opens on the server"), IProximaInteractable::Execute_Interact(Door, Character));
	TestTrue(TEXT("Open state is authoritative"), Door->IsOpen());
	TestTrue(TEXT("Open door rotates the leaf by the configured yaw"),
		FMath::IsNearlyEqual(Hinge->GetRelativeRotation().Yaw, 90.0f));
	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(ProximaDoorFrameTest), false);
	TraceParams.AddIgnoredActor(Character);
	const auto TraceFrame = [World, &TraceParams](const float Y, const float Z)
	{
		FHitResult Hit;
		return World->LineTraceSingleByChannel(Hit, FVector(-40.0f, Y, Z), FVector(40.0f, Y, Z), ECC_Visibility, TraceParams);
	};
	TestFalse(TEXT("Open aperture has no frame collision"), TraceFrame(150.0f, 200.0f));
	TestTrue(TEXT("Left jamb blocks traces"), TraceFrame(-8.0f, 200.0f));
	TestTrue(TEXT("Right jamb blocks traces"), TraceFrame(308.0f, 200.0f));
	TestTrue(TEXT("Header blocks traces"), TraceFrame(150.0f, 408.0f));
	TestTrue(TEXT("Open door restores default navigability"), NavigationModifier->AreaClass == UNavArea_Default::StaticClass());
	TestTrue(TEXT("Open door changes its prompt"),
		IProximaInteractable::Execute_GetInteractionPrompt(Door).EqualTo(NSLOCTEXT("ProximaDoor", "ClosePrompt", "Close")));

	TestTrue(TEXT("Server can lock the door"), Door->SetDoorLockedOnServer(true));
	TestFalse(TEXT("Locked door rejects interaction"), Door->CanInteract_Implementation(Character));
	TestFalse(TEXT("Locked door cannot be toggled by interaction"), IProximaInteractable::Execute_Interact(Door, Character));
	TestTrue(TEXT("Server can unlock the door"), Door->SetDoorLockedOnServer(false));
	TestTrue(TEXT("Interaction closes an open door"), IProximaInteractable::Execute_Interact(Door, Character));
	TestFalse(TEXT("Door returns to closed state"), Door->IsOpen());
	TestTrue(TEXT("Closed door restores the leaf rotation"), FMath::IsNearlyZero(Hinge->GetRelativeRotation().Yaw));
	TestTrue(TEXT("Closed door marks its bounds non-navigable again"), NavigationModifier->AreaClass == UNavArea_Null::StaticClass());

	const UFunction* DoorRequest = Door->FindFunction(TEXT("SetDoorOpenOnServer"));
	TestNotNull(TEXT("Door exposes server-only open-state mutation"), DoorRequest);
	if (DoorRequest)
	{
		TestTrue(TEXT("Door state mutation is authority-only"), DoorRequest->HasAnyFunctionFlags(FUNC_BlueprintAuthorityOnly));
	}
	World->DestroyWorld(false);
	UWorld* NoPhysicsWorld = ProximaAutomation::CreateTestWorld(TEXT("ProximaDoorWithoutPhysics"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (TestNotNull(TEXT("No-physics world created"), NoPhysicsWorld))
	{
		NoPhysicsWorld->InitializeActorsForPlay(FURL());
		NoPhysicsWorld->BeginPlay();
		AProximaDoor* NoPhysicsDoor = NoPhysicsWorld->SpawnActor<AProximaDoor>();
		APawn* NoPhysicsPawn = NoPhysicsWorld->SpawnActor<APawn>();
		if (TestNotNull(TEXT("No-physics door spawned"), NoPhysicsDoor) && TestNotNull(TEXT("No-physics pawn spawned"), NoPhysicsPawn))
		{
			TestFalse(TEXT("Door cannot swing without a collision scene"),
				NoPhysicsDoor->SetDoorOpenOnServer(NoPhysicsPawn, true));
			TestFalse(TEXT("Rejected door remains closed"), NoPhysicsDoor->IsOpen());
		}
		NoPhysicsWorld->DestroyWorld(false);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaDoorObstructionTest,
	"Proxima.Interaction.Door.ObstructionDeniesMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaDoorObstructionTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaDoorObstructionTest"), UWorld::InitializationValues()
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
	FScopedInteractionWorldContext WorldContext(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaDoor* Door = World->SpawnActor<AProximaDoor>();
	APawn* Interactor = World->SpawnActor<APawn>();
	APawn* Blocker = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("Door created"), Door) || !TestNotNull(TEXT("Interactor created"), Interactor) ||
		!TestNotNull(TEXT("Pawn blocker created"), Blocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	USceneComponent* InteractorRoot = NewObject<USceneComponent>(Interactor);
	Interactor->SetRootComponent(InteractorRoot);
	Interactor->AddInstanceComponent(InteractorRoot);
	InteractorRoot->RegisterComponent();
	Interactor->SetActorLocation(FVector(600.0f, 600.0f, 200.0f));
	UNavModifierComponent* NavigationModifier = Door->FindComponentByClass<UNavModifierComponent>();
	if (!TestNotNull(TEXT("Door navigation modifier exists"), NavigationModifier))
	{
		World->DestroyWorld(false);
		return false;
	}
	UBoxComponent* BlockerBox = NewObject<UBoxComponent>(Blocker);
	Blocker->AddInstanceComponent(BlockerBox);
	Blocker->SetRootComponent(BlockerBox);
	BlockerBox->SetBoxExtent(FVector(8.0f, 8.0f, 30.0f));
	BlockerBox->SetCollisionObjectType(ECC_WorldDynamic);
	BlockerBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	BlockerBox->SetCollisionResponseToAllChannels(ECR_Block);
	BlockerBox->RegisterComponent();
	const auto MoveBlocker = [Blocker](const FVector& Location)
	{
		Blocker->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
	};
	MoveBlocker(FVector(-141.4f, 141.4f, 200.0f));
	TestFalse(TEXT("Pawn in opening arc denies opening"), IProximaInteractable::Execute_Interact(Door, Interactor));
	TestTrue(TEXT("Arc obstruction reports explicit denial"), Door->WasLastInteractionObstructedOnServer());
	TestEqual(TEXT("Interaction maps this denial to explicit obstruction feedback"),
		UProximaInteractionComponent::GetFailedInteractionResult(Door), EProximaInteractionResult::Obstructed);
	TestFalse(TEXT("Interacting pawn is not ignored by the clearance check"), Door->SetDoorOpenOnServer(Blocker, true));
	TestTrue(TEXT("Interacting pawn obstruction is reported"), Door->WasLastInteractionObstructedOnServer());
	TestFalse(TEXT("Denied opening leaves authoritative state closed"), Door->IsOpen());
	TestTrue(TEXT("Denied opening leaves hinge closed"), FMath::IsNearlyZero(Door->GetDoorHinge()->GetRelativeRotation().Yaw));
	TestTrue(TEXT("Denied opening preserves closed navigation state"), NavigationModifier->AreaClass == UNavArea_Null::StaticClass());

	MoveBlocker(FVector(-200.0f, 0.0f, 200.0f));
	TestFalse(TEXT("Pawn at open destination denies opening"), Door->SetDoorOpenOnServer(Interactor, true));
	TestTrue(TEXT("Open-destination denial is reported"), Door->WasLastInteractionObstructedOnServer());
	MoveBlocker(FVector(600.0f, 600.0f, 200.0f));
	TestTrue(TEXT("Opening succeeds once the path is clear"), Door->SetDoorOpenOnServer(Interactor, true));
	TestFalse(TEXT("Success clears stale obstruction feedback"), Door->WasLastInteractionObstructedOnServer());

	MoveBlocker(FVector(-141.4f, 141.4f, 200.0f));
	TestFalse(TEXT("Pawn in closing arc denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Closing-arc denial is reported"), Door->WasLastInteractionObstructedOnServer());
	TestTrue(TEXT("Denied close leaves authoritative state open"), Door->IsOpen());
	TestTrue(TEXT("Denied close leaves hinge open"), FMath::IsNearlyEqual(Door->GetDoorHinge()->GetRelativeRotation().Yaw, 90.0f));
	TestTrue(TEXT("Denied close preserves open navigation state"), NavigationModifier->AreaClass == UNavArea_Default::StaticClass());
	MoveBlocker(FVector(0.0f, 200.0f, 200.0f));
	TestFalse(TEXT("Pawn at closed destination denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Closed-destination denial is reported"), Door->WasLastInteractionObstructedOnServer());
	MoveBlocker(FVector(600.0f, 600.0f, 200.0f));
	TestTrue(TEXT("Closing succeeds once the path is clear"), Door->SetDoorOpenOnServer(Interactor, false));
	TestFalse(TEXT("Successful closing clears obstruction feedback"), Door->WasLastInteractionObstructedOnServer());
	Door->SetActorScale3D(FVector(1.0f, 2.0f, 1.0f));
	TestFalse(TEXT("Unsupported nonuniform scale fails closed"), Door->SetDoorOpenOnServer(Interactor, true));
	TestFalse(TEXT("Invalid geometry is unavailable, not a pawn obstruction"), Door->WasLastInteractionObstructedOnServer());
	TestEqual(TEXT("Invalid geometry returns unavailable feedback"),
		UProximaInteractionComponent::GetFailedInteractionResult(Door), EProximaInteractionResult::Unavailable);
	TestFalse(TEXT("Invalid geometry leaves the closed state unchanged"), Door->IsOpen());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaDoorWorldObstructionTest,
	"Proxima.Interaction.Door.WorldAndPhysicsObstructions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaDoorWorldObstructionTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaDoorWorldObstructionTest"), UWorld::InitializationValues()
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
	FScopedInteractionWorldContext WorldContext(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaDoor* Door = World->SpawnActor<AProximaDoor>();
	APawn* Interactor = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("Door created"), Door) || !TestNotNull(TEXT("Interactor created"), Interactor))
	{
		World->DestroyWorld(false);
		return false;
	}
	USceneComponent* InteractorRoot = NewObject<USceneComponent>(Interactor);
	Interactor->SetRootComponent(InteractorRoot);
	Interactor->AddInstanceComponent(InteractorRoot);
	InteractorRoot->RegisterComponent();
	Interactor->SetActorLocation(FVector(600.0f, 600.0f, 200.0f));

	const auto MakeBlocker = [World](const FVector& Center, const bool bStatic, const ECollisionChannel ObjectType)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		if (!Actor)
		{
			return static_cast<UBoxComponent*>(nullptr);
		}
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
		Actor->AddInstanceComponent(Box);
		Actor->SetRootComponent(Box);
		Box->SetMobility(bStatic ? EComponentMobility::Static : EComponentMobility::Movable);
		Box->SetRelativeLocation(Center);
		Box->SetBoxExtent(FVector(8.0f, 8.0f, 30.0f));
		Box->SetCollisionObjectType(ObjectType);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Box->SetCollisionResponseToAllChannels(ECR_Block);
		Box->RegisterComponent();
		return Box;
	};

	UBoxComponent* StaticBlocker = MakeBlocker(FVector(-141.4f, 141.4f, 200.0f), true, ECC_WorldStatic);
	if (!TestNotNull(TEXT("Static blocker created"), StaticBlocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestFalse(TEXT("Static geometry in opening arc denies opening"), Door->SetDoorOpenOnServer(Interactor, true));
	TestTrue(TEXT("Static obstruction reports denial"), Door->WasLastInteractionObstructedOnServer());
	TestFalse(TEXT("Static obstruction leaves door closed"), Door->IsOpen());
	StaticBlocker->GetOwner()->Destroy();

	UBoxComponent* PhysicsBlocker = MakeBlocker(FVector(-141.4f, 141.4f, 200.0f), false, ECC_PhysicsBody);
	if (!TestNotNull(TEXT("Physics blocker created"), PhysicsBlocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	PhysicsBlocker->SetSimulatePhysics(true);
	TestTrue(TEXT("Movable blocker simulates physics"), PhysicsBlocker->IsSimulatingPhysics());
	TestFalse(TEXT("Physics prop in opening arc denies opening"), Door->SetDoorOpenOnServer(Interactor, true));
	TestTrue(TEXT("Physics obstruction reports denial"), Door->WasLastInteractionObstructedOnServer());
	PhysicsBlocker->SetCollisionResponseToChannel(Door->GetLeafCollision()->GetCollisionObjectType(), ECR_Ignore);
	TestTrue(TEXT("Other component's ignore response allows opening"), Door->SetDoorOpenOnServer(Interactor, true));
	TestTrue(TEXT("Opening succeeds with ignored prop and own frame"), Door->IsOpen());

	PhysicsBlocker->SetCollisionResponseToChannel(Door->GetLeafCollision()->GetCollisionObjectType(), ECR_Block);
	TestFalse(TEXT("Physics prop in closing arc denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Denied close leaves door open"), Door->IsOpen());
	Door->GetLeafCollision()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Overlap);
	TestTrue(TEXT("Leaf overlap response allows closing past a query-enabled prop"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Leaf overlap response also allows reopening"), Door->SetDoorOpenOnServer(Interactor, true));
	Door->GetLeafCollision()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Block);
	PhysicsBlocker->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	TestFalse(TEXT("Nearby physics-only body denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Nearby physics-only body reports obstruction"), Door->WasLastInteractionObstructedOnServer());
	PhysicsBlocker->SetWorldLocation(FVector(120.0f, 120.0f, 200.0f), false, nullptr, ETeleportType::TeleportPhysics);
	TestTrue(TEXT("Physics-only body near the door but outside its swing does not block closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Physics-only body outside the swing does not block opening"), Door->SetDoorOpenOnServer(Interactor, true));
	PhysicsBlocker->SetWorldLocation(FVector(1000.0f, 1000.0f, 200.0f), false, nullptr, ETeleportType::TeleportPhysics);
	TestTrue(TEXT("Distant physics-only body does not block closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Distant physics-only body does not block opening"), Door->SetDoorOpenOnServer(Interactor, true));
	PhysicsBlocker->SetWorldLocation(FVector(-141.4f, 141.4f, 200.0f), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Physics-only body in the closing arc still blocks"), Door->SetDoorOpenOnServer(Interactor, false));
	Door->GetLeafCollision()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Overlap);
	TestTrue(TEXT("Leaf overlap response permits ignoring a nearby physics-only body"), Door->SetDoorOpenOnServer(Interactor, false));
	Door->GetLeafCollision()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Block);
	TestFalse(TEXT("Nearby physics-only body denies opening"), Door->SetDoorOpenOnServer(Interactor, true));
	PhysicsBlocker->GetOwner()->Destroy();

	Door->FrameLeftCollision->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	Door->FrameLeftCollision->SetRelativeLocation(FVector(-141.4f, 141.4f, 200.0f));
	TestTrue(TEXT("Own physics-only frame and query leaf do not block opening"), Door->SetDoorOpenOnServer(Interactor, true));
	TestTrue(TEXT("Own physics-only frame and query leaf do not block closing"), Door->SetDoorOpenOnServer(Interactor, false));
	Door->FrameLeftCollision->SetRelativeLocation(FVector(0.0f, -8.0f, 200.0f));
	Door->FrameLeftCollision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	TestTrue(TEXT("Door opens with no external blockers"), Door->SetDoorOpenOnServer(Interactor, true));
	StaticBlocker = MakeBlocker(FVector(-141.4f, 141.4f, 200.0f), true, ECC_WorldStatic);
	if (!TestNotNull(TEXT("Closing-arc static blocker created"), StaticBlocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestFalse(TEXT("Static geometry in closing arc denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Static arc obstruction leaves door open"), Door->IsOpen());
	StaticBlocker->GetOwner()->Destroy();
	StaticBlocker = MakeBlocker(FVector(0.0f, 200.0f, 200.0f), true, ECC_WorldStatic);
	if (!TestNotNull(TEXT("Closed-position static blocker created"), StaticBlocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestFalse(TEXT("Static geometry at closed position denies closing"), Door->SetDoorOpenOnServer(Interactor, false));
	TestTrue(TEXT("Denied closing reports obstruction"), Door->WasLastInteractionObstructedOnServer());
	StaticBlocker->GetOwner()->Destroy();
	TestTrue(TEXT("Door closes after static obstruction is removed"), Door->SetDoorOpenOnServer(Interactor, false));
	Door->MaxClearanceStepDegrees = 0.0f;
	TestFalse(TEXT("Invalid angular step fails closed"), Door->SetDoorOpenOnServer(Interactor, true));
	TestFalse(TEXT("Invalid angular step leaves the door closed"), Door->IsOpen());
	Door->MaxClearanceStepDegrees = 0.5f;
	Door->MaxClearanceInspectionCount = 1;
	TestFalse(TEXT("Exhausted inspection budget fails closed"), Door->SetDoorOpenOnServer(Interactor, true));
	TestFalse(TEXT("Inspection budget failure leaves the door closed"), Door->IsOpen());
	World->DestroyWorld(false);
	return true;
}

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
	FScopedInteractionWorldContext WorldContext(World);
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
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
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
	Interaction->CurrentLootSnapshotTarget = Loot;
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
	TestTrue(TEXT("Focus loss preserves the selected source while search is in flight"),
		Interaction->InteractionTarget.Get() == Loot);
	TestEqual(TEXT("Focus loss preserves an in-flight search"), Interaction->PendingLootSearchRequestId, 8u);
	Interaction->ServerRequestInteraction_Implementation(Loot, 5);
	TestEqual(TEXT("An unauthorized request still consumes its ID"), Interaction->LastInteractionRequestId, 5u);
	Interaction->ServerRequestInteraction_Implementation(Blocker, 2);
	TestEqual(TEXT("Older request does not replace the high-water mark"), Interaction->LastInteractionRequestId, 5u);
	AProximaDoor* Door = World->SpawnActor<AProximaDoor>();
	if (TestNotNull(TEXT("Door created"), Door))
	{
		Character->SetActorLocation(FVector(50.0f, 290.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Blocker->SetActorLocation(FVector(700.0f, 700.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		TestTrue(TEXT("Door hinge origin is beyond interaction range"),
			FVector::Dist(Character->GetActorLocation(), Door->GetActorLocation()) > Interaction->MaxInteractionRange);
		TestTrue(TEXT("Far end of door leaf is reachable without its hinge"),
			Interaction->IsServerObservedTargetReachable(Door));
		TestTrue(TEXT("Unobstructed far end of door leaf has server line of sight"), Interaction->HasLineOfSight(Door));
		TestTrue(TEXT("Camera-direction trace finds the same door leaf"),
			Interaction->FindSuggestedTarget(Character->GetActorLocation(), -FVector::ForwardVector) == Door);
		Obstacle->SetBoxExtent(FVector(5.0f, 50.0f, 100.0f));
		Blocker->SetActorLocation(FVector(25.0f, 290.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		TestFalse(TEXT("Wall between pawn and leaf still blocks interaction"), Interaction->HasLineOfSight(Door));
		Blocker->SetActorLocation(FVector(700.0f, 700.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Character->SetActorLocation(FVector(300.0f, 290.0f, 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		TestFalse(TEXT("Door leaf beyond configured range is rejected"), Interaction->IsServerObservedTargetReachable(Door));
		Door->GetLeafCollision()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		TestFalse(TEXT("Door without query collision fails closed"), Interaction->IsServerObservedTargetReachable(Door));
	}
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
	First->Player = NewObject<ULocalPlayer>(GEngine);
	Second->Player = NewObject<ULocalPlayer>(GEngine);
	First->PlayerInput = NewObject<UPlayerInput>(First);
	Second->PlayerInput = NewObject<UPlayerInput>(Second);
	First->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Interaction->SynchronizeAuthoritySession();
	const FGuid OldSession = Interaction->InteractionSessionId;
	TestEqual(TEXT("Server exposes the current bound recovery session"),
		Interaction->GetLootRecoverySessionIdOnServer(), OldSession);
	TestEqual(TEXT("Local owner sees the current interaction epoch"),
		Interaction->GetLocalInteractionSessionId(), OldSession);
	TestTrue(TEXT("First possession gets a session"), OldSession.IsValid());
	Interaction->ServerRequestInteraction_Implementation(Loot, OldSession, 8);
	Interaction->ServerRequestLootSearch_Implementation(Loot, OldSession, 8);
	TestEqual(TEXT("First interaction ID consumed"), Interaction->LastInteractionRequestId, 8u);
	TestEqual(TEXT("First loot ID consumed"), Interaction->LastLootRequestId, 8u);
	Interaction->SessionSearchedSources.Add(TWeakObjectPtr<AProximaLootSource>(Loot));
	Interaction->SessionLootSnapshotIds.Add(TWeakObjectPtr<AProximaLootSource>(Loot), FGuid::NewGuid());
	First->UnPossess();
	TestFalse(TEXT("Unpossession immediately invalidates the session"), Interaction->InteractionSessionId.IsValid());
	TestFalse(TEXT("Unpossessed pawn has no local interaction epoch"), Interaction->GetLocalInteractionSessionId().IsValid());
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
	UProximaInteractionComponent::FPendingInteraction& PendingInteraction = Interaction->PendingInteractions.Add(1);
	PendingInteraction.Target = Loot;
	PendingInteraction.Controller = Second;
	PendingInteraction.LocalPlayer = Second->GetLocalPlayer();
	const FGuid OperationId = FGuid::NewGuid();
	Interaction->TrackLootTakeRequest(2, OperationId, Second);
	Interaction->ClientLootSearchResult_Implementation(Loot, OldSession, 1, true, true, FGuid::NewGuid(), TArray<FProximaLootViewItem>());
	Interaction->ClientInteractionResult_Implementation(Loot, OldSession, 1, EProximaInteractionResult::Success);
	Interaction->ClientLootTakeResult_Implementation(OldSession, 2, OperationId, true, NAME_None);
	TestEqual(TEXT("Old search response cannot clear new pending request"), Interaction->PendingLootSearchRequestId, 1u);
	TestTrue(TEXT("Old interaction response cannot clear new pending request"), Interaction->PendingInteractions.Contains(1));
	TestTrue(TEXT("Old take response cannot clear new pending request"), Interaction->PendingLootTakes.Contains(2));
	for (const uint32 RequestId : {2u, 3u})
	{
		UProximaInteractionComponent::FPendingInteraction& Pending = Interaction->PendingInteractions.Add(RequestId);
		Pending.Target = Loot;
		Pending.Controller = Second;
		Pending.LocalPlayer = Second->GetLocalPlayer();
	}
	Interaction->ClearInteractionTarget();
	Interaction->ClientInteractionResult_Implementation(Loot, NewSession, 3, EProximaInteractionResult::Success);
	TestFalse(TEXT("Door result is delivered after focus or selection loss"), Interaction->PendingInteractions.Contains(3));
	TestTrue(TEXT("Another interaction remains pending"), Interaction->PendingInteractions.Contains(2));
	Interaction->ClientInteractionResult_Implementation(Loot, NewSession, 3, EProximaInteractionResult::Success);
	TestTrue(TEXT("Duplicate interaction result cannot consume another request"), Interaction->PendingInteractions.Contains(2));
	Interaction->ClientInteractionResult_Implementation(Loot, NewSession, 2, EProximaInteractionResult::Obstructed);
	TestFalse(TEXT("Overlapping obstruction result is delivered independently"), Interaction->PendingInteractions.Contains(2));
	Second->UnPossess();
	Second->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	TestTrue(TEXT("Repossessing with the same controller rotates the session"),
		Interaction->InteractionSessionId.IsValid() && Interaction->InteractionSessionId != NewSession);
	const FGuid RepossessedSession = Interaction->InteractionSessionId;
	TestEqual(TEXT("Same-owner repossession exposes its new epoch"), Interaction->GetLocalInteractionSessionId(), RepossessedSession);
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
	First->Player = NewObject<ULocalPlayer>(GEngine);
	Second->Player = NewObject<ULocalPlayer>(GEngine);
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
	Interaction->TrackLootTakeRequest(5, FirstOperation, First);
	UProximaInteractionComponent::FDeferredLootTake& Deferred = Interaction->DeferredLootTakes.Add(5);
	Deferred.OperationId = FirstOperation;
	Deferred.ItemId = FGuid::NewGuid();
	Deferred.SessionId = OldSession;
	Deferred.Source = Loot;
	Interaction->ClientLootTakeProgress_Implementation(OldSession, 5, FirstOperation, TEXT("DurableCommitPending"));
	TestTrue(TEXT("Pending progress is not a terminal result"), Interaction->PendingLootTakes.Contains(5));
	Interaction->ProgressDeferredLootTakeOnServer(OldSession, 5, SecondOperation, TEXT("DurableCommitRetryable"));
	TestFalse(TEXT("Wrong operation cannot make a deferred request retryable"),
		Interaction->DeferredLootTakes.FindChecked(5).bRetryable);
	Interaction->ProgressDeferredLootTakeOnServer(OldSession, 5, FirstOperation, TEXT("DurableCommitRetryable"));
	TestTrue(TEXT("Retryable progress preserves the original deferred request"),
		Interaction->DeferredLootTakes.FindChecked(5).bRetryable);
	UProximaInteractionComponent::FPendingLootTake& LocalPending = Interaction->PendingLootTakes.FindChecked(5);
	LocalPending.bRetryable = true;
	LocalPending.ItemId = Deferred.ItemId;
	LocalPending.Source = Loot;
	const uint32 BeforeRetryId = Interaction->NextLootRequestId;
	Interaction->RequestLootTake(Deferred.ItemId, FirstOperation);
	TestTrue(TEXT("Retry without a fresh snapshot remains pending"),
		Interaction->PendingLootTakes.Contains(5) && Interaction->PendingLootTakes.FindChecked(5).bRetryable);
	TestEqual(TEXT("Retry without a fresh snapshot does not send an RPC"), Interaction->NextLootRequestId, BeforeRetryId);
	Interaction->ServerRetryLootTake_Implementation(Loot, Deferred.ItemId, FGuid::NewGuid(), FirstOperation, OldSession, 5, 6);
	TestTrue(TEXT("Unauthorized retry cannot consume the original pending request"),
		Interaction->DeferredLootTakes.Contains(5) && Interaction->DeferredLootTakes.FindChecked(5).bRetryable);
	Interaction->ResolveDeferredLootTakeOnServer(OldSession, 5, SecondOperation, true, TEXT("Committed"));
	TestTrue(TEXT("Mismatched completion cannot consume the deferred request"), Interaction->DeferredLootTakes.Contains(5));
	Interaction->ResolveDeferredLootTakeOnServer(OldSession, 5, FirstOperation, true, TEXT("Committed"));
	TestFalse(TEXT("Committed completion consumes the deferred request"), Interaction->DeferredLootTakes.Contains(5));
	Interaction->ResolveDeferredLootTakeOnServer(OldSession, 5, FirstOperation, true, TEXT("Committed"));
	TestFalse(TEXT("Duplicate completion cannot revive the request"), Interaction->DeferredLootTakes.Contains(5));
	UProximaInteractionComponent::FDeferredLootTake& Rejected = Interaction->DeferredLootTakes.Add(7);
	Rejected.OperationId = SecondOperation;
	Rejected.SessionId = OldSession;
	Rejected.Source = Loot;
	Interaction->TrackLootTakeRequest(7, SecondOperation, First);
	Interaction->ResolveDeferredLootTakeOnServer(OldSession, 7, SecondOperation, false, TEXT("DurableCommitRejected"));
	TestFalse(TEXT("Terminal rejection consumes its deferred request"), Interaction->DeferredLootTakes.Contains(7));
	AProximaLootSource* LostSource = World->SpawnActor<AProximaLootSource>();
	if (TestNotNull(TEXT("Temporary source created"), LostSource))
	{
		Interaction->CurrentLootSnapshotTarget = LostSource;
		Interaction->CurrentLootSnapshotId = FGuid::NewGuid();
		UProximaInteractionComponent::FDeferredLootTake& Lost = Interaction->DeferredLootTakes.Add(8);
		Lost.OperationId = FirstOperation;
		Lost.SessionId = OldSession;
		Lost.Source = LostSource;
		Interaction->TrackLootTakeRequest(8, FirstOperation, First);
		LostSource->Destroy();
		Interaction->RefreshLocalInteractionTarget();
		TestFalse(TEXT("Destroyed source invalidates the displayed snapshot"), Interaction->CurrentLootSnapshotId.IsValid());
		Interaction->NotifyUnavailableDeferredSourcesOnServer();
		TestTrue(TEXT("Lost source is reported without a false terminal result"),
			Interaction->DeferredLootTakes.Contains(8) && Interaction->DeferredLootTakes.FindChecked(8).bSourceLossReported);
	}
	Interaction->TrackLootTakeRequest(3, FirstOperation, First);
	UProximaInteractionComponent::FDeferredLootTake& OldDeferred = Interaction->DeferredLootTakes.Add(3);
	OldDeferred.OperationId = FirstOperation;
	OldDeferred.SessionId = OldSession;
	OldDeferred.Source = Loot;
	First->UnPossess();
	TestTrue(TEXT("Ownership loss discards the old owner's pending take"), Interaction->PendingLootTakes.IsEmpty());
	TestTrue(TEXT("Ownership loss discards deferred result routing"), Interaction->DeferredLootTakes.IsEmpty());
	Second->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	const FGuid NewSession = Interaction->InteractionSessionId;
	Interaction->TrackLootTakeRequest(3, SecondOperation, Second);
	UProximaInteractionComponent::FDeferredLootTake& NewDeferred = Interaction->DeferredLootTakes.Add(3);
	NewDeferred.OperationId = SecondOperation;
	NewDeferred.SessionId = NewSession;
	NewDeferred.Source = Loot;
	Interaction->ResolveDeferredLootTakeOnServer(OldSession, 3, SecondOperation, true, TEXT("Committed"));
	TestTrue(TEXT("Old-session completion cannot consume the new owner's deferred request"),
		Interaction->DeferredLootTakes.Contains(3));
	Interaction->DeferredLootTakes.Remove(3);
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
	FProximaLootRecoveryNotificationTest,
	"Proxima.Interaction.LootRecoverySessionAndConflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLootRecoveryNotificationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaLootRecoveryNotificationTest"), UWorld::InitializationValues()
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
	FScopedInteractionWorldContext WorldContext(World);
	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
	if (!TestNotNull(TEXT("Character created"), Character) || !TestNotNull(TEXT("Controller created"), Controller) ||
		!TestNotNull(TEXT("Game mode created"), GameMode))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	Controller->InitPlayerState();
	Controller->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Interaction->SynchronizeAuthoritySession();
	const FGuid OldSession = Interaction->InteractionSessionId;
	const FGuid Operation = FGuid::NewGuid();
	const FGuid Item = FGuid::NewGuid();
	TestFalse(TEXT("Inactive participant cannot receive recovery updates"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, EProximaLootRecoveryStatus::Pending, NAME_None));
	FProximaParticipantId Participant;
	Participant.Value = TEXT("loot-recovery-fixture");
	TestTrue(TEXT("Participant bound"), Character->BindRaidParticipantIdentity(Participant));
	if (!TestTrue(TEXT("Raid activated"), GameMode->ActivateRaid()))
	{
		World->DestroyWorld(false);
		return false;
	}
	Interaction->bRecoveryClientReady = false;
	Interaction->ConfirmedRecoverySession.Invalidate();
	TestFalse(TEXT("Missing operation identity refused"),
		Interaction->QueueLootRecoveryUpdateOnServer(FGuid(), Item, EProximaLootRecoveryStatus::Pending, NAME_None));
	TestFalse(TEXT("Unknown recovery status refused"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, static_cast<EProximaLootRecoveryStatus>(255), NAME_None));
	TestTrue(TEXT("Server queues recovery for active participant"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, EProximaLootRecoveryStatus::Pending, NAME_None));
	if (const UProximaInteractionComponent::FQueuedLootRecoveryUpdate* Queued = Interaction->QueuedLootRecoveryUpdates.Find(Operation);
		TestNotNull(TEXT("Queued recovery entry exists"), Queued))
	{
		TestTrue(TEXT("Update waits until owner acknowledges session"), Queued->bNeedsDelivery);
	}
	TestFalse(TEXT("Same operation cannot be rebound to another item"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, FGuid::NewGuid(), EProximaLootRecoveryStatus::Pending, NAME_None));
	Interaction->ClientLootRecoveryUpdate_Implementation(OldSession, Operation, Item,
		EProximaLootRecoveryStatus::Pending, NAME_None);
	TestTrue(TEXT("Recovery notification is not delivered before session confirmation"),
		Interaction->CurrentLootRecoveryUpdates.IsEmpty());
	Interaction->ServerAcknowledgeRecoverySession_Implementation(FGuid::NewGuid());
	TestFalse(TEXT("Wrong session cannot acknowledge delivery"), Interaction->bRecoveryClientReady);
	Interaction->ServerAcknowledgeRecoverySession_Implementation(OldSession);
	TestTrue(TEXT("Current session is acknowledged"), Interaction->bRecoveryClientReady);
	if (const UProximaInteractionComponent::FQueuedLootRecoveryUpdate* Queued = Interaction->QueuedLootRecoveryUpdates.Find(Operation);
		TestNotNull(TEXT("Acknowledged recovery entry exists"), Queued))
	{
		TestFalse(TEXT("Acknowledged update is sent"), Queued->bNeedsDelivery);
	}
	TestTrue(TEXT("Identical recovery update is idempotent"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, EProximaLootRecoveryStatus::Pending, NAME_None));
	if (const UProximaInteractionComponent::FQueuedLootRecoveryUpdate* Queued = Interaction->QueuedLootRecoveryUpdates.Find(Operation);
		TestNotNull(TEXT("Idempotent recovery entry exists"), Queued))
	{
		TestFalse(TEXT("Repeated identical update is not resent"), Queued->bNeedsDelivery);
	}
	TArray<FProximaLootRecoveryUpdate> LateBindingUpdates;
	Interaction->GetCurrentLootRecoveryUpdates(LateBindingUpdates);
	TestEqual(TEXT("Late-bound UI can read the current owner-scoped update"), LateBindingUpdates.Num(), 1);
	Interaction->CurrentLootRecoveryUpdates.Reset();
	Interaction->ConfirmedRecoverySession.Invalidate();
	Interaction->LastRecoveryConfirmationTime = -1.0;
	Interaction->ServerAcknowledgeRecoverySession_Implementation(OldSession);
	TestTrue(TEXT("Re-acknowledgment restores a lost local session snapshot"),
		Interaction->CurrentLootRecoveryUpdates.Contains(Operation));
	Interaction->TrackLootTakeRequest(1, Operation, Controller, Item);
	Interaction->ClientLootRecoveryUpdate_Implementation(OldSession, Operation, FGuid::NewGuid(),
		EProximaLootRecoveryStatus::Committed, NAME_None);
	TestTrue(TEXT("Mismatched recovered item cannot consume the original take"), Interaction->PendingLootTakes.Contains(1));
	Interaction->ClientLootRecoveryUpdate_Implementation(OldSession, Operation, Item,
		EProximaLootRecoveryStatus::Committed, NAME_None);
	TestFalse(TEXT("Verified terminal recovery releases original pending take"), Interaction->PendingLootTakes.Contains(1));
	Interaction->ClientLootRecoveryUpdate_Implementation(OldSession, Operation, Item,
		EProximaLootRecoveryStatus::Rejected, TEXT("Conflicting"));
	if (const FProximaLootRecoveryUpdate* Current = Interaction->CurrentLootRecoveryUpdates.Find(Operation);
		TestNotNull(TEXT("Current recovery update exists"), Current))
	{
		TestEqual(TEXT("Conflicting terminal update cannot overwrite committed result"),
			Current->Status, EProximaLootRecoveryStatus::Committed);
	}
	const uint32 NextBeforeConflict = Interaction->NextLootRequestId;
	Interaction->RequestLootTake(FGuid::NewGuid(), Operation);
	TestEqual(TEXT("Reusing a recovered operation for another item does not send a request"),
		Interaction->NextLootRequestId, NextBeforeConflict);
	UProximaInteractionComponent::FDeferredLootTake& Deferred = Interaction->DeferredLootTakes.Add(9);
	Deferred.OperationId = Operation;
	Deferred.ItemId = Item;
	Deferred.SessionId = OldSession;
	TestTrue(TEXT("Server accepts terminal recovery"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, EProximaLootRecoveryStatus::Committed, NAME_None));
	TestFalse(TEXT("Terminal reconciliation retires the original deferred route"), Interaction->DeferredLootTakes.Contains(9));
	TestFalse(TEXT("Server rejects conflicting terminal result"),
		Interaction->QueueLootRecoveryUpdateOnServer(Operation, Item, EProximaLootRecoveryStatus::Rejected, TEXT("Conflicting")));
	Controller->UnPossess();
	TestTrue(TEXT("Session loss clears old delivery state"), Interaction->QueuedLootRecoveryUpdates.IsEmpty());
	TestFalse(TEXT("Unpossessed pawn exposes no recovery session"), Interaction->GetLootRecoverySessionIdOnServer().IsValid());
	Controller->Possess(Character);
	Interaction->SynchronizeAuthoritySession();
	const FGuid NewSession = Interaction->InteractionSessionId;
	TestTrue(TEXT("Repossessed pawn has a fresh session"), NewSession.IsValid() && NewSession != OldSession);
	Interaction->ClientLootRecoveryUpdate_Implementation(OldSession, Operation, Item,
		EProximaLootRecoveryStatus::Committed, NAME_None);
	TestTrue(TEXT("Old-session recovery cannot leak into new owner session"), Interaction->CurrentLootRecoveryUpdates.IsEmpty());
	Controller->UnPossess();
	APlayerController* Other = World->SpawnActor<APlayerController>();
	if (TestNotNull(TEXT("Second controller created"), Other))
	{
		Other->Player = NewObject<ULocalPlayer>(GEngine);
		Other->PlayerInput = NewObject<UPlayerInput>(Other);
		Other->Possess(Character);
		Interaction->SynchronizeAuthoritySession();
		Interaction->ClientLootRecoveryUpdate_Implementation(NewSession, Operation, Item,
			EProximaLootRecoveryStatus::Committed, NAME_None);
		TestTrue(TEXT("Earlier controller's recovery is not exposed to a new controller"),
			Interaction->CurrentLootRecoveryUpdates.IsEmpty());
		TArray<FProximaLootRecoveryUpdate> VisibleUpdates;
		Interaction->GetCurrentLootRecoveryUpdates(VisibleUpdates);
		TestTrue(TEXT("New owner sees no prior recovery snapshot"), VisibleUpdates.IsEmpty());
	}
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
