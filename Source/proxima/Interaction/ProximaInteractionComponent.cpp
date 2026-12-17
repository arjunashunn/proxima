#include "Interaction/ProximaInteractionComponent.h"

#include "Interaction/ProximaDoor.h"
#include "Interaction/ProximaInteractable.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "CollisionQueryParams.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Loot/ProximaLootSource.h"
#include "Net/UnrealNetwork.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"
#include "Templates/UnrealTemplate.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogProximaInteraction, Log, All);

UProximaInteractionComponent::UProximaInteractionComponent()
	: MaxInteractionRange(0.0f)
	, InteractionTraceChannel(ECC_Visibility)
	, NextRequestId(1)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
	SetIsReplicatedByDefault(true);
}

void UProximaInteractionComponent::BeginPlay()
{
	Super::BeginPlay();
	SynchronizeAuthoritySession();
}

void UProximaInteractionComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	InvalidateAuthoritySession();
	ClearInteractionForOwnershipLoss();
	Super::EndPlay(EndPlayReason);
}

void UProximaInteractionComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UProximaInteractionComponent, InteractionSessionId, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaInteractionComponent, MaxInteractionRange, COND_OwnerOnly);
}

void UProximaInteractionComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	SynchronizeAuthoritySession();
	ValidateLootBrowseSnapshotsOnServer();
	NotifyUnavailableDeferredSourcesOnServer();
	UpdateRecoverySessionReadiness();
	RefreshLocalInteractionTarget();
}

void UProximaInteractionComponent::ResetLocalSessionState()
{
	NextRequestId = 1;
	NextLootRequestId = 1;
	ClearInteractionForOwnershipLoss();
}

void UProximaInteractionComponent::OnRep_InteractionSession()
{
	ResetLocalSessionState();
}

void UProximaInteractionComponent::InvalidateAuthoritySession()
{
	const FGuid PreviousSession = InteractionSessionId;
	APawn* Pawn = Cast<APawn>(GetOwner());
	for (const TPair<TWeakObjectPtr<AProximaLootSource>, FGuid>& Pair : SessionLootSnapshotIds)
	{
		if (AProximaLootSource* Source = Pair.Key.Get())
		{
			Source->ForgetBrowseSnapshot(Pawn, this, PreviousSession);
			ClientLootSnapshotInvalidated(Source, PreviousSession, Pair.Value);
		}
	}
	SessionLootSnapshotIds.Reset();
	SessionSearchedSources.Reset();
	DeferredLootTakes.Reset();
	QueuedLootRecoveryUpdates.Reset();
	bRecoveryClientReady = false;
	LastRecoveryConfirmationTime = -1.0;
	if (APlayerController* Controller = SessionController.Get())
	{
		Controller->OnPossessedPawnChanged.RemoveDynamic(this, &UProximaInteractionComponent::OnSessionControllerPawnChanged);
	}
	SessionController.Reset();
	SessionConnection.Reset();
	bLocalSession = false;
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		InteractionSessionId.Invalidate();
		ResetLocalSessionState();
		GetOwner()->ForceNetUpdate();
	}
}

void UProximaInteractionComponent::OnSessionControllerPawnChanged(APawn* OldPawn, APawn* NewPawn)
{
	if (OldPawn == GetOwner() && NewPawn != OldPawn)
	{
		InvalidateAuthoritySession();
	}
}

void UProximaInteractionComponent::SynchronizeAuthoritySession()
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	if (!IsValid(Pawn) || !Pawn->HasAuthority())
	{
		return;
	}
	APlayerController* Controller = Cast<APlayerController>(Pawn->GetController());
	if (!IsValid(Controller) || Controller->GetPawn() != Pawn)
	{
		if (SessionController.IsValid() || InteractionSessionId.IsValid())
		{
			InvalidateAuthoritySession();
		}
		return;
	}
	const bool bIsLocal = Controller->IsLocalController();
	UNetConnection* Connection = Controller->GetNetConnection();
	if (!bIsLocal && !IsValid(Connection))
	{
		if (SessionController.IsValid() || InteractionSessionId.IsValid())
		{
			InvalidateAuthoritySession();
		}
		return;
	}
	if (IsAuthoritySessionBound())
	{
		return;
	}

	if (IssuedSessionSerial == MAX_uint32)
	{
		if (SessionController.IsValid() || InteractionSessionId.IsValid())
		{
			InvalidateAuthoritySession();
		}
		if (!bReportedSessionExhaustion)
		{
			UE_LOG(LogProximaInteraction, Error, TEXT("%s exhausted its interaction session epochs."), *GetNameSafe(Pawn));
			bReportedSessionExhaustion = true;
		}
		return;
	}
	InvalidateAuthoritySession();
	SessionController = Controller;
	SessionConnection = Connection;
	bLocalSession = bIsLocal;
	Controller->OnPossessedPawnChanged.AddUniqueDynamic(this, &UProximaInteractionComponent::OnSessionControllerPawnChanged);
	InteractionSessionId = FGuid::NewGuid();
	InteractionSessionId.D = ++IssuedSessionSerial;
	bRecoveryClientReady = bIsLocal && (GetNetMode() == NM_Standalone || IsValid(Controller->GetLocalPlayer()));
	LastInteractionRequestId = 0;
	LastLootRequestId = 0;
	ResetLocalSessionState();
	if (bRecoveryClientReady)
	{
		ConfirmedRecoverySession = InteractionSessionId;
		RecoveryReadyController = Controller;
		RecoveryReadyLocalPlayer = Controller->GetLocalPlayer();
	}
	Pawn->ForceNetUpdate();
}

bool UProximaInteractionComponent::IsAuthoritySessionBound() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = SessionController.Get();
	return InteractionSessionId.IsValid() && IsValid(Pawn) && IsValid(Controller) &&
		Pawn->GetController() == Controller && Controller->GetPawn() == Pawn &&
		Controller->IsLocalController() == bLocalSession &&
		(bLocalSession || (SessionConnection.IsValid() && SessionConnection.Get() == Controller->GetNetConnection()));
}

bool UProximaInteractionComponent::IsCurrentAuthoritySession(const FGuid& SessionId)
{
	SynchronizeAuthoritySession();
	return SessionId.IsValid() && SessionId == InteractionSessionId && IsAuthoritySessionBound();
}

void UProximaInteractionComponent::SetInteractionTarget(AActor* Target)
{
	SynchronizeAuthoritySession();
	if (CurrentLootSnapshotTarget.Get() != Target)
	{
		ClearCurrentLootSnapshot();
	}
	if (!IsValid(Target) || !bHasExplicitTarget || InteractionTarget.Get() != Target)
	{
		if (!bPendingSearchAutomatic)
		{
			PendingLootSearchRequestId = 0;
		}
	}
	InteractionTarget = Target;
	bHasExplicitTarget = true;
}

void UProximaInteractionComponent::UseAutomaticInteractionTarget()
{
	if (CurrentLootSnapshotTarget.Get() != AutomaticTarget.Get())
	{
		ClearCurrentLootSnapshot();
	}
	if (!bPendingSearchAutomatic)
	{
		PendingLootSearchRequestId = 0;
	}
	InteractionTarget.Reset();
	bHasExplicitTarget = false;
}

void UProximaInteractionComponent::SetAutomaticTarget(AActor* Target)
{
	if (!IsValid(Target) || AutomaticTarget.Get() != Target)
	{
		if (!bHasExplicitTarget && CurrentLootSnapshotTarget.Get() != Target)
		{
			ClearCurrentLootSnapshot();
		}
		if (bPendingSearchAutomatic)
		{
			PendingLootSearchRequestId = 0;
		}
	}
	AutomaticTarget = Target;
}

