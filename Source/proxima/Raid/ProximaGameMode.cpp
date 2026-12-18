#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"

#include "Core/ProximaLog.h"
#include "Components/SphereComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"
#include "Combat/ProximaCombatEvent.h"
#include "EngineUtils.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Interaction/ProximaDoor.h"
#include "Loot/ProximaLootSource.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Raid/ProximaRaidLootServiceBridge.h"
#include "Raid/ProximaExtractionZone.h"
#include "UI/ProximaFrontEndHUD.h"

	bool AProximaGameMode::TryParseNpcEquipmentItem(
		const TSharedPtr<FJsonValue>& Value,
		const FGuid& ExpectedRaidId,
		const TArray<FProximaInventoryItem>& ExpectedItems,
		FProximaInventoryItem& OutItem)
	{
		OutItem = FProximaInventoryItem();
		const TSharedPtr<FJsonObject> ItemObject = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!ItemObject.IsValid() || ItemObject->Values.Num() != 5)
		{
			return false;
		}

		double SchemaVersion = 0.0;
		double Quantity = 0.0;
		FString InstanceIdText;
		FString DefinitionIdText;
		const TSharedPtr<FJsonObject>* Provenance = nullptr;
		if (!ItemObject->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
			!ItemObject->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion) || SchemaVersion != 1.0 ||
			!ItemObject->TryGetStringField(TEXT("instanceId"), InstanceIdText) ||
			!ItemObject->TryGetStringField(TEXT("definitionId"), DefinitionIdText) || DefinitionIdText.IsEmpty() ||
			!ItemObject->HasTypedField<EJson::Number>(TEXT("quantity")) ||
			!ItemObject->TryGetNumberField(TEXT("quantity"), Quantity) ||
			!FMath::IsFinite(Quantity) || Quantity < 1.0 || Quantity > MAX_int32 ||
			FMath::FloorToDouble(Quantity) != Quantity ||
			!ItemObject->TryGetObjectField(TEXT("provenance"), Provenance) ||
			!Provenance || !Provenance->IsValid() || (*Provenance)->Values.Num() != 3)
		{
			return false;
		}

		FString ProvenanceRaidId;
		FString ProvenanceSource;
		const TArray<TSharedPtr<FJsonValue>>* TransferHistory = nullptr;
		if (!(*Provenance)->TryGetStringField(TEXT("raidInstanceId"), ProvenanceRaidId) ||
			!(*Provenance)->TryGetStringField(TEXT("source"), ProvenanceSource) ||
			!ProvenanceSource.Equals(TEXT("NpcEquipment"), ESearchCase::CaseSensitive) ||
			!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), TransferHistory) ||
			!TransferHistory || !TransferHistory->IsEmpty())
		{
			return false;
		}

		FGuid InstanceId;
		FGuid RaidInstanceId;
		if (!FGuid::ParseExact(InstanceIdText, EGuidFormats::DigitsLower, InstanceId) ||
			!InstanceId.IsValid() ||
			!InstanceId.ToString(EGuidFormats::DigitsLower).Equals(InstanceIdText, ESearchCase::CaseSensitive) ||
			!FGuid::ParseExact(ProvenanceRaidId, EGuidFormats::DigitsLower, RaidInstanceId) ||
			!RaidInstanceId.ToString(EGuidFormats::DigitsLower).Equals(ProvenanceRaidId, ESearchCase::CaseSensitive) ||
			RaidInstanceId != ExpectedRaidId)
		{
			return false;
		}

		const FProximaInventoryItem* ExpectedItem = ExpectedItems.FindByPredicate(
			[InstanceId](const FProximaInventoryItem& Item) { return Item.InstanceId == InstanceId; });
		if (!ExpectedItem || !DefinitionIdText.Equals(ExpectedItem->DefinitionId.ToString(), ESearchCase::CaseSensitive) ||
			Quantity != ExpectedItem->Quantity)
		{
			return false;
		}

		OutItem.InstanceId = InstanceId;
		OutItem.DefinitionId = FName(*DefinitionIdText);
		OutItem.Quantity = static_cast<int32>(Quantity);
		OutItem.RaidInstanceId = RaidInstanceId;
		OutItem.ProvenanceSource = FName(*ProvenanceSource);
		return OutItem.DefinitionId != NAME_None;
	}

namespace
{
	bool HasConfiguredExtractionEndpoint(UWorld* World)
	{
		if (!World || !World->PersistentLevel)
		{
			return false;
		}

		for (TActorIterator<AProximaExtractionZone> It(World); It; ++It)
		{
			const AProximaExtractionZone* Zone = *It;
			if (IsValid(Zone) && Zone->HasAuthority() && Zone->EndpointId.IsValid() &&
				FMath::IsFinite(Zone->ZoneRadius) && Zone->ZoneRadius > 0.0f &&
				FMath::IsFinite(Zone->HoldDurationSeconds) && Zone->HoldDurationSeconds > 0.0f &&
				IsValid(Zone->TriggerVolume.Get()))
			{
				return true;
			}
		}

		return false;
	}
}

AProximaGameMode::AProximaGameMode()
{
	DefaultPawnClass = AProximaCharacter::StaticClass();
	GameStateClass = AProximaGameState::StaticClass();
	HUDClass = AProximaFrontEndHUD::StaticClass();
}

void AProximaGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (!HasAuthority())
	{
		return;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		UE_LOG(LogProxima, Error, TEXT("Raid GameState is unavailable; raid lifecycle cannot start."));
		return;
	}

	FProximaRaidId NewRaidId;
	NewRaidId.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	RaidGameState->SetAuthoritativeRaidState(NewRaidId, EProximaRaidPhase::WaitingPlayers, 1);

	const UGameInstance* GameInstance = GetGameInstance();
	const UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	FName CurrentMapId = NAME_None;
	const bool bApprovedRaidMap = GetWorld() && GetWorld()->GetOutermost() &&
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			GetWorld()->GetOutermost()->GetName(), CurrentMapId);
	if (bApprovedRaidMap)
	{
		if (UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
		{
			ANavigationData* NavData = NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
			if (!IsValid(NavData))
			{
				NavData = NavSys->GetDefaultNavDataInstance(FNavigationSystem::Create);
				if (IsValid(NavData))
				{
					NavSys->Build();
					UE_LOG(LogProxima, Display,
						TEXT("Initialized runtime navigation data '%s' for approved raid map '%s'."),
						*NavData->GetName(), *CurrentMapId.ToString());
				}
				else
				{
					UE_LOG(LogProxima, Warning,
						TEXT("NavigationSystemV1 could not create MainNavData for approved raid map '%s'."),
						*CurrentMapId.ToString());
				}
			}
		}

		FString NativeBindingFailure;
		if (!LoadRuntimeCatalog(NativeBindingFailure) ||
			!RuntimeCatalog->ConfigureExtractionEndpoints(GetWorld(), CurrentMapId, NativeBindingFailure))
		{
			const FString RejectReason = NativeBindingFailure.IsEmpty()
				? TEXT("Raid map runtime contract is unavailable.") : NativeBindingFailure;
			UE_LOG(LogProxima, Error,
				TEXT("BeginPlay rejected approved raid map '%s': %s"), *CurrentMapId.ToString(), *RejectReason);
			RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Rejected, RejectReason);
			return;
		}

		int32 DoorCount = 0;
		for (TActorIterator<AProximaDoor> It(GetWorld()); It; ++It)
		{
			++DoorCount;
			if (!It->ValidateDoorRuntimeBindingsOnServer(NativeBindingFailure))
			{
				const FString RejectReason = FString::Printf(TEXT("Raid door '%s' is not runtime-ready: %s"),
					*It->GetName(), *NativeBindingFailure);
				UE_LOG(LogProxima, Error,
					TEXT("BeginPlay rejected approved raid map '%s': %s"), *CurrentMapId.ToString(), *RejectReason);
				RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Rejected, RejectReason);
				return;
			}
		}
		if (DoorCount == 0)
		{
			const FString RejectReason = TEXT("Approved ship raid map has no native ProximaDoor bindings.");
			UE_LOG(LogProxima, Error,
				TEXT("BeginPlay rejected approved raid map '%s': %s"), *CurrentMapId.ToString(), *RejectReason);
			RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Rejected, RejectReason);
			return;
		}
		bNativeMapRuntimeBindingsValidated = true;
	}
	if (Api && Api->IsLocalRaidTravelContext(CurrentMapId) && bApprovedRaidMap)
	{
		RaidGameState->SetAuthoritativeFrontendMode(
			EProximaFrontendMode::AdmissionPending,
			FString(),
			TEXT("Waiting for trusted service admission and server-side participant composition. The raid is not active."));
		GetWorld()->GetTimerManager().SetTimer(
			LocalStartupTimeoutTimer, this, &AProximaGameMode::HandleLocalStartupTimeout, 30.0f, false);
		FString CatalogFailure;
		if (!LoadRuntimeCatalog(CatalogFailure) ||
			!RuntimeCatalog->ConfigureExtractionEndpoints(GetWorld(), CurrentMapId, CatalogFailure))
		{
			UE_LOG(LogProxima, Error,
				TEXT("BeginPlay local raid travel rejected for map '%s': %s"), *CurrentMapId.ToString(), *CatalogFailure);
			RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Rejected, CatalogFailure);
			return;
		}
		GetWorld()->GetTimerManager().SetTimer(
			LocalPossessionTimer, this, &AProximaGameMode::TryStartConfiguredLocalRaid, 0.1f, true);
	}
	else if (!IsRunningDedicatedServer() &&
		(GetNetMode() == NM_Standalone ||
			(GetNetMode() == NM_ListenServer &&
				FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid")))))
	{
		RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Title);
	}
	else
	{
		RaidGameState->SetAuthoritativeFrontendMode(
			EProximaFrontendMode::AdmissionPending,
			FString(),
			TEXT("Waiting for authenticated admission and server-side participant composition. The raid is not active."));
		GetWorld()->GetTimerManager().SetTimer(
			LocalStartupTimeoutTimer, this, &AProximaGameMode::HandleLocalStartupTimeout, 60.0f, false);
	}
}

void AProximaGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		StopMapBossesAndDynamicEventsOnServer();
	}
	if (HasAuthority() && bLocalRaidStartupFlowStarted && !bLocalRaidStartupFinished)
	{
		FinishLocalRaidStartup(false, ServiceAdmittedParticipantId,
			TEXT("Raid world ended during startup; admission and custody may require authoritative recovery."));
	}
	Super::EndPlay(EndPlayReason);
}

