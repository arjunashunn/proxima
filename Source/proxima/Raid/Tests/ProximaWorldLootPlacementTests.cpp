#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/AutomationTest.h"
#include "NavigationSystem.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaRaidWorldLootComposition.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaWorldLootPlacementTest,
	"Proxima.Raid.WorldLoot.PlacementFailsClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWorldLootPlacementTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaWorldLootPlacement"),
		UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.CreatePhysicsScene(true).CreateNavigation(true).CreateAISystem(false)
			.ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Physics world"), World)) return false;
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	TestNotNull(TEXT("Transient navigation system exists"),
		FNavigationSystem::GetCurrent<UNavigationSystemV1>(World));
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>(
		AProximaCharacter::StaticClass(), FVector(0, 0, 96), FRotator::ZeroRotator, Spawn);
	AProximaLootSource* Source = World->SpawnActor<AProximaLootSource>(
		AProximaLootSource::StaticClass(), FVector(200, 0, 96), FRotator::ZeroRotator, Spawn);
	AActor* Blocker = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Controller"), Controller) || !TestNotNull(TEXT("Character"), Character) ||
		!TestNotNull(TEXT("Source"), Source) || !TestNotNull(TEXT("Blocker"), Blocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	TestTrue(TEXT("Server interaction configured"), Interaction &&
		Interaction->ConfigureLootInteractionOnServer(300.0f, 4.0f, 1.0f));
	if (Interaction) Interaction->SetInteractionTarget(nullptr);
	FString Failure;
	TestTrue(TEXT("Witness capsule and view are clear"), Character->HasSafeAuthoritativePlacement());
	TestTrue(TEXT("Clear source passes the actual server range and LOS check"),
		Interaction && Interaction->IsTargetReachableOnServer(Source));
	const FVector Hypothetical(50, 0, 96);
	TestTrue(TEXT("Clear hypothetical standing position has a spatial certificate without a navigation surface"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	Character->SetActorLocation(Hypothetical, false, nullptr, ETeleportType::TeleportPhysics);
	FVector Origin;
	TestTrue(TEXT("Shared trusted view resolves at the tested position"), Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Trusted standing view stays on the capsule center line"), FMath::IsNearlyEqual(Origin.X, Hypothetical.X) &&
		FMath::IsNearlyEqual(Origin.Y, Hypothetical.Y));
	TestTrue(TEXT("Trusted standing view stays inside the certified vertical envelope"),
		FMath::Abs(Origin.Z - Hypothetical.Z) <= Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - 5.0f);
	TestTrue(TEXT("Certificate agrees with actual server interaction after test relocation"),
		Interaction && Interaction->IsTargetReachableOnServer(Source));
	Character->SetActorLocation(FVector(0, 0, 96), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Missing witness is rejected"), ProximaRaidServices::ValidateWorldLootPlacement(nullptr, Source, Failure));
	TestFalse(TEXT("A navigation system without a built surface cannot establish placement"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("Missing navigation is actionable"), Failure.Contains(TEXT("navigation")));

	TestTrue(TEXT("Player can crouch in unobstructed space"),
		Character->SetMovementStanceOnServer(EProximaPlayerStance::Crouched));
	TestFalse(TEXT("A crouched view is not proof of a standing interaction"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("Standing requirement is actionable"), Failure.Contains(TEXT("standing")));
	TestFalse(TEXT("Hypothetical standing certificate rejects a crouched capsule"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	TestTrue(TEXT("Player can stand again"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));

	Source->SetActorLocation(FVector(1000, 0, 96), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Out-of-range source is rejected"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("Out-of-range placement needs real navigation"), Failure.Contains(TEXT("navigation")));
	TestFalse(TEXT("Hypothetical interaction also rejects an out-of-range target"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	Source->SetActorLocation(FVector(200, 0, 96), false, nullptr, ETeleportType::TeleportPhysics);

	UBoxComponent* Box = NewObject<UBoxComponent>(Blocker);
	Blocker->AddInstanceComponent(Box);
	Blocker->SetRootComponent(Box);
	Box->SetBoxExtent(FVector(5, 60, 100));
	Box->SetCollisionObjectType(ECC_WorldDynamic);
	Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Box->SetCollisionResponseToAllChannels(ECR_Block);
	Box->RegisterComponent();
	Box->SetBoxExtent(FVector(5, 60, 8));
	Blocker->SetActorLocation(FVector(100, 0, 155), false, nullptr, ETeleportType::TeleportPhysics);
	TestTrue(TEXT("High obstruction does not block the current trusted view"),
		Interaction && Interaction->IsTargetReachableOnServer(Source));
	TestFalse(TEXT("Hypothetical certificate rejects an obstruction anywhere in the possible-view envelope"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	Box->SetBoxExtent(FVector(5, 60, 100));
	Blocker->SetActorLocation(FVector(100, 0, 128), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Wall blocks authoritative interaction line of sight"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("A blocked direct view needs real navigation"), Failure.Contains(TEXT("navigation")));
	TestFalse(TEXT("Hypothetical view envelope rejects a blocking wall"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	TestFalse(TEXT("A hypothetical capsule intersecting the wall is rejected"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, FVector(100, 0, 96), Failure));
	TestTrue(TEXT("Unsafe hypothetical capsule is reported"), Failure.Contains(TEXT("unsafe")));

	Blocker->SetActorLocation(FVector(200, 0, 96), false, nullptr, ETeleportType::TeleportPhysics);
	TestFalse(TEXT("Source embedded in collision is rejected"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("Embedded source reports clearance"), Failure.Contains(TEXT("intersects")));
	Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
	TestFalse(TEXT("Pawn-blocking geometry still rejects embedded source even if visibility ignores it"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestTrue(TEXT("Pawn collision reports clearance"), Failure.Contains(TEXT("intersects")));
	Blocker->Destroy();
	FByteProperty* Channel = FindFProperty<FByteProperty>(
		UProximaInteractionComponent::StaticClass(), TEXT("InteractionTraceChannel"));
	if (TestNotNull(TEXT("Interaction trace channel property"), Channel))
	{
		Channel->SetPropertyValue_InContainer(Interaction, ECC_Camera);
		TestFalse(TEXT("Non-visibility acquisition channel is rejected"),
			ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
		TestTrue(TEXT("Wrong channel reason is actionable"), Failure.Contains(TEXT("trace channel")));
		TestFalse(TEXT("Hypothetical certificate rejects a different acquisition channel"),
			ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
		Channel->SetPropertyValue_InContainer(Interaction, ECC_Visibility);
	}
	Source->GetLootInteractionCollision()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	TestFalse(TEXT("Non-queryable source is rejected even if a line trace would miss"),
		ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
	TestFalse(TEXT("Hypothetical certificate requires queryable source collision"),
		ProximaRaidServices::HasWorldLootStandingInteractionAt(Character, Source, Hypothetical, Failure));
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaWorldLootFlatRouteTest,
	"Proxima.Raid.WorldLoot.FlatRouteCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWorldLootFlatRouteTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaWorldLootFlatRoute"),
		UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false)
			.ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Physics world"), World)) return false;
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AActor* FloorActor = World->SpawnActor<AActor>();
	AActor* WallActor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Floor actor"), FloorActor) || !TestNotNull(TEXT("Wall actor"), WallActor))
	{
		World->DestroyWorld(false);
		return false;
	}
	UBoxComponent* Floor = NewObject<UBoxComponent>(FloorActor);
	FloorActor->AddInstanceComponent(Floor);
	FloorActor->SetRootComponent(Floor);
	Floor->SetMobility(EComponentMobility::Static);
	Floor->SetRelativeLocation(FVector(0, 0, -10));
	Floor->SetBoxExtent(FVector(1000, 300, 10));
	Floor->SetCollisionObjectType(ECC_WorldStatic);
	Floor->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Floor->SetCollisionResponseToAllChannels(ECR_Block);
	Floor->RegisterComponent();
	const float HalfHeight = GetDefault<AProximaCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>(
		AProximaCharacter::StaticClass(), FVector(0, 0, HalfHeight + 2.0f), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("Character"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}
	Character->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	const FVector Start = Character->GetActorLocation();
	const FVector End = Start + FVector(500, 0, 0);
	FString Failure;
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaLootSource* Source = World->SpawnActor<AProximaLootSource>(
		AProximaLootSource::StaticClass(), Start + FVector(700, 0, 0), FRotator::ZeroRotator, Spawn);
	if (TestNotNull(TEXT("Controller"), Controller) && TestNotNull(TEXT("Source"), Source))
	{
		Controller->Possess(Character);
		TestTrue(TEXT("Server interaction configured"),
			Character->GetInteractionComponent()->ConfigureLootInteractionOnServer(300.0f, 4.0f, 1.0f));
		TestNull(TEXT("World has no navigation system"), FNavigationSystem::GetCurrent<UNavigationSystemV1>(World));
		TestFalse(TEXT("Physical floor alone cannot certify a distant source without navigation"),
			ProximaRaidServices::ValidateWorldLootPlacement(Character, Source, Failure));
		TestTrue(TEXT("Missing navigation is reported"), Failure.Contains(TEXT("navigation")));
		Source->Destroy();
	}
	TestTrue(TEXT("Flat box supports an unobstructed standing route"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, End }, Failure));
	TestFalse(TEXT("Path beyond the support footprint is rejected"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, Start + FVector(990, 0, 0) }, Failure));
	TestFalse(TEXT("A path requiring a vertical transition is rejected"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, End + FVector(0, 0, 10) }, Failure));
	UBoxComponent* Wall = NewObject<UBoxComponent>(WallActor);
	WallActor->AddInstanceComponent(Wall);
	WallActor->SetRootComponent(Wall);
	Wall->SetRelativeLocation(Start + FVector(250, 0, 0));
	Wall->SetBoxExtent(FVector(10, 100, HalfHeight));
	Wall->SetCollisionObjectType(ECC_WorldDynamic);
	Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Wall->SetCollisionResponseToAllChannels(ECR_Block);
	Wall->RegisterComponent();
	TestFalse(TEXT("Continuous capsule sweep detects an obstacle between clear endpoints"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, End }, Failure));
	Wall->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
	TestFalse(TEXT("Pawn-blocking wall stops a route even when it does not block visibility"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, End }, Failure));
	TestTrue(TEXT("A supplied path around the wall passes continuous capsule clearance"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character,
			{ Start, Start + FVector(0, 200, 0), End + FVector(0, 200, 0), End }, Failure));
	Wall->SetBoxExtent(FVector(10, 100, 5));
	Wall->SetRelativeLocation(FVector(250, 0, 2 * HalfHeight - 3));
	TestFalse(TEXT("Capsule sweep detects low overhead obstruction between endpoints"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, End }, Failure));
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaWorldLootFloorSeamTest,
	"Proxima.Raid.WorldLoot.AdjacentFloorBoxesFailClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWorldLootFloorSeamTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaWorldLootFloorSeam"),
		UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false)
			.ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Physics world"), World)) return false;
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	for (const float X : { 0.0f, 500.0f })
	{
		AActor* FloorActor = World->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("Floor actor"), FloorActor))
		{
			World->DestroyWorld(false);
			return false;
		}
		UBoxComponent* Floor = NewObject<UBoxComponent>(FloorActor);
		FloorActor->AddInstanceComponent(Floor);
		FloorActor->SetRootComponent(Floor);
		Floor->SetMobility(EComponentMobility::Static);
		Floor->SetRelativeLocation(FVector(X, 0, -10));
		Floor->SetBoxExtent(FVector(250, 300, 10));
		Floor->SetCollisionObjectType(ECC_WorldStatic);
		Floor->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Floor->SetCollisionResponseToAllChannels(ECR_Block);
		Floor->RegisterComponent();
	}
	const float HalfHeight = GetDefault<AProximaCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>(
		AProximaCharacter::StaticClass(), FVector(0, 0, HalfHeight + 2.0f), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("Character"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}
	Character->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	const FVector Start = Character->GetActorLocation();
	FString Failure;
	TestTrue(TEXT("A route entirely on the first floor box is supported"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, Start + FVector(100, 0, 0) }, Failure));
	TestFalse(TEXT("Touching floor boxes do not prove continuous single-box support"),
		ProximaRaidServices::HasClearFlatStandingRoute(Character, { Start, Start + FVector(500, 0, 0) }, Failure));
	World->DestroyWorld(false);
	return true;
}

#endif