AActor* UProximaInteractionComponent::ResolveTarget(bool bAutomaticOnly) const
{
	return !bAutomaticOnly && bHasExplicitTarget ? InteractionTarget.Get() : AutomaticTarget.Get();
}

void UProximaInteractionComponent::ClearInteractionTarget()
{
	ClearCurrentLootSnapshot();
	InteractionTarget.Reset();
	AutomaticTarget.Reset();
	bHasExplicitTarget = false;
	PendingLootSearchRequestId = 0;
}

void UProximaInteractionComponent::ClearInteractionForOwnershipLoss()
{
	ClearInteractionTarget();
	PendingInteractions.Reset();
	PendingLootTakes.Reset();
	CurrentLootRecoveryUpdates.Reset();
	ConfirmedRecoverySession.Invalidate();
	RecoveryReadyController.Reset();
	RecoveryReadyLocalPlayer.Reset();
	NextRecoveryReadySend = 0.0;
}

void UProximaInteractionComponent::ClearCurrentLootSnapshot(AProximaLootSource* ExpectedTarget, const FGuid& ExpectedSnapshotId)
{
	AProximaLootSource* PreviousTarget = CurrentLootSnapshotTarget.Get();
	if (!CurrentLootSnapshotId.IsValid() || (ExpectedTarget && PreviousTarget != ExpectedTarget) ||
		(ExpectedSnapshotId.IsValid() && CurrentLootSnapshotId != ExpectedSnapshotId))
	{
		return;
	}
	CurrentLootSnapshotTarget.Reset();
	CurrentLootSnapshotId.Invalidate();
	CurrentLootSnapshotItems.Reset();
	OnLootSearchResult.Broadcast(PreviousTarget, false, false, TArray<FProximaLootViewItem>());
}

bool UProximaInteractionComponent::GetServerConfirmedLootSnapshot(AProximaLootSource*& OutTarget,
	TArray<FProximaLootViewItem>& OutItems) const
{
	OutTarget = nullptr;
	OutItems.Reset();
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!IsValid(Pawn) || !IsValid(Controller) || !Controller->IsLocalController() ||
		Controller->GetPawn() != Pawn || !CurrentLootSnapshotTarget.IsValid() ||
		ResolveTarget(false) != CurrentLootSnapshotTarget.Get())
	{
		return false;
	}
	const UProximaHealthComponent* Health = Pawn->FindComponentByClass<UProximaHealthComponent>();
	if (Health && Health->IsEliminated())
	{
		return false;
	}
	OutTarget = CurrentLootSnapshotTarget.Get();
	OutItems = CurrentLootSnapshotItems;
	return CurrentLootSnapshotId.IsValid();
}

bool UProximaInteractionComponent::HasLocalViewportFocus() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
	const UGameViewportClient* ViewportClient = LocalPlayer ? LocalPlayer->ViewportClient : nullptr;
	return IsValid(Pawn) && IsValid(Controller) && Controller->GetPawn() == Pawn && Controller->IsLocalController() &&
		ViewportClient && ViewportClient->Viewport && ViewportClient->Viewport->HasFocus();
}

void UProximaInteractionComponent::RefreshLocalInteractionTarget()
{
	if (CurrentLootSnapshotId.IsValid() && !CurrentLootSnapshotTarget.IsValid())
	{
		ClearCurrentLootSnapshot();
	}
	if (!HasLocalViewportFocus())
	{
		if (CurrentLootSnapshotTarget.IsValid() || PendingLootSearchRequestId != 0)
		{
			if (CurrentLootSnapshotTarget.IsValid())
			{
				if (!bHasExplicitTarget)
				{
					AutomaticTarget = CurrentLootSnapshotTarget.Get();
				}
			}
			return;
		}
		ClearInteractionTarget();
		return;
	}

	const UProximaHealthComponent* Health = GetOwner()->FindComponentByClass<UProximaHealthComponent>();
	if (Health && Health->IsEliminated())
	{
		ClearInteractionTarget();
		return;
	}
	if (!FMath::IsFinite(MaxInteractionRange) || MaxInteractionRange <= 0.0f)
	{
		SetAutomaticTarget(nullptr);
		if (!bReportedMissingRange)
		{
			UE_LOG(LogProximaInteraction, Verbose, TEXT("%s requires a positive finite interaction range for local targeting."), *GetNameSafe(GetOwner()));
			bReportedMissingRange = true;
		}
		return;
	}
	bReportedMissingRange = false;
	SetAutomaticTarget(FindCurrentAutomaticTarget());
}

AActor* UProximaInteractionComponent::FindCurrentAutomaticTarget() const
{
	if (!HasLocalViewportFocus() || !FMath::IsFinite(MaxInteractionRange) || MaxInteractionRange <= 0.0f)
	{
		return nullptr;
	}
	const UProximaHealthComponent* Health = GetOwner()->FindComponentByClass<UProximaHealthComponent>();
	const UCameraComponent* Camera = GetOwner()->FindComponentByClass<UCameraComponent>();
	if ((Health && Health->IsEliminated()) || !IsValid(Camera) || !Camera->IsActive())
	{
		return nullptr;
	}
	FVector Origin = Camera->GetComponentLocation();
	if (const AProximaCharacter* Character = Cast<AProximaCharacter>(GetOwner()))
	{
		if (!Character->ResolveTrustedViewOrigin(Origin))
		{
			return nullptr;
		}
	}
	return FindSuggestedTarget(Origin, Camera->GetForwardVector());
}

AActor* UProximaInteractionComponent::FindSuggestedTarget(const FVector& Start, const FVector& Direction) const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!IsValid(Pawn) || !GetWorld() || !FMath::IsFinite(MaxInteractionRange) || MaxInteractionRange <= 0.0f ||
		Start.ContainsNaN() || Direction.ContainsNaN() || !Direction.IsNormalized())
	{
		return nullptr;
	}
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaInteractionSuggestion), true, Pawn);
	FHitResult Hit;
	if (!GetWorld()->LineTraceSingleByChannel(Hit, Start, Start + Direction * MaxInteractionRange, InteractionTraceChannel, QueryParams))
	{
		return nullptr;
	}
	for (AActor* Candidate = Hit.GetActor(); IsValid(Candidate); Candidate = Candidate->GetAttachParentActor())
	{
		if (Candidate->IsA<AProximaLootSource>() || Candidate->GetClass()->ImplementsInterface(UProximaInteractable::StaticClass()))
		{
			return Candidate;
		}
	}
	return nullptr;
}

void UProximaInteractionComponent::RequestLootSearch()
{
	SynchronizeAuthoritySession();
	RefreshLocalInteractionTarget();
	RequestLootSearchForTarget(Cast<AProximaLootSource>(ResolveTarget(false)), false);
}

void UProximaInteractionComponent::RequestLootSearchForTarget(AProximaLootSource* Target, bool bAutomaticOnly)
{
	if (!IsValid(Target) || !InteractionSessionId.IsValid() || NextLootRequestId == 0)
	{
		PendingLootSearchRequestId = 0;
		ClearCurrentLootSnapshot();
		OnLootSearchResult.Broadcast(Target, false, false, TArray<FProximaLootViewItem>());
		return;
	}
	ClearCurrentLootSnapshot();
	const uint32 RequestId = NextLootRequestId++;
	PendingLootSearchRequestId = RequestId;
	bPendingSearchAutomatic = bAutomaticOnly;
	ServerRequestLootSearch(Target, InteractionSessionId, RequestId);
}