void AProximaGameMode::Logout(AController* Exiting)
{
	if (HasAuthority())
	{
		if (APlayerController* PlayerController = Cast<APlayerController>(Exiting))
		{
			const TWeakObjectPtr<APlayerController> ControllerKey(PlayerController);
			if (const FProximaParticipantId* RegisteredParticipantId = ParticipantIdsByController.Find(ControllerKey))
			{
				const FProximaParticipantId ParticipantId = *RegisteredParticipantId;
				const AProximaGameState* State = GetProximaGameState();
				const bool bPreserveUnactivatedAdmission = State &&
					State->RaidPhase == EProximaRaidPhase::WaitingPlayers &&
					State->FrontendMode == EProximaFrontendMode::Rejected;
				if (!bPreserveUnactivatedAdmission)
					FinalizeParticipantOutcomeById(ParticipantId, EProximaRaidOutcome::Disconnected, TEXT("PlayerDisconnected"));
				ParticipantIdsByController.Remove(ControllerKey);
			}
		}
	}

	Super::Logout(Exiting);
}

bool AProximaGameMode::TransitionRaidPhase(EProximaRaidPhase NewPhase)
{
	if (!HasAuthority() || NewPhase == EProximaRaidPhase::Complete || NewPhase == EProximaRaidPhase::Aborted)
	{
		return false;
	}

	if (NewPhase == EProximaRaidPhase::Closing)
	{
		return BeginRaidClosing();
	}

	if (NewPhase == EProximaRaidPhase::Active &&
		(bLocalRaidStartupTimedOut ||
			(bLocalRaidStartupFlowStarted && !CanContinueLocalRaidStartup()) ||
			(UProximaRaidMapCatalog::IsApprovedRaidMapPackage(
				GetWorld() && GetWorld()->GetOutermost() ? GetWorld()->GetOutermost()->GetName() : FString()) &&
				!bNativeMapRuntimeBindingsValidated) ||
			(bLocalRaidStartupFlowStarted && !bServiceWeaponStateVerified) || !HasEligibleParticipant()))
	{
		return false;
	}

	const bool bTransitioned = TransitionRaidPhaseInternal(NewPhase, TEXT("RaidClosing"));
	if (bTransitioned && NewPhase == EProximaRaidPhase::Active)
	{
		if (AProximaGameState* RaidGameState = GetProximaGameState())
		{
			RaidGameState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Raid);
		}
		RefreshProviderReadiness();
		FName ActiveMapId = NAME_None;
		if (GetWorld() && GetWorld()->GetOutermost() &&
			UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(GetWorld()->GetOutermost()->GetName(), ActiveMapId))
		{
			InitializeMapBossesAndDynamicEventsOnServer(ActiveMapId);
		}
		EmitRaidTelemetryMilestoneOnServer(TEXT("raid.activated"), ActiveMapId.ToString());
	}
	else if (bTransitioned && NewPhase != EProximaRaidPhase::Active)
	{
		StopMapBossesAndDynamicEventsOnServer();
	}
	return bTransitioned;
}

bool AProximaGameMode::ActivateRaid()
{
	return TransitionRaidPhase(EProximaRaidPhase::Active);
}

bool AProximaGameMode::BeginRaidClosing()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Complete)
	{
		return true;
	}

	if (RegisteredParticipants.IsEmpty())
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidClosed")))
		{
			return false;
		}
	}
	else if (RaidGameState->RaidPhase != EProximaRaidPhase::Closing)
	{
		return false;
	}

	if (!FinalizeUnresolvedParticipants(EProximaRaidOutcome::Abandoned, TEXT("RaidClosedUnextracted")))
	{
		return false;
	}

	UpdateRaidCompletionState();
	return GetProximaGameState() && GetProximaGameState()->RaidPhase == EProximaRaidPhase::Complete;
}

bool AProximaGameMode::CompleteRaid()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Closing ||
		!CanFinalizeRaid(RegisteredParticipants.Num(), FinalizedResults.Num()))
	{
		return false;
	}

	StopMapBossesAndDynamicEventsOnServer();
	const bool bCompleted = TransitionRaidPhaseInternal(EProximaRaidPhase::Complete, TEXT("RaidClosed"));
	if (bCompleted)
	{
		EmitRaidTelemetryMilestoneOnServer(TEXT("raid.completed"));
	}
	return bCompleted;
}

bool AProximaGameMode::AbortRaid()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || RaidGameState->RaidPhase == EProximaRaidPhase::Complete || RaidGameState->RaidPhase == EProximaRaidPhase::Aborted)
	{
		return false;
	}
	if (bLocalRaidStartupFlowStarted && RaidGameState->RaidPhase == EProximaRaidPhase::WaitingPlayers)
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidAborted")))
		{
			return false;
		}
	}
	else if (RaidGameState->RaidPhase != EProximaRaidPhase::Creating &&
		RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers &&
		RaidGameState->RaidPhase != EProximaRaidPhase::Closing)
	{
		return false;
	}

	if (!FinalizeUnresolvedParticipants(EProximaRaidOutcome::Aborted, TEXT("RaidAborted")))
	{
		return false;
	}

	StopMapBossesAndDynamicEventsOnServer();
	const bool bAborted = TransitionRaidPhaseInternal(EProximaRaidPhase::Aborted, TEXT("RaidAborted"));
	if (bAborted)
	{
		EmitRaidTelemetryMilestoneOnServer(TEXT("raid.aborted"));
	}
	return bAborted;
}

bool AProximaGameMode::RequestLocalRaidMapTravel(const FName MapId)
{
	UWorld* World = GetWorld();
	AProximaGameState* RaidGameState = GetProximaGameState();
	FProximaRaidMapOption MapOption;
	const bool bExplicitLocalMode = World &&
		(World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_Standalone) &&
		!IsRunningDedicatedServer() &&
		FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));

	if (!HasAuthority() || !bExplicitLocalMode || !RaidGameState ||
		RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RegisteredParticipants.IsEmpty() || !FinalizedResults.IsEmpty() ||
		!UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, MapOption) || !MapOption.bAvailable)
	{
		UE_LOG(LogProxima, Error,
			TEXT("Local raid map travel rejected for map '%s'. Require -ProximaLocalRaid on a non-dedicated authoritative host, an empty WaitingPlayers raid, and an existing approved/cooked map asset."),
			*MapId.ToString());
		return false;
	}

	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api || !Api->IsLocalListenServerMode())
	{
		UE_LOG(LogProxima, Error, TEXT("Cannot travel locally without the explicit local service subsystem."));
		return false;
	}
	if (Api->IsLocalRaidTravelContext())
	{
		UE_LOG(LogProxima, Error, TEXT("Cannot start another local raid travel while an earlier attempt is unresolved."));
		return false;
	}
	Api->SetLocalRaidTravelContext(MapId);

	const FString TravelUrl = FString::Printf(TEXT("%s?ProximaLocalRaid=1"), *MapOption.LongPackageName);
	if (!World->ServerTravel(TravelUrl))
	{
		UE_LOG(LogProxima, Error,
			TEXT("Travel to approved map %s was not confirmed; retaining the original admission identity."), *TravelUrl);
		return false;
	}
	return true;
}

bool AProximaGameMode::RequestReturnToLocalFrontend()
{
	UWorld* World = GetWorld();
	AProximaGameState* RaidGameState = GetProximaGameState();
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	FProximaRaidMapOption StartupMap;
	const bool bLocalHost = World &&
		(World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_Standalone) &&
		!IsRunningDedicatedServer() &&
		FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));
	const bool bTerminalOrRejected = RaidGameState &&
		(RaidGameState->FrontendMode == EProximaFrontendMode::Results ||
			RaidGameState->FrontendMode == EProximaFrontendMode::Rejected) &&
		(RaidGameState->RaidPhase == EProximaRaidPhase::Complete ||
			RaidGameState->RaidPhase == EProximaRaidPhase::Aborted ||
			(RaidGameState->RaidPhase == EProximaRaidPhase::WaitingPlayers &&
				(RegisteredParticipants.IsEmpty() || (bLocalRaidStartupFlowStarted &&
					RaidGameState->FrontendMode == EProximaFrontendMode::Rejected))));

	if (!HasAuthority() || !bLocalHost || !bTerminalOrRejected ||
		!Api || !Api->IsLocalListenServerMode() ||
		!UProximaRaidMapCatalog::TryGetRaidMapOption(FName(TEXT("ship_maintenance_bay")), StartupMap) ||
		!StartupMap.bAvailable || !World)
	{
		return false;
	}

	const bool bClearResolvedContext =
		RaidGameState->FrontendMode == EProximaFrontendMode::Results ||
		(RaidGameState->FrontendMode == EProximaFrontendMode::Rejected &&
			RaidGameState->RaidPhase == EProximaRaidPhase::WaitingPlayers);
	if (!World->ServerTravel(StartupMap.LongPackageName))
	{
		return false;
	}
	// Clear travel context after terminal results or a rejected startup that never activated,
	// so returning to the Ship Hub does not permanently lock out future raid launches.
	if (bClearResolvedContext)
		Api->ClearLocalRaidTravelContext();
	return true;
}

