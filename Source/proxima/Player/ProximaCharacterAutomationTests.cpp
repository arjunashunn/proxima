#if WITH_DEV_AUTOMATION_TESTS

#include "Ballistics/ProximaHitscanComponent.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Combat/ProximaHealthComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootSource.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaCharacterMovement.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include "Weapons/ProximaWeaponComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaCharacterLocomotionAutomationTest,
	"Proxima.Player.Locomotion.AuthoritativeStancesAndObstruction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCharacterLocomotionAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlayerLocomotionTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(true)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Character spawned"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}

	UCapsuleComponent* Capsule = Character->GetCapsuleComponent();
	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	UCameraComponent* Camera = Character->FindComponentByClass<UCameraComponent>();
	USkeletalMeshComponent* Mesh = Character->GetMesh();
	if (!TestNotNull(TEXT("Character capsule exists"), Capsule) ||
		!TestNotNull(TEXT("Character movement exists"), Movement) ||
		!TestNotNull(TEXT("Character camera exists"), Camera) ||
		!TestNotNull(TEXT("Character mesh exists"), Mesh))
	{
		World->DestroyWorld(false);
		return false;
	}

	Character->SetActorScale3D(FVector(1.25f));
	const float StandingHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	const float InitialFeetZ = Character->GetActorLocation().Z - Capsule->GetScaledCapsuleHalfHeight();
	const float InitialCameraZ = Camera->GetComponentLocation().Z;
	const float InitialMeshZ = Mesh->GetComponentLocation().Z;
	TestTrue(TEXT("Scaled standing capsule dimensions are honored"), FMath::IsNearlyEqual(Capsule->GetScaledCapsuleHalfHeight(), StandingHalfHeight * 1.25f));
	TestTrue(TEXT("Walk speed is the initial gait"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 300.0f));
	TestTrue(TEXT("Server accepts run gait"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
	TestTrue(TEXT("Run speed is applied on the server"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 600.0f));
	TestTrue(TEXT("Server accepts crouch"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Crouched));
	TestEqual(TEXT("Crouch state replicates from authoritative property"), Character->GetMovementStance(), EProximaPlayerStance::Crouched);
	const float CrouchedHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	TestTrue(TEXT("Crouch lowers the capsule"), CrouchedHalfHeight < StandingHalfHeight);
	TestTrue(TEXT("Crouch preserves the scaled capsule base"), FMath::IsNearlyEqual(Character->GetActorLocation().Z - Capsule->GetScaledCapsuleHalfHeight(), InitialFeetZ));
	TestTrue(TEXT("Crouch lowers the camera with the capsule"), Camera->GetComponentLocation().Z < InitialCameraZ);
	TestTrue(TEXT("Crouch preserves the mesh world base"), FMath::IsNearlyEqual(Mesh->GetComponentLocation().Z, InitialMeshZ));
	const float CrouchedCameraZ = Camera->GetComponentLocation().Z;
	TestEqual(TEXT("Crouching clears the run gait"), Character->GetMovementGait(), EProximaPlayerGait::Walk);
	TestTrue(TEXT("Crouch uses crouch speed rather than run speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 180.0f));
	TestFalse(TEXT("Run cannot be selected while crouched"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));

	AActor* OverheadBlocker = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("Overhead blocker spawned"), OverheadBlocker))
	{
		World->DestroyWorld(false);
		return false;
	}
	UBoxComponent* BlockerCollision = NewObject<UBoxComponent>(OverheadBlocker);
	OverheadBlocker->AddInstanceComponent(BlockerCollision);
	OverheadBlocker->SetRootComponent(BlockerCollision);
	BlockerCollision->SetBoxExtent(FVector(30.0f, 30.0f, 10.0f));
	BlockerCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	BlockerCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
	BlockerCollision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	BlockerCollision->RegisterComponent();
	OverheadBlocker->SetActorLocation(FVector(0.0f, 0.0f, 85.0f));

	TestFalse(TEXT("Stand-up from crouch is denied under an obstruction"),
		Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));
	TestEqual(TEXT("A denied crouch stand-up retains crouch"), Character->GetMovementStance(), EProximaPlayerStance::Crouched);
	TestTrue(TEXT("Prone transition succeeds beneath the same obstruction"),
		Character->SetMovementStanceOnServer(EProximaPlayerStance::Prone));
	TestEqual(TEXT("Prone stance is applied"), Character->GetMovementStance(), EProximaPlayerStance::Prone);
	const float ProneHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	TestTrue(TEXT("Prone lowers the capsule below crouch height"), ProneHalfHeight < CrouchedHalfHeight);
	TestTrue(TEXT("Prone preserves the scaled capsule base"), FMath::IsNearlyEqual(Character->GetActorLocation().Z - Capsule->GetScaledCapsuleHalfHeight(), InitialFeetZ));
	TestTrue(TEXT("Prone lowers the camera below crouch height"), Camera->GetComponentLocation().Z < CrouchedCameraZ);
	TestTrue(TEXT("Prone preserves the mesh world base"), FMath::IsNearlyEqual(Mesh->GetComponentLocation().Z, InitialMeshZ));
	TestTrue(TEXT("Prone uses crawl speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 100.0f));

	TestFalse(TEXT("Stand-up is denied when the expanded capsule would hit an obstruction"),
		Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));
	TestEqual(TEXT("A denied stand-up keeps prone state"), Character->GetMovementStance(), EProximaPlayerStance::Prone);
	TestTrue(TEXT("A denied stand-up keeps the crawl capsule"), FMath::IsNearlyEqual(Capsule->GetUnscaledCapsuleHalfHeight(), ProneHalfHeight));
	TestTrue(TEXT("A denied stand-up does not move the character"), FMath::IsNearlyEqual(
		Character->GetActorLocation().Z - Capsule->GetScaledCapsuleHalfHeight(), InitialFeetZ));

	OverheadBlocker->Destroy();
	TestTrue(TEXT("Stand-up succeeds after the obstruction is removed"),
		Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));
	TestTrue(TEXT("Stand-up restores the default capsule height"),
		FMath::IsNearlyEqual(Capsule->GetUnscaledCapsuleHalfHeight(), StandingHalfHeight));
	TestTrue(TEXT("Stand-up restores the original capsule base"), FMath::IsNearlyEqual(
		Character->GetActorLocation().Z - Capsule->GetScaledCapsuleHalfHeight(), InitialFeetZ));
	TestTrue(TEXT("Stand-up restores the camera height"), FMath::IsNearlyEqual(Camera->GetComponentLocation().Z, InitialCameraZ));
	TestTrue(TEXT("Stand-up preserves the mesh world base"), FMath::IsNearlyEqual(Mesh->GetComponentLocation().Z, InitialMeshZ));
	TestTrue(TEXT("Standing after crawl returns to walk speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 300.0f));
	TestTrue(TEXT("Run can be requested again after standing"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
	TestTrue(TEXT("Run speed is restored"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 600.0f));
	TestTrue(TEXT("Server accepts walk gait"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Walk));
	TestTrue(TEXT("Walk speed is restored"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 300.0f));

	TestTrue(TEXT("Rapid sequence starts running"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
	TestTrue(TEXT("Rapid sequence enters prone"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Prone));
	TestTrue(TEXT("Prone transition immediately applies crawl speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 100.0f));
	TestEqual(TEXT("Prone transition clears run"), Character->GetMovementGait(), EProximaPlayerGait::Walk);
	TestFalse(TEXT("Rapid run request is rejected while prone"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
	TestTrue(TEXT("Rapid sequence moves from prone to crouch"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Crouched));
	TestTrue(TEXT("Crouch transition immediately applies crouch speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 180.0f));
	TestTrue(TEXT("Rapid sequence stands"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));
	TestTrue(TEXT("Rapid sequence can run again"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
	TestTrue(TEXT("Rapid sequence finishes walking"), Character->SetMovementGaitOnServer(EProximaPlayerGait::Walk));
	TestEqual(TEXT("Rapid sequence leaves standing stance"), Character->GetMovementStance(), EProximaPlayerStance::Standing);
	TestEqual(TEXT("Rapid sequence leaves walking gait"), Character->GetMovementGait(), EProximaPlayerGait::Walk);
	TestTrue(TEXT("Rapid sequence restores standing capsule"), FMath::IsNearlyEqual(Capsule->GetUnscaledCapsuleHalfHeight(), StandingHalfHeight));
	TestTrue(TEXT("Rapid sequence restores walking speed"), FMath::IsNearlyEqual(Movement->MaxWalkSpeed, 300.0f));

	const FProperty* StanceProperty = Character->GetClass()->FindPropertyByName(TEXT("MovementStance"));
	const FProperty* GaitProperty = Character->GetClass()->FindPropertyByName(TEXT("MovementGait"));
	TestNotNull(TEXT("Custom movement component is installed"), Cast<UProximaCharacterMovement>(Movement));
	TestNotNull(TEXT("Replicated stance property exists"), StanceProperty);
	TestNotNull(TEXT("Replicated gait property exists"), GaitProperty);
	if (StanceProperty)
	{
		TestTrue(TEXT("Stance is network replicated"), StanceProperty->HasAnyPropertyFlags(CPF_Net));
	}
	if (GaitProperty)
	{
		TestTrue(TEXT("Gait is network replicated"), GaitProperty->HasAnyPropertyFlags(CPF_Net));
	}
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaMovementPredictionAutomationTest,
	"Proxima.Player.Locomotion.PredictionAndCorrection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaMovementPredictionAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaMovementPredictionTest"), UWorld::InitializationValues()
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
	UProximaCharacterMovement* Movement = Character ? Cast<UProximaCharacterMovement>(Character->GetCharacterMovement()) : nullptr;
	if (!TestNotNull(TEXT("Character created"), Character) || !TestNotNull(TEXT("Custom movement installed"), Movement))
	{
		World->DestroyWorld(false);
		return false;
	}

	uint8 Stance = 0;
	bool bRun = false;
	TestTrue(TEXT("Standing run encodes"), UProximaCharacterMovement::DecodeIntent(
		UProximaCharacterMovement::EncodeIntent(0, true), Stance, bRun));
	TestTrue(TEXT("Run decodes as standing run"), Stance == 0 && bRun);
	TestFalse(TEXT("Prone run is rejected"), UProximaCharacterMovement::DecodeIntent(6, Stance, bRun));
	TestFalse(TEXT("Unknown stance is rejected"), UProximaCharacterMovement::DecodeIntent(3, Stance, bRun));
	TestFalse(TEXT("Unknown intent bits are rejected"), UProximaCharacterMovement::DecodeIntent(8, Stance, bRun));
	TestFalse(TEXT("Unadmitted pawn cannot apply compressed run intent on server"),
		Character->ApplyMovementIntent(EProximaPlayerStance::Standing, EProximaPlayerGait::Run));
	TestEqual(TEXT("Rejected run leaves authoritative gait unchanged"), Character->GetMovementGait(), EProximaPlayerGait::Walk);

	FProximaSavedMove Walk;
	Walk.Intent = UProximaCharacterMovement::EncodeIntent(0, false);
	FSavedMovePtr PronePtr(new FProximaSavedMove());
	FProximaSavedMove* Prone = static_cast<FProximaSavedMove*>(PronePtr.Get());
	Prone->Intent = UProximaCharacterMovement::EncodeIntent(2, false);
	TestTrue(TEXT("Prone intent uses a custom compressed bit"),
		(Prone->GetCompressedFlags() & FSavedMove_Character::FLAG_Custom_1) != 0);
	TestFalse(TEXT("Stance changes cannot be combined away"), Walk.CanCombineWith(PronePtr, Character, 1.0f));
	TestTrue(TEXT("Stance changes are important for retransmission"), Walk.IsImportantMove(PronePtr));
	Movement->UpdateFromCompressedFlags(Prone->GetCompressedFlags());
	TestEqual(TEXT("Compressed stance is restored for replay"), Movement->GetDesiredIntent(), Prone->Intent);
	Movement->RequestRun(true);
	TestEqual(TEXT("Prone cannot request run"), Movement->GetDesiredIntent(), Prone->Intent);
	Movement->RequestStance(0);
	Movement->RequestRun(true);
	TestEqual(TEXT("Rapid stance and gait input retains latest run intent"), Movement->GetDesiredIntent(),
		UProximaCharacterMovement::EncodeIntent(0, true));
	Character->CancelHeldRunInput();
	TestEqual(TEXT("Unpossessed pawn cannot use the local modal hook"), Movement->GetDesiredIntent(),
		UProximaCharacterMovement::EncodeIntent(0, true));
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	if (TestNotNull(TEXT("Local controller created"), Controller))
	{
		Controller->Player = NewObject<ULocalPlayer>(GEngine);
		Controller->Possess(Character);
		Character->CancelHeldRunInput();
		TestEqual(TEXT("Modal takeover cancels held run through movement intent"),
			Movement->GetDesiredIntent(), UProximaCharacterMovement::EncodeIntent(0, false));
		TestTrue(TEXT("Authoritative run can be selected before possession loss"),
			Character->SetMovementGaitOnServer(EProximaPlayerGait::Run));
		Movement->RequestStance(2);
		Controller->UnPossess();
		TestEqual(TEXT("Possession loss clears unconsumed stance intent"),
			Movement->GetDesiredIntent(), UProximaCharacterMovement::EncodeIntent(0, false));
		TestEqual(TEXT("Possession loss clears authoritative run"), Character->GetMovementGait(), EProximaPlayerGait::Walk);
	}

	FProximaClientPredictionData Prediction(*Movement);
	FSavedMovePtr OldMove(new FProximaSavedMove());
	FSavedMovePtr NewMove(new FProximaSavedMove());
	FSavedMovePtr AckedMove(new FProximaSavedMove());
	OldMove->TimeStamp = 1.0f;
	AckedMove->TimeStamp = 2.0f;
	NewMove->TimeStamp = 3.0f;
	Prediction.SavedMoves.Add(OldMove);
	Prediction.SavedMoves.Add(NewMove);
	Prediction.LastAckedMove = AckedMove;
	TestEqual(TEXT("Reordered older correction is rejected"), Prediction.GetSavedMoveIndex(1.0f), INDEX_NONE);
	TestEqual(TEXT("Later unacknowledged move remains eligible"), Prediction.GetSavedMoveIndex(3.0f), 1);

	Movement->CorrectionTimeStamp = 3.0f;
	Movement->CorrectionIntent = UProximaCharacterMovement::EncodeIntent(2, false);
	uint8 Snapshot = 0;
	TestFalse(TEXT("A stale correction cannot read a newer snapshot"), Movement->GetCorrectionSnapshot(1.0f, Snapshot));
	TestTrue(TEXT("Matching correction reads its exact snapshot"), Movement->GetCorrectionSnapshot(3.0f, Snapshot));
	TestEqual(TEXT("Matching correction keeps authoritative stance"), Snapshot, UProximaCharacterMovement::EncodeIntent(2, false));
	FClientAdjustment Adjustment;
	Adjustment.TimeStamp = 3.0f;
	FProximaMoveResponse Response;
	Response.ServerFillResponseData(*Movement, Adjustment);
	TestTrue(TEXT("Matching correction contains a stance snapshot"), Response.bHasIntent);
	FBitWriter Writer(2048, true);
	TestTrue(TEXT("Correction serializes"), Response.Serialize(*Movement, Writer, nullptr));
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FProximaMoveResponse Received;
	TestTrue(TEXT("Correction deserializes"), Received.Serialize(*Movement, Reader, nullptr));
	TestTrue(TEXT("Correction preserves snapshot"), Received.bHasIntent && Received.AuthoritativeIntent == Snapshot);
	Adjustment.TimeStamp = 1.0f;
	Response.ServerFillResponseData(*Movement, Adjustment);
	TestFalse(TEXT("Mismatched timestamp cannot attach a newer snapshot"), Response.bHasIntent);

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaCharacterEliminationAutomationTest,
	"Proxima.Player.Elimination.ReleasesReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCharacterEliminationAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlayerEliminationTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}

	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Character spawned"), Character))
	{
		World->DestroyWorld(false);
		return false;
	}

	UProximaHealthComponent* Health = Character->GetHealthComponent();
	UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	UProximaInventoryComponent* Inventory = Character->GetInventoryComponent();
	UProximaWeaponComponent* Weapon = Character->GetWeaponComponent();
	if (!TestNotNull(TEXT("Health attached"), Health) ||
		!TestNotNull(TEXT("Extraction attached"), Extraction) ||
		!TestNotNull(TEXT("Inventory attached"), Inventory) ||
		!TestNotNull(TEXT("Weapon attached"), Weapon))
	{
		World->DestroyWorld(false);
		return false;
	}

	FProximaParticipantId MissingParticipantId;
	TestFalse(TEXT("An unbound participant cannot become eligible"), Extraction->SetParticipantEligible(true));
	TestFalse(TEXT("An empty identity cannot be bound"), Character->BindRaidParticipantIdentity(MissingParticipantId));
	FProximaParticipantId FixtureParticipantId;
	FixtureParticipantId.Value = TEXT("test-fixture-only");
	TestFalse(TEXT("An identity without a possessed server player context cannot register"), Character->BindRaidParticipantIdentity(FixtureParticipantId));

	APlayerController* Controller = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Player controller spawned"), Controller))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->InitPlayerState();
	Controller->Possess(Character);
	TestTrue(TEXT("Participant bound"), Character->BindRaidParticipantIdentity(FixtureParticipantId));
	AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
	FGuid RaidId;
	if (!TestNotNull(TEXT("Raid game mode exists"), GameMode) || !TestNotNull(TEXT("Raid state exists"), GameState) ||
		!TestTrue(TEXT("Raid ID valid"), GameState->RaidInstanceId.TryToGuid(RaidId)))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("Raid active"), GameMode->ActivateRaid());
	const FGuid WeaponId = FGuid::NewGuid();
	auto AllowedWeapon = FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; });
	auto AllowedShot = FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; });
	TestTrue(TEXT("Raid weapon policies installed"), Character->InstallRaidWeaponPolicies(RaidId, WeaponId, AllowedWeapon, AllowedShot));
	UProximaInventoryContainerComponent* Container = NewObject<UProximaInventoryContainerComponent>(Character);
	Character->AddInstanceComponent(Container);
	Container->RegisterComponent();
	FProximaInventoryItem Ammo;
	Ammo.InstanceId = FGuid::NewGuid();
	Ammo.DefinitionId = TEXT("test.ammo");
	Ammo.Quantity = 3;
	Ammo.RaidInstanceId = RaidId;

	TestTrue(TEXT("Inventory initialized"), Inventory->InitializeInventory(RaidId));
	TestTrue(TEXT("Container initialized"), Container->InitializeContainer(FGuid::NewGuid(), RaidId, Character));
	TestTrue(TEXT("Ammo added"), Container->AddItem(Ammo));
	TestTrue(TEXT("Container registered"), Inventory->RegisterContainer(Container));
	Weapon->RequestReload(FGuid::NewGuid());
	int32 Reserved = 0;
	const FGuid UnconfiguredReservation = FGuid::NewGuid();
	TestTrue(TEXT("Unconfigured weapon does not reserve ammo"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 3, UnconfiguredReservation, Reserved));
	TestTrue(TEXT("Unconfigured check reservation released"), Inventory->ReleaseAmmoReservation(UnconfiguredReservation));
	TestTrue(TEXT("Weapon durable authority verified"), Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
	TestTrue(TEXT("Weapon configured"), Weapon->ConfigureWeapon(RaidId, WeaponId, TEXT("test.weapon"),
		3, 0, 1.0f, 60.0f, Ammo.DefinitionId, EProximaBallisticPolicy::ServerTrace));
	TestTrue(TEXT("Health initialized"), Health->InitializeHealth(10.0f));
	TestFalse(TEXT("Damage without configured limit fails closed"),
		Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 10.0f));

	FFloatProperty* DamageLimit = FindFProperty<FFloatProperty>(UProximaHealthComponent::StaticClass(), TEXT("MaxAcceptedDamage"));
	if (!TestNotNull(TEXT("Damage limit property exists"), DamageLimit))
	{
		World->DestroyWorld(false);
		return false;
	}
	DamageLimit->SetPropertyValue_InContainer(Health, 10.0f);

	UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	if (!TestNotNull(TEXT("Character movement exists"), Movement))
	{
		World->DestroyWorld(false);
		return false;
	}
	Movement->SetMovementMode(MOVE_Flying);
	Movement->Velocity = FVector(100.0f, 0.0f, 0.0f);
	Character->AddMovementInput(FVector::ForwardVector);
	TestFalse(TEXT("Living character accepts movement input"), Character->IsMoveInputIgnored());
	TestFalse(TEXT("Living character has pending movement input"), Character->GetPendingMovementInputVector().IsNearlyZero());
	TestTrue(TEXT("Nonlethal damage accepted"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 1.0f));
	TestTrue(TEXT("Nonlethal damage preserves movement"), Movement->MovementMode == MOVE_Flying);
	TestTrue(TEXT("Nonlethal damage preserves collision"), Character->GetActorEnableCollision());

	Weapon->RequestReload(FGuid::NewGuid());
	TestFalse(TEXT("Reload holds reserve ammo"), Inventory->ReserveAmmo(Ammo.DefinitionId, 3, FGuid::NewGuid(), Reserved));
	TestTrue(TEXT("Lethal server damage accepted"), Health->ApplyDamageTransaction(FGuid::NewGuid(), nullptr, 9.0f));
	TestTrue(TEXT("Character eliminated"), Health->IsEliminated());
	TestTrue(TEXT("Elimination disables authoritative movement"), Movement->MovementMode == MOVE_None);
	TestTrue(TEXT("Elimination stops existing velocity"), Movement->Velocity.IsNearlyZero());
	TestTrue(TEXT("Elimination clears pending movement"), Character->GetPendingMovementInputVector().IsNearlyZero());
	TestTrue(TEXT("Eliminated character ignores movement input"), Character->IsMoveInputIgnored());
	Character->AddMovementInput(FVector::ForwardVector);
	TestTrue(TEXT("New movement input is ignored"), Character->GetPendingMovementInputVector().IsNearlyZero());
	TestFalse(TEXT("Eliminated character no longer blocks collision"), Character->GetActorEnableCollision());
	TestTrue(TEXT("Elimination keeps the controller for raid callbacks"), Character->GetController() == Controller);
	TestTrue(TEXT("Killed outcome still reaches the raid"), Extraction->FinalizedResult.Outcome == EProximaRaidOutcome::Killed);
	const FGuid CheckReservation = FGuid::NewGuid();
	TestTrue(TEXT("Elimination releases reload reservation"), Inventory->ReserveAmmo(Ammo.DefinitionId, 3, CheckReservation, Reserved));
	TestEqual(TEXT("All ammo remains available"), Reserved, 3);
	TestTrue(TEXT("Check reservation released"), Inventory->ReleaseAmmoReservation(CheckReservation));

	Weapon->RequestReload(FGuid::NewGuid());
	const FGuid PostEliminationCheck = FGuid::NewGuid();
	TestTrue(TEXT("Eliminated character cannot reserve ammo through reload"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 3, PostEliminationCheck, Reserved));
	TestEqual(TEXT("Rejected reload leaves ammo available"), Reserved, 3);
	TestTrue(TEXT("No reload committed ammo"),
		Container->GetItems().Num() == 1 && Container->GetItems()[0].Quantity == 3);
	TestTrue(TEXT("Post-elimination check reservation released"), Inventory->ReleaseAmmoReservation(PostEliminationCheck));
	Movement->SetMovementMode(MOVE_Flying);
	Movement->Velocity = FVector(100.0f, 0.0f, 0.0f);
	Character->SetActorEnableCollision(true);
	Character->AddMovementInput(FVector::ForwardVector, 1.0f, true);
	Character->Restart();
	TestTrue(TEXT("Restart re-applies terminal movement restrictions"), Movement->MovementMode == MOVE_None);
	TestTrue(TEXT("Restart clears forced pending input"), Character->GetPendingMovementInputVector().IsNearlyZero());
	TestTrue(TEXT("Restart stops velocity"), Movement->Velocity.IsNearlyZero());
	TestFalse(TEXT("Restart does not restore collision"), Character->GetActorEnableCollision());
	Controller->UnPossess();
	Controller->Possess(Character);
	TestTrue(TEXT("Repossessing does not restore movement"), Movement->MovementMode == MOVE_None);
	TestFalse(TEXT("Repossessing does not restore collision"), Character->GetActorEnableCollision());
	Weapon->RequestReload(FGuid::NewGuid());
	TestTrue(TEXT("Repossessing an eliminated character cannot revive its weapon"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 3, FGuid::NewGuid(), Reserved));

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlayerWeaponInputAutomationTest,
	"Proxima.Player.Weapons.ServerAimAndEligibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerWeaponInputAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlayerWeaponInputTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Character spawned"), Character) || !TestNotNull(TEXT("Controller spawned"), Controller))
	{
		World->DestroyWorld(false);
		return false;
	}
	UProximaWeaponComponent* Weapon = Character->GetWeaponComponent();
	UProximaInventoryComponent* Inventory = Character->GetInventoryComponent();
	UProximaHealthComponent* Health = Character->GetHealthComponent();
	UProximaInventoryContainerComponent* Container = NewObject<UProximaInventoryContainerComponent>(Character);
	Character->AddInstanceComponent(Container);
	Container->RegisterComponent();
	UProximaHitscanComponent* Hitscan = NewObject<UProximaHitscanComponent>(Character);
	Character->AddInstanceComponent(Hitscan);
	Hitscan->RegisterComponent();

	FGuid RaidId;
	AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
	AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
	if (!TestNotNull(TEXT("Raid state exists"), GameState) || !TestNotNull(TEXT("Raid game mode exists"), GameMode) ||
		!TestTrue(TEXT("Raid ID valid"), GameState->RaidInstanceId.TryToGuid(RaidId)))
	{
		World->DestroyWorld(false);
		return false;
	}
	const FGuid WeaponId = FGuid::NewGuid();
	const FName AmmoId(TEXT("test.ammo"));
	FProximaInventoryItem Ammo;
	Ammo.InstanceId = FGuid::NewGuid();
	Ammo.DefinitionId = AmmoId;
	Ammo.Quantity = 2;
	Ammo.RaidInstanceId = RaidId;
	TestTrue(TEXT("Health initialized"), Health->InitializeHealth(10.0f));
	TestTrue(TEXT("Inventory initialized"), Inventory->InitializeInventory(RaidId));
	TestTrue(TEXT("Container initialized"), Container->InitializeContainer(FGuid::NewGuid(), RaidId, Character));
	TestTrue(TEXT("Ammo added"), Container->AddItem(Ammo));
	TestTrue(TEXT("Container registered"), Inventory->RegisterContainer(Container));
	TestTrue(TEXT("Weapon durable authority verified"), Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
	TestTrue(TEXT("Weapon configured"), Weapon->ConfigureWeapon(RaidId, WeaponId, TEXT("test.weapon"),
		3, 1, 1.0f, 1.0f, AmmoId, EProximaBallisticPolicy::ServerTrace));

	int32 AcceptedShots = 0;
	FVector ObservedAim = FVector::ZeroVector;
	auto ShotPolicy = FProximaHitscanShotValidator::CreateLambda([&](const FProximaAcceptedShot& Shot)
	{
		++AcceptedShots;
		ObservedAim = Shot.AimDirection;
		return false;
	});
	auto TargetPolicy = FProximaHitscanTargetValidator::CreateLambda(
		[](const FProximaAcceptedShot&, const AActor*) { return false; });
	TestTrue(TEXT("Test ballistics observer bound"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
		TEXT("test.weapon"), 10.0f, 1.0f, ECC_Visibility, 8, true, true, ShotPolicy, TargetPolicy));

	Weapon->RequestFire(FGuid::NewGuid(), FVector(0, -1, 0));
	TestEqual(TEXT("Unpossessed character cannot fire"), AcceptedShots, 0);
	Controller->InitPlayerState();
	Controller->Possess(Character);
	FProximaParticipantId ParticipantId;
	ParticipantId.Value = TEXT("player-input-test");
	TestTrue(TEXT("Participant bound"), Character->BindRaidParticipantIdentity(ParticipantId));
	TestTrue(TEXT("Raid active"), GameMode->ActivateRaid());
	Controller->SetControlRotation(FRotator(0, 90, 0));
	TestTrue(TEXT("Ordinary validator installed before raid policies"),
		Weapon->SetEligibilityValidator(FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; })));
	Weapon->RequestFire(FGuid::NewGuid(), FVector(0, -1, 0));
	TestEqual(TEXT("Missing required raid policy rejects fire"), AcceptedShots, 0);
	Weapon->RequestReload(FGuid::NewGuid());
	int32 Reserved = 0;
	const FGuid MissingValidatorCheck = FGuid::NewGuid();
	TestTrue(TEXT("Missing raid policy rejects reload without reserving ammo"),
		Inventory->ReserveAmmo(AmmoId, 2, MissingValidatorCheck, Reserved));
	TestTrue(TEXT("Check reservation released"), Inventory->ReleaseAmmoReservation(MissingValidatorCheck));

	bool bEligible = true;
	auto Eligibility = FProximaWeaponEligibilityCheck::CreateLambda([&](const AActor*) { return bEligible; });
	auto ApprovedShot = FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; });
	TestTrue(TEXT("Weapon policy installed"), Character->InstallRaidWeaponPolicies(RaidId, WeaponId, Eligibility, ApprovedShot));
	Character->SetOwner(nullptr);
	Weapon->RequestFire(FGuid::NewGuid(), FVector(0, -1, 0));
	TestEqual(TEXT("Controller without actor ownership cannot fire"), AcceptedShots, 0);
	Character->SetOwner(Controller);
	const FGuid ShotRequest = FGuid::NewGuid();
	Weapon->RequestFire(ShotRequest, FVector(0, -1, 0));
	TestEqual(TEXT("Eligible shot is handed to ballistics once"), AcceptedShots, 1);
	TestTrue(TEXT("Shot uses server controller view instead of supplied aim"), ObservedAim.Equals(FVector(0, 1, 0), 0.001f));
	Weapon->RequestFire(ShotRequest, FVector(0, -1, 0));
	Weapon->RequestFire(ShotRequest, FVector(1, 0, 0));
	TestEqual(TEXT("Repeated and changed-payload request cannot fire twice"), AcceptedShots, 1);

	bEligible = false;
	Weapon->RequestReload(FGuid::NewGuid());
	const FGuid IneligibleCheck = FGuid::NewGuid();
	TestTrue(TEXT("Ineligible character cannot reserve reload ammo"),
		Inventory->ReserveAmmo(AmmoId, 2, IneligibleCheck, Reserved));
	TestTrue(TEXT("Ineligible check reservation released"), Inventory->ReleaseAmmoReservation(IneligibleCheck));
	bEligible = true;
	Weapon->RequestReload(FGuid::NewGuid());
	TestFalse(TEXT("Eligible reload reserves ammo"), Inventory->ReserveAmmo(AmmoId, 2, FGuid::NewGuid(), Reserved));
	bEligible = false;
	World->GetTimerManager().Tick(2.0f);
	TestTrue(TEXT("Eligibility loss before completion releases ammo"),
		Inventory->ReserveAmmo(AmmoId, 2, FGuid::NewGuid(), Reserved));
	TestTrue(TEXT("No ammo was committed"), Container->GetItems().Num() == 1 && Container->GetItems()[0].Quantity == 2);

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlayerRaidWeaponAutomationTest,
	"Proxima.Player.Weapons.RaidMembershipPolicies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerRaidWeaponAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlayerRaidWeaponTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	FGuid RaidId;
	if (!TestNotNull(TEXT("Raid game mode exists"), GameMode) || !TestNotNull(TEXT("Raid state exists"), GameState) ||
		!TestNotNull(TEXT("Character exists"), Character) || !TestNotNull(TEXT("Controller exists"), Controller) ||
		!TestTrue(TEXT("Raid identity exists"), GameState->RaidInstanceId.TryToGuid(RaidId)))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->InitPlayerState();
	if (!TestNotNull(TEXT("Player state exists"), Controller->GetPlayerState<APlayerState>()))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Possess(Character);
	Controller->SetControlRotation(FRotator::ZeroRotator);
	FProximaParticipantId ParticipantId;
	ParticipantId.Value = TEXT("player-weapon-test");
	TestTrue(TEXT("Participant registered"), Character->BindRaidParticipantIdentity(ParticipantId));

	bool bWeaponPolicy = true;
	bool bShotPolicy = true;
	bool bExistingPolicy = true;
	const FGuid WeaponId = FGuid::NewGuid();
	const FGuid TerminalWeaponId = FGuid::NewGuid();
	auto WeaponPolicy = FProximaWeaponEligibilityCheck::CreateLambda([&](const AActor*) { return bWeaponPolicy; });
	auto ShotPolicy = FProximaHitscanShotValidator::CreateLambda([&](const FProximaAcceptedShot&) { return bShotPolicy; });
	FActorSpawnParameters AdditionalSpawnParameters;
	AdditionalSpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AProximaCharacter* TerminalCharacter = World->SpawnActor<AProximaCharacter>(AdditionalSpawnParameters);
	APlayerController* TerminalController = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Second character exists"), TerminalCharacter) ||
		!TestNotNull(TEXT("Second controller exists"), TerminalController))
	{
		World->DestroyWorld(false);
		return false;
	}
	TerminalController->InitPlayerState();
	TerminalController->Possess(TerminalCharacter);
	FProximaParticipantId TerminalParticipantId;
	TerminalParticipantId.Value = TEXT("player-weapon-terminal-test");
	TestTrue(TEXT("Second participant registered"), TerminalCharacter->BindRaidParticipantIdentity(TerminalParticipantId));
	TestTrue(TEXT("Second participant policies installed"), TerminalCharacter->InstallRaidWeaponPolicies(RaidId, TerminalWeaponId, WeaponPolicy, ShotPolicy));
	TestTrue(TEXT("Second participant durable authority verified"), TerminalCharacter->GetWeaponComponent()->SetDurableAmmoAuthorityVerifiedOnServer(true));
	TestTrue(TEXT("Second participant weapon configured"), TerminalCharacter->GetWeaponComponent()->ConfigureWeapon(
		RaidId, TerminalWeaponId, TEXT("test.weapon"), 1, 1, 1.0f, 1.0f, TEXT("test.ammo"), EProximaBallisticPolicy::ServerTrace));
	const FProximaHitscanShotValidator TerminalValidator = TerminalCharacter->MakeRaidShotValidator();
	TestFalse(TEXT("Missing additional weapon policy is rejected"),
		Character->InstallRaidWeaponPolicies(RaidId, WeaponId, FProximaWeaponEligibilityCheck(), ShotPolicy));
	TestFalse(TEXT("Missing additional shot policy is rejected"),
		Character->InstallRaidWeaponPolicies(RaidId, WeaponId, WeaponPolicy, FProximaHitscanShotValidator()));
	TestFalse(TEXT("Shot policy unavailable before setup"), Character->MakeRaidShotValidator().IsBound());
	TestTrue(TEXT("Existing weapon policy installed"), Character->GetWeaponComponent()->SetEligibilityValidator(
		FProximaWeaponEligibilityCheck::CreateLambda([&](const AActor*) { return bExistingPolicy; })));
	TestTrue(TEXT("Approved policies installed"), Character->InstallRaidWeaponPolicies(RaidId, WeaponId, WeaponPolicy, ShotPolicy));
	TestFalse(TEXT("Policies cannot be replaced"), Character->InstallRaidWeaponPolicies(RaidId, WeaponId, WeaponPolicy, ShotPolicy));
	TestFalse(TEXT("Later weapon validator cannot replace existing policy"),
		Character->GetWeaponComponent()->SetEligibilityValidator(FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; })));
	TestTrue(TEXT("Weapon durable authority verified"), Character->GetWeaponComponent()->SetDurableAmmoAuthorityVerifiedOnServer(true));
	TestTrue(TEXT("Weapon configured"), Character->GetWeaponComponent()->ConfigureWeapon(RaidId, WeaponId, TEXT("test.weapon"),
		3, 1, 1.0f, 60.0f, TEXT("test.ammo"), EProximaBallisticPolicy::ServerTrace));
	const FProximaHitscanShotValidator Validator = Character->MakeRaidShotValidator();
	if (!TestTrue(TEXT("Shot validator bound"), Validator.IsBound()))
	{
		World->DestroyWorld(false);
		return false;
	}
	FProximaAcceptedShot Shot;
	Shot.Attacker = Character;
	Shot.RaidInstanceId = RaidId;
	Shot.WeaponInstanceId = WeaponId;
	Shot.AimDirection = FVector(1, 0, 0);
	TestFalse(TEXT("Waiting participant cannot shoot"), Validator.Execute(Shot));
	TestTrue(TEXT("Raid activates"), GameMode->ActivateRaid());
	TestTrue(TEXT("Active participant with approved policies can shoot"), Validator.Execute(Shot));
	FProximaAcceptedShot TerminalShot;
	TerminalShot.Attacker = TerminalCharacter;
	TerminalShot.RaidInstanceId = RaidId;
	TerminalShot.WeaponInstanceId = TerminalWeaponId;
	TerminalShot.AimDirection = TerminalController->GetControlRotation().Vector();
	if (!TestTrue(TEXT("Second participant shot validator bound"), TerminalValidator.IsBound()))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("Second participant is initially active"), TerminalValidator.Execute(TerminalShot));
	TestTrue(TEXT("Second participant finalized while possessed"),
		GameMode->FinalizeParticipantOutcomeById(TerminalParticipantId, EProximaRaidOutcome::Abandoned, TEXT("TestTerminal")));
	TestFalse(TEXT("Finalized possessed participant cannot shoot"), TerminalValidator.Execute(TerminalShot));
	Shot.AimDirection = FVector(0, 1, 0);
	TestFalse(TEXT("Aim differing from server view rejected"), Validator.Execute(Shot));
	Shot.AimDirection = FVector(1, 0, 0);
	Shot.RaidInstanceId = FGuid::NewGuid();
	TestFalse(TEXT("Cross-raid shot rejected"), Validator.Execute(Shot));
	Shot.RaidInstanceId = RaidId;
	Shot.WeaponInstanceId = FGuid::NewGuid();
	TestFalse(TEXT("Cross-weapon shot rejected"), Validator.Execute(Shot));
	Shot.WeaponInstanceId = WeaponId;
	bShotPolicy = false;
	TestFalse(TEXT("Additional shot policy remains mandatory"), Validator.Execute(Shot));
	bShotPolicy = true;
	bWeaponPolicy = false;
	TestFalse(TEXT("Additional equipment policy remains mandatory"), Validator.Execute(Shot));
	bWeaponPolicy = true;
	TestTrue(TEXT("Raid pauses"), GameMode->TransitionRaidPhase(EProximaRaidPhase::Paused));
	TestFalse(TEXT("Paused participant cannot shoot"), Validator.Execute(Shot));
	TestTrue(TEXT("Raid resumes"), GameMode->ActivateRaid());

	UProximaWeaponComponent* Weapon = Character->GetWeaponComponent();
	UProximaInventoryComponent* Inventory = Character->GetInventoryComponent();
	UProximaInventoryContainerComponent* Container = NewObject<UProximaInventoryContainerComponent>(Character);
	Character->AddInstanceComponent(Container);
	Container->RegisterComponent();
	FProximaInventoryItem Ammo;
	Ammo.InstanceId = FGuid::NewGuid();
	Ammo.DefinitionId = TEXT("test.ammo");
	Ammo.Quantity = 2;
	Ammo.RaidInstanceId = RaidId;
	TestTrue(TEXT("Health initialized"), Character->GetHealthComponent()->InitializeHealth(10.0f));
	TestTrue(TEXT("Inventory initialized"), Inventory->InitializeInventory(RaidId));
	TestTrue(TEXT("Container initialized"), Container->InitializeContainer(FGuid::NewGuid(), RaidId, Character));
	TestTrue(TEXT("Ammo added"), Container->AddItem(Ammo));
	TestTrue(TEXT("Container registered"), Inventory->RegisterContainer(Container));
	FIntProperty* LoadedAmmo = FindFProperty<FIntProperty>(UProximaWeaponComponent::StaticClass(), TEXT("LoadedAmmo"));
	if (!TestNotNull(TEXT("Loaded ammo property exists"), LoadedAmmo))
	{
		World->DestroyWorld(false);
		return false;
	}
	Weapon->RequestFire(FGuid::NewGuid(), FVector::ZeroVector);
	TestEqual(TEXT("Missing ballistics cannot consume ammunition"), LoadedAmmo->GetPropertyValue_InContainer(Weapon), 1);
	int32 Reserved = 0;
	bExistingPolicy = false;
	Weapon->RequestReload(FGuid::NewGuid());
	const FGuid ExistingPolicyCheck = FGuid::NewGuid();
	TestTrue(TEXT("Existing policy still gates reload"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 2, ExistingPolicyCheck, Reserved));
	TestTrue(TEXT("Existing policy check reservation released"), Inventory->ReleaseAmmoReservation(ExistingPolicyCheck));
	bExistingPolicy = true;
	bWeaponPolicy = false;
	Weapon->RequestReload(FGuid::NewGuid());
	const FGuid RequiredPolicyCheck = FGuid::NewGuid();
	TestTrue(TEXT("Required policy still gates reload after replacement attempt"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 2, RequiredPolicyCheck, Reserved));
	TestTrue(TEXT("Required policy check reservation released"), Inventory->ReleaseAmmoReservation(RequiredPolicyCheck));
	bWeaponPolicy = true;
	Weapon->RequestReload(FGuid::NewGuid());
	TestFalse(TEXT("Active reload reserves ammo"), Inventory->ReserveAmmo(Ammo.DefinitionId, 2, FGuid::NewGuid(), Reserved));
	TestTrue(TEXT("Raid pauses during reload"), GameMode->TransitionRaidPhase(EProximaRaidPhase::Paused));
	World->GetTimerManager().Tick(61.0f);
	const FGuid PausedCheck = FGuid::NewGuid();
	TestTrue(TEXT("Inactive raid releases reload at completion"),
		Inventory->ReserveAmmo(Ammo.DefinitionId, 2, PausedCheck, Reserved));
	TestTrue(TEXT("Paused check reservation released"), Inventory->ReleaseAmmoReservation(PausedCheck));
	TestTrue(TEXT("Raid resumes after pause"), GameMode->ActivateRaid());
	Weapon->RequestReload(FGuid::NewGuid());
	TestFalse(TEXT("Resumed reload reserves ammo"), Inventory->ReserveAmmo(Ammo.DefinitionId, 2, FGuid::NewGuid(), Reserved));
	Controller->UnPossess();
	TestFalse(TEXT("Unpossessed participant cannot shoot"), Validator.Execute(Shot));
	const FGuid UnpossessedCheck = FGuid::NewGuid();
	TestTrue(TEXT("Unpossession releases pending reload"), Inventory->ReserveAmmo(Ammo.DefinitionId, 2, UnpossessedCheck, Reserved));
	TestEqual(TEXT("All reload ammo remains"), Reserved, 2);
	TestTrue(TEXT("Unpossessed check reservation released"), Inventory->ReleaseAmmoReservation(UnpossessedCheck));
	Controller->Possess(Character);
	TestTrue(TEXT("Repossessed participant remains eligible"), Validator.Execute(Shot));
	Weapon->RequestReload(FGuid::NewGuid());
	TestFalse(TEXT("Repossessed weapon can reload"), Inventory->ReserveAmmo(Ammo.DefinitionId, 2, FGuid::NewGuid(), Reserved));
	Controller->UnPossess();
	const FGuid FinalCheck = FGuid::NewGuid();
	TestTrue(TEXT("Second unpossession releases pending reload"), Inventory->ReserveAmmo(Ammo.DefinitionId, 2, FinalCheck, Reserved));
	TestTrue(TEXT("Final check reservation released"), Inventory->ReleaseAmmoReservation(FinalCheck));
	TestTrue(TEXT("Participant can be finalized after unpossession"),
		GameMode->FinalizeParticipantOutcomeById(ParticipantId, EProximaRaidOutcome::Disconnected, TEXT("TestDisconnect")));
	TestFalse(TEXT("Finalized participant cannot shoot"), Validator.Execute(Shot));

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlayerWeaponIdentityAutomationTest,
	"Proxima.Player.Weapons.MismatchedIdentityFailsClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerWeaponIdentityAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlayerWeaponIdentityTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
	FGuid RaidId;
	if (!TestNotNull(TEXT("Raid authority exists"), GameMode) || !TestNotNull(TEXT("Raid state exists"), GameState) ||
		!TestTrue(TEXT("Raid identity exists"), GameState->RaidInstanceId.TryToGuid(RaidId)))
	{
		World->DestroyWorld(false);
		return false;
	}

	struct FMismatchFixture
	{
		UProximaWeaponComponent* Weapon = nullptr;
		UProximaInventoryComponent* Inventory = nullptr;
		FName AmmoId = TEXT("test.ammo");
	};
	TArray<FMismatchFixture> Fixtures;
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>(SpawnParameters);
		APlayerController* Controller = World->SpawnActor<APlayerController>();
		if (!TestNotNull(TEXT("Character spawned"), Character) || !TestNotNull(TEXT("Controller spawned"), Controller))
		{
			World->DestroyWorld(false);
			return false;
		}
		Controller->InitPlayerState();
		Controller->Possess(Character);
		FProximaParticipantId ParticipantId;
		ParticipantId.Value = FString::Printf(TEXT("identity-fixture-%d"), Index);
		TestTrue(TEXT("Participant bound"), Character->BindRaidParticipantIdentity(ParticipantId));
		const FGuid ApprovedWeaponId = FGuid::NewGuid();
		const FGuid ConfiguredWeaponId = Index == 0 ? ApprovedWeaponId : FGuid::NewGuid();
		const FGuid ConfiguredRaidId = Index == 0 ? FGuid::NewGuid() : RaidId;
		auto WeaponPolicy = FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; });
		auto ShotPolicy = FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return false; });
		auto TargetPolicy = FProximaHitscanTargetValidator::CreateLambda([](const FProximaAcceptedShot&, const AActor*) { return false; });
		TestTrue(TEXT("Approved identity policy installed"),
			Character->InstallRaidWeaponPolicies(RaidId, ApprovedWeaponId, WeaponPolicy, ShotPolicy));
		UProximaWeaponComponent* Weapon = Character->GetWeaponComponent();
		TestTrue(TEXT("Mismatched weapon durable authority verified"), Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
		TestTrue(TEXT("Mismatched weapon configuration installed"), Weapon->ConfigureWeapon(ConfiguredRaidId, ConfiguredWeaponId,
			TEXT("test.weapon"), 3, 1, 1.0f, 60.0f, TEXT("test.ammo"), EProximaBallisticPolicy::ServerTrace));
		TestTrue(TEXT("Health initialized"), Character->GetHealthComponent()->InitializeHealth(10.0f));
		UProximaInventoryComponent* Inventory = Character->GetInventoryComponent();
		UProximaInventoryContainerComponent* Container = NewObject<UProximaInventoryContainerComponent>(Character);
		Character->AddInstanceComponent(Container);
		Container->RegisterComponent();
		FProximaInventoryItem Ammo;
		Ammo.InstanceId = FGuid::NewGuid();
		Ammo.DefinitionId = TEXT("test.ammo");
		Ammo.Quantity = 2;
		Ammo.RaidInstanceId = RaidId;
		TestTrue(TEXT("Inventory initialized"), Inventory->InitializeInventory(RaidId));
		TestTrue(TEXT("Container initialized"), Container->InitializeContainer(FGuid::NewGuid(), RaidId, Character));
		TestTrue(TEXT("Ammo added"), Container->AddItem(Ammo));
		TestTrue(TEXT("Container registered"), Inventory->RegisterContainer(Container));
		UProximaHitscanComponent* Hitscan = NewObject<UProximaHitscanComponent>(Character);
		Character->AddInstanceComponent(Hitscan);
		Hitscan->RegisterComponent();
		TestTrue(TEXT("Matching downstream consumer installed"), Hitscan->ConfigureHitscan(Weapon, ConfiguredRaidId,
			ConfiguredWeaponId, TEXT("test.weapon"), 10.0f, 1.0f, ECC_Visibility, 8, true, true, ShotPolicy, TargetPolicy));
		FMismatchFixture Fixture;
		Fixture.Weapon = Weapon;
		Fixture.Inventory = Inventory;
		Fixtures.Add(Fixture);
	}
	TestTrue(TEXT("Raid activates"), GameMode->ActivateRaid());
	FIntProperty* LoadedAmmo = FindFProperty<FIntProperty>(UProximaWeaponComponent::StaticClass(), TEXT("LoadedAmmo"));
	if (!TestNotNull(TEXT("Loaded ammo property exists"), LoadedAmmo))
	{
		World->DestroyWorld(false);
		return false;
	}
	for (int32 Index = 0; Index < Fixtures.Num(); ++Index)
	{
		FMismatchFixture& Fixture = Fixtures[Index];
		Fixture.Weapon->RequestFire(FGuid::NewGuid(), FVector::ZeroVector);
		TestEqual(Index == 0 ? TEXT("Wrong raid cannot consume loaded ammo") : TEXT("Wrong weapon cannot consume loaded ammo"),
			LoadedAmmo->GetPropertyValue_InContainer(Fixture.Weapon), 1);
		Fixture.Weapon->RequestReload(FGuid::NewGuid());
		int32 Reserved = 0;
		TestTrue(Index == 0 ? TEXT("Wrong raid cannot reserve reload ammo") : TEXT("Wrong weapon cannot reserve reload ammo"),
			Fixture.Inventory->ReserveAmmo(Fixture.AmmoId, 2, FGuid::NewGuid(), Reserved));
		TestEqual(TEXT("All reserve ammo remains"), Reserved, 2);
	}

	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaTrustedViewOriginAutomationTest,
	"Proxima.Player.Camera.TrustedOriginClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaTrustedViewOriginAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaTrustedViewOriginTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Loot = World->SpawnActor<AProximaLootSource>();
	if (!TestNotNull(TEXT("Character spawned"), Character) || !TestNotNull(TEXT("Loot spawned"), Loot))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("Player capsule participates in movement queries"), Character->GetCapsuleComponent()->IsQueryCollisionEnabled());
	TestEqual(TEXT("Player capsule blocks NPC pawn collision"),
		Character->GetCapsuleComponent()->GetCollisionResponseToChannel(ECC_Pawn), ECR_Block);
	Loot->SetActorLocation(Character->GetActorLocation());
	FVector Origin;
	TestTrue(TEXT("Native loot sphere is ignored for view clearance even on initial overlap"),
		Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Native loot query sphere does not block authoritative spawn placement"),
		Character->HasSafeAuthoritativePlacement());
	UCapsuleComponent* PlayerCapsule = Character->GetCapsuleComponent();
	PlayerCapsule->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Ignore);
	TestFalse(TEXT("Placement rejects a capsule configured to pass through civilian collision"),
		Character->HasSafeAuthoritativePlacement());
	PlayerCapsule->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Block);
	AActor* Occupant = World->SpawnActor<AActor>();
	if (TestNotNull(TEXT("Placement blocker spawned"), Occupant))
	{
		USphereComponent* OccupantCollision = NewObject<USphereComponent>(Occupant);
		Occupant->AddInstanceComponent(OccupantCollision);
		Occupant->SetRootComponent(OccupantCollision);
		OccupantCollision->InitSphereRadius(34.0f);
		OccupantCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		OccupantCollision->SetCollisionObjectType(ECC_WorldDynamic);
		OccupantCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
		OccupantCollision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		OccupantCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		OccupantCollision->RegisterComponent();
		Occupant->SetActorLocation(Character->GetActorLocation());
		const FVector OriginalPosition = Character->GetActorLocation();
		TestFalse(TEXT("Civilian-style blocking sphere rejects overlapping spawn"),
			Character->HasSafeAuthoritativePlacement());
		TestTrue(TEXT("Rejected placement never teleports player"), Character->GetActorLocation().Equals(OriginalPosition));
		const FVector RemoteDestination = OriginalPosition + FVector(500.0f, 0.0f, 0.0f);
		Occupant->SetActorLocation(RemoteDestination);
		TestTrue(TEXT("Current position is safe after the occupant leaves"), Character->HasSafeAuthoritativePlacement());
		TestFalse(TEXT("Exact teleport destination overlapping a civilian is rejected before moving"),
			Character->HasSafeAuthoritativePlacementAt(RemoteDestination, PlayerCapsule->GetComponentQuat()));
		TestTrue(TEXT("Teleport preflight leaves the player at the original position"),
			Character->GetActorLocation().Equals(OriginalPosition));
		TestTrue(TEXT("An unblocked exact destination passes preflight"),
			Character->HasSafeAuthoritativePlacementAt(OriginalPosition + FVector(0.0f, 500.0f, 0.0f),
				PlayerCapsule->GetComponentQuat()));
		TestFalse(TEXT("A tilted capsule pose is rejected"),
			Character->HasSafeAuthoritativePlacementAt(OriginalPosition, FRotator(30.0f, 0.0f, 0.0f).Quaternion()));
		Occupant->SetActorLocation(OriginalPosition);
		OccupantCollision->SetCollisionObjectType(ECC_WorldStatic);
		TestFalse(TEXT("World obstruction rejects overlapping spawn"), Character->HasSafeAuthoritativePlacement());
		Occupant->Destroy();
		TestTrue(TEXT("Placement is accepted after obstruction is removed"), Character->HasSafeAuthoritativePlacement());
	}
	FMinimalViewInfo CameraView;
	Character->CalcCamera(0.0f, CameraView);
	TestTrue(TEXT("Rendered player camera uses the trusted view origin"), CameraView.Location.Equals(Origin, KINDA_SMALL_NUMBER));
	const float StandingZ = Origin.Z;
	TestTrue(TEXT("Standing view is above capsule center"), StandingZ > Character->GetActorLocation().Z);
	TestTrue(TEXT("Crouching succeeds"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Crouched));
	TestTrue(TEXT("Crouched view resolves"), Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Crouch lowers resolved view"), Origin.Z < StandingZ);
	const float CrouchedZ = Origin.Z;
	TestTrue(TEXT("Prone succeeds"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Prone));
	TestTrue(TEXT("Prone view resolves"), Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Prone lowers resolved view"), Origin.Z < CrouchedZ);
	TestTrue(TEXT("Standing succeeds"), Character->SetMovementStanceOnServer(EProximaPlayerStance::Standing));

	UBoxComponent* Occluder = NewObject<UBoxComponent>(Loot);
	Loot->AddInstanceComponent(Occluder);
	Occluder->SetupAttachment(Loot->GetRootComponent());
	Occluder->SetBoxExtent(FVector(20.0f, 20.0f, 5.0f));
	Occluder->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Occluder->SetCollisionResponseToAllChannels(ECR_Ignore);
	Occluder->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Occluder->RegisterComponent();
	Occluder->SetWorldLocation(Character->GetActorLocation() + FVector(0.0f, 0.0f, 40.0f));
	TestTrue(TEXT("Visibility-only obstruction clamps view"), Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Other components on a loot actor are not ignored"), Origin.Z < StandingZ - 10.0f);
	Occluder->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
	Occluder->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	TestTrue(TEXT("Camera-only obstruction clamps view"), Character->ResolveTrustedViewOrigin(Origin));
	TestTrue(TEXT("Camera-only obstruction limits eye height"), Origin.Z < StandingZ - 10.0f);
	Occluder->SetWorldLocation(Character->GetActorLocation());
	TestFalse(TEXT("Non-loot-sphere start penetration fails closed"), Character->ResolveTrustedViewOrigin(Origin));
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	APlayerCameraManager* Manager = World->SpawnActor<APlayerCameraManager>();
	if (TestNotNull(TEXT("Local controller spawned"), Controller) && TestNotNull(TEXT("Camera manager spawned"), Manager))
	{
		Controller->Player = NewObject<ULocalPlayer>(GEngine);
		Controller->PlayerCameraManager = Manager;
		Controller->Possess(Character);
		Character->CalcCamera(0.0f, CameraView);
		TestTrue(TEXT("Invalid view requests an opaque local camera fade"), Character->ObstructedViewFadeManager.Get() == Manager);
		Occluder->SetWorldLocation(Character->GetActorLocation() + FVector(0.0f, 0.0f, 200.0f));
		Character->CalcCamera(0.0f, CameraView);
		TestFalse(TEXT("Clear view releases the obstruction fade"), Character->ObstructedViewFadeManager.IsValid());
		Controller->UnPossess();
		Controller->Player = nullptr;
	}
	World->DestroyWorld(false);

	UWorld* NoPhysicsWorld = ProximaAutomation::CreateTestWorld(TEXT("ProximaViewWithoutPhysics"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (TestNotNull(TEXT("No-physics world created"), NoPhysicsWorld))
	{
		NoPhysicsWorld->InitializeActorsForPlay(FURL());
		NoPhysicsWorld->BeginPlay();
		AProximaCharacter* NoPhysicsCharacter = NoPhysicsWorld->SpawnActor<AProximaCharacter>();
		if (TestNotNull(TEXT("No-physics character spawned"), NoPhysicsCharacter))
		{
			TestFalse(TEXT("Missing collision scene fails closed"), NoPhysicsCharacter->ResolveTrustedViewOrigin(Origin));
			TestFalse(TEXT("Missing collision scene rejects authoritative placement"),
				NoPhysicsCharacter->HasSafeAuthoritativePlacement());
			TestFalse(TEXT("Missing collision scene rejects a stance transition"),
				NoPhysicsCharacter->SetMovementStanceOnServer(EProximaPlayerStance::Crouched));
			TestEqual(TEXT("Rejected stance transition preserves stance"),
				NoPhysicsCharacter->GetMovementStance(), EProximaPlayerStance::Standing);
		}
		NoPhysicsWorld->DestroyWorld(false);
	}
	return true;
}

#endif
