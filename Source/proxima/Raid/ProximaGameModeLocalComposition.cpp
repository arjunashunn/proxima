#include "Raid/ProximaGameMode.h"

#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"
#include "AI/ProximaNpcEncounter.h"
#include "Combat/ProximaHealthComponent.h"
#include "Core/ProximaLog.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Raid/ProximaRaidRuntimeCatalog.h"
#include "TimerManager.h"

bool AProximaGameMode::LoadRuntimeCatalog(FString& OutFailure)
{
	if (RuntimeCatalog.IsValid()) return true;
	FProximaRaidRuntimeCatalog Loaded;
	if (!HasAuthority() || !FProximaRaidRuntimeCatalog::Load(Loaded, OutFailure)) return false;
	RuntimeCatalog = MakeShared<FProximaRaidRuntimeCatalog>(MoveTemp(Loaded));
	LootItemDefinitions.Reset();
	for (const auto& Item : RuntimeCatalog->ItemLimits)
	{
		FProximaLootItemDefinition Definition;
		Definition.DefinitionId = Item.Key;
		Definition.MaxStackQuantity = Item.Value;
		LootItemDefinitions.Add(Definition);
	}
	ParticipantInventoryMaxItemSlots = RuntimeCatalog->InventorySlots;
	LootInteractionRangeCm = RuntimeCatalog->InteractionRange;
	LootRequestBurstCapacity = RuntimeCatalog->RequestBurstCapacity;
	LootRequestsPerSecond = RuntimeCatalog->RequestsPerSecond;
	return true;
}

void AProximaGameMode::TryStartConfiguredLocalRaid()
{
	UWorld* World = GetWorld();
	AProximaGameState* State = GetProximaGameState();
	if (!HasAuthority() || !World) return;
	if (!State || State->FrontendMode != EProximaFrontendMode::AdmissionPending || bLocalRaidStartupFlowStarted)
	{
		World->GetTimerManager().ClearTimer(LocalPossessionTimer);
		return;
	}
	APlayerController* Controller = World->GetFirstPlayerController();
	AProximaCharacter* Character = Controller ? Cast<AProximaCharacter>(Controller->GetPawn()) : nullptr;
	if (!IsValid(Character) || !Controller->IsLocalController() || !Controller->GetPlayerState<APlayerState>()) return;
	FName MapId;
	if (!World->GetOutermost() ||
		!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), MapId)) return;
	World->GetTimerManager().ClearTimer(LocalPossessionTimer);
	FString Failure;
	StartLocalRaidForParticipant(Character, MapId,
		FProximaLocalRaidStartupCompletion::CreateLambda([](bool, const FProximaParticipantId&, const FString&) {}),
		Failure);
}

bool AProximaGameMode::StartLocalRaidForParticipant(AProximaCharacter* Character, FName MapId,
	FProximaLocalRaidStartupCompletion Completion, FString& OutFailureReason)
{
	OutFailureReason.Reset();
	const AProximaGameState* State = GetProximaGameState();
	if (!HasAuthority() || bLocalRaidStartupFlowStarted || bLocalRaidStartupFinished ||
		!State || State->FrontendMode != EProximaFrontendMode::AdmissionPending ||
		State->RaidPhase != EProximaRaidPhase::WaitingPlayers)
	{
		OutFailureReason = TEXT("Local raid startup is unavailable or already finished.");
		Completion.ExecuteIfBound(false, FProximaParticipantId(), OutFailureReason);
		return false;
	}
	if (!IsValid(Character) ||
		Character->GetWorld() != GetWorld() || !Completion.IsBound() ||
		!LoadRuntimeCatalog(OutFailureReason) ||
		!RuntimeCatalog->ConfigureExtractionEndpoints(GetWorld(), MapId, OutFailureReason))
	{
		if (OutFailureReason.IsEmpty()) OutFailureReason = TEXT("Local raid composition is unavailable or already started.");
		if (GIsAutomationTesting)
		{
			UE_LOG(LogProxima, Display, TEXT("StartLocalRaidForParticipant rejected (Map=%s): %s"),
				*MapId.ToString(), *OutFailureReason);
		}
		else
		{
			UE_LOG(LogProxima, Error, TEXT("StartLocalRaidForParticipant rejected (Map=%s): %s"),
				*MapId.ToString(), *OutFailureReason);
		}
		if (AProximaGameState* MutableState = GetProximaGameState())
			MutableState->SetAuthoritativeFrontendMode(EProximaFrontendMode::Rejected, OutFailureReason);
		Completion.ExecuteIfBound(false, FProximaParticipantId(), OutFailureReason);
		return false;
	}
	bLocalRaidStartupFlowStarted = true;
	LocalRaidStartupCharacter = Character;
	LocalRaidStartupCompletion = MoveTemp(Completion);
	TWeakObjectPtr<AProximaGameMode> WeakMode(this);
	TWeakObjectPtr<AProximaCharacter> WeakCharacter(Character);
	const bool bQueued = RequestLocalRaidAdmission(MapId,
		FProximaLocalRaidAdmissionCompletion::CreateLambda(
			[WeakMode, WeakCharacter, MapId](const FProximaParticipantId& ParticipantId, const FString& AdmissionFailure)
			{
				AProximaGameMode* Mode = WeakMode.Get();
				if (!Mode || !Mode->CanContinueLocalRaidStartup()) return;
				if (!AdmissionFailure.IsEmpty() || !ParticipantId.IsValid())
				{
					Mode->FinishLocalRaidStartup(false, ParticipantId,
						AdmissionFailure.IsEmpty() ? TEXT("Service returned no valid participant.") : AdmissionFailure);
					return;
				}
				Mode->RecoverAndComposeAdmittedLocalParticipant(WeakCharacter.Get(), MapId, ParticipantId);
			}), OutFailureReason);
	if (!bQueued)
	{
		FinishLocalRaidStartup(false, FProximaParticipantId(), OutFailureReason);
		return false;
	}
	return true;
}