bool AProximaGameMode::RequestLocalRaidAdmission(
	const FName MapId,
	FProximaLocalRaidAdmissionCompletion Completion,
	FString& OutFailureReason)
{
	OutFailureReason.Reset();
	UWorld* World = GetWorld();
	AProximaGameState* RaidGameState = GetProximaGameState();
	FProximaRaidMapOption MapOption;
	FName CurrentMapId = NAME_None;
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	FString AdmissionIdempotencyKey;
	const bool bExplicitLocalMode = World &&
		(World->GetNetMode() == NM_ListenServer || World->GetNetMode() == NM_Standalone) &&
		!IsRunningDedicatedServer() &&
		FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid"));

	if (!HasAuthority() || !bExplicitLocalMode || !Completion.IsBound() || !RaidGameState ||
		RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RegisteredParticipants.IsEmpty() || bServiceAdmissionConfirmed ||
		!Api || !Api->IsLocalListenServerMode() || !Api->IsLocalRaidTravelContext(MapId) ||
		!Api->GetLocalRaidAdmissionIdempotencyKey(MapId, AdmissionIdempotencyKey) ||
		!UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, MapOption) || !MapOption.bAvailable ||
		!World->GetOutermost() ||
		!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), CurrentMapId) ||
		CurrentMapId != MapId)
	{
		OutFailureReason = TEXT("Local admission requires an explicit local authoritative world on its selected, existing approved ship map with no current participants.");
		return false;
	}
	if (!LoadRuntimeCatalog(OutFailureReason)) return false;

	TWeakObjectPtr<AProximaGameMode> WeakGameMode(this);
	const TSharedRef<bool> bResponseHandled = MakeShared<bool>(false);
	const bool bQueued = Api->RequestRaidAdmission(
		MapId.ToString(),
		AdmissionIdempotencyKey,
		FProximaGameApiCompletion::CreateLambda(
			[WeakGameMode, MapId, AdmissionIdempotencyKey, bResponseHandled,
				Completion = MoveTemp(Completion)](const FProximaGameApiResponse& Response) mutable
			{
				if (*bResponseHandled) return;
				*bResponseHandled = true;
				AProximaGameMode* GameMode = WeakGameMode.Get();
				if (!GameMode || !GameMode->CanContinueLocalRaidStartup())
				{
					return;
				}

				FProximaParticipantId ParticipantId;
				FString FailureReason;
				TSharedPtr<FJsonObject> Body = Response.Body;
				FString ReturnedRaidId;
				FString ReturnedRaidInstanceId;
				FString ReturnedParticipantId;
				FString ReturnedAdmissionId;
				FString ReturnedMapId;
				FString ReturnedMapPackage;
				FString ReturnedIdempotencyKey;
				FString ReturnedState;
				bool bResponseOk = false;
				bool bValidResponse = Response.bSucceeded && Body.IsValid() &&
					Body->TryGetBoolField(TEXT("ok"), bResponseOk) && bResponseOk &&
					Body->TryGetStringField(TEXT("raid_id"), ReturnedRaidId) &&
					Body->TryGetStringField(TEXT("raid_instance_id"), ReturnedRaidInstanceId) &&
					Body->TryGetStringField(TEXT("participant_id"), ReturnedParticipantId) &&
					Body->TryGetStringField(TEXT("admission_id"), ReturnedAdmissionId) &&
					Body->TryGetStringField(TEXT("map_id"), ReturnedMapId) &&
					Body->TryGetStringField(TEXT("map_package"), ReturnedMapPackage) &&
					Body->TryGetStringField(TEXT("idempotency_key"), ReturnedIdempotencyKey) &&
					Body->TryGetStringField(TEXT("state"), ReturnedState) &&
					!ReturnedIdempotencyKey.IsEmpty() && ReturnedIdempotencyKey.Len() <= 128 &&
					(ReturnedIdempotencyKey == AdmissionIdempotencyKey || Response.bResumedAdmission) &&
					ReturnedState == TEXT("ADMITTED");
				FString ReturnedCatalogId, ReturnedCatalogVersion;
				bValidResponse = bValidResponse && GameMode->RuntimeCatalog.IsValid() &&
					Body->TryGetStringField(TEXT("catalog_id"), ReturnedCatalogId) &&
					Body->TryGetStringField(TEXT("catalog_version"), ReturnedCatalogVersion) &&
					ReturnedCatalogId == GameMode->RuntimeCatalog->CatalogId &&
					ReturnedCatalogVersion == GameMode->RuntimeCatalog->CatalogVersion;
				const TArray<TSharedPtr<FJsonValue>>* LoadoutItems = nullptr;
				bValidResponse = bValidResponse &&
					Body->TryGetArrayField(TEXT("loadout_items"), LoadoutItems) && LoadoutItems;

				FProximaRaidId RaidInstanceId;
				FGuid RaidInstanceGuid;
				FProximaRaidMapOption MapOption;
				AProximaGameState* GameState = GameMode->GetProximaGameState();
				FName CurrentMapId = NAME_None;
				const bool bMatchesCurrentWorld = GameMode->GetWorld() && GameMode->GetWorld()->GetOutermost() &&
					UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
						GameMode->GetWorld()->GetOutermost()->GetName(), CurrentMapId) &&
					CurrentMapId == MapId;
				bValidResponse = bValidResponse &&
					ReturnedRaidId == MapId.ToString() &&
					ReturnedMapId == MapId.ToString() &&
					ReturnedMapPackage == (UProximaRaidMapCatalog::TryGetRaidMapOption(MapId, MapOption)
						? MapOption.LongPackageName : FString()) &&
					GameState && GameState->RaidPhase == EProximaRaidPhase::WaitingPlayers &&
					GameMode->RegisteredParticipants.IsEmpty() && bMatchesCurrentWorld &&
					!ReturnedParticipantId.IsEmpty() && !ReturnedAdmissionId.IsEmpty();
				RaidInstanceId.Value = ReturnedRaidInstanceId;
				bValidResponse = bValidResponse && RaidInstanceId.TryToGuid(RaidInstanceGuid);

				TArray<FProximaInventoryItem> ParsedLoadoutItems;
				TMap<FGuid, TSharedPtr<FJsonObject>> ParsedLoadoutProvenance;
				FGuid ParsedPrimaryWeaponId;
				if (bValidResponse && LoadoutItems->Num() > GameMode->ParticipantInventoryMaxItemSlots)
				{
					bValidResponse = false;
					FailureReason = TEXT("Service-issued loadout exceeds the server-approved inventory capacity.");
				}
				if (bValidResponse)
				{
					TSet<FGuid> SeenItemIds;
					TSet<FName> SeenSlots;
					for (const TSharedPtr<FJsonValue>& Value : *LoadoutItems)
					{
						const TSharedPtr<FJsonObject> ItemObject = Value.IsValid() ? Value->AsObject() : nullptr;
						FString InstanceIdText;
						FString DefinitionIdText;
						FString SlotIdText;
						double Quantity = 0.0;
						const TSharedPtr<FJsonObject>* Provenance = nullptr;
						FString OriginalRaidId;
						if (!ItemObject.IsValid() ||
							!ItemObject->TryGetStringField(TEXT("instance_id"), InstanceIdText) ||
							!ItemObject->TryGetStringField(TEXT("definition_id"), DefinitionIdText) ||
							!ItemObject->TryGetStringField(TEXT("slot_id"), SlotIdText) || SlotIdText.IsEmpty() ||
							DefinitionIdText.IsEmpty() ||
							!ItemObject->HasTypedField<EJson::Number>(TEXT("quantity")) ||
							!ItemObject->TryGetNumberField(TEXT("quantity"), Quantity) ||
							!FMath::IsFinite(Quantity) || Quantity < 1.0 || Quantity > MAX_int32 ||
							FMath::FloorToDouble(Quantity) != Quantity ||
							!ItemObject->TryGetObjectField(TEXT("provenance"), Provenance) ||
							!Provenance || !Provenance->IsValid() ||
							!(*Provenance)->TryGetStringField(TEXT("raidInstanceId"), OriginalRaidId) ||
							OriginalRaidId.IsEmpty() || OriginalRaidId.Len() > 128)
						{
							bValidResponse = false;
							FailureReason = TEXT("Service-issued loadout contains an invalid item or provenance record.");
							break;
						}

						FGuid ItemGuid;
						if (!FGuid::ParseExact(InstanceIdText, EGuidFormats::DigitsLower, ItemGuid) ||
							!ItemGuid.IsValid() || ItemGuid.ToString(EGuidFormats::DigitsLower) != InstanceIdText ||
							SeenItemIds.Contains(ItemGuid))
						{
							bValidResponse = false;
							FailureReason = TEXT("Service-issued loadout contains a noncanonical or duplicate item identity.");
							break;
						}
						const FName DefinitionId(*DefinitionIdText);
						const FName SlotId(*SlotIdText);
						const int32 ItemQuantity = static_cast<int32>(Quantity);
						const TSet<FName>* Allowed = GameMode->RuntimeCatalog.IsValid()
							? GameMode->RuntimeCatalog->SlotDefinitions.Find(SlotId) : nullptr;
						const FString* CanonicalId = GameMode->RuntimeCatalog.IsValid()
							? GameMode->RuntimeCatalog->CanonicalItemIds.Find(DefinitionId) : nullptr;
						if (!GameMode->IsLootItemDefinitionApprovedOnServer(DefinitionId, ItemQuantity) ||
							!CanonicalId || DefinitionIdText != *CanonicalId ||
							!Allowed || !Allowed->Contains(DefinitionId) || SeenSlots.Contains(SlotId))
						{
							bValidResponse = false;
							FailureReason = FString::Printf(
								TEXT("Service admitted item '%s', but this server has no approved catalog entry for it."),
								*DefinitionIdText);
							break;
						}

						FProximaInventoryItem Item;
						Item.InstanceId = ItemGuid;
						Item.DefinitionId = DefinitionId;
						Item.Quantity = ItemQuantity;
						Item.RaidInstanceId = RaidInstanceGuid;
						FString ProvenanceSource;
						if ((*Provenance)->TryGetStringField(TEXT("source"), ProvenanceSource) &&
							!ProvenanceSource.IsEmpty())
						{
							Item.ProvenanceSource = FName(*ProvenanceSource);
						}
						SeenItemIds.Add(ItemGuid);
						SeenSlots.Add(SlotId);
						if (SlotId == GameMode->RuntimeCatalog->SelectedWeaponSlotId)
						{
							ParsedPrimaryWeaponId = ItemGuid;
						}
						ParsedLoadoutItems.Add(MoveTemp(Item));
						ParsedLoadoutProvenance.Add(ItemGuid, *Provenance);
					}
					if (bValidResponse && !ParsedPrimaryWeaponId.IsValid())
					{
						bValidResponse = false;
						FailureReason = TEXT("Persisted loadout has no weapon in the catalog-selected primary slot.");
					}
				}

				if (!bValidResponse)
				{
					if (FailureReason.IsEmpty())
					{
						FailureReason = Response.bSucceeded
						? TEXT("Local admission response did not match the selected raid/map or had invalid server-issued identities.")
						: FString::Printf(TEXT("%s: %s (correlation %s)"),
							*Response.ErrorCode.ToString(), *Response.ErrorMessage, *Response.CorrelationId);
					}
				}
				else
				{
					ParticipantId.Value = ReturnedParticipantId;
					GameState->SetAuthoritativeRaidState(
						RaidInstanceId, EProximaRaidPhase::WaitingPlayers, GameState->RaidSequence + 1);
					GameMode->ServiceAdmittedRaidInstanceId = RaidInstanceId;
					GameMode->ServiceAdmittedParticipantId = ParticipantId;
					GameMode->ServiceAdmittedMapId = MapId;
					GameMode->ServiceAdmissionId = ReturnedAdmissionId;
					GameMode->ServiceAdmittedAccountId.Reset();
					GameMode->ServiceAdmittedCharacterId.Reset();
					Body->TryGetStringField(TEXT("account_id"), GameMode->ServiceAdmittedAccountId);
					Body->TryGetStringField(TEXT("character_id"), GameMode->ServiceAdmittedCharacterId);
					GameMode->AdmittedWeaponLoadedRounds = -1;
					GameMode->bServiceWeaponStateVerified = false;
					bool bReplayedAdmission = true;
					Body->TryGetBoolField(TEXT("replayed"), bReplayedAdmission);
					GameMode->bServiceAdmissionResumed = Response.bResumedAdmission || bReplayedAdmission;
					GameMode->bServiceAdmissionConfirmed = true;
					GameMode->AdmittedLoadoutItems = MoveTemp(ParsedLoadoutItems);
					GameMode->AdmittedPrimaryWeaponId = ParsedPrimaryWeaponId;
					GameMode->AdmittedLoadoutProvenance = MoveTemp(ParsedLoadoutProvenance);
				}

				if (Completion.IsBound())
				{
					Completion.Execute(ParticipantId, FailureReason);
				}
			}),
		OutFailureReason,
		[WeakGameMode]()
		{
			const AProximaGameMode* GameMode = WeakGameMode.Get();
			return GameMode && GameMode->CanContinueLocalRaidStartup();
		});
	return bQueued;
}