void UProximaInteractionComponent::RequestLootTake(FGuid ItemId, FGuid OperationId)
{
	SynchronizeAuthoritySession();
	for (TPair<uint32, FPendingLootTake>& Pair : PendingLootTakes)
	{
		if (OperationId.IsValid() && Pair.Value.OperationId == OperationId)
		{
			FPendingLootTake& Pending = Pair.Value;
			const APawn* RetryPawn = Cast<APawn>(GetOwner());
			APlayerController* RetryController = RetryPawn ? Cast<APlayerController>(RetryPawn->GetController()) : nullptr;
			AProximaLootSource* RetrySource = CurrentLootSnapshotTarget.Get();
			if (!Pending.bRetryable)
			{
				OnLootTakeProgress.Broadcast(OperationId, FName(TEXT("RequestPending")));
				return;
			}
			if (!IsValid(RetrySource) || RetrySource != Pending.Source.Get() || ItemId != Pending.ItemId ||
				!CurrentLootSnapshotId.IsValid() || CurrentLootSnapshotId == Pending.LastAttemptSnapshotId ||
				!CurrentLootSnapshotItems.ContainsByPredicate([&ItemId](const FProximaLootViewItem& Item) { return Item.ItemId == ItemId; }) ||
				!InteractionSessionId.IsValid() || NextLootRequestId == 0 || !IsValid(RetryController) ||
				!RetryController->IsLocalController() || RetryController->GetPawn() != RetryPawn ||
				Pending.Controller.Get() != RetryController || Pending.LocalPlayer.IsStale() ||
				Pending.LocalPlayer.Get() != RetryController->GetLocalPlayer())
			{
				OnLootTakeProgress.Broadcast(OperationId, FName(TEXT("RetryRequiresFreshSnapshot")));
				return;
			}
			const uint32 OriginalRequestId = Pair.Key;
			const uint32 RetryRequestId = NextLootRequestId++;
			Pending.bRetryable = false;
			Pending.LastAttemptSnapshotId = CurrentLootSnapshotId;
			ServerRetryLootTake(RetrySource, ItemId, CurrentLootSnapshotId, OperationId, InteractionSessionId,
				OriginalRequestId, RetryRequestId);
			return;
		}
	}
	if (IsRecoveryClientSessionBound(InteractionSessionId))
	{
		if (const FProximaLootRecoveryUpdate* Existing = CurrentLootRecoveryUpdates.Find(OperationId))
		{
			if (Existing->ItemId != ItemId)
			{
				OnLootTakeProgress.Broadcast(OperationId, FName(TEXT("OperationItemConflict")));
			}
			else
			{
				OnLootRecoveryUpdate.Broadcast(Existing->OperationId, Existing->ItemId, Existing->Status, Existing->Reason);
			}
			return;
		}
	}
	AProximaLootSource* Target = CurrentLootSnapshotTarget.Get();
	const APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!IsValid(Target) || !ItemId.IsValid() || !OperationId.IsValid() ||
		CurrentLootSnapshotTarget.Get() != Target || !CurrentLootSnapshotId.IsValid() ||
		!CurrentLootSnapshotItems.ContainsByPredicate([&ItemId](const FProximaLootViewItem& Item) { return Item.ItemId == ItemId; }) ||
		!InteractionSessionId.IsValid() || NextLootRequestId == 0 ||
		!IsValid(Controller) || !Controller->IsLocalController() || Controller->GetPawn() != Pawn)
	{
		OnLootTakeResult.Broadcast(OperationId, false, FName(TEXT("Unavailable")));
		return;
	}
	const uint32 RequestId = NextLootRequestId++;
	TrackLootTakeRequest(RequestId, OperationId, Controller, ItemId, Target);
	ServerRequestLootTake(Target, ItemId, CurrentLootSnapshotId, OperationId, InteractionSessionId, RequestId);
}

void UProximaInteractionComponent::TrackLootTakeRequest(uint32 RequestId, const FGuid& OperationId,
	APlayerController* Controller, const FGuid& ItemId, AProximaLootSource* Source)
{
	FPendingLootTake& Pending = PendingLootTakes.Add(RequestId);
	Pending.OperationId = OperationId;
	Pending.ItemId = ItemId;
	Pending.LastAttemptSnapshotId = CurrentLootSnapshotId;
	Pending.Source = Source;
	Pending.Controller = Controller;
	Pending.LocalPlayer = Controller->GetLocalPlayer();
}

bool UProximaInteractionComponent::AcceptLootRequestId(uint32 RequestId)
{
	if (RequestId == 0 || RequestId <= LastLootRequestId)
	{
		return false;
	}
	LastLootRequestId = RequestId;
	return true;
}

bool UProximaInteractionComponent::AcceptInteractionRequestId(uint32 RequestId)
{
	if (RequestId == 0 || RequestId <= LastInteractionRequestId)
	{
		return false;
	}
	LastInteractionRequestId = RequestId;
	return true;
}

void UProximaInteractionComponent::SetLootRequestValidator(FProximaLootRequestValidator Validator)
{
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		LootRequestValidator = MoveTemp(Validator);
	}
}

bool UProximaInteractionComponent::ConfigureLootInteractionOnServer(const float InRange,
	const float RequestBurstCapacity, const float RequestsPerSecond)
{
	UWorld* World = GetWorld();
	if (!GetOwner() || !GetOwner()->HasAuthority() || !World || !FMath::IsFinite(InRange) ||
		InRange < 50.0f || InRange > 1000.0f || !FMath::IsFinite(RequestBurstCapacity) ||
		RequestBurstCapacity < 1.0f || RequestBurstCapacity > 100.0f ||
		!FMath::IsFinite(RequestsPerSecond) || RequestsPerSecond < 0.1f || RequestsPerSecond > 20.0f)
	{
		return false;
	}
	MaxInteractionRange = InRange;
	LootRequestBurstCapacity = RequestBurstCapacity;
	LootRequestsPerSecond = RequestsPerSecond;
	LootRequestTokens = RequestBurstCapacity;
	LootRequestLastRefillTime = World->GetTimeSeconds();
	bLootRequestBudgetInitialized = true;
	GetOwner()->ForceNetUpdate();
	return HasValidLootInteractionConfigurationOnServer();
}

bool UProximaInteractionComponent::HasValidLootInteractionConfigurationOnServer() const
{
	return GetOwner() && GetOwner()->HasAuthority() && GetWorld() &&
		FMath::IsFinite(MaxInteractionRange) && MaxInteractionRange >= 50.0f && MaxInteractionRange <= 1000.0f &&
		FMath::IsFinite(LootRequestBurstCapacity) && LootRequestBurstCapacity >= 1.0f && LootRequestBurstCapacity <= 100.0f &&
		FMath::IsFinite(LootRequestsPerSecond) && LootRequestsPerSecond >= 0.1f && LootRequestsPerSecond <= 20.0f &&
		FMath::IsFinite(LootRequestTokens) && LootRequestTokens >= 0.0f && LootRequestTokens <= LootRequestBurstCapacity &&
		FMath::IsFinite(LootRequestLastRefillTime) &&
		bLootRequestBudgetInitialized;
}

