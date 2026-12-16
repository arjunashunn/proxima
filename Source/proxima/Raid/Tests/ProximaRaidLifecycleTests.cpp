#if WITH_DEV_AUTOMATION_TESTS

#include "Combat/ProximaHealthComponent.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Interaction/ProximaInteractable.h"
#include "Loot/ProximaLootSource.h"
#include "GameFramework/WorldSettings.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"
#include "Player/ProximaCharacter.h"
#include "UI/ProximaFrontEndHUD.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

namespace
{
	struct FScopedRaidClosureWorld
	{
		UWorld* World = nullptr;

		bool Initialize(const FName WorldName)
		{
			World = ProximaAutomation::CreateTestWorld(WorldName, UWorld::InitializationValues()
				.AllowAudioPlayback(false)
				.RequiresHitProxies(false)
				.CreatePhysicsScene(true)
				.CreateNavigation(false)
				.CreateAISystem(false)
				.ShouldSimulatePhysics(false)
				.SetTransactional(false));
			if (!World)
			{
				return false;
			}


			UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
			if (!GameInstance)
			{
				return false;
			}

			World->SetGameInstance(GameInstance);
			World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
			World->SetGameMode(FURL());
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			return true;
		}

		~FScopedRaidClosureWorld()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		AProximaCharacter* SpawnParticipant(const FString& Identity, const bool bBindIdentity = true)
		{
			if (!World)
			{
				return nullptr;
			}

			APlayerController* Controller = World->SpawnActor<APlayerController>();
			AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
			if (!Controller || !Character)
			{
				return nullptr;
			}

			Controller->Player = NewObject<ULocalPlayer>(GEngine);
			Controller->InitPlayerState();
			if (!Controller->GetPlayerState<APlayerState>())
			{
				return nullptr;
			}

			Controller->Possess(Character);
			if (!bBindIdentity)
			{
				return Character;
			}

			FProximaParticipantId ParticipantId;
			ParticipantId.Value = Identity;
			return Character->BindRaidParticipantIdentity(ParticipantId) ? Character : nullptr;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidNativeClassDefaultsTest,
	"Proxima.Raid.Configuration.NativeClassDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidNativeClassDefaultsTest::RunTest(const FString& Parameters)
{
	const AProximaGameMode* GameModeDefaults = GetDefault<AProximaGameMode>();
	TestNotNull(TEXT("Raid game mode defaults exist"), GameModeDefaults);
	if (!GameModeDefaults)
	{
		return false;
	}

	TestTrue(TEXT("Raid game mode spawns the native Proxima character"),
		GameModeDefaults->DefaultPawnClass == AProximaCharacter::StaticClass());
	TestTrue(TEXT("Raid game mode uses the native raid HUD"),
		GameModeDefaults->HUDClass == AProximaFrontEndHUD::StaticClass());
	TestTrue(TEXT("Raid game mode uses its native replicated game state"),
		GameModeDefaults->GameStateClass == AProximaGameState::StaticClass());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaProviderReadinessResetTest,
	"Proxima.Raid.Provider.ReadinessResetsWithRaidAndPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaProviderReadinessResetTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaProviderReadinessWorld"))) return false;
	AProximaGameState* State = TestWorld.World->GetGameState<AProximaGameState>();
	if (!TestNotNull(TEXT("Authoritative game state"), State)) return false;
	FProximaRaidId First;
	First.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	State->SetAuthoritativeRaidState(First, EProximaRaidPhase::Active, 1);
	FProximaProviderReadiness Ready;
	Ready.Status = EProximaProviderReadiness::Available;
	Ready.RaidInstanceId = First.Value;
	Ready.ProviderId = TEXT("provider.test");
	Ready.DisplayName = TEXT("Iven Daro");
	State->SetAuthoritativeProviderReadiness(Ready);
	TestEqual(TEXT("Active provider ID is exposed"), State->GetActiveProviderId(), FString(TEXT("provider.test")));
	TestEqual(TEXT("Active provider display name is exposed"), State->GetActiveProviderDisplayName(), FString(TEXT("Iven Daro")));
	State->SetAuthoritativeCivilianHarmAlert(true, TEXT("SECURITY ALERT: Civilian harmed"));
	TestTrue(TEXT("Civilian harm alert activates"), State->IsCivilianHarmAlertActive());
	Ready.Status = EProximaProviderReadiness::Eliminated;
	State->SetAuthoritativeProviderReadiness(Ready);
	TestTrue(TEXT("Eliminated provider status replicates"),
		State->GetProviderReadinessStatus() == EProximaProviderReadiness::Eliminated);
	State->SetAuthoritativeRaidState(First, EProximaRaidPhase::Closing, 2);
	TestTrue(TEXT("Closing resets readiness to unknown"),
		State->ProviderReadiness.Status == EProximaProviderReadiness::Unknown);
	State->SetAuthoritativeProviderReadiness(Ready);
	FProximaRaidId Second;
	Second.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	State->SetAuthoritativeRaidState(Second, EProximaRaidPhase::Active, 1);
	TestTrue(TEXT("A new raid cannot inherit old availability or civilian harm alert"),
		State->ProviderReadiness.Status == EProximaProviderReadiness::Unknown &&
		State->ProviderReadiness.RaidInstanceId.IsEmpty() &&
		State->GetActiveProviderId().IsEmpty() &&
		State->GetActiveProviderDisplayName().IsEmpty() &&
		!State->IsCivilianHarmAlertActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLootRegistryReservationTest,
	"Proxima.Raid.Loot.AtomicRegistryReservation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLootRegistryReservationTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaLootRegistryReservationWorld"))) return false;
	AProximaGameMode* Mode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* State = TestWorld.World->GetGameState<AProximaGameState>();
	FGuid RaidId;
	if (!Mode || !State || !State->RaidInstanceId.TryToGuid(RaidId)) return false;
	const FGuid Existing = FGuid::NewGuid();
	const FGuid Fresh = FGuid::NewGuid();
	TestTrue(TEXT("Prior committed ID is registered"), Mode->RegisterLootInstanceOnServer(RaidId, Existing));
	FGuid Reservation;
	TestFalse(TEXT("Late conflict rejects an entire batch"),
		Mode->ReserveLootInstancesOnServer(RaidId, { Fresh, Existing }, Reservation));
	TestFalse(TEXT("Rejected batch produces no rollback token"), Reservation.IsValid());
	TestTrue(TEXT("Earlier batch ID was not poisoned by the later conflict"),
		Mode->RegisterLootInstanceOnServer(RaidId, Fresh));
	const FGuid First = FGuid::NewGuid();
	const FGuid Second = FGuid::NewGuid();
	TestTrue(TEXT("Distinct IDs reserve atomically"),
		Mode->ReserveLootInstancesOnServer(RaidId, { First, Second }, Reservation));
	TestTrue(TEXT("Failed source can roll back its own reservation"),
		Mode->RollbackLootInstanceReservationOnServer(Reservation));
	TestFalse(TEXT("Rollback token cannot be reused"), Mode->RollbackLootInstanceReservationOnServer(Reservation));
	TestTrue(TEXT("Rolled-back first ID is available"), Mode->RegisterLootInstanceOnServer(RaidId, First));
	TestTrue(TEXT("Rolled-back second ID is available"), Mode->RegisterLootInstanceOnServer(RaidId, Second));
	TestFalse(TEXT("Rollback never unregisters an older committed ID"),
		Mode->RegisterLootInstanceOnServer(RaidId, Existing));
	const FGuid Committed = FGuid::NewGuid();
	TestTrue(TEXT("New source reserves its item"),
		Mode->ReserveLootInstancesOnServer(RaidId, { Committed }, Reservation));
	TestTrue(TEXT("Successful source commits its reservation"),
		Mode->CommitLootInstanceReservationOnServer(Reservation));
	TestFalse(TEXT("Committed reservation cannot be rolled back"),
		Mode->RollbackLootInstanceReservationOnServer(Reservation));
	TestFalse(TEXT("Committed item identity remains globally unique"),
		Mode->RegisterLootInstanceOnServer(RaidId, Committed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaCatalogExtractionMarkerTest,
	"Proxima.Raid.Catalog.ExtractionMarkersRejectWrongClassDuplicates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCatalogExtractionMarkerTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	FProximaRaidRuntimeCatalog Catalog;
	FString Failure;
	if (!TestWorld.Initialize(TEXT("ProximaExtractionCatalogWorld")) ||
		!FProximaRaidRuntimeCatalog::Load(Catalog, Failure) || Catalog.Extractions.IsEmpty()) return false;
	const FName MapId = Catalog.Extractions[0].MapId;
	TArray<AProximaExtractionZone*> Zones;
	for (const FProximaCatalogExtraction& Entry : Catalog.Extractions)
	{
		if (Entry.MapId != MapId) continue;
		AProximaExtractionZone* Zone = TestWorld.World->SpawnActor<AProximaExtractionZone>();
		if (!Zone) return false;
		Zone->Tags = {FName(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString())),
			FName(*FString::Printf(TEXT("ShipMarker.%s"), *Entry.MarkerId.ToString()))};
		Zone->EndpointId.Value = Entry.EndpointId;
		Zone->ZoneRadius = Entry.Radius;
		Zone->HoldDurationSeconds = Entry.HoldSeconds;
		Zone->TriggerVolume->SetSphereRadius(Entry.Radius);
		Zones.Add(Zone);
	}
	TestTrue(TEXT("Authoritative catalog enables only matching authored zones"),
		Catalog.ConfigureExtractionEndpoints(TestWorld.World, MapId, Failure));
	for (AProximaExtractionZone* Zone : Zones) Zone->SetAvailable(false);
	AActor* WrongClassMarker = TestWorld.World->SpawnActor<AActor>();
	if (!WrongClassMarker) return false;
	WrongClassMarker->Tags = Zones[0]->Tags;
	TestFalse(TEXT("Same marker tags on a non-zone actor make the binding ambiguous"),
		Catalog.ConfigureExtractionEndpoints(TestWorld.World, MapId, Failure));
	TestFalse(TEXT("Validation failure does not partly enable another endpoint"), Zones.Last()->bAvailable);
	TestFalse(TEXT("A failed revalidation revokes the old actor approval"),
		Catalog.IsConfiguredExtractionZone(MapId, Zones[0]));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidTrustedBootstrapTest,
	"Proxima.Raid.Lifecycle.TrustedParticipantBootstrap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidTrustedBootstrapTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidTrustedBootstrapWorld")))
	{
		AddError(TEXT("Could not initialize the transient raid test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaCharacter* Character = TestWorld.SpawnParticipant(TEXT("auth-issued-participant"), false);
	TestNotNull(TEXT("Raid game mode exists"), GameMode);
	TestNotNull(TEXT("Raid game state exists"), GameState);
	TestNotNull(TEXT("Possessed character has no pre-assigned identity"), Character);
	if (!GameMode || !GameState || !Character)
	{
		return false;
	}

	TestNull(TEXT("Bootstrap is not exposed as a reflected client-callable function"),
		AProximaGameMode::StaticClass()->FindFunctionByName(FName(TEXT("BootstrapAuthenticatedParticipant"))));
	GameMode->LootInteractionRangeCm = 250;
	GameMode->LootRequestBurstCapacity = 6;
	GameMode->LootRequestsPerSecond = 3;

	FProximaParticipantId AuthenticatedParticipantId;
	AuthenticatedParticipantId.Value = TEXT("auth-issued-participant");
	FGuid RaidInstanceId;
	const FGuid WeaponInstanceId = FGuid::NewGuid();
	TestTrue(TEXT("Raid instance ID is available to server policy injection"),
		GameState->RaidInstanceId.TryToGuid(RaidInstanceId));

	bool bAdmissionApproved = false;
	bool bExtractionApproved = false;
	const FString ExpectedParticipantId = AuthenticatedParticipantId.Value;
	FProximaRaidParticipantAdmissionPolicy AdmissionPolicy = FProximaRaidParticipantAdmissionPolicy::CreateLambda(
		[&bAdmissionApproved, ExpectedParticipantId](const FProximaRaidId& RaidId, const FProximaParticipantId& ParticipantId)
		{
			return bAdmissionApproved && RaidId.IsValid() && ParticipantId.Value == ExpectedParticipantId;
		});
	FProximaWeaponEligibilityCheck WeaponPolicy = FProximaWeaponEligibilityCheck::CreateLambda(
		[](const AActor*) { return true; });
	FProximaHitscanShotValidator ShotPolicy = FProximaHitscanShotValidator::CreateLambda(
		[](const FProximaAcceptedShot&) { return true; });
	FProximaExtractionEligibilityCheck ExtractionPolicy = FProximaExtractionEligibilityCheck::CreateLambda(
		[&bExtractionApproved](const APawn* Pawn, const AProximaExtractionZone* Zone)
		{
			return bExtractionApproved && IsValid(Pawn) && IsValid(Zone);
		});

	bAdmissionApproved = true;
	TestFalse(TEXT("Bootstrap fails closed when the current map has no configured extraction endpoint"),
		GameMode->BootstrapAuthenticatedParticipant(Character, AuthenticatedParticipantId, WeaponInstanceId,
			AdmissionPolicy, WeaponPolicy, ShotPolicy, ExtractionPolicy));
	TestFalse(TEXT("A map without an extraction endpoint cannot activate the raid"), GameMode->ActivateRaid());

	const FTransform ZoneTransform(FRotator::ZeroRotator, Character->GetActorLocation());
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), ZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("A server-authored extraction endpoint is created"), Zone);
	if (!Zone || !Zone->TriggerVolume)
	{
		return false;
	}

	Zone->EndpointId.Value = TEXT("trusted-bootstrap-exit");
	Zone->ZoneRadius = 300.0f;
	Zone->HoldDurationSeconds = 10.0f;
	Zone->FinishSpawning(ZoneTransform);
	Zone->SetAvailable(true);

	bAdmissionApproved = false;
	FProximaParticipantId MissingParticipantId;
	TestFalse(TEXT("Bootstrap rejects a missing authenticated identity"),
		GameMode->BootstrapAuthenticatedParticipant(Character, MissingParticipantId, WeaponInstanceId,
			AdmissionPolicy, WeaponPolicy, ShotPolicy, ExtractionPolicy));
	TestFalse(TEXT("Unauthorised participant admission is rejected"),
		GameMode->BootstrapAuthenticatedParticipant(Character, AuthenticatedParticipantId, WeaponInstanceId,
			AdmissionPolicy, WeaponPolicy, ShotPolicy, ExtractionPolicy));
	TestFalse(TEXT("Raid cannot activate when admission is denied"), GameMode->ActivateRaid());

	bAdmissionApproved = true;
	TestFalse(TEXT("Missing weapon and shot policies reject composition"),
		GameMode->BootstrapAuthenticatedParticipant(Character, AuthenticatedParticipantId, WeaponInstanceId,
			AdmissionPolicy, FProximaWeaponEligibilityCheck(), FProximaHitscanShotValidator(), ExtractionPolicy));
	TestFalse(TEXT("Missing extraction policy rejects composition before participant registration"),
		GameMode->BootstrapAuthenticatedParticipant(Character, AuthenticatedParticipantId, WeaponInstanceId,
			AdmissionPolicy, WeaponPolicy, ShotPolicy, FProximaExtractionEligibilityCheck()));
	TestFalse(TEXT("Missing extraction policy leaves the raid without an eligible participant"), GameMode->ActivateRaid());

	FProximaLootItemDefinition BootstrapLootDefinition;
	BootstrapLootDefinition.DefinitionId = TEXT("test.bootstrap-loot");
	BootstrapLootDefinition.MaxStackQuantity = 2;
	GameMode->LootItemDefinitions.Add(BootstrapLootDefinition);

	TestTrue(TEXT("Authenticated identity and all approved server policies compose the participant"),
		GameMode->BootstrapAuthenticatedParticipant(Character, AuthenticatedParticipantId, WeaponInstanceId,
			AdmissionPolicy, WeaponPolicy, ShotPolicy, ExtractionPolicy));
	TestTrue(TEXT("Raid activation follows successful participant composition"), GameMode->ActivateRaid());
	TestTrue(TEXT("Composed participant health policy is initialized"),
		Character->GetHealthComponent()->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f));
	TestTrue(TEXT("Composed participant is recognized by server raid membership"), GameMode->IsActiveParticipant(Character));
	TestTrue(TEXT("Character exposes its installed server shot policy while active"),
		Character->MakeRaidShotValidator().IsBound());
	FGuid PrimaryDestinationId;
	TestTrue(TEXT("Participant bootstrap initializes the inventory and primary destination"),
		Character->GetInventoryComponent()->ResolvePrimaryDestinationOnServer(PrimaryDestinationId));
	TestTrue(TEXT("Loot interaction receives a validated server range and request budget"),
		Character->GetInteractionComponent()->HasValidLootInteractionConfigurationOnServer());
	TestEqual(TEXT("Participant destination capacity is configured"), Character->GetRaidInventoryDestination()->GetMaxItemSlots(),
		GameMode->ParticipantInventoryMaxItemSlots);

	AProximaLootSource* LootSource = TestWorld.World->SpawnActor<AProximaLootSource>();
	TestNotNull(TEXT("Bootstrap test loot source exists"), LootSource);
	if (!LootSource)
	{
		return false;
	}
	FProximaInventoryItem LootItem;
	LootItem.InstanceId = FGuid::NewGuid();
	LootItem.DefinitionId = BootstrapLootDefinition.DefinitionId;
	LootItem.Quantity = 1;
	LootItem.RaidInstanceId = RaidInstanceId;
	LootItem.ProvenanceSource = TEXT("test.bootstrap-placement");
	TestTrue(TEXT("GameMode binds source access and approves configured item"),
		LootSource->InitializeLootOnServer(LootItem));

	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	Interaction->SynchronizeAuthoritySession();
	TestTrue(TEXT("Composed participant receives an authority interaction session"),
		Interaction->InteractionSessionId.IsValid());
	Interaction->ServerRequestLootSearch_Implementation(LootSource, Interaction->InteractionSessionId, 1);
	TestTrue(TEXT("Composed request and access validators authorize current search"),
		Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(LootSource)));
	const FGuid LootSnapshotId = Interaction->SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(LootSource));
	const FGuid TakeOperationId = FGuid::NewGuid();
	Interaction->ServerRequestLootTake_Implementation(LootSource, LootItem.InstanceId, LootSnapshotId,
		TakeOperationId, Interaction->InteractionSessionId, 2);
	TestEqual(TEXT("Composed transfer validator moves loot to the bootstrapped destination"),
		Character->GetRaidInventoryDestination()->GetItems().Num(), 1);
	TestEqual(TEXT("Successful composed take consumes its source"), LootSource->Contents->GetItems().Num(), 0);

	Zone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("Composed participant is inside the configured extraction endpoint"), Zone->IsActorInside(Character));

	UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	TestNotNull(TEXT("Composed character has extraction state"), Extraction);
	if (!Extraction)
	{
		return false;
	}

	Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Injected extraction policy vetoes an otherwise valid endpoint"),
		Extraction->ExtractionState == EProximaExtractionState::Cancelled);
	TestTrue(TEXT("Rejected endpoint policy cannot create extraction success"),
		Extraction->FinalizedResult.Outcome != EProximaRaidOutcome::Extracted);

	bExtractionApproved = true;
	Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Approved extraction policy allows a valid server-checked request"),
		Extraction->ExtractionState == EProximaExtractionState::Starting);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaExtractionInteractionTest,
	"Proxima.Raid.Extraction.AuthoritativeInteraction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaExtractionInteractionTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaExtractionInteractionWorld"))) return false;
	AProximaGameState* State = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaCharacter* Character = TestWorld.SpawnParticipant(TEXT("extraction-test"), false);
	if (!State || !Character) return false;
	UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	UProximaHealthComponent* Health = Character->FindComponentByClass<UProximaHealthComponent>();
	UProximaInteractionComponent* Interaction = Character->FindComponentByClass<UProximaInteractionComponent>();
	if (!Extraction || !Health || !Interaction) return false;

	const FTransform Transform(FRotator::ZeroRotator, Character->GetActorLocation() + FVector(100, 0, 0));
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Zone) return false;
	Zone->EndpointId.Value = TEXT("test.exit");
	Zone->ZoneRadius = 250.0f;
	Zone->HoldDurationSeconds = 8.0f;
	Zone->FinishSpawning(Transform);
	Zone->SetAvailable(true);
	Zone->TriggerVolume->UpdateOverlaps();
	TestFalse(TEXT("Unregistered participant cannot start extraction"),
		IProximaInteractable::Execute_Interact(Zone, Character));

	TestTrue(TEXT("Test range is configured"), Interaction->ConfigureLootInteractionOnServer(250.0f, 4.0f, 2.0f));
	bool bPolicyApproved = true;
	TestTrue(TEXT("Injected endpoint policy is installed before identity"),
		Extraction->InstallExtractionEligibilityPolicyOnServer(FProximaExtractionEligibilityCheck::CreateLambda(
			[Zone, &bPolicyApproved](const APawn*, const AProximaExtractionZone* Candidate)
			{ return bPolicyApproved && Candidate == Zone; })));
	FProximaParticipantId Participant;
	Participant.Value = TEXT("extraction-test");
	State->RaidPhase = EProximaRaidPhase::WaitingPlayers;
	TestTrue(TEXT("Test participant binds"), Extraction->BindParticipantIdentity(Participant));
	TestTrue(TEXT("Test participant registers"), Extraction->SetParticipantEligible(true));
	State->RaidPhase = EProximaRaidPhase::Active;
	TestFalse(TEXT("Uninitialized health cannot authorize extraction"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	TestTrue(TEXT("Test health policy initialized"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f));
	TestTrue(TEXT("Configured zone overlaps the participant"), Zone->IsActorInside(Character));
	bPolicyApproved = false;
	TestFalse(TEXT("Injected endpoint policy can veto interaction"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	bPolicyApproved = true;
	Zone->SetActorLocation(Character->GetActorLocation() + FVector(500, 0, 0));
	Zone->TriggerVolume->UpdateOverlaps();
	TestFalse(TEXT("Distant endpoint cannot be activated"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	Zone->SetActorLocation(Transform.GetLocation());
	Zone->TriggerVolume->UpdateOverlaps();

	AActor* Blocker = TestWorld.World->SpawnActor<AActor>();
	if (!Blocker) return false;
	UBoxComponent* Collision = NewObject<UBoxComponent>(Blocker);
	Blocker->SetRootComponent(Collision);
	Collision->SetBoxExtent(FVector(5, 100, 200));
	Collision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
	Collision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Collision->RegisterComponent();
	Blocker->SetActorLocation(Character->GetActorLocation() + FVector(50, 0, 0));
	TestFalse(TEXT("A wall blocks server extraction interaction"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	Blocker->Destroy();

	TestTrue(TEXT("Authorized interaction starts the server hold"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	TestTrue(TEXT("Interaction acknowledges Starting, not completion"),
		Extraction->ExtractionState == EProximaExtractionState::Starting);
	Extraction->AdvanceOnServer();
	TestTrue(TEXT("Server advances to Holding"), Extraction->ExtractionState == EProximaExtractionState::Holding);
	TestTrue(TEXT("Interacting again cancels the same hold"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	TestTrue(TEXT("Cancellation is authoritative"), Extraction->ExtractionState == EProximaExtractionState::Cancelled);
	TestTrue(TEXT("A cancelled pre-settlement attempt can start again"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	Zone->SetAvailable(false);
	Extraction->AdvanceOnServer();
	TestTrue(TEXT("Loss of endpoint availability cancels the hold"),
		Extraction->ExtractionState == EProximaExtractionState::Cancelled);
	Zone->SetAvailable(true);
	Extraction->ExtractionState = EProximaExtractionState::Settling;
	Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Direct RPC cannot replace an uncertain settlement"),
		Extraction->ExtractionState == EProximaExtractionState::Settling);
	TestFalse(TEXT("Interaction cannot replace an uncertain settlement"),
		IProximaInteractable::Execute_Interact(Zone, Character));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaTravelFailureScopeTest,
	"Proxima.Raid.Travel.PreservesUncertainAdmissionIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaTravelFailureScopeTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld First, Other;
	if (!First.Initialize(TEXT("ProximaTravelFailureWorld")) ||
		!Other.Initialize(TEXT("ProximaOtherTravelFailureWorld"))) return false;
	UProximaGameApiSubsystem* Api = NewObject<UProximaGameApiSubsystem>(First.World->GetGameInstance());
	if (!Api) return false;
	const FName MapId(TEXT("ship_maintenance_bay"));
	Api->SetLocalRaidTravelContext(MapId);
	FString Original, After;
	TestTrue(TEXT("Travel identity is established"), Api->GetLocalRaidAdmissionIdempotencyKey(MapId, Original));
	Api->HandleTravelFailure(Other.World, static_cast<ETravelFailure::Type>(0), TEXT("other world"));
	TestTrue(TEXT("Other world failure preserves identity"), Api->GetLocalRaidAdmissionIdempotencyKey(MapId, After));
	TestEqual(TEXT("Other world retains the same key"), After, Original);
	Api->HandleTravelFailure(First.World, static_cast<ETravelFailure::Type>(0), TEXT("uncorrelated failure"));
	TestTrue(TEXT("Uncorrelated same-world failure keeps admission pending"),
		Api->GetLocalRaidAdmissionIdempotencyKey(MapId, After));
	TestEqual(TEXT("Ambiguous failure cannot remint the key"), After, Original);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLocalRaidStartupTimeoutTest,
	"Proxima.Raid.Startup.TimeoutFencesLateWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLocalRaidStartupTimeoutTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld Scope;
	if (!Scope.Initialize(TEXT("ProximaStartupTimeoutWorld"))) return false;
	AProximaGameMode* Mode = Scope.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* State = Scope.World->GetGameState<AProximaGameState>();
	if (!TestNotNull(TEXT("Game mode"), Mode) || !TestNotNull(TEXT("Game state"), State)) return false;

	State->FrontendMode = EProximaFrontendMode::AdmissionPending;
	State->RaidPhase = EProximaRaidPhase::WaitingPlayers;
	Mode->bLocalRaidStartupFlowStarted = true;
	Mode->bServiceAdmissionConfirmed = true;
	const FGuid RaidId = FGuid::NewGuid();
	Mode->ServiceAdmittedRaidInstanceId.Value = RaidId.ToString(EGuidFormats::DigitsLower);
	Mode->ServiceAdmittedParticipantId.Value = TEXT("participant");
	Mode->ServiceAdmittedMapId = FName(TEXT("ship_maintenance_bay"));
	Mode->ServiceAdmissionId = TEXT("admission");
	AProximaCharacter* Character = Scope.SpawnParticipant(TEXT("participant"), false);
	AProximaCharacter* OtherCharacter = Scope.SpawnParticipant(TEXT("other"), false);
	if (!Character || !OtherCharacter) return false;
	UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	if (!Extraction) return false;
	Mode->LocalRaidStartupCharacter = Character;
	Mode->RegisteredParticipants.Add(Mode->ServiceAdmittedParticipantId.Value, Extraction);
	int32 Completions = 0;
	bool bReportedSuccess = true;
	Mode->LocalRaidStartupCompletion = FProximaLocalRaidStartupCompletion::CreateLambda(
		[Mode, &Completions, &bReportedSuccess](bool bSuccess, const FProximaParticipantId& Participant, const FString&)
		{
			++Completions;
			bReportedSuccess = bSuccess;
			Mode->FinishLocalRaidStartup(true, Participant, FString());
		});
	TestTrue(TEXT("Matching world-loot work is initially authorized"),
		Mode->IsLocalRaidStartupPendingForWorldLoot(Mode->ServiceAdmittedMapId, RaidId,
			Mode->ServiceAdmittedParticipantId, Mode->ServiceAdmissionId));
	TestFalse(TEXT("Wrong admission cannot publish world loot"),
		Mode->IsLocalRaidStartupPendingForWorldLoot(Mode->ServiceAdmittedMapId, RaidId,
			Mode->ServiceAdmittedParticipantId, TEXT("other")));
	Mode->bServiceAdmissionConfirmed = false;
	TestTrue(TEXT("Consumed bootstrap policy retains validated world-loot identity"),
		Mode->IsLocalRaidStartupPendingForWorldLoot(Mode->ServiceAdmittedMapId, RaidId,
			Mode->ServiceAdmittedParticipantId, Mode->ServiceAdmissionId));
	TestTrue(TEXT("Witness is the registered startup participant"),
		Mode->IsPendingLocalRaidStartupParticipant(Character, Mode->ServiceAdmittedParticipantId));
	TestFalse(TEXT("Another possessed pawn cannot witness this admission"),
		Mode->IsPendingLocalRaidStartupParticipant(OtherCharacter, Mode->ServiceAdmittedParticipantId));
	Mode->HandleLocalStartupTimeout();
	TestEqual(TEXT("Timeout completes exactly once even under reentry"), Completions, 1);
	TestFalse(TEXT("Timeout reports failure"), bReportedSuccess);
	TestTrue(TEXT("Timeout rejects the frontend"), State->FrontendMode == EProximaFrontendMode::Rejected);
	TestTrue(TEXT("Timeout keeps the raid waiting"), State->RaidPhase == EProximaRaidPhase::WaitingPlayers);
	TestTrue(TEXT("Committed admission evidence remains"),
		Mode->ServiceAdmittedRaidInstanceId.Value == RaidId.ToString(EGuidFormats::DigitsLower) &&
		Mode->ServiceAdmissionId == TEXT("admission"));
	TestFalse(TEXT("Late inventory callback may not proceed"), Mode->CanContinueLocalRaidStartup());
	TestFalse(TEXT("Timed-out participant cannot witness world loot"),
		Mode->IsPendingLocalRaidStartupParticipant(Character, Mode->ServiceAdmittedParticipantId));
	TestFalse(TEXT("Late world-loot work may not publish"),
		Mode->IsLocalRaidStartupPendingForWorldLoot(Mode->ServiceAdmittedMapId, RaidId,
			Mode->ServiceAdmittedParticipantId, Mode->ServiceAdmissionId));
	Mode->FinishLocalRaidStartup(true, Mode->ServiceAdmittedParticipantId, FString());
	Mode->HandleLocalStartupTimeout();
	TestEqual(TEXT("Late completion and repeated timeout are ignored"), Completions, 1);
	TestFalse(TEXT("Timed-out raid cannot activate"), Mode->ActivateRaid());
	TestFalse(TEXT("Unactivated admission cannot be aborted"), Mode->AbortRaid());
	TestTrue(TEXT("Late completion cannot change rejection"), State->FrontendMode == EProximaFrontendMode::Rejected);

	FScopedRaidClosureWorld BeforeStart;
	if (!BeforeStart.Initialize(TEXT("ProximaStartupPossessionTimeoutWorld"))) return false;
	AProximaGameMode* WaitingMode = BeforeStart.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* WaitingState = BeforeStart.World->GetGameState<AProximaGameState>();
	if (!WaitingMode || !WaitingState) return false;
	WaitingState->FrontendMode = EProximaFrontendMode::AdmissionPending;
	WaitingState->RaidPhase = EProximaRaidPhase::WaitingPlayers;
	WaitingMode->HandleLocalStartupTimeout();
	FString Failure;
	int32 RejectedAttempts = 0;
	TestFalse(TEXT("Possession arriving after timeout cannot start admission"),
		WaitingMode->StartLocalRaidForParticipant(nullptr, NAME_None,
			FProximaLocalRaidStartupCompletion::CreateLambda(
				[&RejectedAttempts](bool, const FProximaParticipantId&, const FString&) { ++RejectedAttempts; }), Failure));
	TestEqual(TEXT("Rejected attempt completes once"), RejectedAttempts, 1);
	TestTrue(TEXT("Possession timeout stays rejected"), WaitingState->FrontendMode == EProximaFrontendMode::Rejected);

	FScopedRaidClosureWorld Completed;
	if (!Completed.Initialize(TEXT("ProximaStartupCompletedWorld"))) return false;
	AProximaGameMode* CompletedMode = Completed.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* CompletedState = Completed.World->GetGameState<AProximaGameState>();
	if (!CompletedMode || !CompletedState) return false;
	CompletedMode->bLocalRaidStartupFlowStarted = true;
	CompletedState->RaidPhase = EProximaRaidPhase::Active;
	CompletedState->FrontendMode = EProximaFrontendMode::Raid;
	int32 SuccessCompletions = 0;
	CompletedMode->LocalRaidStartupCompletion = FProximaLocalRaidStartupCompletion::CreateLambda(
		[&SuccessCompletions](bool bSuccess, const FProximaParticipantId&, const FString&)
		{ if (bSuccess) ++SuccessCompletions; });
	CompletedMode->FinishLocalRaidStartup(true, FProximaParticipantId(), FString());
	CompletedMode->HandleLocalStartupTimeout();
	TestEqual(TEXT("Completed startup remains completed once"), SuccessCompletions, 1);
	TestTrue(TEXT("Late timeout cannot reject an active raid"),
		CompletedState->FrontendMode == EProximaFrontendMode::Raid &&
		CompletedState->RaidPhase == EProximaRaidPhase::Active && !CompletedMode->bLocalRaidStartupTimedOut);

	FScopedRaidClosureWorld Ending;
	if (!Ending.Initialize(TEXT("ProximaStartupWorldEnd"))) return false;
	AProximaGameMode* EndingMode = Ending.World->GetAuthGameMode<AProximaGameMode>();
	if (!EndingMode) return false;
	EndingMode->bLocalRaidStartupFlowStarted = true;
	int32 EndCompletions = 0;
	bool bEndSucceeded = true;
	EndingMode->LocalRaidStartupCompletion = FProximaLocalRaidStartupCompletion::CreateLambda(
		[&EndCompletions, &bEndSucceeded](bool bSuccess, const FProximaParticipantId&, const FString&)
		{ ++EndCompletions; bEndSucceeded = bSuccess; });
	Ending.World->DestroyWorld(false);
	Ending.World = nullptr;
	TestEqual(TEXT("World teardown completes pending startup once"), EndCompletions, 1);
	TestFalse(TEXT("World teardown reports failure"), bEndSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidLifecycleTest, "Proxima.Raid.Lifecycle.TerminalFinalizationGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidLifecycleTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("An empty raid cannot complete vacuously"), AProximaGameMode::CanFinalizeRaid(0, 0));
	TestFalse(TEXT("A participant without a result keeps the raid open"), AProximaGameMode::CanFinalizeRaid(1, 0));
	TestFalse(TEXT("A partially finalized roster keeps the raid open"), AProximaGameMode::CanFinalizeRaid(2, 1));
	TestTrue(TEXT("A fully finalized non-empty roster can complete"), AProximaGameMode::CanFinalizeRaid(2, 2));
	TestFalse(TEXT("Result count cannot exceed roster size"), AProximaGameMode::CanFinalizeRaid(1, 2));

	TestTrue(TEXT("Active raids may enter closing"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Closing));
	TestFalse(TEXT("Active raids cannot skip directly to complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Complete));
	TestTrue(TEXT("Only closing raids may complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Closing, EProximaRaidPhase::Complete));
	TestFalse(TEXT("Terminal raids cannot transition again"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Complete, EProximaRaidPhase::Active));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidClosingFinalizationTest,
	"Proxima.Raid.Lifecycle.ClosingFinalizesUnresolvedParticipants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidClosingFinalizationTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidClosingFinalizationWorld")))
	{
		AddError(TEXT("Could not initialize the transient raid test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	auto SpawnExtractableParticipant = [&TestWorld](const FString& Identity) -> AProximaCharacter*
	{
		AProximaCharacter* Character = TestWorld.SpawnParticipant(Identity, false);
		if (!Character)
		{
			return nullptr;
		}
		UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
		UProximaHealthComponent* Health = Character->GetHealthComponent();
		UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
		if (!Extraction || !Health || !Interaction ||
			!Extraction->InstallExtractionEligibilityPolicyOnServer(
				FProximaExtractionEligibilityCheck::CreateLambda(
					[](const APawn*, const AProximaExtractionZone*) { return true; })) ||
			!Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f) ||
			!Interaction->ConfigureLootInteractionOnServer(350.0f, 6.0f, 3.0f))
		{
			return nullptr;
		}
		FProximaParticipantId ParticipantId;
		ParticipantId.Value = Identity;
		return Character->BindRaidParticipantIdentity(ParticipantId) ? Character : nullptr;
	};
	AProximaCharacter* ExtractedCharacter = SpawnExtractableParticipant(TEXT("closing-extracted-participant"));
	AProximaCharacter* ExtractingCharacter = SpawnExtractableParticipant(TEXT("closing-extracting-participant"));
	AProximaCharacter* UnresolvedCharacter = TestWorld.SpawnParticipant(TEXT("closing-unresolved-participant"));
	TestNotNull(TEXT("Raid game mode exists"), GameMode);
	TestNotNull(TEXT("Raid game state exists"), GameState);
	TestNotNull(TEXT("Previously extracted participant registers with an explicit identity"), ExtractedCharacter);
	TestNotNull(TEXT("Participant with an incomplete hold registers with an explicit identity"), ExtractingCharacter);
	TestNotNull(TEXT("Unresolved participant registers with an explicit identity"), UnresolvedCharacter);
	if (!GameMode || !GameState || !ExtractedCharacter || !ExtractingCharacter || !UnresolvedCharacter)
	{
		return false;
	}

	UProximaExtractionComponent* ExtractedParticipant = ExtractedCharacter->FindComponentByClass<UProximaExtractionComponent>();
	UProximaExtractionComponent* ExtractingParticipant = ExtractingCharacter->FindComponentByClass<UProximaExtractionComponent>();
	UProximaExtractionComponent* UnresolvedParticipant = UnresolvedCharacter->FindComponentByClass<UProximaExtractionComponent>();
	TestNotNull(TEXT("Previously extracted participant has extraction state"), ExtractedParticipant);
	TestNotNull(TEXT("First participant has extraction state"), ExtractingParticipant);
	TestNotNull(TEXT("Second participant has extraction state"), UnresolvedParticipant);
	if (!ExtractedParticipant || !ExtractingParticipant || !UnresolvedParticipant)
	{
		return false;
	}

	TestTrue(TEXT("Registered participant allows raid activation"), GameMode->ActivateRaid());

	const FTransform CompletedZoneTransform(FRotator::ZeroRotator, ExtractedCharacter->GetActorLocation());
	AProximaExtractionZone* CompletedZone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), CompletedZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("Completed extraction endpoint is created"), CompletedZone);
	if (!CompletedZone || !CompletedZone->TriggerVolume)
	{
		return false;
	}

	CompletedZone->EndpointId.Value = TEXT("completed-test-exit");
	CompletedZone->ZoneRadius = 300.0f;
	CompletedZone->HoldDurationSeconds = 0.01f;
	CompletedZone->FinishSpawning(CompletedZoneTransform);
	CompletedZone->SetAvailable(true);
	CompletedZone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("Previously extracted participant is inside the endpoint"), CompletedZone->IsActorInside(ExtractedCharacter));
	ExtractedParticipant->ServerRequestBeginExtraction(CompletedZone);
	TestWorld.World->Tick(LEVELTICK_All, 0.01f);
	TestWorld.World->Tick(LEVELTICK_All, 0.02f);
	TestTrue(TEXT("Extraction cannot finalize without a durable service receipt"),
		ExtractedParticipant->ExtractionState != EProximaExtractionState::Complete);
	TestTrue(TEXT("Raid remains active while other participants are unresolved"),
		GameState->RaidPhase == EProximaRaidPhase::Active);

	const FTransform ZoneTransform(FRotator::ZeroRotator, ExtractingCharacter->GetActorLocation());
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), ZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("Incomplete extraction endpoint is created"), Zone);
	if (!Zone || !Zone->TriggerVolume)
	{
		return false;
	}

	Zone->EndpointId.Value = TEXT("closing-test-exit");
	Zone->ZoneRadius = 300.0f;
	Zone->HoldDurationSeconds = 10.0f;
	Zone->FinishSpawning(ZoneTransform);
	Zone->SetAvailable(true);
	Zone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("Participant is inside the extraction endpoint"), Zone->IsActorInside(ExtractingCharacter));
	ExtractingParticipant->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Extraction hold starts"), ExtractingParticipant->ExtractionState == EProximaExtractionState::Starting);
	TestWorld.World->Tick(LEVELTICK_All, 0.01f);
	TestTrue(TEXT("Extraction is still incomplete while holding"), ExtractingParticipant->ExtractionState == EProximaExtractionState::Holding);

	AddExpectedError(TEXT("durable loss service/map binding unavailable"), EAutomationExpectedErrorFlags::Contains, 0);
	TestFalse(TEXT("Normal closing cannot finalize unresolved losses without durable receipts"), GameMode->BeginRaidClosing());
	TestTrue(TEXT("Raid remains closing while settlement is unconfirmed"), GameState->RaidPhase == EProximaRaidPhase::Closing);
	TestTrue(TEXT("Closing cancels an incomplete extraction hold"),
		ExtractingParticipant->ExtractionState == EProximaExtractionState::Cancelled);
	TestTrue(TEXT("Cancellation identifies normal raid closure"), ExtractingParticipant->CancellationReason == TEXT("RaidClosed"));
	TestFalse(TEXT("Unconfirmed extraction does not become a finalized result"),
		ExtractedParticipant->FinalizedResult.ParticipantId.IsValid());
	TestFalse(TEXT("Incomplete extraction does not fabricate abandonment settlement"),
		ExtractingParticipant->FinalizedResult.ParticipantId.IsValid());
	TestFalse(TEXT("Unresolved participant does not receive a fabricated terminal result"),
		UnresolvedParticipant->FinalizedResult.ParticipantId.IsValid());
	TestEqual(TEXT("No terminal results exist without committed receipts"), GameState->FinalizedRaidResults.Num(), 0);

	const int32 ClosedSequence = GameState->RaidSequence;
	TestFalse(TEXT("Repeated close still waits for durable settlement"), GameMode->BeginRaidClosing());
	TestFalse(TEXT("Transitioning to Closing cannot bypass durable finalization"),
		GameMode->TransitionRaidPhase(EProximaRaidPhase::Closing));
	TestEqual(TEXT("Repeated close does not fabricate results"), GameState->FinalizedRaidResults.Num(), 0);
	TestEqual(TEXT("Repeated close does not advance the terminal lifecycle"), GameState->RaidSequence, ClosedSequence);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidAbortOutcomeTest,
	"Proxima.Raid.Lifecycle.AbortUsesAbortOutcome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidAbortOutcomeTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidAbortOutcomeWorld")))
	{
		AddError(TEXT("Could not initialize the transient raid test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaCharacter* Character = TestWorld.SpawnParticipant(TEXT("abort-test-participant"));
	TestNotNull(TEXT("Raid game mode exists"), GameMode);
	TestNotNull(TEXT("Raid game state exists"), GameState);
	TestNotNull(TEXT("Participant registers with an explicit identity"), Character);
	if (!GameMode || !GameState || !Character)
	{
		return false;
	}

	TestTrue(TEXT("Registered participant allows raid activation"), GameMode->ActivateRaid());
	TestFalse(TEXT("Abort cannot invent an unsupported durable loss policy"), GameMode->AbortRaid());
	TestTrue(TEXT("Raid remains closing until abort settlement policy exists"),
		GameState->RaidPhase == EProximaRaidPhase::Closing);
	TestEqual(TEXT("Abort does not fabricate participant settlement"), GameState->FinalizedRaidResults.Num(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidResultPrivacyTest, "Proxima.Raid.Security.ParticipantResultsNotGloballyReflected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidResultPrivacyTest::RunTest(const FString& Parameters)
{
	const FArrayProperty* GlobalResults = FindFProperty<FArrayProperty>(AProximaGameState::StaticClass(), TEXT("FinalizedRaidResults"));
	TestNull(TEXT("Participant results are not reflected on the globally replicated GameState"), GlobalResults);
	return true;
}
#endif
