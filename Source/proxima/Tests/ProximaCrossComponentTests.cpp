#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardComponent.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "UObject/UnrealType.h"
#include "Weapons/ProximaWeaponComponent.h"

namespace
{
	struct FCrossComponentTestWorld
	{
		UWorld* World = nullptr;

		bool Initialize(const FName Name)
		{
			World = ProximaAutomation::CreateTestWorld(Name, UWorld::InitializationValues()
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
			World->SetGameInstance(GameInstance);
			World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
			World->SetGameMode(FURL());
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			return true;
		}

		~FCrossComponentTestWorld()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		AProximaCharacter* SpawnActivePlayer(APlayerController*& OutController, const TCHAR* ParticipantName)
		{
			AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
			AProximaCharacter* Player = World ? World->SpawnActor<AProximaCharacter>() : nullptr;
			OutController = World ? World->SpawnActor<APlayerController>() : nullptr;
			if (!GameMode || !Player || !OutController)
			{
				return nullptr;
			}

			OutController->InitPlayerState();
			APlayerState* PlayerState = OutController->GetPlayerState<APlayerState>();
			if (!PlayerState)
			{
				return nullptr;
			}
			PlayerState->SetPlayerId(1);
			OutController->Possess(Player);

			FProximaParticipantId ParticipantId;
			ParticipantId.Value = ParticipantName;
			if (!Player->BindRaidParticipantIdentity(ParticipantId) ||
				!Player->GetHealthComponent()->InitializeHealth(100.0f) ||
				!GameMode->ActivateRaid())
			{
				return nullptr;
			}
			return Player;
		}

		template <typename T>
		T* AddComponent(AActor* Owner)
		{
			T* Component = NewObject<T>(Owner);
			Owner->AddInstanceComponent(Component);
			Component->RegisterComponent();
			return Component;
		}
	};

	FProximaGuardActorConfig MakeValidGuardConfig(const FGuid RaidId)
	{
		FProximaGuardActorConfig Config;
		Config.RaidId = RaidId;
		Config.WeaponId = FGuid::NewGuid();
		Config.WeaponDefinition = TEXT("GuardWeapon");
		Config.AmmoDefinition = TEXT("GuardAmmo");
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaUnconfiguredGuardIntegrationTest,
	"Proxima.CrossComponent.RaidGuardPlayer.UnconfiguredGuardFailsClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaUnconfiguredGuardIntegrationTest::RunTest(const FString& Parameters)
{
	FCrossComponentTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaUnconfiguredGuardIntegrationTest")))
	{
		AddError(TEXT("Could not initialize test world"));
		return false;
	}

	AProximaGameState* Raid = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	APlayerController* Controller = nullptr;
	AProximaCharacter* Player = TestWorld.SpawnActivePlayer(Controller, TEXT("UnconfiguredGuardPlayer"));
	AProximaGuardActor* Guard = TestWorld.World->SpawnActor<AProximaGuardActor>();
	if (!TestNotNull(TEXT("Raid state exists"), Raid) || !TestNotNull(TEXT("Game mode exists"), GameMode) ||
		!TestNotNull(TEXT("Active participant exists"), Player) || !TestNotNull(TEXT("Controller exists"), Controller) ||
		!TestNotNull(TEXT("Guard exists"), Guard))
	{
		return false;
	}

	FGuid RaidId;
	if (!TestTrue(TEXT("Raid identity is valid"), Raid->RaidInstanceId.TryToGuid(RaidId)))
	{
		return false;
	}
	TestTrue(TEXT("Raid is active"), Raid->RaidPhase == EProximaRaidPhase::Active);
	TestFalse(TEXT("Well-formed guard config without trusted policies is rejected"),
		Guard->ConfigureGuard(MakeValidGuardConfig(RaidId), FProximaGuardActorPolicies()));
	TestFalse(TEXT("Guard remains unconfigured"), Guard->IsGuardConfigured());
	TestTrue(TEXT("Guard health is available for behavior evaluation"),
		Guard->GetGuardHealthComponent()->InitializeGuardHealth(10.0f, 10.0f));

	const float HealthBefore = Player->GetHealthComponent()->GetHealth();
	for (int32 Tick = 0; Tick < 3; ++Tick)
	{
		Guard->GetGuardComponent()->TickComponent(0.1f, LEVELTICK_All, nullptr);
	}

	TestTrue(TEXT("Unconfigured guard remains inactive"),
		Guard->GetGuardComponent()->GetGuardState() == EProximaGuardState::Inactive);
	TestFalse(TEXT("Unconfigured guard cannot raise a player warning"),
		Player->GetThreatWarningComponent()->IsThreatWarningActive());
	TestEqual(TEXT("Unconfigured guard cannot damage an active participant"),
		Player->GetHealthComponent()->GetHealth(), HealthBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidWeaponReplayIntegrationTest,
	"Proxima.CrossComponent.RaidPlayerWeapon.ReplayedShotDoesNotConsumeTwice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidWeaponReplayIntegrationTest::RunTest(const FString& Parameters)
{
	FCrossComponentTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidWeaponReplayIntegrationTest")))
	{
		AddError(TEXT("Could not initialize test world"));
		return false;
	}

	APlayerController* Controller = nullptr;
	AProximaCharacter* Player = TestWorld.SpawnActivePlayer(Controller, TEXT("ReplayTestPlayer"));
	AProximaGameState* Raid = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	if (!TestNotNull(TEXT("Active player exists"), Player) || !TestNotNull(TEXT("Controller exists"), Controller) ||
		!TestNotNull(TEXT("Raid state exists"), Raid) || !TestNotNull(TEXT("Game mode exists"), GameMode))
	{
		return false;
	}

	FGuid RaidId;
	if (!TestTrue(TEXT("Raid identity is valid"), Raid->RaidInstanceId.TryToGuid(RaidId)))
	{
		return false;
	}
	const FGuid WeaponId = FGuid::NewGuid();
	Controller->SetControlRotation(FRotator::ZeroRotator);
	TestTrue(TEXT("Player is an active raid participant"), GameMode->IsActiveParticipant(Player));
	TestTrue(TEXT("Raid weapon policies are installed"), Player->InstallRaidWeaponPolicies(RaidId, WeaponId,
		FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; }),
		FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; })));