bool UProximaInteractionComponent::ConsumeLootRequestBudget()
{
	UWorld* World = GetWorld();
	if (!World || !HasValidLootInteractionConfigurationOnServer())
	{
		return false;
	}

	const double Now = World->GetTimeSeconds();
	if (!FMath::IsFinite(Now) || Now < LootRequestLastRefillTime)
	{
		return false;
	}
	const double Elapsed = Now - LootRequestLastRefillTime;
	LootRequestTokens = FMath::Min(LootRequestBurstCapacity,
		LootRequestTokens + static_cast<float>(Elapsed) * LootRequestsPerSecond);
	LootRequestLastRefillTime = Now;
	if (!FMath::IsFinite(LootRequestTokens))
	{
		return false;
	}
	if (LootRequestTokens < 1.0f)
	{
		return false;
	}
	LootRequestTokens -= 1.0f;
	return true;
}

bool UProximaInteractionComponent::CanProcessLootRequest(APawn* Pawn, FGuid SessionId, uint32 RequestId)
{
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!IsCurrentAuthoritySession(SessionId) || !AcceptLootRequestId(RequestId) || !GameMode || !GameMode->IsActiveParticipant(Pawn) ||
		!LootRequestValidator.IsBound())
	{
		return false;
	}
	return LootRequestValidator.Execute(Pawn) && IsValid(GameMode) && GameMode->IsActiveParticipant(Pawn) &&
		IsCurrentAuthoritySession(SessionId) && ConsumeLootRequestBudget();
}

bool UProximaInteractionComponent::IsTargetReachableOnServer(AActor* Target) const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return IsValid(Pawn) && Pawn->HasAuthority() && IsValid(Target) && Target->GetWorld() == Pawn->GetWorld() &&
		(!ActiveLootTransactionSession.IsValid() ||
			(ActiveLootTransactionSession == InteractionSessionId && IsAuthoritySessionBound())) &&
		IsServerObservedTargetReachable(Target) && HasLineOfSight(Target);
}

void UProximaInteractionComponent::ServerRequestLootSearch_Implementation(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	TArray<FProximaLootViewItem> Items;
	FGuid SnapshotId;
	APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bAccepted = CanProcessLootRequest(Pawn, SessionId, RequestId) &&
		IsTargetReachableOnServer(Target) && Target->SearchOnServer(Pawn, this, SessionId, Items, SnapshotId);
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	if (bAccepted)
	{
		SessionSearchedSources.Add(TWeakObjectPtr<AProximaLootSource>(Target));
		SessionLootSnapshotIds.Add(TWeakObjectPtr<AProximaLootSource>(Target), SnapshotId);
	}
	if (!bAccepted)
	{
		Items.Reset();
		InvalidateLootBrowseSnapshot(Target);
	}
	ClientLootSearchResult(Target, SessionId, RequestId, bAccepted, bAccepted, SnapshotId, Items);
}

void UProximaInteractionComponent::ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId,
	FGuid SnapshotId, FGuid OperationId, FGuid SessionId, uint32 RequestId)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	FName Reason(TEXT("Unavailable"));
	APawn* Pawn = Cast<APawn>(GetOwner());
	TGuardValue<FGuid> GuardSession(ActiveLootTransactionSession, SessionId);
	const bool bCanTake = CanProcessLootRequest(Pawn, SessionId, RequestId) &&
		SessionSearchedSources.Contains(TWeakObjectPtr<AProximaLootSource>(Target)) && IsTargetReachableOnServer(Target) &&
		SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(Target)) == SnapshotId;
	if (!bCanTake || DeferredLootTakes.Num() >= 64)
	{
		ValidateLootBrowseSnapshotsOnServer();
		if (IsCurrentAuthoritySession(SessionId))
		{
			ClientLootTakeResult(SessionId, RequestId, OperationId, false, Reason);
		}
		return;
	}
	for (const TPair<uint32, FDeferredLootTake>& Pair : DeferredLootTakes)
	{
		if (Pair.Value.OperationId == OperationId)
		{
			ClientLootTakeResult(SessionId, RequestId, OperationId, false, FName(TEXT("DuplicateOperation")));
			return;
		}
	}
	if (QueuedLootRecoveryUpdates.Contains(OperationId))
	{
		ClientLootTakeResult(SessionId, RequestId, OperationId, false, FName(TEXT("OperationAlreadyRecovering")));
		return;
	}
	FDeferredLootTake& Deferred = DeferredLootTakes.Add(RequestId);
	Deferred.OperationId = OperationId;
	Deferred.ItemId = ItemId;
	Deferred.SessionId = SessionId;
	Deferred.LastAttemptSnapshotId = SnapshotId;
	Deferred.Source = Target;
	const TWeakObjectPtr<UProximaInteractionComponent> WeakInteraction(this);
	FProximaLootTakeCompletion Completion = FProximaLootTakeCompletion::CreateLambda(
		[WeakInteraction, SessionId, RequestId, OperationId](FGuid CompletedOperation,
			EProximaInventoryDurableTransferStatus Status, FName CompletionReason)
		{
			if (CompletedOperation != OperationId)
			{
				return;
			}
			if (UProximaInteractionComponent* Interaction = WeakInteraction.Get())
			{
				if (Status == EProximaInventoryDurableTransferStatus::RetryableFailure)
				{
					Interaction->ProgressDeferredLootTakeOnServer(SessionId, RequestId, OperationId, CompletionReason);
				}
				else
				{
					Interaction->ResolveDeferredLootTakeOnServer(SessionId, RequestId, OperationId,
						Status == EProximaInventoryDurableTransferStatus::Committed, CompletionReason);
				}
			}
		});
	const bool bAccepted = Target->TakeOnServer(Pawn, this, ItemId, SnapshotId, OperationId, Reason, MoveTemp(Completion));
	if (!DeferredLootTakes.Contains(RequestId))
	{
		return;
	}
	if (!bAccepted && Reason == FName(TEXT("DurableCommitPending")))
	{
		if (IsCurrentAuthoritySession(SessionId) && DeferredLootTakes.Contains(RequestId) &&
			!DeferredLootTakes.FindChecked(RequestId).bRetryable)
		{
			ClientLootTakeProgress(SessionId, RequestId, OperationId, Reason);
		}
		return;
	}
	DeferredLootTakes.Remove(RequestId);
	if (!bAccepted)
	{
		ValidateLootBrowseSnapshotsOnServer();
	}
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	ClientLootTakeResult(SessionId, RequestId, OperationId, bAccepted, Reason);
}

