#include "Audio/ProximaGameplayAudioSubsystem.h"

#include "Audio/ProximaAudioSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameState.h"

bool ProximaGameplayAudio::FFootstepTracker::Sample(FVector Location, bool bMovingOnGround, float DeltaTime)
{
	if (Location.ContainsNaN() || !bMovingOnGround || !FMath::IsFinite(DeltaTime) ||
		DeltaTime <= 0.0f || DeltaTime > 0.25f)
	{
		Reset();
		return false;
	}
	if (!bHasLocation)
	{
		LastLocation = Location;
		bHasLocation = true;
		return false;
	}
	const float Travel = FVector::Dist2D(LastLocation, Location);
	LastLocation = Location;
	if (!FMath::IsFinite(Travel) || Travel > 1200.0f * DeltaTime + 20.0f)
	{
		Distance = 0.0f;
		return false;
	}
	Distance += Travel;
	if (Distance < 120.0f)
	{
		return false;
	}
	Distance = 0.0f;
	return true;
}

void ProximaGameplayAudio::FFootstepTracker::Reset()
{
	bHasLocation = false;
	Distance = 0.0f;
	LastLocation = FVector::ZeroVector;
}

ProximaGameplayAudio::EExtractionNotice ProximaGameplayAudio::FExtractionTracker::Sample(
	EProximaExtractionState State, int32 Sequence, const FString& AttemptId,
	const FProximaIdempotencyKey& Key, const FProximaRaidId& CurrentRaid, const FProximaRaidResult& Result)
{
	if (!bInitialized)
	{
		LastState = State;
		LastSequence = Sequence;
		LastAttempt = AttemptId;
		bInitialized = true;
		return EExtractionNotice::None;
	}
	FGuid Attempt;
	if (!FGuid::Parse(AttemptId, Attempt) || !Attempt.IsValid())
	{
		// Inactive may clear an attempt; other states must wait for their identity.
		if (State == EProximaExtractionState::Inactive && Sequence > LastSequence)
		{
			LastState = State;
			LastSequence = Sequence;
			LastAttempt.Reset();
		}
		return EExtractionNotice::None;
	}
	// A confirmed result is owner-only and may replicate independently of state/sequence.
	if ((LastState == EProximaExtractionState::Holding || LastState == EProximaExtractionState::Settling) &&
		(State == EProximaExtractionState::Holding || State == EProximaExtractionState::Settling ||
		 State == EProximaExtractionState::Complete) &&
		LastAttempt == AttemptId && Key.IsValid() && Result.IdempotencyKey.IsValid() &&
		Key.Value == Result.IdempotencyKey.Value && CurrentRaid.IsValid() &&
		Result.RaidInstanceId.Value == CurrentRaid.Value && Result.ParticipantId.IsValid() &&
		Result.FinalizedSequence > 0 && Result.Outcome == EProximaRaidOutcome::Extracted &&
		LastCompletionKey != Key.Value)
	{
		LastCompletionKey = Key.Value;
		LastState = State;
		LastSequence = FMath::Max(Sequence, LastSequence);
		return EExtractionNotice::Complete;
	}
	if (Sequence <= LastSequence)
	{
		return EExtractionNotice::None;
	}
	if (LastState == EProximaExtractionState::Cancelled && LastAttempt == AttemptId &&
		(State == EProximaExtractionState::Starting || State == EProximaExtractionState::Holding))
	{
		return EExtractionNotice::None;
	}
	EExtractionNotice Notice = EExtractionNotice::None;
	if (State == EProximaExtractionState::Holding &&
		(LastState != State || LastAttempt != AttemptId))
	{
		Notice = EExtractionNotice::Hold;
	}
	else if (State == EProximaExtractionState::Cancelled &&
		(LastState == EProximaExtractionState::Starting || LastState == EProximaExtractionState::Holding) &&
		LastAttempt == AttemptId)
	{
		Notice = EExtractionNotice::Cancel;
	}
	else if (State == EProximaExtractionState::Complete)
	{
		// Do not consume a terminal transition before the matching receipt arrives.
		return EExtractionNotice::None;
	}
	LastState = State;
	LastSequence = Sequence;
	LastAttempt = AttemptId;
	return Notice;
}

void ProximaGameplayAudio::FExtractionTracker::Reset()
{
	*this = FExtractionTracker();
}

bool UProximaGameplayAudioSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

bool UProximaGameplayAudioSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UProximaGameplayAudioSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UProximaGameplayAudioSubsystem, STATGROUP_Tickables);
}

void UProximaGameplayAudioSubsystem::Deinitialize()
{
	UnbindCharacter();
	Super::Deinitialize();
}