bool AProximaGameMode::CanContinueLocalRaidStartup() const
{
	const AProximaGameState* State = GetProximaGameState();
	return HasAuthority() && bLocalRaidStartupFlowStarted && !bLocalRaidStartupFinished &&
		!bLocalRaidStartupTimedOut && State &&
		State->FrontendMode == EProximaFrontendMode::AdmissionPending &&
		State->RaidPhase == EProximaRaidPhase::WaitingPlayers;
}

bool AProximaGameMode::IsLocalRaidStartupPendingForWorldLoot(FName MapId, const FGuid& RaidId,
	const FProximaParticipantId& ParticipantId, const FString& AdmissionId) const
{
	FGuid AdmittedRaidId;
	// Bootstrap consumes the one-shot admission policy but retains its validated identities.
	return CanContinueLocalRaidStartup() &&
		ServiceAdmittedRaidInstanceId.TryToGuid(AdmittedRaidId) && AdmittedRaidId == RaidId &&
		ServiceAdmittedMapId == MapId && ServiceAdmittedParticipantId.Value == ParticipantId.Value &&
		ParticipantId.IsValid() && !AdmissionId.IsEmpty() && ServiceAdmissionId == AdmissionId;
}

bool AProximaGameMode::IsPendingLocalRaidStartupParticipant(const AProximaCharacter* Character,
	const FProximaParticipantId& ParticipantId) const
{
	const TWeakObjectPtr<UProximaExtractionComponent>* Registered = RegisteredParticipants.Find(ParticipantId.Value);
	const APlayerController* Controller = IsValid(Character) ? Cast<APlayerController>(Character->GetController()) : nullptr;
	return CanContinueLocalRaidStartup() && ParticipantId.IsValid() &&
		ParticipantId.Value == ServiceAdmittedParticipantId.Value && Character == LocalRaidStartupCharacter.Get() &&
		Registered && Registered->IsValid() && Registered->Get()->GetOwner() == Character &&
		IsValid(Controller) && Controller->HasAuthority() && Controller->GetPawn() == Character;
}