void UProximaInteractionComponent::ServerRetryLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId,
	FGuid SnapshotId, FGuid OperationId, FGuid SessionId, uint32 OriginalRequestId, uint32 RetryRequestId)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	APawn* Pawn = Cast<APawn>(GetOwner());
	TGuardValue<FGuid> GuardSession(ActiveLootTransactionSession, SessionId);
	const bool bRequestAllowed = CanProcessLootRequest(Pawn, SessionId, RetryRequestId);
	FDeferredLootTake* Deferred = DeferredLootTakes.Find(OriginalRequestId);
	if (!Deferred || Deferred->SessionId != SessionId || Deferred->OperationId != OperationId ||
		Deferred->ItemId != ItemId || Deferred->Source.Get() != Target)
	{
		return;
	}
	if (!Deferred->bRetryable)
	{
		ClientLootTakeProgress(SessionId, OriginalRequestId, OperationId, FName(TEXT("RequestPending")));
		return;
	}
	if (!bRequestAllowed || !SnapshotId.IsValid() || SnapshotId == Deferred->LastAttemptSnapshotId ||
		!SessionSearchedSources.Contains(TWeakObjectPtr<AProximaLootSource>(Target)) ||
		SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(Target)) != SnapshotId ||
		!IsTargetReachableOnServer(Target))
	{
		ProgressDeferredLootTakeOnServer(SessionId, OriginalRequestId, OperationId, FName(TEXT("RetryRequiresFreshSnapshot")));
		return;
	}
	Deferred->bRetryable = false;
	Deferred->LastAttemptSnapshotId = SnapshotId;
	FName Reason(TEXT("Unavailable"));
	const bool bAccepted = Target->TakeOnServer(Pawn, this, ItemId, SnapshotId, OperationId, Reason);
	Deferred = DeferredLootTakes.Find(OriginalRequestId);
	if (!Deferred || !IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	if (bAccepted)
	{
		ResolveDeferredLootTakeOnServer(SessionId, OriginalRequestId, OperationId, true, Reason);
	}
	else if (Reason != FName(TEXT("DurableCommitPending")))
	{
		ValidateLootBrowseSnapshotsOnServer();
		ProgressDeferredLootTakeOnServer(SessionId, OriginalRequestId, OperationId,
			Reason.IsNone() ? FName(TEXT("RetryUnavailable")) : Reason);
	}
	else if (!Deferred->bRetryable)
	{
		ClientLootTakeProgress(SessionId, OriginalRequestId, OperationId, Reason);
	}
}

void UProximaInteractionComponent::ProgressDeferredLootTakeOnServer(FGuid SessionId, uint32 RequestId,
	FGuid OperationId, FName Reason)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	FDeferredLootTake* Deferred = DeferredLootTakes.Find(RequestId);
	if (!Deferred || Deferred->SessionId != SessionId || Deferred->OperationId != OperationId)
	{
		return;
	}
	Deferred->bRetryable = true;
	ClientLootTakeProgress(SessionId, RequestId, OperationId,
		Reason.IsNone() ? FName(TEXT("DurableCommitRetryable")) : Reason);
}

void UProximaInteractionComponent::ResolveDeferredLootTakeOnServer(FGuid SessionId, uint32 RequestId,
	FGuid OperationId, bool bAccepted, FName Reason)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	const FDeferredLootTake* Deferred = DeferredLootTakes.Find(RequestId);
	if (!Deferred || Deferred->SessionId != SessionId || Deferred->OperationId != OperationId)
	{
		return;
	}
	DeferredLootTakes.Remove(RequestId);
	if (!bAccepted)
	{
		ValidateLootBrowseSnapshotsOnServer();
	}
	if (IsCurrentAuthoritySession(SessionId))
	{
		ClientLootTakeResult(SessionId, RequestId, OperationId, bAccepted, Reason);
	}
}

void UProximaInteractionComponent::ClientLootSearchResult_Implementation(AProximaLootSource* Target, FGuid SessionId,
	uint32 RequestId, bool bAccepted, bool bCurrentAtServerResponse, FGuid SnapshotId,
	const TArray<FProximaLootViewItem>& Items)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || RequestId == 0 || PendingLootSearchRequestId != RequestId)
	{
		return;
	}
	RefreshLocalInteractionTarget();
	if (PendingLootSearchRequestId != RequestId)
	{
		return;
	}
	PendingLootSearchRequestId = 0;
	if (!bAccepted || !bCurrentAtServerResponse || !SnapshotId.IsValid() || !IsValid(Target) ||
		ResolveTarget(bPendingSearchAutomatic) != Target)
	{
		ClearCurrentLootSnapshot(Target);
		OnLootSearchResult.Broadcast(Target, false, false, TArray<FProximaLootViewItem>());
		return;
	}
	CurrentLootSnapshotTarget = Target;
	CurrentLootSnapshotId = SnapshotId;
	CurrentLootSnapshotItems = Items;
	OnLootSearchResult.Broadcast(Target, true, true, Items);
}

void UProximaInteractionComponent::ClientLootSnapshotInvalidated_Implementation(AProximaLootSource* Target,
	FGuid SessionId, FGuid SnapshotId)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || !IsValid(Target) ||
		CurrentLootSnapshotTarget.Get() != Target || CurrentLootSnapshotId != SnapshotId)
	{
		return;
	}
	ClearCurrentLootSnapshot(Target, SnapshotId);
}

void UProximaInteractionComponent::ClientLootTakeResult_Implementation(FGuid SessionId, uint32 RequestId, FGuid OperationId, bool bAccepted, FName Reason)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || RequestId == 0 ||
		!PendingLootTakes.Contains(RequestId))
	{
		return;
	}
	const FPendingLootTake& Pending = PendingLootTakes.FindChecked(RequestId);
	if (Pending.OperationId != OperationId)
	{
		return;
	}
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!IsValid(Controller) || !Controller->IsLocalController() || Controller->GetPawn() != Pawn ||
		Pending.Controller.Get() != Controller || Pending.LocalPlayer.IsStale() ||
		Pending.LocalPlayer.Get() != Controller->GetLocalPlayer())
	{
		PendingLootTakes.Reset();
		return;
	}
	PendingLootTakes.Remove(RequestId);
	OnLootTakeResult.Broadcast(OperationId, bAccepted, Reason);
}

void UProximaInteractionComponent::ClientLootTakeProgress_Implementation(FGuid SessionId, uint32 RequestId, FGuid OperationId, FName Reason)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || RequestId == 0)
	{
		return;
	}
	FPendingLootTake* Pending = PendingLootTakes.Find(RequestId);
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!Pending || Pending->OperationId != OperationId || !IsValid(Controller) || !Controller->IsLocalController() ||
		Controller->GetPawn() != Pawn || Pending->Controller.Get() != Controller || Pending->LocalPlayer.IsStale() ||
		Pending->LocalPlayer.Get() != Controller->GetLocalPlayer())
	{
		return;
	}
	Pending->bRetryable = Reason != FName(TEXT("DurableCommitPending")) && Reason != FName(TEXT("RequestPending")) &&
		Reason != FName(TEXT("SourceUnavailable"));
	OnLootTakeProgress.Broadcast(OperationId, Reason);
}

FGuid UProximaInteractionComponent::GetLootRecoverySessionIdOnServer() const
{
	return IsInGameThread() && GetOwner() && GetOwner()->HasAuthority() && IsAuthoritySessionBound()
		? InteractionSessionId : FGuid();
}

FGuid UProximaInteractionComponent::GetLocalInteractionSessionId() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!IsInGameThread() || !InteractionSessionId.IsValid() || !IsValid(Pawn) || !IsValid(Controller) ||
		!Controller->IsLocalController() || Controller->GetPawn() != Pawn ||
		(GetNetMode() != NM_Standalone && !IsValid(Controller->GetLocalPlayer())) ||
		(Pawn->HasAuthority() && !IsAuthoritySessionBound()))
	{
		return FGuid();
	}
	return InteractionSessionId;
}