FProximaRaidParticipantAdmissionPolicy AProximaGameMode::MakeCurrentServiceAdmissionPolicy()
{
	if (!HasAuthority() || !bServiceAdmissionConfirmed || !GetWorld() ||
		GetWorld()->GetAuthGameMode<AProximaGameMode>() != this)
	{
		return FProximaRaidParticipantAdmissionPolicy();
	}
	return FProximaRaidParticipantAdmissionPolicy::CreateUObject(
		this, &AProximaGameMode::ValidateServiceIssuedAdmission);
}

bool AProximaGameMode::ValidateServiceIssuedAdmission(
	const FProximaRaidId& RaidId, const FProximaParticipantId& ParticipantId) const
{
	const AProximaGameState* RaidGameState = GetProximaGameState();
	return HasAuthority() && bServiceAdmissionConfirmed && RaidGameState &&
		RaidGameState->RaidPhase == EProximaRaidPhase::WaitingPlayers &&
		RaidId.Value == ServiceAdmittedRaidInstanceId.Value &&
		ParticipantId.Value == ServiceAdmittedParticipantId.Value &&
		RaidGameState->RaidInstanceId.Value == ServiceAdmittedRaidInstanceId.Value;
}

FProximaNpcDeathHandler AProximaGameMode::MakeNpcDeathHandlerOnServer()
{
	if (!HasAuthority() || !GetWorld() || GetWorld()->GetAuthGameMode<AProximaGameMode>() != this)
	{
		return FProximaNpcDeathHandler();
	}
	return FProximaNpcDeathHandler::CreateUObject(this, &AProximaGameMode::HandleNpcDeathOnServer);
}

FProximaNpcDeathInstigatorResolver AProximaGameMode::MakeNpcDeathInstigatorResolverOnServer()
{
	if (!HasAuthority() || !GetWorld() || GetWorld()->GetAuthGameMode<AProximaGameMode>() != this)
	{
		return FProximaNpcDeathInstigatorResolver();
	}

	return FProximaNpcDeathInstigatorResolver::CreateUObject(
		this, &AProximaGameMode::ResolveNpcDeathInstigatorOnServer);
}

bool AProximaGameMode::ResolveNpcDeathInstigatorOnServer(
	const AActor* InstigatorActor, FProximaParticipantId& OutParticipantId) const
{
	OutParticipantId = FProximaParticipantId();
	if (!HasAuthority() || !IsValid(InstigatorActor) || InstigatorActor->GetWorld() != GetWorld())
	{
		return false;
	}

	const APawn* InstigatorPawn = Cast<APawn>(InstigatorActor);
	if (!InstigatorPawn || !IsActiveParticipant(InstigatorPawn))
	{
		return false;
	}

	const UProximaExtractionComponent* Extraction =
		InstigatorPawn->FindComponentByClass<UProximaExtractionComponent>();
	return FindParticipantId(Extraction, OutParticipantId);
}