void UProximaGameplayAudioSubsystem::BindCharacter(AProximaCharacter* Character)
{
	UnbindCharacter();
	if (!Character)
	{
		return;
	}
	TrackedCharacter = Character;
	TrackedWeapon = Character->GetWeaponComponent();
	TrackedHitscan = Character->FindComponentByClass<UProximaHitscanComponent>();
	TrackedInteraction = Character->GetInteractionComponent();
	TrackedExtraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	if (UProximaWeaponComponent* Weapon = TrackedWeapon.Get())
	{
		Weapon->OnAcceptedShot.AddDynamic(this, &UProximaGameplayAudioSubsystem::HandleAcceptedShot);
		Weapon->OnActionResolved.AddDynamic(this, &UProximaGameplayAudioSubsystem::HandleWeaponActionResolved);
	}
	if (UProximaHitscanComponent* Hitscan = TrackedHitscan.Get())
	{
		HitscanResolvedHandle = Hitscan->OnHitscanResolved.AddUObject(
			this, &UProximaGameplayAudioSubsystem::HandleHitscanResolved);
	}
	if (UProximaInteractionComponent* Interaction = TrackedInteraction.Get())
	{
		Interaction->OnLootTakeResult.AddDynamic(this, &UProximaGameplayAudioSubsystem::HandleLootTakeResult);
	}
}

void UProximaGameplayAudioSubsystem::UnbindCharacter()
{
	if (UProximaWeaponComponent* Weapon = TrackedWeapon.Get())
	{
		Weapon->OnAcceptedShot.RemoveDynamic(this, &UProximaGameplayAudioSubsystem::HandleAcceptedShot);
		Weapon->OnActionResolved.RemoveDynamic(this, &UProximaGameplayAudioSubsystem::HandleWeaponActionResolved);
	}
	if (UProximaHitscanComponent* Hitscan = TrackedHitscan.Get())
	{
		if (HitscanResolvedHandle.IsValid())
		{
			Hitscan->OnHitscanResolved.Remove(HitscanResolvedHandle);
		}
	}
	HitscanResolvedHandle.Reset();
	if (UProximaInteractionComponent* Interaction = TrackedInteraction.Get())
	{
		Interaction->OnLootTakeResult.RemoveDynamic(this, &UProximaGameplayAudioSubsystem::HandleLootTakeResult);
	}
	TrackedCharacter.Reset();
	TrackedWeapon.Reset();
	TrackedHitscan.Reset();
	TrackedInteraction.Reset();
	TrackedExtraction.Reset();
	Footsteps.Reset();
	Extraction.Reset();
}

bool UProximaGameplayAudioSubsystem::IsCurrentLocalCharacter() const
{
	const AProximaCharacter* Character = TrackedCharacter.Get();
	const APlayerController* Controller = Character ? Cast<APlayerController>(Character->GetController()) : nullptr;
	const UWorld* World = GetWorld();
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return World && World->GetNetMode() != NM_DedicatedServer && Character && Controller &&
		Controller->IsLocalController() && Controller->GetPawn() == Character &&
		Instance && Controller->GetLocalPlayer() == Instance->GetFirstGamePlayer();
}

UProximaAudioSubsystem* UProximaGameplayAudioSubsystem::GetAudio() const
{
	UGameInstance* Instance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UProximaAudioSubsystem>() : nullptr;
}

void UProximaGameplayAudioSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	ULocalPlayer* LocalPlayer = Instance ? Instance->GetFirstGamePlayer() : nullptr;
	APlayerController* Controller = LocalPlayer ? LocalPlayer->GetPlayerController(World) : nullptr;
	AProximaCharacter* Character = Controller && Controller->GetWorld() == World &&
		Controller->IsLocalController() ? Cast<AProximaCharacter>(Controller->GetPawn()) : nullptr;
	if (!World || World->GetNetMode() == NM_DedicatedServer || !Character)
	{
		UnbindCharacter();
		return;
	}
	if (TrackedCharacter.Get() != Character || TrackedWeapon.Get() != Character->GetWeaponComponent() ||
		TrackedHitscan.Get() != Character->FindComponentByClass<UProximaHitscanComponent>() ||
		TrackedInteraction.Get() != Character->GetInteractionComponent() ||
		TrackedExtraction.Get() != Character->FindComponentByClass<UProximaExtractionComponent>())
	{
		BindCharacter(Character);
	}
	if (!IsCurrentLocalCharacter())
	{
		return;
	}
	UProximaAudioSubsystem* Audio = GetAudio();
	const AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
	if (GameState)
	{
		if (LastAlarmRaidId != GameState->RaidInstanceId.Value)
		{
			LastAlarmRaidId = GameState->RaidInstanceId.Value;
			bPlayedCivilianHarmAlarm = false;
		}
		if (GameState->IsCivilianHarmAlertActive() && !bPlayedCivilianHarmAlarm)
		{
			bPlayedCivilianHarmAlarm = true;
			if (Audio)
			{
				Audio->PostLocal(EProximaAudioEvent::CivilianHarmAlarm,
					FString::Printf(TEXT("alarm.civ.%s"), *LastAlarmRaidId));
			}
		}
	}
	const UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	const bool bMoving = Movement && Movement->IsMovingOnGround() &&
		!Movement->Velocity.ContainsNaN() && Movement->Velocity.Size2D() >= 25.0f;
	if (Footsteps.Sample(Character->GetActorLocation(), bMoving, DeltaTime) && Audio)
	{
		Audio->PostWorld(EProximaAudioEvent::Footstep,
			FGuid::NewGuid().ToString(EGuidFormats::Digits), Character->GetActorLocation());
	}
	if (const UProximaExtractionComponent* Status = TrackedExtraction.Get())
	{
		const FProximaRaidId CurrentRaid = GameState ? GameState->RaidInstanceId : FProximaRaidId();
		const ProximaGameplayAudio::EExtractionNotice Notice = Extraction.Sample(
			Status->ExtractionState, Status->Sequence, Status->AttemptId.Value,
			Status->IdempotencyKey, CurrentRaid, Status->FinalizedResult);
		EProximaAudioEvent Event = EProximaAudioEvent::ExtractionHoldStart;
		switch (Notice)
		{
		case ProximaGameplayAudio::EExtractionNotice::Hold: Event = EProximaAudioEvent::ExtractionHoldStart; break;
		case ProximaGameplayAudio::EExtractionNotice::Cancel: Event = EProximaAudioEvent::ExtractionHoldCancelled; break;
		case ProximaGameplayAudio::EExtractionNotice::Complete: Event = EProximaAudioEvent::ExtractionCompleted; break;
		default: return;
		}
		if (Audio)
		{
			Audio->PostLocal(Event, FString::Printf(TEXT("extract.%s.%d"), *Status->AttemptId.Value, static_cast<int32>(Event)));
		}
	}
}

