#if WITH_DEV_AUTOMATION_TESTS

#include "Ballistics/ProximaHitscanComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/URL.h"
#include "Engine/World.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"
#include "Weapons/ProximaWeaponComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaCharacterEliminationAutomationTest,
	"Proxima.Player.Elimination.ReleasesReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCharacterEliminationAutomationTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaPlayerEliminationTest"));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}

	World->InitializeNewWorld(UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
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
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaPlayerWeaponInputTest"));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeNewWorld(UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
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
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaPlayerRaidWeaponTest"));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeNewWorld(UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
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
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaPlayerWeaponIdentityTest"));
	if (!TestNotNull(TEXT("Test world created"), World))
	{
		return false;
	}
	World->InitializeNewWorld(UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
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

#endif