bool AProximaGameMode::ComposeAdmittedLocalParticipant(AProximaCharacter* Character, FName MapId, FString& OutFailure)
{
	auto FailComposition = [&](const FString& Reason) -> bool
	{
		OutFailure = Reason;
		if (GIsAutomationTesting)
		{
			UE_LOG(LogProxima, Display, TEXT("ComposeAdmittedLocalParticipant failed (Map=%s): %s"),
				*MapId.ToString(), *OutFailure);
		}
		else
		{
			UE_LOG(LogProxima, Error, TEXT("ComposeAdmittedLocalParticipant failed (Map=%s): %s"),
				*MapId.ToString(), *OutFailure);
		}
		return false;
	};

	OutFailure = TEXT("Committed loadout could not be composed from the canonical catalog.");
	FGuid RaidId;
	if (!HasAuthority() || !RuntimeCatalog.IsValid() || !IsValid(Character) ||
		!ServiceAdmittedRaidInstanceId.TryToGuid(RaidId) || !AdmittedPrimaryWeaponId.IsValid())
	{
		return FailComposition(TEXT("Committed loadout prerequisites (authority, catalog, pawn, raid ID, or weapon ID) are invalid."));
	}
	if (!RuntimeCatalog->CanComposeEncounters(MapId, bServiceAdmissionResumed, OutFailure))
	{
		return FailComposition(OutFailure);
	}
	if (!bServiceWeaponStateVerified)
	{
		return FailComposition(TEXT("Durable weapon magazine custody is unavailable; raid admission remains reserved."));
	}
	if (bServiceAdmissionResumed && IsRunningDedicatedServer())
	{
		return FailComposition(TEXT("Resumed player health requires a verified recovered state on dedicated servers."));
	}
	UProximaHealthComponent* PlayerHealth = Character->FindComponentByClass<UProximaHealthComponent>();
	if (!IsValid(PlayerHealth) || PlayerHealth->HasAuthoritativeHealthPolicy())
	{
		return FailComposition(TEXT("Player health is missing or was already initialized for another admission."));
	}
	const FProximaInventoryItem* SelectedWeapon = AdmittedLoadoutItems.FindByPredicate(
		[this](const FProximaInventoryItem& Item) { return Item.InstanceId == AdmittedPrimaryWeaponId; });
	const FProximaCatalogWeapon* Weapon = SelectedWeapon ? RuntimeCatalog->Weapons.Find(SelectedWeapon->DefinitionId) : nullptr;
	UProximaWeaponComponent* WeaponComponent = Character->GetWeaponComponent();
	if (!SelectedWeapon || SelectedWeapon->Quantity != 1 || !Weapon || !IsValid(WeaponComponent))
	{
		return FailComposition(FString::Printf(
			TEXT("Admitted primary weapon '%s' is missing from the runtime weapon catalog or pawn has no WeaponComponent."),
			SelectedWeapon ? *SelectedWeapon->DefinitionId.ToString() : TEXT("None")));
	}
	const FGuid WeaponId = SelectedWeapon->InstanceId;
	const FName DefinitionId = SelectedWeapon->DefinitionId;
	const int32 VerifiedLoadedRounds = AdmittedWeaponLoadedRounds >= 0
		? FMath::Clamp(AdmittedWeaponLoadedRounds, 0, Weapon->Capacity)
		: Weapon->InitialAmmo;
	TWeakObjectPtr<AProximaGameMode> WeakMode(this);
	TWeakObjectPtr<AProximaCharacter> WeakCharacter(Character);
	const FProximaWeaponEligibilityCheck WeaponPolicy = FProximaWeaponEligibilityCheck::CreateLambda(
		[WeakMode, WeakCharacter, RaidId, WeaponId, DefinitionId](const AActor* Actor)
		{
			const AProximaGameMode* Mode = WeakMode.Get();
			const AProximaCharacter* Pawn = WeakCharacter.Get();
			const UProximaInventoryContainerComponent* Equipment = Pawn ? Pawn->GetRaidInventoryDestination() : nullptr;
			return Mode && Pawn && Actor == Pawn && Mode->IsActiveParticipant(Pawn) &&
				IsValid(Equipment) && Equipment->GetRaidInstanceId() == RaidId &&
				Equipment->GetItems().ContainsByPredicate([WeaponId, DefinitionId](const FProximaInventoryItem& Item)
				{ return Item.InstanceId == WeaponId && Item.DefinitionId == DefinitionId && Item.Quantity == 1; });
		});
	const FProximaHitscanShotValidator ShotPolicy = FProximaHitscanShotValidator::CreateLambda(
		[WeakCharacter, WeaponPolicy, RaidId, WeaponId, DefinitionId](const FProximaAcceptedShot& Shot)
		{
			const AProximaCharacter* Pawn = WeakCharacter.Get();
			return Pawn && Shot.Attacker == Pawn && WeaponPolicy.Execute(Pawn) &&
				Shot.RaidInstanceId == RaidId && Shot.WeaponInstanceId == WeaponId &&
				Shot.DefinitionId == DefinitionId && Shot.BallisticPolicy == EProximaBallisticPolicy::ServerTrace;
		});
	const FProximaExtractionEligibilityCheck ExtractionPolicy = FProximaExtractionEligibilityCheck::CreateLambda(
		[WeakMode, WeakCharacter, MapId](const APawn* Pawn, const AProximaExtractionZone* Zone)
		{
			const AProximaGameMode* Mode = WeakMode.Get();
			if (!Mode || Pawn != WeakCharacter.Get() || !Mode->IsActiveParticipant(Pawn) ||
				!IsValid(Zone) || Zone->GetWorld() != Mode->GetWorld() || !Zone->bAvailable || !Zone->IsConfigured() ||
				!Mode->RuntimeCatalog.IsValid()) return false;
			return Mode->RuntimeCatalog->IsConfiguredExtractionZone(MapId, Zone);
		});
	if (!WeaponComponent->SetDurableAmmoAuthorityVerifiedOnServer(true) ||
		!WeaponComponent->ConfigureWeapon(RaidId, WeaponId, DefinitionId, Weapon->Capacity, VerifiedLoadedRounds,
		Weapon->FireInterval, Weapon->ReloadDuration, Weapon->AmmoDefinitionId, EProximaBallisticPolicy::ServerTrace))
	{
		return FailComposition(FString::Printf(
			TEXT("Failed to configure WeaponComponent for '%s' (Capacity=%d, Loaded=%d, Ammo=%s)."),
			*DefinitionId.ToString(), Weapon->Capacity, VerifiedLoadedRounds, *Weapon->AmmoDefinitionId.ToString()));
	}
	const FProximaPlayerHealthPolicy& HealthPolicy = RuntimeCatalog->PlayerHealthPolicy;
	if (!PlayerHealth->InitializeHealthFromPolicyOnServer(
		HealthPolicy.InitialHealth, HealthPolicy.MaxHealth, HealthPolicy.MaxAcceptedDamage))
	{
		return FailComposition(TEXT("Explicit local player-health policy could not be initialized."));
	}
	if (!BootstrapAuthenticatedParticipant(Character, ServiceAdmittedParticipantId, WeaponId,
		MakeCurrentServiceAdmissionPolicy(), WeaponPolicy, ShotPolicy, ExtractionPolicy, AdmittedLoadoutItems))
	{
		return FailComposition(TEXT("BootstrapAuthenticatedParticipant failed for admitted local participant."));
	}

	UProximaHitscanComponent* Hitscan = NewObject<UProximaHitscanComponent>(Character);
	Character->AddInstanceComponent(Hitscan);
	Hitscan->RegisterComponent();
	const FProximaHitscanTargetValidator TargetPolicy = FProximaHitscanTargetValidator::CreateLambda(
		[WeakMode, ShotPolicy, RaidId](const FProximaAcceptedShot& Shot, const AActor* Target)
		{
			const AProximaGameMode* Mode = WeakMode.Get();
			if (!Mode || !ShotPolicy.Execute(Shot) || !IsValid(Target) || Target == Shot.Attacker ||
				Target->GetWorld() != Mode->GetWorld() || !Target->HasAuthority()) return false;
			const UProximaHealthComponent* Health = Target->FindComponentByClass<UProximaHealthComponent>();
			if (!IsValid(Health) || Health->IsEliminated()) return false;
			if (const APawn* Pawn = Cast<APawn>(Target)) return Mode->IsActiveParticipant(Pawn);
			if (const AProximaGuardActor* Guard = Cast<AProximaGuardActor>(Target))
			{
				const UProximaInventoryContainerComponent* Equipment = Guard->GetNpcEquipmentContainer();
				return Guard->IsGuardConfigured() && IsValid(Equipment) && Equipment->GetRaidInstanceId() == RaidId;
			}
			const AProximaCivilianActor* Civilian = Cast<AProximaCivilianActor>(Target);
			return Civilian && Civilian->IsConfiguredForRaid(RaidId);
		});
	if (!Hitscan->ConfigureHitscan(WeaponComponent, RaidId, WeaponId, DefinitionId, Weapon->Range, Weapon->Damage,
		ECC_Visibility, Weapon->MaxTransactions, true, true, Character->MakeRaidShotValidator(), TargetPolicy))
	{
		Hitscan->DestroyComponent();
		return FailComposition(FString::Printf(
			TEXT("Failed to configure HitscanComponent for weapon '%s' (Range=%.1f, Damage=%.1f)."),
			*DefinitionId.ToString(), Weapon->Range, Weapon->Damage));
	}
	if (!ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer(
		this, RuntimeCatalog->Document, MapId, RaidId, OutFailure))
	{
		return FailComposition(OutFailure);
	}
	OutFailure.Reset();
	return true;
}