bool UProximaInteractionComponent::QueueLootRecoveryUpdateOnServer(FGuid OperationId, FGuid ItemId,
	EProximaLootRecoveryStatus Status, FName Reason)
{
	if (!IsInGameThread())
	{
		return false;
	}
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!IsValid(Pawn) || !Pawn->HasAuthority() || !IsValid(GameMode) || !GameMode->IsActiveParticipant(Pawn) ||
		!OperationId.IsValid() || !ItemId.IsValid() ||
		static_cast<uint8>(Status) > static_cast<uint8>(EProximaLootRecoveryStatus::Conflict) ||
		!IsCurrentAuthoritySession(InteractionSessionId))
	{
		return false;
	}
	for (const TPair<uint32, FDeferredLootTake>& Pair : DeferredLootTakes)
	{
		if (Pair.Value.OperationId == OperationId && Pair.Value.ItemId.IsValid() && Pair.Value.ItemId != ItemId)
		{
			return false;
		}
	}
	FQueuedLootRecoveryUpdate* Existing = QueuedLootRecoveryUpdates.Find(OperationId);
	if (Existing)
	{
		if (Existing->Update.ItemId != ItemId)
		{
			return false;
		}
		const bool bTerminal = Existing->Update.Status == EProximaLootRecoveryStatus::Committed ||
			Existing->Update.Status == EProximaLootRecoveryStatus::Rejected;
		if (bTerminal && (Existing->Update.Status != Status || Existing->Update.Reason != Reason))
		{
			return false;
		}
		if (Existing->Update.Status == Status && Existing->Update.Reason == Reason)
		{
			FlushLootRecoveryUpdatesOnServer();
			return true;
		}
	}
	else if (QueuedLootRecoveryUpdates.Num() >= 256)
	{
		return false;
	}
	FQueuedLootRecoveryUpdate& Queued = QueuedLootRecoveryUpdates.FindOrAdd(OperationId);
	Queued.Update.OperationId = OperationId;
	Queued.Update.ItemId = ItemId;
	Queued.Update.Status = Status;
	Queued.Update.Reason = Reason;
	Queued.bNeedsDelivery = true;
	if (Status == EProximaLootRecoveryStatus::Committed || Status == EProximaLootRecoveryStatus::Rejected)
	{
		for (auto It = DeferredLootTakes.CreateIterator(); It; ++It)
		{
			if (It.Value().OperationId == OperationId)
			{
				It.RemoveCurrent();
			}
		}
	}
	FlushLootRecoveryUpdatesOnServer();
	return true;
}

void UProximaInteractionComponent::GetCurrentLootRecoveryUpdates(TArray<FProximaLootRecoveryUpdate>& OutUpdates) const
{
	OutUpdates.Reset();
	if (IsRecoveryClientSessionBound(InteractionSessionId))
	{
		CurrentLootRecoveryUpdates.GenerateValueArray(OutUpdates);
	}
}

void UProximaInteractionComponent::UpdateRecoverySessionReadiness()
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	if (!IsValid(Pawn))
	{
		return;
	}
	if (Pawn->HasAuthority())
	{
		APlayerController* LocalController = SessionController.Get();
		if (!bRecoveryClientReady && bLocalSession && IsAuthoritySessionBound() && IsValid(LocalController) &&
			(GetNetMode() == NM_Standalone || IsValid(LocalController->GetLocalPlayer())))
		{
			bRecoveryClientReady = true;
			ConfirmedRecoverySession = InteractionSessionId;
			RecoveryReadyController = LocalController;
			RecoveryReadyLocalPlayer = LocalController->GetLocalPlayer();
		}
		FlushLootRecoveryUpdatesOnServer();
		return;
	}
	APlayerController* Controller = Cast<APlayerController>(Pawn->GetController());
	const UWorld* World = GetWorld();
	if (!IsValid(Controller) || !Controller->IsLocalController() || Controller->GetPawn() != Pawn ||
		!InteractionSessionId.IsValid() || ConfirmedRecoverySession == InteractionSessionId || !World ||
		(GetNetMode() != NM_Standalone && !IsValid(Controller->GetLocalPlayer())))
	{
		return;
	}
	if (RecoveryReadyController.IsStale() ||
		(RecoveryReadyController.IsValid() && (RecoveryReadyController.Get() != Controller ||
			RecoveryReadyLocalPlayer.IsStale() || RecoveryReadyLocalPlayer.Get() != Controller->GetLocalPlayer())))
	{
		return;
	}
	RecoveryReadyController = Controller;
	RecoveryReadyLocalPlayer = Controller->GetLocalPlayer();
	const double Now = World->GetRealTimeSeconds();
	if (FMath::IsFinite(Now) && Now >= NextRecoveryReadySend)
	{
		NextRecoveryReadySend = Now + 1.0;
		ServerAcknowledgeRecoverySession(InteractionSessionId);
	}
}

void UProximaInteractionComponent::ServerAcknowledgeRecoverySession_Implementation(FGuid SessionId)
{
	if (!IsCurrentAuthoritySession(SessionId) || !GetWorld())
	{
		return;
	}
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (!FMath::IsFinite(Now) || (LastRecoveryConfirmationTime >= 0.0 && Now - LastRecoveryConfirmationTime < 1.0))
	{
		return;
	}
	LastRecoveryConfirmationTime = Now;
	bRecoveryClientReady = true;
	for (TPair<FGuid, FQueuedLootRecoveryUpdate>& Pair : QueuedLootRecoveryUpdates)
	{
		Pair.Value.bNeedsDelivery = true;
	}
	ClientConfirmRecoverySession(SessionId);
	FlushLootRecoveryUpdatesOnServer();
}

void UProximaInteractionComponent::ClientConfirmRecoverySession_Implementation(FGuid SessionId)
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (SessionId.IsValid() && SessionId == InteractionSessionId && IsValid(Controller) &&
		Controller->IsLocalController() && Controller->GetPawn() == Pawn &&
		(GetNetMode() == NM_Standalone || IsValid(Controller->GetLocalPlayer())) &&
		RecoveryReadyController.Get() == Controller && !RecoveryReadyLocalPlayer.IsStale() &&
		RecoveryReadyLocalPlayer.Get() == Controller->GetLocalPlayer())
	{
		ConfirmedRecoverySession = SessionId;
	}
}

bool UProximaInteractionComponent::IsRecoveryClientSessionBound(FGuid SessionId) const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	return SessionId.IsValid() && SessionId == InteractionSessionId && ConfirmedRecoverySession == SessionId &&
		IsValid(Controller) && Controller->IsLocalController() && Controller->GetPawn() == Pawn &&
		(GetNetMode() == NM_Standalone || IsValid(Controller->GetLocalPlayer())) &&
		RecoveryReadyController.Get() == Controller && !RecoveryReadyLocalPlayer.IsStale() &&
		RecoveryReadyLocalPlayer.Get() == Controller->GetLocalPlayer();
}

void UProximaInteractionComponent::FlushLootRecoveryUpdatesOnServer()
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!IsValid(Pawn) || !Pawn->HasAuthority() || !bRecoveryClientReady || !IsAuthoritySessionBound() ||
		!IsValid(GameMode) || !GameMode->IsActiveParticipant(Pawn))
	{
		return;
	}
	TArray<FGuid> OperationIds;
	QueuedLootRecoveryUpdates.GetKeys(OperationIds);
	for (const FGuid& OperationId : OperationIds)
	{
		FQueuedLootRecoveryUpdate* Queued = QueuedLootRecoveryUpdates.Find(OperationId);
		if (!Queued || !Queued->bNeedsDelivery || !IsAuthoritySessionBound())
		{
			continue;
		}
		const FGuid SessionId = InteractionSessionId;
		const FProximaLootRecoveryUpdate Update = Queued->Update;
		Queued->bNeedsDelivery = false;
		ClientLootRecoveryUpdate(SessionId, Update.OperationId, Update.ItemId, Update.Status, Update.Reason);
	}
}