FProximaNpcDeathReceipt AProximaGameMode::HandleNpcDeathOnServer(const FProximaNpcDeathEvent& DeathEvent)
{
	AProximaGameState* RaidGameState = GetProximaGameState();
	FGuid CurrentRaidId;
	bool bApprovedEquipmentSnapshot = DeathEvent.IsValid();
	if (bApprovedEquipmentSnapshot)
	{
		for (const FProximaInventoryItem& Item : DeathEvent.EquipmentItems)
		{
			if (!IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity))
			{
				bApprovedEquipmentSnapshot = false;
				break;
			}
		}
	}
	if (const FProximaNpcDeathReceipt* CachedReceipt = AcceptedNpcDeathReceipts.Find(DeathEvent.EventId);
		CachedReceipt && CachedReceipt->IsValidFor(DeathEvent))
	{
		const TWeakObjectPtr<AActor>* ProcessedVictim = ProcessedNpcDeathEventIds.Find(DeathEvent.EventId);
		return ProcessedVictim && ProcessedVictim->Get() == DeathEvent.VictimActor.Get()
			? *CachedReceipt : FProximaNpcDeathReceipt();
	}
	if (PendingNpcDeathEventIds.Contains(DeathEvent.EventId))
	{
		return FProximaNpcDeathReceipt();
	}

	if (!HasAuthority() || !GetWorld() || GetWorld()->GetAuthGameMode<AProximaGameMode>() != this ||
		!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Active ||
		!RaidGameState->RaidInstanceId.TryToGuid(CurrentRaidId) ||
		!bApprovedEquipmentSnapshot ||
		!DeathEvent.EventId.IsValid() || !DeathEvent.VictimEntityId.IsValid() ||
		DeathEvent.RaidInstanceId != CurrentRaidId ||
		!DeathEvent.WeaponInstanceId.IsValid() || DeathEvent.WeaponDefinitionId.IsNone() ||
		!FMath::IsFinite(DeathEvent.Damage) || DeathEvent.Damage <= 0.0f ||
		DeathEvent.FinalDamageSource.IsNone() ||
		!IsValid(DeathEvent.VictimActor.Get()) || DeathEvent.VictimActor->GetWorld() != GetWorld() ||
		!DeathEvent.VictimActor->HasAuthority())
	{
		return FProximaNpcDeathReceipt();
	}

	if (DeathEvent.InstigatorPlayerId.IsValid())
	{
		const TWeakObjectPtr<UProximaExtractionComponent>* ParticipantComponent =
			RegisteredParticipants.Find(DeathEvent.InstigatorPlayerId.Value);
		const UProximaExtractionComponent* Participant = ParticipantComponent ? ParticipantComponent->Get() : nullptr;
		const APawn* InstigatorPawn = Participant ? Cast<APawn>(Participant->GetOwner()) : nullptr;
		if (!InstigatorPawn || !IsActiveParticipant(InstigatorPawn) ||
			InstigatorPawn != DeathEvent.InstigatorActor.Get())
		{
			UE_LOG(LogProxima, Error, TEXT("NPC death event %s names an unregistered or inactive instigator."),
				*DeathEvent.EventId.ToString());
			return FProximaNpcDeathReceipt();
		}
	}

	FName MapId = NAME_None;
	const UWorld* World = GetWorld();
	if (!World || !World->GetOutermost() ||
		!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), MapId))
	{
		return FProximaNpcDeathReceipt();
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api || (!Api->IsLocalListenServerMode() && !Api->IsDedicatedServerMode()))
	{
		UE_LOG(LogProxima, Error, TEXT("NPC death event %s remains pending: durable death service is unavailable."),
			*DeathEvent.EventId.ToString());
		if (DeathEvent.VictimRole == EProximaNpcRole::Civilian)
		{
			NotifyCivilianHarmOnServer(DeathEvent);
			RefreshProviderReadiness();
		}
		return FProximaNpcDeathReceipt();
	}

	if (DeathEvent.VictimRole == EProximaNpcRole::Civilian)
	{
		NotifyCivilianHarmOnServer(DeathEvent);
		RefreshProviderReadiness();
	}

	PendingNpcDeathEventIds.Add(DeathEvent.EventId);
	PendingNpcDeathEvents.Add(DeathEvent.EventId, DeathEvent);
	const FGuid EventId = DeathEvent.EventId;
	const FProximaNpcDeathEvent Event = DeathEvent;
	TWeakObjectPtr<AProximaGameMode> WeakGameMode(this);
	TWeakObjectPtr<AActor> WeakVictim(DeathEvent.VictimActor.Get());
	FString FailureReason;
	if (!Api->RequestNpcDeath(
		MapId.ToString(),
		DeathEvent,
		FProximaGameApiCompletion::CreateLambda(
			[WeakGameMode, WeakVictim, Event](const FProximaGameApiResponse& Response)
			{
				const FGuid EventId = Event.EventId;
				const EProximaNpcRole VictimRole = Event.VictimRole;
				AProximaGameMode* GameMode = WeakGameMode.Get();
				if (!GameMode || !GameMode->HasAuthority())
				{
					return;
				}
				GameMode->PendingNpcDeathEventIds.Remove(EventId);

				AActor* Victim = WeakVictim.Get();
				TSharedPtr<FJsonObject> Body = Response.Body;
				FString ReturnedEventId;
				FString CorpseContainerId;
				FString LootCustodyId;
				FString ConsequenceId;
				bool bReplayed = false;
				bool bResponseOk = false;
				bool bClaimAvailable = false;
				double SnapshotRevisionValue = 0.0;
				TArray<FProximaInventoryItem> ParsedItems;
				bool bValidReceipt = Response.bSucceeded && Body.IsValid() &&
					Body->TryGetBoolField(TEXT("ok"), bResponseOk) && bResponseOk &&
					Body->TryGetStringField(TEXT("event_id"), ReturnedEventId) &&
					ReturnedEventId == EventId.ToString(EGuidFormats::DigitsLower) &&
					Body->TryGetBoolField(TEXT("replayed"), bReplayed);
				if (VictimRole == EProximaNpcRole::Combatant)
				{
					const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
					FGuid CorpseContainerGuid;
					FGuid LootCustodyGuid;
					bValidReceipt = bValidReceipt &&
						Body->TryGetStringField(TEXT("corpse_container_id"), CorpseContainerId) &&
						FGuid::ParseExact(CorpseContainerId, EGuidFormats::DigitsLower, CorpseContainerGuid) &&
						CorpseContainerGuid.IsValid() &&
						CorpseContainerGuid.ToString(EGuidFormats::DigitsLower) == CorpseContainerId &&
						Body->TryGetStringField(TEXT("loot_custody_id"), LootCustodyId) &&
						FGuid::ParseExact(LootCustodyId, EGuidFormats::DigitsLower, LootCustodyGuid) &&
						LootCustodyGuid.IsValid() &&
						LootCustodyGuid.ToString(EGuidFormats::DigitsLower) == LootCustodyId &&
						Body->HasTypedField<EJson::Number>(TEXT("snapshot_revision")) &&
						Body->TryGetNumberField(TEXT("snapshot_revision"), SnapshotRevisionValue) &&
						FMath::IsFinite(SnapshotRevisionValue) && SnapshotRevisionValue >= 1.0 &&
						SnapshotRevisionValue <= 9007199254740991.0 &&
						FMath::FloorToDouble(SnapshotRevisionValue) == SnapshotRevisionValue &&
						Body->TryGetArrayField(TEXT("items"), Items) && Items &&
						Body->TryGetBoolField(TEXT("claim_available"), bClaimAvailable) && bClaimAvailable &&
						!Body->HasField(TEXT("consequence_id"));
					if (bValidReceipt && Items->Num() == Event.EquipmentItems.Num())
					{
						for (const TSharedPtr<FJsonValue>& ItemValue : *Items)
						{
							FProximaInventoryItem Item;
							if (!TryParseNpcEquipmentItem(ItemValue, Event.RaidInstanceId, Event.EquipmentItems, Item) ||
								!GameMode->IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity))
							{
								bValidReceipt = false;
								break;
							}
							ParsedItems.Add(MoveTemp(Item));
						}
					}
					else
					{
						bValidReceipt = false;
					}
				}
				else if (VictimRole == EProximaNpcRole::Civilian)
				{
					bValidReceipt = bValidReceipt &&
						Body->TryGetStringField(TEXT("consequence_id"), ConsequenceId) &&
						!ConsequenceId.IsEmpty() &&
						!Body->HasField(TEXT("corpse_container_id")) &&
						!Body->HasField(TEXT("loot_custody_id")) &&
						!Body->HasField(TEXT("items")) &&
						!Body->HasField(TEXT("claim_available"));
				}
				else
				{
					bValidReceipt = false;
				}

				if (!bValidReceipt || !IsValid(Victim) || Victim->GetWorld() != GameMode->GetWorld())
				{
					const FString ErrorCode = Response.ErrorCode.IsNone()
						? TEXT("INVALID_DEATH_RECEIPT") : Response.ErrorCode.ToString();
					UE_LOG(LogProxima, Error,
						TEXT("NPC death event %s remains pending: %s (%s)."),
						*EventId.ToString(), *ErrorCode, *Response.ErrorMessage);
					if (Response.bRetryable)
					{
						GameMode->ScheduleNpcDeathRetry(Event);
					}
					return;
				}

				FProximaNpcDeathReceipt Receipt;
				Receipt.EventId = EventId;
				Receipt.bReplayed = bReplayed;
				Receipt.CorpseContainerId = CorpseContainerId;
				Receipt.LootCustodyId = LootCustodyId;
				Receipt.ConsequenceId = ConsequenceId;
				Receipt.SnapshotRevision = static_cast<uint64>(SnapshotRevisionValue);
				Receipt.Items = MoveTemp(ParsedItems);
				Receipt.bClaimAvailable = bClaimAvailable;
				if (!Receipt.IsValidFor(Event))
				{
					UE_LOG(LogProxima, Error, TEXT("Durable NPC death receipt failed role/event validation for %s."),
						*EventId.ToString());
					return;
				}
				GameMode->AcceptedNpcDeathReceipts.Add(EventId, Receipt);
				GameMode->ProcessedNpcDeathEventIds.Add(EventId, TWeakObjectPtr<AActor>(Victim));
				GameMode->PendingNpcDeathEvents.Remove(EventId);
				GameMode->NpcDeathRetryAttempts.Remove(EventId);
				UE_LOG(LogProxima, Log, TEXT("Durable NPC death receipt accepted for event %s (replayed=%s)."),
					*EventId.ToString(), bReplayed ? TEXT("true") : TEXT("false"));
				GameMode->NpcDeathCommitted.Broadcast(Event, Receipt);
				if (!IsValid(GameMode) || !GameMode->HasAuthority() || !IsValid(Victim))
				{
					return;
				}
				if (AProximaGuardActor* Guard = Cast<AProximaGuardActor>(Victim))
				{
					Guard->RetryPendingDeathEventOnServer();
				}
				else if (AProximaCivilianActor* Civilian = Cast<AProximaCivilianActor>(Victim))
				{
					Civilian->RetryPendingDeathEventOnServer();
				}
			}),
		FailureReason))
	{
		PendingNpcDeathEventIds.Remove(DeathEvent.EventId);
		UE_LOG(LogProxima, Error, TEXT("NPC death event %s remains pending: %s."),
			*DeathEvent.EventId.ToString(), *FailureReason);
		ScheduleNpcDeathRetry(DeathEvent);
		return FProximaNpcDeathReceipt();
	}
	return FProximaNpcDeathReceipt();
}

void AProximaGameMode::ScheduleNpcDeathRetry(const FProximaNpcDeathEvent& DeathEvent)
{
	if (!HasAuthority() || !GetWorld() || !DeathEvent.EventId.IsValid() ||
		!PendingNpcDeathEvents.Contains(DeathEvent.EventId))
	{
		return;
	}

	int32& AttemptCount = NpcDeathRetryAttempts.FindOrAdd(DeathEvent.EventId);
	if (AttemptCount >= 4)
	{
		UE_LOG(LogProxima, Error,
			TEXT("NPC death event %s exhausted bounded live retries; check the local outbox and service before recovery."),
			*DeathEvent.EventId.ToString());
		return;
	}
	++AttemptCount;

	const float DelaySeconds = FMath::Min(8.0f, FMath::Pow(2.0f, static_cast<float>(AttemptCount - 1)));
	TWeakObjectPtr<AProximaGameMode> WeakGameMode(this);
	const FTimerDelegate RetryDelegate = FTimerDelegate::CreateLambda(
		[WeakGameMode, DeathEvent]()
		{
			if (AProximaGameMode* GameMode = WeakGameMode.Get())
			{
				GameMode->HandleNpcDeathOnServer(DeathEvent);
			}
		});
	FTimerHandle RetryTimer;
	GetWorldTimerManager().SetTimer(RetryTimer, RetryDelegate, DelaySeconds, false);
}