	UProximaWeaponComponent* Weapon = Player->GetWeaponComponent();
	UProximaHitscanComponent* Hitscan = TestWorld.AddComponent<UProximaHitscanComponent>(Player);
	if (!TestNotNull(TEXT("Player weapon exists"), Weapon) || !TestNotNull(TEXT("Hitscan resolver exists"), Hitscan))
	{
		return false;
	}
	TestTrue(TEXT("Weapon durable authority verified"), Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
	TestTrue(TEXT("Weapon is configured for the current raid"), Weapon->ConfigureWeapon(RaidId, WeaponId,
		TEXT("TestRifle"), 3, 2, 0.1f, 1.0f, TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
	TestTrue(TEXT("Hitscan is bound to the configured weapon"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
		TEXT("TestRifle"), 200.0f, 3.0f, ECC_Visibility, 8, true, true, Player->MakeRaidShotValidator(),
		FProximaHitscanTargetValidator::CreateLambda(
			[GameMode](const FProximaAcceptedShot&, const AActor* Target)
			{
				return IsValid(Target) && GameMode->IsActiveParticipant(Cast<APawn>(Target));
			})));

	int32 ResolvedShots = 0;
	EProximaHitscanResult LastHitscanResult = EProximaHitscanResult::Rejected;
	Hitscan->OnHitscanResolved.AddLambda([&ResolvedShots, &LastHitscanResult](const FGuid&, EProximaHitscanResult Result)
	{
		++ResolvedShots;
		LastHitscanResult = Result;
	});

	FIntProperty* LoadedAmmo = FindFProperty<FIntProperty>(UProximaWeaponComponent::StaticClass(), TEXT("LoadedAmmo"));
	FInt64Property* ServerSequence = FindFProperty<FInt64Property>(UProximaWeaponComponent::StaticClass(), TEXT("ServerSequence"));
	if (!TestNotNull(TEXT("Loaded ammo property exists"), LoadedAmmo) ||
		!TestNotNull(TEXT("Server sequence property exists"), ServerSequence))
	{
		return false;
	}

	const FGuid RequestId = FGuid::NewGuid();
	const FVector Aim(1.0f, 0.0f, 0.0f);
	Weapon->RequestFire(RequestId, Aim);
	TestEqual(TEXT("First valid request is resolved once"), ResolvedShots, 1);
	TestTrue(TEXT("Empty line of fire resolves as a miss"), LastHitscanResult == EProximaHitscanResult::Miss);
	TestEqual(TEXT("First shot consumes one round"), LoadedAmmo->GetPropertyValue_InContainer(Weapon), 1);
	TestEqual(TEXT("First shot advances server sequence once"), ServerSequence->GetPropertyValue_InContainer(Weapon), int64(1));

	Weapon->RequestFire(RequestId, Aim);
	TestEqual(TEXT("Same request replay does not run hitscan again"), ResolvedShots, 1);
	TestEqual(TEXT("Same request replay does not consume another round"), LoadedAmmo->GetPropertyValue_InContainer(Weapon), 1);
	TestEqual(TEXT("Same request replay does not advance sequence"), ServerSequence->GetPropertyValue_InContainer(Weapon), int64(1));

	Weapon->RequestFire(RequestId, FVector(0.0f, 1.0f, 0.0f));
	TestEqual(TEXT("Changed-payload replay does not run hitscan"), ResolvedShots, 1);
	TestEqual(TEXT("Changed-payload replay cannot consume ammunition"), LoadedAmmo->GetPropertyValue_InContainer(Weapon), 1);
	TestEqual(TEXT("Changed-payload replay cannot advance sequence"), ServerSequence->GetPropertyValue_InContainer(Weapon), int64(1));

	Weapon->RequestFire(FGuid(), Aim);
	TestEqual(TEXT("Invalid request identity cannot fire"), LoadedAmmo->GetPropertyValue_InContainer(Weapon), 1);
	TestEqual(TEXT("Invalid request identity cannot advance sequence"), ServerSequence->GetPropertyValue_InContainer(Weapon), int64(1));
	return true;
}

#endif