void UProximaGameplayAudioSubsystem::HandleAcceptedShot(const FProximaAcceptedShot& Shot)
{
	if (!IsCurrentLocalCharacter() || Shot.Attacker != TrackedCharacter.Get() ||
		!Shot.ShotId.IsValid() || !Shot.RaidInstanceId.IsValid() || Shot.Origin.ContainsNaN())
	{
		return;
	}
	if (UProximaAudioSubsystem* Audio = GetAudio())
	{
		Audio->PostWorld(EProximaAudioEvent::WeaponFireConfirmed,
			FString::Printf(TEXT("shot.%s.%s"), *Shot.RaidInstanceId.ToString(EGuidFormats::Digits),
				*Shot.ShotId.ToString(EGuidFormats::Digits)), Shot.Origin);
	}
}

void UProximaGameplayAudioSubsystem::HandleWeaponActionResolved(const FGuid RequestId, const FName Result)
{
	if (!IsCurrentLocalCharacter() || !TrackedCharacter.IsValid())
	{
		return;
	}
	UProximaAudioSubsystem* Audio = GetAudio();
	if (!Audio)
	{
		return;
	}
	const FVector Location = TrackedCharacter->GetActorLocation();
	const FString IdToken = RequestId.IsValid()
		? RequestId.ToString(EGuidFormats::Digits)
		: FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (Result == FName(TEXT("Empty")))
	{
		Audio->PostWorld(EProximaAudioEvent::WeaponDryFire, FString::Printf(TEXT("dry.%s"), *IdToken), Location);
	}
	else if (Result == FName(TEXT("ReloadStarted")))
	{
		Audio->PostWorld(EProximaAudioEvent::WeaponReloadStarted, FString::Printf(TEXT("rstart.%s"), *IdToken), Location);
	}
	else if (Result == FName(TEXT("ReloadCompleted")))
	{
		Audio->PostWorld(EProximaAudioEvent::WeaponReloadCompleted, FString::Printf(TEXT("rend.%s"), *IdToken), Location);
	}
}

void UProximaGameplayAudioSubsystem::HandleHitscanResolved(const FGuid& ShotId, const EProximaHitscanResult Result)
{
	if (!IsCurrentLocalCharacter() || Result != EProximaHitscanResult::DamageApplied || !ShotId.IsValid())
	{
		return;
	}
	if (UProximaAudioSubsystem* Audio = GetAudio())
	{
		Audio->PostLocal(EProximaAudioEvent::HitConfirm,
			FString::Printf(TEXT("hit.%s"), *ShotId.ToString(EGuidFormats::Digits)));
	}
}

void UProximaGameplayAudioSubsystem::HandleLootTakeResult(const FGuid OperationId, const bool bAccepted, const FName Reason)
{
	if (!IsCurrentLocalCharacter() || !bAccepted)
	{
		return;
	}
	if (UProximaAudioSubsystem* Audio = GetAudio())
	{
		const FString IdToken = OperationId.IsValid()
			? OperationId.ToString(EGuidFormats::Digits)
			: FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Audio->PostLocal(EProximaAudioEvent::LootTake, FString::Printf(TEXT("loot.%s"), *IdToken));
	}
}