bool AProximaGameMode::BootstrapAuthenticatedParticipant(
	AProximaCharacter* Character,
	const FProximaParticipantId& AuthenticatedParticipantId,
	const FGuid& WeaponInstanceId,
	const FProximaRaidParticipantAdmissionPolicy& AdmissionPolicy,
	const FProximaWeaponEligibilityCheck& WeaponPolicy,
	const FProximaHitscanShotValidator& ShotPolicy,
	const FProximaExtractionEligibilityCheck& ExtractionPolicy,
	TArray<FProximaInventoryItem> InitialItems)
{
	UWorld* World = GetWorld();
	AProximaGameState* RaidGameState = GetProximaGameState();
	FGuid RaidInstanceId;
	APlayerController* PlayerController = IsValid(Character) ? Cast<APlayerController>(Character->GetController()) : nullptr;
	UProximaExtractionComponent* Extraction = IsValid(Character) ? Character->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	UProximaInteractionComponent* Interaction = IsValid(Character) ? Character->GetInteractionComponent() : nullptr;
	UProximaInventoryComponent* Inventory = IsValid(Character) ? Character->GetInventoryComponent() : nullptr;
	UProximaInventoryContainerComponent* Destination = IsValid(Character) ? Character->GetRaidInventoryDestination() : nullptr;
	UProximaHealthComponent* Health = IsValid(Character) ? Character->GetHealthComponent() : nullptr;

	FName CurrentMapId = NAME_None;
	const bool bApprovedMap = World && World->GetOutermost() &&
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), CurrentMapId);
	if (bApprovedMap && !bNativeMapRuntimeBindingsValidated)
	{
		return false;
	}

	if (!HasAuthority() || !World || World->GetAuthGameMode<AProximaGameMode>() != this ||
		!HasConfiguredExtractionEndpoint(World) ||
		!IsValid(Character) || Character->GetWorld() != World || !Character->HasAuthority() ||
		!PlayerController || !PlayerController->HasAuthority() || PlayerController->GetPawn() != Character ||
		!PlayerController->GetPlayerState<APlayerState>() || !IsValid(Extraction) ||
		!IsValid(Extraction->GetOwner()) || Extraction->GetOwner() != Character || !Extraction->GetOwner()->HasAuthority() ||
		!IsValid(Health) || Health->GetOwner() != Character ||
		!IsValid(Interaction) || Interaction->GetOwner() != Character ||
		!IsValid(Inventory) || Inventory->GetOwner() != Character || Inventory->IsInitialized() ||
		!IsValid(Destination) || Destination->GetOwner() != Character || Destination->GetContainerId().IsValid() ||
		ParticipantInventoryMaxItemSlots < 1 || ParticipantInventoryMaxItemSlots > 100 ||
		!FMath::IsFinite(LootInteractionRangeCm) || LootInteractionRangeCm <= 0 ||
		!FMath::IsFinite(LootRequestBurstCapacity) || LootRequestBurstCapacity <= 0 ||
		!FMath::IsFinite(LootRequestsPerSecond) || LootRequestsPerSecond <= 0 ||
		InitialItems.Num() > ParticipantInventoryMaxItemSlots ||
		!AuthenticatedParticipantId.IsValid() || !WeaponInstanceId.IsValid() ||
		!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RaidGameState->RaidInstanceId.TryToGuid(RaidInstanceId) ||
		!AdmissionPolicy.IsBound() || !WeaponPolicy.IsBound() || !ShotPolicy.IsBound() || !ExtractionPolicy.IsBound() ||
		RegisteredParticipants.Contains(AuthenticatedParticipantId.Value) ||
		FinalizedResults.Contains(AuthenticatedParticipantId.Value) ||
		ParticipantIdsByController.Contains(TWeakObjectPtr<APlayerController>(PlayerController)) ||
		Extraction->bParticipantIdentityBound || Extraction->bParticipantEligible ||
		Extraction->ExtractionState != EProximaExtractionState::Inactive ||
		Extraction->FinalizedResult.ParticipantId.IsValid() ||
		Extraction->bRequiresInjectedExtractionPolicy || Extraction->InjectedExtractionPolicy.IsBound())
	{
		return false;
	}

	FGuid RevalidatedRaidInstanceId;
	TSet<FGuid> InitialItemIds;
	for (const FProximaInventoryItem& Item : InitialItems)
	{
		if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
			Item.RaidInstanceId != RaidInstanceId || InitialItemIds.Contains(Item.InstanceId) ||
			!IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity))
		{
			return false;
		}
		InitialItemIds.Add(Item.InstanceId);
	}

	if (!AdmissionPolicy.Execute(RaidGameState->RaidInstanceId, AuthenticatedParticipantId) ||
		!HasAuthority() || GetWorld() != World || !IsValid(World) ||
		World->GetAuthGameMode<AProximaGameMode>() != this || GetProximaGameState() != RaidGameState ||
		!IsValid(RaidGameState) || RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RaidGameState->RaidInstanceId.TryToGuid(RevalidatedRaidInstanceId) || RevalidatedRaidInstanceId != RaidInstanceId ||
		!HasConfiguredExtractionEndpoint(World) || !IsValid(Character) || !Character->HasAuthority() ||
		!IsValid(PlayerController) || Character->GetController() != PlayerController || !PlayerController->HasAuthority() ||
		PlayerController->GetPawn() != Character || !PlayerController->GetPlayerState<APlayerState>() ||
		!IsValid(Extraction) || !IsValid(Extraction->GetOwner()) || Extraction->GetOwner() != Character ||
		!Extraction->GetOwner()->HasAuthority() ||
		!AuthenticatedParticipantId.IsValid() || !WeaponInstanceId.IsValid() ||
		!AdmissionPolicy.IsBound() || !WeaponPolicy.IsBound() || !ShotPolicy.IsBound() || !ExtractionPolicy.IsBound() ||
		RegisteredParticipants.Contains(AuthenticatedParticipantId.Value) ||
		FinalizedResults.Contains(AuthenticatedParticipantId.Value) ||
		ParticipantIdsByController.Contains(TWeakObjectPtr<APlayerController>(PlayerController)) ||
		Extraction->bParticipantIdentityBound || Extraction->bParticipantEligible ||
		Extraction->ExtractionState != EProximaExtractionState::Inactive ||
		Extraction->FinalizedResult.ParticipantId.IsValid() ||
		Extraction->bRequiresInjectedExtractionPolicy || Extraction->InjectedExtractionPolicy.IsBound())
	{
		return false;
	}

	if (!Character->InstallRaidWeaponPolicies(RaidInstanceId, WeaponInstanceId, WeaponPolicy, ShotPolicy))
	{
		return false;
	}

	if (!Extraction->InstallExtractionEligibilityPolicyOnServer(ExtractionPolicy))
	{
		return false;
	}

	Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateUObject(
		this, &AProximaGameMode::ValidateLootRequestOnServer));
	Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateUObject(
		this, &AProximaGameMode::ValidateInventoryTransferOnServer));
	if (!Interaction->ConfigureLootInteractionOnServer(
			LootInteractionRangeCm, LootRequestBurstCapacity, LootRequestsPerSecond) ||
		!Character->InitializeRaidInventoryOnServer(RaidInstanceId, ParticipantInventoryMaxItemSlots))
	{
		return false;
	}
	if (!ProximaRaidServices::BindDurableLootTransfer(this, Character, AuthenticatedParticipantId))
	{
		return false;
	}
	for (const FProximaInventoryItem& Item : InitialItems)
	{
		if (!Destination->AddItem(Item))
		{
			return false;
		}
	}

	if (!Character->BindRaidParticipantIdentity(AuthenticatedParticipantId))
	{
		return false;
	}

	Health->OnDamageTransactionApplied.AddUniqueDynamic(this, &AProximaGameMode::HandleParticipantDamageTransaction);
	if (bServiceAdmissionConfirmed)
	{
		bServiceAdmissionConfirmed = false;
	}
	return true;
}

bool AProximaGameMode::IsLootItemDefinitionApprovedOnServer(const FName DefinitionId, const int32 Quantity) const
{
	if (!HasAuthority() || DefinitionId.IsNone() || Quantity <= 0)
	{
		return false;
	}

	const FProximaLootItemDefinition* Match = nullptr;
	for (const FProximaLootItemDefinition& Definition : LootItemDefinitions)
	{
		if (Definition.DefinitionId != DefinitionId)
		{
			continue;
		}
		if (Match)
		{
			return false;
		}
		Match = &Definition;
	}
	return Match && Match->MaxStackQuantity > 0 && Quantity <= Match->MaxStackQuantity;
}

bool AProximaGameMode::ConfigureLootSourceOnServer(AProximaLootSource* LootSource)
{
	if (!HasAuthority() || !GetWorld() || GetWorld()->GetAuthGameMode<AProximaGameMode>() != this ||
		!IsValid(LootSource) || LootSource->GetWorld() != GetWorld() || !LootSource->HasAuthority())
	{
		return false;
	}
	LootSource->SetLootAccessValidator(FProximaLootAccessValidator::CreateUObject(
		this, &AProximaGameMode::ValidateLootAccessOnServer));
	return true;
}

bool AProximaGameMode::ValidateLootRequestOnServer(const APawn* Pawn) const
{
	const UProximaInteractionComponent* Interaction = IsValid(Pawn)
		? Pawn->FindComponentByClass<UProximaInteractionComponent>() : nullptr;
	return IsActiveParticipant(Pawn) && IsValid(Interaction) && Interaction->GetOwner() == Pawn &&
		Interaction->HasValidLootInteractionConfigurationOnServer();
}