void UProximaInteractionComponent::ClientLootRecoveryUpdate_Implementation(FGuid SessionId, FGuid OperationId,
	FGuid ItemId, EProximaLootRecoveryStatus Status, FName Reason)
{
	if (!IsRecoveryClientSessionBound(SessionId) || !OperationId.IsValid() || !ItemId.IsValid() ||
		static_cast<uint8>(Status) > static_cast<uint8>(EProximaLootRecoveryStatus::Conflict))
	{
		return;
	}
	for (const TPair<uint32, FPendingLootTake>& Pair : PendingLootTakes)
	{
		if (Pair.Value.OperationId == OperationId && Pair.Value.ItemId.IsValid() && Pair.Value.ItemId != ItemId)
		{
			return;
		}
	}
	FProximaLootRecoveryUpdate* Existing = CurrentLootRecoveryUpdates.Find(OperationId);
	if (Existing)
	{
		if (Existing->ItemId != ItemId)
		{
			return;
		}
		const bool bTerminal = Existing->Status == EProximaLootRecoveryStatus::Committed ||
			Existing->Status == EProximaLootRecoveryStatus::Rejected;
		if (bTerminal || (Existing->Status == Status && Existing->Reason == Reason))
		{
			return;
		}
	}
	else if (CurrentLootRecoveryUpdates.Num() >= 256)
	{
		return;
	}
	FProximaLootRecoveryUpdate& Update = CurrentLootRecoveryUpdates.FindOrAdd(OperationId);
	Update.OperationId = OperationId;
	Update.ItemId = ItemId;
	Update.Status = Status;
	Update.Reason = Reason;
	if (Status == EProximaLootRecoveryStatus::Committed || Status == EProximaLootRecoveryStatus::Rejected)
	{
		for (auto It = PendingLootTakes.CreateIterator(); It; ++It)
		{
			if (It.Value().OperationId == OperationId)
			{
				It.RemoveCurrent();
			}
		}
	}
	OnLootRecoveryUpdate.Broadcast(OperationId, ItemId, Status, Reason);
}

void UProximaInteractionComponent::NotifyUnavailableDeferredSourcesOnServer()
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}
	TArray<uint32> RequestIds;
	DeferredLootTakes.GetKeys(RequestIds);
	for (const uint32 RequestId : RequestIds)
	{
		FDeferredLootTake* Deferred = DeferredLootTakes.Find(RequestId);
		if (!Deferred || Deferred->bSourceLossReported || Deferred->Source.IsValid() ||
			Deferred->SessionId != InteractionSessionId || !IsAuthoritySessionBound())
		{
			continue;
		}
		Deferred->bSourceLossReported = true;
		Deferred->bRetryable = false;
		ClientLootTakeProgress(Deferred->SessionId, RequestId, Deferred->OperationId, FName(TEXT("SourceUnavailable")));
	}
}

void UProximaInteractionComponent::InvalidateLootBrowseSnapshot(AProximaLootSource* Target)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsValid(Target))
	{
		return;
	}
	const TWeakObjectPtr<AProximaLootSource> Key(Target);
	const FGuid* SnapshotId = SessionLootSnapshotIds.Find(Key);
	if (!SnapshotId)
	{
		return;
	}
	const FGuid Id = *SnapshotId;
	const FGuid SessionId = InteractionSessionId;
	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Target->ForgetBrowseSnapshot(Pawn, this, SessionId);
	}
	SessionLootSnapshotIds.Remove(Key);
	SessionSearchedSources.Remove(Key);
	if (SessionId.IsValid())
	{
		ClientLootSnapshotInvalidated(Target, SessionId, Id);
	}
}

void UProximaInteractionComponent::ValidateLootBrowseSnapshotsOnServer()
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || SessionLootSnapshotIds.IsEmpty())
	{
		return;
	}
	APawn* Pawn = Cast<APawn>(GetOwner());
	const FGuid SessionId = InteractionSessionId;
	TArray<TWeakObjectPtr<AProximaLootSource>> Sources;
	SessionLootSnapshotIds.GetKeys(Sources);
	for (const TWeakObjectPtr<AProximaLootSource>& SourceKey : Sources)
	{
		const FGuid* SnapshotId = SessionLootSnapshotIds.Find(SourceKey);
		if (!SnapshotId)
		{
			continue;
		}
		AProximaLootSource* Source = SourceKey.Get();
		const FGuid Id = *SnapshotId;
		if (IsValid(Source) && Source->IsBrowseSnapshotCurrent(Pawn, this, SessionId, Id))
		{
			continue;
		}
		if (IsValid(Source))
		{
			Source->ForgetBrowseSnapshot(Pawn, this, SessionId);
		}
		SessionLootSnapshotIds.Remove(SourceKey);
		SessionSearchedSources.Remove(SourceKey);
		if (IsValid(Source) && SessionId.IsValid())
		{
			ClientLootSnapshotInvalidated(Source, SessionId, Id);
		}
	}
}

void UProximaInteractionComponent::RequestInteraction()
{
	RequestInteractionForTarget(false);
}

void UProximaInteractionComponent::RequestAutomaticInteraction()
{
	RequestInteractionForTarget(true);
}

void UProximaInteractionComponent::RequestInteractionForTarget(bool bAutomaticOnly)
{
	SynchronizeAuthoritySession();
	RefreshLocalInteractionTarget();
	DispatchInteractionForTarget(bAutomaticOnly);
}

void UProximaInteractionComponent::DispatchInteractionForTarget(bool bAutomaticOnly)
{
	AActor* Target = ResolveTarget(bAutomaticOnly);
	if (!IsValid(Target))
	{
		OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::InvalidTarget);
		return;
	}

	if (AProximaLootSource* Loot = Cast<AProximaLootSource>(Target))
	{
		RequestLootSearchForTarget(Loot, bAutomaticOnly);
		return;
	}
	if (!InteractionSessionId.IsValid() || NextRequestId == 0)
	{
		OnInteractionResult.Broadcast(Target, InteractionSessionId.IsValid()
			? EProximaInteractionResult::DuplicateRequest : EProximaInteractionResult::Unauthorized);
		return;
	}
	const APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!IsValid(Controller) || !Controller->IsLocalController() || Controller->GetPawn() != Pawn ||
		PendingInteractions.Num() >= 64)
	{
		OnInteractionResult.Broadcast(Target, EProximaInteractionResult::Unavailable);
		return;
	}
	const uint32 RequestId = NextRequestId++;
	FPendingInteraction& Pending = PendingInteractions.Add(RequestId);
	Pending.Target = Target;
	Pending.Controller = Controller;
	Pending.LocalPlayer = Controller->GetLocalPlayer();
	ServerRequestInteraction(Target, InteractionSessionId, RequestId);
}

FText UProximaInteractionComponent::GetInteractionPrompt() const
{
	return PromptForTarget(FindCurrentAutomaticTarget());
}

FText UProximaInteractionComponent::GetSelectedInteractionPrompt() const
{
	if (!HasLocalViewportFocus())
	{
		return FText::GetEmpty();
	}
	const UProximaHealthComponent* Health = GetOwner()->FindComponentByClass<UProximaHealthComponent>();
	if (Health && Health->IsEliminated())
	{
		return FText::GetEmpty();
	}
	return PromptForTarget(bHasExplicitTarget ? InteractionTarget.Get() : FindCurrentAutomaticTarget());
}

