#include "Interaction/ProximaInteractionComponent.h"

#include "Interaction/ProximaInteractable.h"
#include "Camera/CameraComponent.h"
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
	LastInteractionRequestId = 0;
	LastLootRequestId = 0;
	ResetLocalSessionState();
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
	PendingInteractionRequestId = 0;
	PendingInteractionTarget.Reset();
}

void UProximaInteractionComponent::ClearInteractionForOwnershipLoss()
{
	ClearInteractionTarget();
	PendingLootTakes.Reset();
}

void UProximaInteractionComponent::ClearCurrentLootSnapshot(AProximaLootSource* ExpectedTarget, const FGuid& ExpectedSnapshotId)
{
	AProximaLootSource* PreviousTarget = CurrentLootSnapshotTarget.Get();
	if (!PreviousTarget || (ExpectedTarget && PreviousTarget != ExpectedTarget) ||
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
			UE_LOG(LogProximaInteraction, Warning, TEXT("%s requires a positive finite interaction range for local targeting."), *GetNameSafe(GetOwner()));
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
	return FindSuggestedTarget(Camera->GetComponentLocation(), Camera->GetForwardVector());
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
	TrackLootTakeRequest(RequestId, OperationId, Controller);
	ServerRequestLootTake(Target, ItemId, CurrentLootSnapshotId, OperationId, InteractionSessionId, RequestId);
}

void UProximaInteractionComponent::TrackLootTakeRequest(uint32 RequestId, const FGuid& OperationId, APlayerController* Controller)
{
	FPendingLootTake& Pending = PendingLootTakes.Add(RequestId);
	Pending.OperationId = OperationId;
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
	const bool bAccepted = CanProcessLootRequest(Pawn, SessionId, RequestId) &&
		SessionSearchedSources.Contains(TWeakObjectPtr<AProximaLootSource>(Target)) && IsTargetReachableOnServer(Target) &&
		SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(Target)) == SnapshotId &&
		Target->TakeOnServer(Pawn, this, ItemId, SnapshotId, OperationId, Reason);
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
		PendingInteractionRequestId = 0;
		PendingInteractionTarget.Reset();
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
		PendingInteractionRequestId = 0;
		PendingInteractionTarget.Reset();
		OnInteractionResult.Broadcast(Target, InteractionSessionId.IsValid()
			? EProximaInteractionResult::DuplicateRequest : EProximaInteractionResult::Unauthorized);
		return;
	}
	const uint32 RequestId = NextRequestId++;
	PendingInteractionRequestId = RequestId;
	PendingInteractionTarget = Target;
	bPendingInteractionAutomatic = bAutomaticOnly;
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

	if (!IProximaInteractable::Execute_Interact(Target, OwningPawn))
	{
		ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Unavailable);
		return;
	}

	ClientInteractionResult(Target, SessionId, RequestId, EProximaInteractionResult::Success);
}

void UProximaInteractionComponent::ClientInteractionResult_Implementation(AActor* Target, FGuid SessionId, uint32 RequestId, EProximaInteractionResult Result)
{
	if (!SessionId.IsValid() || SessionId != InteractionSessionId || RequestId == 0 || PendingInteractionRequestId != RequestId)
	{
		return;
	}
	RefreshLocalInteractionTarget();
	if (PendingInteractionRequestId != RequestId || !PendingInteractionTarget.IsValid() ||
		PendingInteractionTarget.Get() != Target || ResolveTarget(bPendingInteractionAutomatic) != Target)
	{
		PendingInteractionRequestId = 0;
		PendingInteractionTarget.Reset();
		return;
	}
	PendingInteractionRequestId = 0;
	PendingInteractionTarget.Reset();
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

	return FVector::Dist(OwningPawn->GetActorLocation(), Target->GetActorLocation()) <= MaxInteractionRange;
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
	const FVector Start = OwningPawn->GetActorLocation();
	const FVector End = Target->GetActorLocation();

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