bool AProximaGameMode::ValidateLootAccessOnServer(const APawn* Pawn, const AProximaLootSource* LootSource) const
{
	const AProximaGameState* RaidState = GetProximaGameState();
	FGuid RaidId;
	return IsActiveParticipant(Pawn) && IsValid(LootSource) && LootSource->GetWorld() == GetWorld() &&
		RaidState && RaidState->RaidPhase == EProximaRaidPhase::Active &&
		RaidState->RaidInstanceId.TryToGuid(RaidId) && LootSource->GetLootRaidInstanceId() == RaidId;
}

bool AProximaGameMode::ValidateInventoryTransferOnServer(const AActor* Participant,
	const UProximaInventoryContainerComponent* Source,
	const UProximaInventoryContainerComponent* Destination,
	const FProximaInventoryItem& Item) const
{
	const APawn* Pawn = Cast<APawn>(Participant);
	const UProximaInventoryComponent* Inventory = IsValid(Pawn)
		? Pawn->FindComponentByClass<UProximaInventoryComponent>() : nullptr;
	const AProximaGameState* RaidState = GetProximaGameState();
	FGuid RaidId;
	return IsActiveParticipant(Pawn) && IsValid(Inventory) && Inventory->IsInitialized() &&
		Inventory->GetRaidInstanceId().IsValid() && IsValid(Source) && IsValid(Destination) &&
		RaidState && RaidState->RaidPhase == EProximaRaidPhase::Active &&
		RaidState->RaidInstanceId.TryToGuid(RaidId) && Inventory->GetRaidInstanceId() == RaidId &&
		Source->GetRaidInstanceId() == RaidId && Destination->GetRaidInstanceId() == RaidId &&
		Destination->GetOwner() == Pawn && !Destination->IsLootClaimOnly() &&
		Source->CanParticipantAccess(Pawn) && Destination->CanParticipantAccess(Pawn) &&
		Destination->CanFitItemOnServer(Item) &&
		Item.RaidInstanceId == RaidId && IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity);
}

bool AProximaGameMode::FinalizeParticipantOutcome(UProximaExtractionComponent* Participant, EProximaRaidOutcome Outcome, const FString& Reason)
{
	FProximaParticipantId ParticipantId;
	return FindParticipantId(Participant, ParticipantId) && FinalizeParticipantOutcomeById(ParticipantId, Outcome, Reason);
}

void AProximaGameMode::HandleParticipantDamageTransaction(const FProximaDamageResult& DamageResult)
{
	if (!HasAuthority() || !DamageResult.bEliminated || !DamageResult.TransactionId.IsValid() ||
		!IsValid(DamageResult.Target) || DamageResult.Target->GetWorld() != GetWorld())
	{
		return;
	}

	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		const UProximaExtractionComponent* Participant = Entry.Value.Get();
		if (!IsValid(Participant) || Participant->GetOwner() != DamageResult.Target)
		{
			continue;
		}

		FProximaParticipantId ParticipantId;
		if (FindParticipantId(Participant, ParticipantId))
		{
			FinalizeParticipantOutcomeById(
				ParticipantId, EProximaRaidOutcome::Killed, TEXT("KilledByServerDamageTransaction"));
		}
		return;
	}
}

bool AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase CurrentPhase, EProximaRaidPhase NewPhase)
{
	switch (CurrentPhase)
	{
	case EProximaRaidPhase::Creating:
		return NewPhase == EProximaRaidPhase::WaitingPlayers || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::WaitingPlayers:
		return NewPhase == EProximaRaidPhase::Active || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::Active:
		return NewPhase == EProximaRaidPhase::Paused || NewPhase == EProximaRaidPhase::Closing;
	case EProximaRaidPhase::Paused:
		return NewPhase == EProximaRaidPhase::Active || NewPhase == EProximaRaidPhase::Closing;
	case EProximaRaidPhase::Closing:
		return NewPhase == EProximaRaidPhase::Complete || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::Complete:
	case EProximaRaidPhase::Aborted:
	default:
		return false;
	}
}

bool AProximaGameMode::CanFinalizeRaid(int32 RegisteredParticipantCount, int32 FinalizedParticipantCount)
{
	return RegisteredParticipantCount > 0 && FinalizedParticipantCount == RegisteredParticipantCount;
}

AProximaGameState* AProximaGameMode::GetProximaGameState() const
{
	return GetGameState<AProximaGameState>();
}

bool AProximaGameMode::RegisterParticipant(UProximaExtractionComponent* Participant)
{
	if (!HasAuthority() || !IsValid(Participant) || Participant->GetWorld() != GetWorld() ||
		!Participant->GetOwner() || !Participant->GetOwner()->HasAuthority())
	{
		return false;
	}

	const APawn* OwnerPawn = Cast<APawn>(Participant->GetOwner());
	APlayerController* PlayerController = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr;
	const APlayerState* PlayerState = PlayerController ? PlayerController->GetPlayerState<APlayerState>() : nullptr;
	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!Participant->bParticipantIdentityBound || !Participant->BoundParticipantId.IsValid() ||
		!PlayerController || !PlayerController->HasAuthority() || !PlayerState || !RaidGameState ||
		(RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers && RaidGameState->RaidPhase != EProximaRaidPhase::Active &&
			RaidGameState->RaidPhase != EProximaRaidPhase::Paused))
	{
		return false;
	}

	const FString ParticipantKey = Participant->BoundParticipantId.Value;
	if (FinalizedResults.Contains(ParticipantKey))
	{
		return false;
	}

	if (TWeakObjectPtr<UProximaExtractionComponent>* ExistingParticipant = RegisteredParticipants.Find(ParticipantKey))
	{
		if (ExistingParticipant->Get() != Participant)
		{
			return false;
		}

		ParticipantIdsByController.Add(TWeakObjectPtr<APlayerController>(PlayerController), Participant->BoundParticipantId);
		return true;
	}

	if (RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers)
	{
		return false;
	}

	RegisteredParticipants.Add(ParticipantKey, Participant);
	ParticipantIdsByController.Add(TWeakObjectPtr<APlayerController>(PlayerController), Participant->BoundParticipantId);
	return true;
}

bool AProximaGameMode::HasEligibleParticipant() const
{
	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (!FinalizedResults.Contains(Entry.Key))
		{
			if (const UProximaExtractionComponent* Participant = Entry.Value.Get(); Participant && Participant->bParticipantEligible)
			{
				return true;
			}
		}
	}

	return false;
}

bool AProximaGameMode::FindParticipantId(const UProximaExtractionComponent* Participant, FProximaParticipantId& OutParticipantId) const
{
	if (!IsValid(Participant) || !Participant->bParticipantIdentityBound || !Participant->BoundParticipantId.IsValid())
	{
		return false;
	}

	const TWeakObjectPtr<UProximaExtractionComponent>* RegisteredParticipant = RegisteredParticipants.Find(Participant->BoundParticipantId.Value);
	if (!RegisteredParticipant || RegisteredParticipant->Get() != Participant)
	{
		return false;
	}

	OutParticipantId = Participant->BoundParticipantId;
	return true;
}

bool AProximaGameMode::IsActiveParticipant(const APawn* Pawn) const
{
	const AProximaGameState* RaidState = GetProximaGameState();
	if (!HasAuthority() || !IsValid(Pawn) || !Pawn->HasAuthority() || Pawn->GetWorld() != GetWorld() ||
		!RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active)
	{
		return false;
	}

	APlayerController* Controller = Cast<APlayerController>(Pawn->GetController());
	const UProximaExtractionComponent* Participant = Pawn->FindComponentByClass<UProximaExtractionComponent>();
	FProximaParticipantId ParticipantId;
	const FProximaParticipantId* ControllerId = Controller ? ParticipantIdsByController.Find(TWeakObjectPtr<APlayerController>(Controller)) : nullptr;
	return Controller && Controller->HasAuthority() && Controller->GetPawn() == Pawn &&
		Controller->GetPlayerState<APlayerState>() && IsValid(Participant) && Participant->bParticipantEligible &&
		Participant->ExtractionState != EProximaExtractionState::Settling &&
		FindParticipantId(Participant, ParticipantId) && ControllerId && ControllerId->Value == ParticipantId.Value &&
		!FinalizedResults.Contains(ParticipantId.Value);
}