FText UProximaInteractionComponent::PromptForTarget(AActor* Target) const
{
	if (!IsValid(Target))
	{
		return FText::GetEmpty();
	}
	if (Target->IsA<AProximaLootSource>())
	{
		return NSLOCTEXT("ProximaInteraction", "SearchLoot", "Search");
	}
	if (!Target->GetClass()->ImplementsInterface(UProximaInteractable::StaticClass()))
	{
		return FText::GetEmpty();
	}

	return IProximaInteractable::Execute_GetInteractionPrompt(Target);
}

void UProximaInteractionComponent::ServerRequestInteraction_Implementation(AActor* Target, FGuid SessionId, uint32 RequestId)
{
	if (!IsCurrentAuthoritySession(SessionId))
	{
		return;
	}
	if (!AcceptInteractionRequestId(RequestId))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::DuplicateRequest);
		return;
	}
	APawn* OwningPawn = Cast<APawn>(GetOwner());
	APlayerController* PlayerController = OwningPawn ? Cast<APlayerController>(OwningPawn->GetController()) : nullptr;
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!IsValid(OwningPawn) || !IsValid(PlayerController) || PlayerController->GetPawn() != OwningPawn ||
		!GameMode || !GameMode->IsActiveParticipant(OwningPawn))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Unauthorized);
		return;
	}

	if (!IsValid(Target) || Target->GetWorld() != OwningPawn->GetWorld() ||
		!Target->GetClass()->ImplementsInterface(UProximaInteractable::StaticClass()))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::InvalidTarget);
		return;
	}

	if (!IsServerObservedTargetReachable(Target))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::OutOfRange);
		return;
	}
	if (!HasLineOfSight(Target))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::LineOfSightBlocked);
		return;
	}
	if (!IProximaInteractable::Execute_CanInteract(Target, OwningPawn))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Unavailable);
		return;
	}

	if (!IsValid(Target) || !IsValid(OwningPawn) || !IsValid(PlayerController) || !IsValid(GameMode) ||
		PlayerController->GetPawn() != OwningPawn || OwningPawn->GetController() != PlayerController ||
		!GameMode->IsActiveParticipant(OwningPawn) || !IsCurrentAuthoritySession(SessionId))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Unauthorized);
		return;
	}
	if (!IsServerObservedTargetReachable(Target))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::OutOfRange);
		return;
	}

	if (!HasLineOfSight(Target))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::LineOfSightBlocked);
		return;
	}

	AProximaDoor* Door = Cast<AProximaDoor>(Target);
	if (IsValid(Door))
	{
		Door->ResetInteractionAttemptOnServer();
	}
	if (!IProximaInteractable::Execute_Interact(Target, OwningPawn))
	{
		ClientInteractionResult(Target, SessionId, RequestId, GetFailedInteractionResult(Target));
		return;
	}

	ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Success);
}

EProximaInteractionResult UProximaInteractionComponent::GetFailedInteractionResult(AActor* Target)
{
	const AProximaDoor* Door = Cast<AProximaDoor>(Target);
	return IsValid(Door) && Door->WasLastInteractionObstructedOnServer()
		? EProximaInteractionResult::Obstructed : EProximaInteractionResult::Unavailable;
}

void UProximaInteractionComponent::ClientInteractionResult_Implementation(AActor* Target, FGuid SessionId, uint32 RequestId, EProximaInteractionResult Result)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || RequestId == 0)
	{
		return;
	}
	const FPendingInteraction* Pending = PendingInteractions.Find(RequestId);
	if (!Pending)
	{
		return;
	}
	if (!Pending->Target.IsValid())
	{
		PendingInteractions.Remove(RequestId);
		return;
	}
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Controller = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (Pending->Target.Get() != Target ||
		!IsValid(Controller) || !Controller->IsLocalController() || Controller->GetPawn() != Pawn ||
		Pending->Controller.Get() != Controller || Pending->LocalPlayer.IsStale() ||
		Pending->LocalPlayer.Get() != Controller->GetLocalPlayer())
	{
		return;
	}
	PendingInteractions.Remove(RequestId);
	OnInteractionResult.Broadcast(Target, Result);
}

void UProximaInteractionComponent::ServerRequestInteraction_Implementation(AActor* Target, uint32 RequestId)
{
	SynchronizeAuthoritySession();
	ServerRequestInteraction_Implementation(Target, InteractionSessionId, RequestId);
}

void UProximaInteractionComponent::ServerRequestLootSearch_Implementation(AProximaLootSource* Target, uint32 RequestId)
{
	SynchronizeAuthoritySession();
	ServerRequestLootSearch_Implementation(Target, InteractionSessionId, RequestId);
}

void UProximaInteractionComponent::ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId,
	FGuid SnapshotId, FGuid OperationId, uint32 RequestId)
{
	SynchronizeAuthoritySession();
	ServerRequestLootTake_Implementation(Target, ItemId, SnapshotId, OperationId, InteractionSessionId, RequestId);
}

bool UProximaInteractionComponent::IsServerObservedTargetReachable(AActor* Target) const
{
	const APawn* OwningPawn = Cast<APawn>(GetOwner());
	if (!IsValid(OwningPawn) || !IsValid(Target) || !FMath::IsFinite(MaxInteractionRange) || MaxInteractionRange <= 0.0f)
	{
		return false;
	}

	FVector TargetPoint;
	return GetServerInteractionPoint(Target, TargetPoint) &&
		FVector::Dist(OwningPawn->GetActorLocation(), TargetPoint) <= MaxInteractionRange;
}

bool UProximaInteractionComponent::GetServerInteractionPoint(AActor* Target, FVector& OutPoint) const
{
	const APawn* OwningPawn = Cast<APawn>(GetOwner());
	if (!IsValid(OwningPawn) || !IsValid(Target))
	{
		return false;
	}
	const AProximaDoor* Door = Cast<AProximaDoor>(Target);
	if (!Door)
	{
		OutPoint = Target->GetActorLocation();
		return !OutPoint.ContainsNaN();
	}
	const UBoxComponent* Leaf = Door->GetLeafCollision();
	if (!IsValid(Leaf) || !Leaf->IsRegistered() || !Leaf->IsQueryCollisionEnabled() ||
		Leaf->GetCollisionResponseToChannel(InteractionTraceChannel) != ECR_Block)
	{
		return false;
	}
	const float Distance = Leaf->GetClosestPointOnCollision(OwningPawn->GetActorLocation(), OutPoint);
	return FMath::IsFinite(Distance) && Distance >= 0.0f && !OutPoint.ContainsNaN();
}

bool UProximaInteractionComponent::HasLineOfSight(AActor* Target) const
{
	const APawn* OwningPawn = Cast<APawn>(GetOwner());
	if (!OwningPawn || !Target)
	{
		return false;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaInteractionLineOfSight), true, OwningPawn);
	FHitResult Hit;
	FVector Start = OwningPawn->GetActorLocation();
	if (const AProximaCharacter* Character = Cast<AProximaCharacter>(OwningPawn))
	{
		if (!Character->ResolveTrustedViewOrigin(Start))
		{
			return false;
		}
	}
	FVector End;
	if (!GetServerInteractionPoint(Target, End))
	{
		return false;
	}

	const bool bHit = OwningPawn->GetWorld()->LineTraceSingleByChannel(Hit, Start, End, InteractionTraceChannel, QueryParams);
	if (!bHit)
	{
		return true;
	}

	AActor* HitActor = Hit.GetActor();
	if (HitActor == Target)
	{
		return true;
	}

	for (AActor* Attachment = HitActor; Attachment; Attachment = Attachment->GetAttachParentActor())
	{
		if (Attachment == Target)
		{
			return true;
		}
	}

	return false;
}