bool AProximaGameMode::RecordExtractionOutcome(UProximaExtractionComponent* Participant)
{
	if (!HasAuthority() || !IsValid(Participant) || !Participant->bParticipantEligible ||
		Participant->ExtractionState != EProximaExtractionState::Holding)
	{
		return false;
	}
	if (bLocalRaidStartupFlowStarted && !bServiceWeaponStateVerified)
	{
		Participant->CancellationReason = TEXT("Extraction blocked: durable weapon magazine custody is unavailable.");
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	FProximaParticipantId ParticipantId;
	if (!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Active ||
		!FindParticipantId(Participant, ParticipantId) || FinalizedResults.Contains(ParticipantId.Value) ||
		!Participant->IdempotencyKey.IsValid())
	{
		return false;
	}

	const AProximaCharacter* Character = Cast<AProximaCharacter>(Participant->GetOwner());
	const UProximaInventoryContainerComponent* Destination =
		Character ? Character->GetRaidInventoryDestination() : nullptr;
	UProximaInventoryComponent* Inventory = Character ? Character->GetInventoryComponent() : nullptr;
	FGuid CurrentRaidGuid;
	if (!Character || !IsValid(Inventory) || !IsValid(Destination) || Destination->GetOwner() != Character ||
		!RaidGameState->RaidInstanceId.TryToGuid(CurrentRaidGuid) ||
		Destination->GetRaidInstanceId() != CurrentRaidGuid)
	{
		return false;
	}
	TArray<TPair<FGuid, FGuid>> PendingClaims;
	Inventory->GetPendingLootRecoveryOperationsOnServer(PendingClaims);
	if (!PendingClaims.IsEmpty())
	{
		Participant->CancellationReason = TEXT("Extraction blocked: a loot transfer is still unresolved.");
		return false;
	}

	FName MapId = NAME_None;
	const UWorld* World = GetWorld();
	if (!World || !World->GetOutermost() ||
		!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			World->GetOutermost()->GetName(), MapId))
	{
		Participant->CancellationReason = TEXT("Extraction rejected: current world is not an approved ship interior.");
		return false;
	}

	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance
		? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api)
	{
		Participant->CancellationReason = TEXT("Durable game service subsystem is unavailable.");
		return false;
	}

	FGuid Operation;
	TArray<FProximaInventoryItem> SnapshotItems;
	FName SnapshotFailure;
	if (!FGuid::ParseExact(Participant->IdempotencyKey.Value, EGuidFormats::DigitsLower, Operation) ||
		!Operation.IsValid() || Operation.ToString(EGuidFormats::DigitsLower) != Participant->IdempotencyKey.Value ||
		!Inventory->BeginInventoryMutationFenceOnServer(Operation, SnapshotItems, SnapshotFailure))
	{
		Participant->CancellationReason = TEXT("Extraction blocked: inventory could not be fenced and captured.");
		return false;
	}
	for (const FProximaInventoryItem& Item : SnapshotItems)
	{
		if (!IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity))
		{
			Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(Operation);
			Participant->CancellationReason = TEXT("Extraction rejected: loot snapshot contains an unapproved item definition.");
			return false;
		}
	}

	FProximaRaidResult ResultDraft;
	ResultDraft.RaidInstanceId = RaidGameState->RaidInstanceId;
	ResultDraft.ParticipantId = ParticipantId;
	ResultDraft.Outcome = EProximaRaidOutcome::Extracted;
	ResultDraft.Reason = TEXT("ExtractionCompleted");
	ResultDraft.LootSnapshotRef = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	ResultDraft.FinalizedSequence = RaidGameState->RaidSequence + FinalizedResults.Num() + 1;
	ResultDraft.IdempotencyKey = Participant->IdempotencyKey;

	Participant->ExtractionState = EProximaExtractionState::Settling;
	++Participant->Sequence;
	Participant->GetOwner()->ForceNetUpdate();

	TWeakObjectPtr<AProximaGameMode> WeakGameMode(this);
	TWeakObjectPtr<UProximaExtractionComponent> WeakParticipant(Participant);
	FString FailureReason;
	if (!Api->SubmitRaidExtraction(
		MapId.ToString(),
		ResultDraft,
		SnapshotItems,
		AdmittedLoadoutProvenance,
		TSharedPtr<FJsonObject>(),
		Inventory,
		FProximaGameApiCompletion::CreateLambda(
			[WeakGameMode, WeakParticipant, MapId, Operation](const FProximaGameApiResponse& Response)
			{
				AProximaGameMode* GameMode = WeakGameMode.Get();
				UProximaExtractionComponent* Extraction = WeakParticipant.Get();
				if (!GameMode || !GameMode->HasAuthority() || !IsValid(Extraction) ||
					Extraction->ExtractionState != EProximaExtractionState::Settling)
				{
					return;
				}

				Extraction->CancellationReason = Response.bSucceeded
					? TEXT("Settlement committed; inventory reconciliation remains unavailable.")
					: FString::Printf(TEXT("Extraction outcome unconfirmed: %s: %s"),
						*Response.ErrorCode.ToString(), *Response.ErrorMessage).Left(256);
				++Extraction->Sequence;
				Extraction->GetOwner()->ForceNetUpdate();
				if (!Response.bSucceeded)
				{
					UE_LOG(LogProxima, Error, TEXT("Raid extraction settlement failed (%s, correlation %s)."),
						*Response.ErrorCode.ToString(), *Response.CorrelationId);
					UGameInstance* Instance = GameMode->GetGameInstance();
					UProximaGameApiSubsystem* RecoveryApi = Instance
						? Instance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
					FString RecoveryFailure;
					if (RecoveryApi)
					{
						RecoveryApi->QueryJournaledExtractionStatus(MapId.ToString(), Operation,
							FProximaGameApiCompletion::CreateLambda(
								[WeakParticipant](const FProximaGameApiResponse& Status)
								{
									UProximaExtractionComponent* Current = WeakParticipant.Get();
									if (!IsValid(Current) || Current->ExtractionState != EProximaExtractionState::Settling)
										return;
									FString State;
									if (Status.bSucceeded && Status.Body.IsValid() &&
										Status.Body->TryGetStringField(TEXT("state"), State))
									{
										Current->CancellationReason = State == TEXT("COMMITTED")
											? TEXT("Settlement committed; inventory reconciliation remains unavailable.")
											: TEXT("Settlement remains unknown; the inventory stays locked.");
										++Current->Sequence;
										Current->GetOwner()->ForceNetUpdate();
									}
								}), RecoveryFailure);
					}
				}
			}),
		FailureReason))
	{
		Participant->CancellationReason = FString::Printf(
			TEXT("Extraction outcome unconfirmed: %s"), *FailureReason).Left(256);
		++Participant->Sequence;
		Participant->GetOwner()->ForceNetUpdate();
		UE_LOG(LogProxima, Error, TEXT("Raid extraction dispatch was not confirmed: %s"), *FailureReason);
		return false;
	}
	return true;
}

bool AProximaGameMode::StoreFinalizedResult(
	const FProximaParticipantId& ParticipantId,
	const EProximaRaidOutcome Outcome,
	const FString& Reason,
	const FProximaIdempotencyKey& IdempotencyKey,
	const FString& LootSnapshotRef,
	const int32 FinalizedSequence)
{
	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!HasAuthority() || !ParticipantId.IsValid() || !RaidGameState || !RaidGameState->RaidInstanceId.IsValid() ||
		FinalizedResults.Contains(ParticipantId.Value))
	{
		return false;
	}

	FProximaRaidResult Result;
	Result.RaidInstanceId = RaidGameState->RaidInstanceId;
	Result.ParticipantId = ParticipantId;
	Result.Outcome = Outcome;
	Result.Reason = Reason.Left(256);
	Result.LootSnapshotRef = LootSnapshotRef;
	Result.FinalizedSequence = FinalizedSequence > 0
		? FinalizedSequence : RaidGameState->RaidSequence + FinalizedResults.Num() + 1;
	Result.IdempotencyKey = IdempotencyKey.IsValid() ? IdempotencyKey : FProximaIdempotencyKey();
	if (!Result.IdempotencyKey.IsValid())
	{
		Result.IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	}
	Result.FinalizedAtServerTime = GetWorld() ? static_cast<double>(GetWorld()->GetTimeSeconds()) : 0.0;

	if (TWeakObjectPtr<UProximaExtractionComponent>* RegisteredParticipant = RegisteredParticipants.Find(ParticipantId.Value))
	{
		if (UProximaExtractionComponent* Participant = RegisteredParticipant->Get())
		{
			if (!Participant->SetFinalizedResultOnServer(Result))
			{
				return false;
			}
		}
	}

	if (!RaidGameState->AddAuthoritativeRaidResult(Result))
	{
		return false;
	}

	FinalizedResults.Add(ParticipantId.Value, Result);
	return true;
}

bool AProximaGameMode::TransitionRaidPhaseInternal(EProximaRaidPhase NewPhase, const TCHAR* ExtractionCancellationReason)
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || !IsTransitionAllowed(RaidGameState->RaidPhase, NewPhase))
	{
		return false;
	}

	RaidGameState->SetAuthoritativeRaidState(RaidGameState->RaidInstanceId, NewPhase, RaidGameState->RaidSequence + 1);
	if (NewPhase == EProximaRaidPhase::Closing || NewPhase == EProximaRaidPhase::Aborted)
	{
		CancelActiveExtractions(ExtractionCancellationReason);
	}
	return true;
}

void AProximaGameMode::UpdateRaidCompletionState()
{
	if (!HasAuthority() || !CanFinalizeRaid(RegisteredParticipants.Num(), FinalizedResults.Num()))
	{
		return;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		return;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidClosed")))
		{
			return;
		}
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Closing)
	{
		CompleteRaid();
	}
}

void AProximaGameMode::HandleLocalStartupTimeout()
{
	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!HasAuthority() || !RaidGameState ||
		RaidGameState->FrontendMode != EProximaFrontendMode::AdmissionPending)
	{
		return;
	}

	bLocalRaidStartupTimedOut = true;
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(LocalPossessionTimer);
	FinishLocalRaidStartup(false, ServiceAdmittedParticipantId,
		TEXT("Authenticated admission and server-side participant bootstrap timed out. No active raid was started; admission and custody may require authoritative recovery."));
}

bool AProximaGameMode::FinalizeUnresolvedParticipants(EProximaRaidOutcome Outcome, const FString& Reason)
{
	if (!HasAuthority() || (Outcome != EProximaRaidOutcome::Abandoned && Outcome != EProximaRaidOutcome::Aborted))
	{
		return false;
	}

	bool bAllFinalized = true;
	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (FinalizedResults.Contains(Entry.Key))
		{
			continue;
		}

		FProximaParticipantId ParticipantId;
		ParticipantId.Value = Entry.Key;
		if (!FinalizeParticipantOutcomeById(ParticipantId, Outcome, Reason))
		{
			bAllFinalized = false;
		}
	}

	return bAllFinalized;
}

void AProximaGameMode::CancelActiveExtractions(const TCHAR* Reason)
{
	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (UProximaExtractionComponent* Participant = Entry.Value.Get())
		{
			Participant->bParticipantEligible = false;
			Participant->CancelOnServer(Reason);
		}
	}
}
