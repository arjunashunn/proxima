#include "Raid/ProximaRaidWorldLootComposition.h"

#include "Core/ProximaGameApiSubsystem.h"
#include "Core/ProximaLog.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Interaction/ProximaDoor.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/SecureHash.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/GameInstance.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"
#endif

namespace
{
	struct FSourcePlan
	{
		FString LootId;
		TWeakObjectPtr<ATargetPoint> Marker;
		TMap<FString, int32> AuthoredItems;
		FProximaWorldLootCustodySnapshot Snapshot;
	};

	struct FComposition
	{
		TWeakObjectPtr<AProximaGameMode> Mode;
		TWeakObjectPtr<UProximaGameApiSubsystem> Api;
		FName MapId;
		FGuid RaidId;
		FProximaParticipantId ParticipantId;
		FString AdmissionId;
		TArray<FSourcePlan> Sources;
		TSet<FGuid> CustodyIds;
		TSet<FGuid> ContainerIds;
		TSet<FGuid> ItemIds;
		TSet<int32> FinishedCallbacks;
		int32 Next = 0;
		int32 NavWaitAttempts = 0;
		bool bNavRetryScheduled = false;
		FTimerHandle NavRetryTimer;
		bool bCompleted = false;
		FProximaWorldLootCompositionCompletion Completion;
	};

	void CompleteOnce(const TSharedRef<FComposition>& Context, bool bSucceeded, const FString& Failure)
	{
		if (Context->bCompleted) return;
		Context->bCompleted = true;
		Context->Completion.ExecuteIfBound(bSucceeded, Failure);
	}

	bool IsStartupPending(const TSharedRef<FComposition>& Context)
	{
		const AProximaGameMode* Mode = Context->Mode.Get();
		return !Context->bCompleted && IsValid(Mode) && Mode->HasAuthority() && Mode->GetWorld() &&
			Mode->IsLocalRaidStartupPendingForWorldLoot(
				Context->MapId, Context->RaidId, Context->ParticipantId, Context->AdmissionId);
	}

	void Advance(const TSharedRef<FComposition>& Context);

	void ScheduleNavigationRetry(UWorld* World, const TSharedRef<FComposition>& Context)
	{
		Context->bNavRetryScheduled = true;
		World->GetTimerManager().SetTimer(Context->NavRetryTimer,
			FTimerDelegate::CreateLambda([Context]()
			{
				Context->bNavRetryScheduled = false;
				Advance(Context);
			}), 0.25f, false);
	}

	void RollbackStagedSources(AProximaGameMode* Mode, const FGuid& ReservationId,
		const TArray<AProximaLootSource*>& Spawned)
	{
		for (AProximaLootSource* Source : Spawned) if (IsValid(Source)) Source->Destroy();
		Mode->RollbackLootInstanceReservationOnServer(ReservationId);
	}

	AProximaCharacter* FindSinglePossessedWitness(UWorld* World)
	{
		AProximaCharacter* Witness = nullptr;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Controller = It->Get();
			if (!IsValid(Controller) || !Controller->HasAuthority()) continue;
			AProximaCharacter* Character = Cast<AProximaCharacter>(Controller->GetPawn());
			if (!IsValid(Character) || Character->GetController() != Controller) continue;
			if (Witness) return nullptr;
			Witness = Character;
		}
		return Witness;
	}

	bool ReadGuid(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FGuid& Out)
	{
		FString Text;
		return Object.IsValid() && Object->TryGetStringField(Field, Text) &&
			FGuid::ParseExact(Text, EGuidFormats::DigitsLower, Out) && Out.IsValid() &&
			Out.ToString(EGuidFormats::DigitsLower) == Text;
	}

	bool ParseSourceSnapshot(const TSharedPtr<FJsonObject>& Body, FComposition& Context, FSourcePlan& Plan)
	{
		bool bOk = false, bReplay = false, bAvailable = false;
		FString LootId, Participant;
		double Revision = 0;
		FGuid RaidId;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Body.IsValid() || (Body->Values.Num() != 10 && Body->Values.Num() != 14) ||
			!Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
			!Body->TryGetBoolField(TEXT("replayed"), bReplay) ||
			!Body->TryGetBoolField(TEXT("claim_available"), bAvailable) ||
			!Body->TryGetStringField(TEXT("loot_id"), LootId) || LootId != Plan.LootId ||
			!Body->TryGetStringField(TEXT("participant_id"), Participant) || Participant != Context.ParticipantId.Value ||
			!ReadGuid(Body, TEXT("raid_instance_id"), RaidId) || RaidId != Context.RaidId ||
			!ReadGuid(Body, TEXT("custody_id"), Plan.Snapshot.LootCustodyId) ||
			!ReadGuid(Body, TEXT("container_id"), Plan.Snapshot.ContainerId) ||
			Context.CustodyIds.Contains(Plan.Snapshot.LootCustodyId) ||
			Context.ContainerIds.Contains(Plan.Snapshot.ContainerId) ||
			!Body->HasTypedField<EJson::Number>(TEXT("snapshot_revision")) ||
			!Body->TryGetNumberField(TEXT("snapshot_revision"), Revision) ||
			!FMath::IsFinite(Revision) || Revision < 1 || Revision > 9007199254740991.0 ||
			FMath::FloorToDouble(Revision) != Revision ||
			!Body->TryGetArrayField(TEXT("items"), Items) || !Items ||
			Items->Num() > Plan.AuthoredItems.Num() || bAvailable != !Items->IsEmpty()) return false;
		if (Body->Values.Num() == 14)
		{
			FString MapIdField, RaidIdField, StateField;
			FGuid LootCustodyIdField;
			if (!Body->TryGetStringField(TEXT("map_id"), MapIdField) || MapIdField != Context.MapId.ToString() ||
				!Body->TryGetStringField(TEXT("raid_id"), RaidIdField) || RaidIdField != Context.MapId.ToString() ||
				!ReadGuid(Body, TEXT("loot_custody_id"), LootCustodyIdField) || LootCustodyIdField != Plan.Snapshot.LootCustodyId ||
				!Body->TryGetStringField(TEXT("state"), StateField) ||
				(bAvailable ? StateField != TEXT("AVAILABLE") : StateField != TEXT("CLAIMED")))
			{
				return false;
			}
		}
		Plan.Snapshot.RaidInstanceId = RaidId;
		Plan.Snapshot.SnapshotRevision = static_cast<uint64>(Revision);
		Plan.Snapshot.bClaimAvailable = bAvailable;
		Plan.Snapshot.Items.Reset();
		TSet<FGuid> ItemIds;
		TSet<FName> Definitions;
		for (const TSharedPtr<FJsonValue>& Value : *Items)
		{
			const TSharedPtr<FJsonObject> Item = Value.IsValid() ? Value->AsObject() : nullptr;
			const TSharedPtr<FJsonObject>* Provenance = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* History = nullptr;
			FString Definition, Source;
			double Version = 0, Quantity = 0;
			FGuid Origin;
			FProximaInventoryItem Entry;
			if (!Item.IsValid() || Item->Values.Num() != 5 ||
				!Item->HasTypedField<EJson::Number>(TEXT("schemaVersion")) ||
				!Item->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
				!ReadGuid(Item, TEXT("instanceId"), Entry.InstanceId) || ItemIds.Contains(Entry.InstanceId) ||
				Context.ItemIds.Contains(Entry.InstanceId) ||
				!Item->TryGetStringField(TEXT("definitionId"), Definition) ||
				!Item->HasTypedField<EJson::Number>(TEXT("quantity")) ||
				!Item->TryGetNumberField(TEXT("quantity"), Quantity) ||
				!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
				!Item->TryGetObjectField(TEXT("provenance"), Provenance) || !Provenance || !Provenance->IsValid() ||
				(*Provenance)->Values.Num() != 3 ||
				!ReadGuid(*Provenance, TEXT("raidInstanceId"), Origin) || Origin != Context.RaidId ||
				!(*Provenance)->TryGetStringField(TEXT("source"), Source) || Source != TEXT("WorldLoot") ||
				!(*Provenance)->TryGetArrayField(TEXT("transferHistory"), History) || !History || !History->IsEmpty()) return false;
			Entry.DefinitionId = FName(*Definition);
			const int32* ExpectedQuantity = Plan.AuthoredItems.Find(Definition);
			if (!ExpectedQuantity || Quantity != *ExpectedQuantity || Definitions.Contains(Entry.DefinitionId)) return false;
			Entry.Quantity = static_cast<int32>(Quantity);
			Entry.RaidInstanceId = Context.RaidId;
			Entry.ProvenanceSource = FName(TEXT("WorldLoot"));
			Plan.Snapshot.Items.Add(Entry);
			ItemIds.Add(Entry.InstanceId);
			Definitions.Add(Entry.DefinitionId);
		}
		Context.CustodyIds.Add(Plan.Snapshot.LootCustodyId);
		Context.ContainerIds.Add(Plan.Snapshot.ContainerId);
		Context.ItemIds.Append(ItemIds);
		return true;
	}

	void Advance(const TSharedRef<FComposition>& Context)
	{
		if (Context->bCompleted) return;
		if (!IsStartupPending(Context))
		{
			CompleteOnce(Context, false, TEXT("World loot startup is no longer pending; service custody remains intact."));
			return;
		}
		AProximaGameMode* Mode = Context->Mode.Get();
		UProximaGameApiSubsystem* Api = Context->Api.Get();
		if (!Mode || !Mode->HasAuthority() || !Mode->GetWorld() || !Api)
		{
			CompleteOnce(Context, false, TEXT("Raid world disappeared while opening durable world loot."));
			return;
		}
		if (Context->Next >= Context->Sources.Num())
		{
			const TArray<FGuid> ItemIds = Context->ItemIds.Array();
			if (ItemIds.IsEmpty())
			{
				CompleteOnce(Context, true, FString());
				return;
			}
			UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Mode->GetWorld());
			if (Navigation && UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(Mode->GetWorld()))
			{
				if (Context->bNavRetryScheduled) return;
				if (++Context->NavWaitAttempts > 120)
				{
					CompleteOnce(Context, false, TEXT("Player navigation did not become ready; service custody remains intact."));
					return;
				}
				ScheduleNavigationRetry(Mode->GetWorld(), Context);
				return;
			}
			FGuid ReservationId;
			if (!Mode->ReserveLootInstancesOnServer(Context->RaidId, ItemIds, ReservationId))
			{
				CompleteOnce(Context, false, TEXT("World loot item batch could not be reserved."));
				return;
			}
			TArray<AProximaLootSource*> Spawned;
			const auto Rollback = [&]()
			{
				RollbackStagedSources(Mode, ReservationId, Spawned);
			};
			for (const FSourcePlan& Plan : Context->Sources)
			{
				if (!Plan.Snapshot.bClaimAvailable) continue;
				if (!IsStartupPending(Context))
				{
					Rollback();
					CompleteOnce(Context, false, TEXT("World loot startup expired during staging; service custody remains intact."));
					return;
				}
				ATargetPoint* Marker = Plan.Marker.Get();
				FActorSpawnParameters Parameters;
				Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AProximaLootSource* Source = Marker ? Mode->GetWorld()->SpawnActor<AProximaLootSource>(
					AProximaLootSource::StaticClass(), Marker->GetActorTransform(), Parameters) : nullptr;
				if (!IsStartupPending(Context))
				{
					if (Source) Source->Destroy();
					Rollback();
					CompleteOnce(Context, false, TEXT("World loot startup expired during spawn; service custody remains intact."));
					return;
				}
				FString PlacementFailure;
				AProximaCharacter* Witness = FindSinglePossessedWitness(Mode->GetWorld());
				if (!Mode->IsPendingLocalRaidStartupParticipant(Witness, Context->ParticipantId))
				{
					if (Source) Source->Destroy();
					Rollback();
					CompleteOnce(Context, false, FString::Printf(
						TEXT("World loot '%s' placement rejected: the unique possessed witness is not the pending admitted participant; service custody remains intact."),
						*Plan.LootId));
					return;
				}
				if (!Source || !ProximaRaidServices::ValidateWorldLootPlacement(
					Witness, Source, PlacementFailure))
				{
					UE_LOG(LogProxima, Warning,
						TEXT("World loot '%s' placement rejected at %s: %s"),
						*Plan.LootId,
						Source ? *Source->GetActorLocation().ToString() : TEXT("null"),
						*(Source ? PlacementFailure : TEXT("marker disappeared or source could not spawn.")));
					if (Source) Source->Destroy();
					Rollback();
					CompleteOnce(Context, false, FString::Printf(
						TEXT("World loot '%s' placement rejected: %s Service custody remains intact; raid remains inactive."),
						*Plan.LootId, *(Source ? PlacementFailure : TEXT("marker disappeared or source could not spawn."))));
					return;
				}
				if (!Source->InitializeWorldLootFromDurableCustodySnapshotOnServer(Plan.Snapshot, ReservationId))
				{
					if (Source) Source->Destroy();
					Rollback();
					CompleteOnce(Context, false, TEXT("Durable world loot could not initialize; raid remains inactive."));
					return;
				}
				Source->Tags.Add(FName(*FString::Printf(TEXT("ShipLootSource.%s"), *Plan.LootId)));
				Spawned.Add(Source);
			}
			if (!IsStartupPending(Context))
			{
				Rollback();
				CompleteOnce(Context, false, TEXT("World loot startup expired before commit; service custody remains intact."));
				return;
			}
			AProximaCharacter* Witness = FindSinglePossessedWitness(Mode->GetWorld());
			if (!Mode->IsPendingLocalRaidStartupParticipant(Witness, Context->ParticipantId))
			{
				Rollback();
				CompleteOnce(Context, false, TEXT("World loot witness changed before commit; service custody remains intact."));
				return;
			}
			for (AProximaLootSource* Source : Spawned)
			{
				FString Failure;
				if (!ProximaRaidServices::ValidateWorldLootPlacement(Witness, Source, Failure))
				{
					Rollback();
					CompleteOnce(Context, false, FString::Printf(
						TEXT("World loot placement changed before commit: %s Service custody remains intact."), *Failure));
					return;
				}
			}
			if (!IsStartupPending(Context) || !Mode->IsPendingLocalRaidStartupParticipant(Witness, Context->ParticipantId))
			{
				Rollback();
				CompleteOnce(Context, false, TEXT("World loot startup or witness changed before commit; service custody remains intact."));
				return;
			}
			if (!Mode->CommitLootInstanceReservationOnServer(ReservationId))
			{
				Rollback();
				CompleteOnce(Context, false, TEXT("World loot item batch could not commit; raid remains inactive."));
				return;
			}
			CompleteOnce(Context, true, FString());
			return;
		}
		const int32 Index = Context->Next++;
		const FSourcePlan& Plan = Context->Sources[Index];
		const FString StableKey = FMD5::HashAnsiString(*(Context->AdmissionId + TEXT("|") + Plan.LootId));
		FString Failure;
		const bool bQueued = Api->OpenWorldLootSource(Context->MapId.ToString(), Plan.LootId, StableKey,
			FProximaGameApiCompletion::CreateLambda([Context, Index](const FProximaGameApiResponse& Response)
				{
					if (Context->bCompleted || Context->FinishedCallbacks.Contains(Index)) return;
					Context->FinishedCallbacks.Add(Index);
					if (!IsStartupPending(Context))
					{
						CompleteOnce(Context, false, TEXT("World loot startup expired while custody was opening; service custody remains intact."));
						return;
					}
					if (!Response.bSucceeded || !ParseSourceSnapshot(Response.Body, *Context, Context->Sources[Index]))
					{
						CompleteOnce(Context, false, TEXT("World loot custody response did not match its catalog source and admission."));
						return;
					}
					Advance(Context);
				}), Failure);
		if (!bQueued && !Context->FinishedCallbacks.Contains(Index)) CompleteOnce(Context, false, Failure);
	}
}

bool ProximaRaidServices::HasClearFlatStandingRoute(AProximaCharacter* Witness, const TArray<FVector>& Centers,
	FString& OutFailure)
{
	OutFailure = TEXT("route requires a grounded standing player on one static, flat box floor.");
	if (!IsValid(Witness) || !Witness->HasAuthority() || !Witness->GetWorld() ||
		!Witness->GetWorld()->GetPhysicsScene() || Witness->GetMovementStance() != EProximaPlayerStance::Standing ||
		Centers.Num() < 2 || Centers.Num() > 130)
		return false;
	const UCapsuleComponent* Capsule = Witness->GetCapsuleComponent();
	const UCharacterMovementComponent* Movement = Witness->GetCharacterMovement();
	if (!IsValid(Capsule) || !IsValid(Movement) || !Movement->IsMovingOnGround() ||
		!Movement->GetGravityDirection().Equals(FVector::DownVector, KINDA_SMALL_NUMBER) ||
		!Centers[0].Equals(Capsule->GetComponentLocation(), 0.1f) ||
		!Witness->HasSafeAuthoritativePlacement())
		return false;
	const float Radius = Capsule->GetScaledCapsuleRadius();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	if (!FMath::IsFinite(Radius) || !FMath::IsFinite(HalfHeight) || Radius <= 0.0f || HalfHeight < Radius)
		return false;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaWorldLootRoute), false, Witness);
	const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
	FHitResult FloorHit;
	if (!Witness->GetWorld()->LineTraceSingleByChannel(FloorHit, Centers[0],
		Centers[0] - FVector(0, 0, HalfHeight + 10.0f), Capsule->GetCollisionObjectType(), Params, Responses))
		return false;
	const UBoxComponent* Floor = Cast<UBoxComponent>(FloorHit.GetComponent());
	if (!IsValid(Floor) || Floor->GetClass() != UBoxComponent::StaticClass() ||
		Floor->Mobility != EComponentMobility::Static || Floor->IsSimulatingPhysics() ||
		Floor->GetCollisionObjectType() != ECC_WorldStatic || !Floor->IsQueryCollisionEnabled() ||
		!Floor->GetComponentQuat().GetUpVector().Equals(FVector::UpVector, KINDA_SMALL_NUMBER) ||
		!Movement->IsWalkable(FloorHit))
		return false;
	const FVector Extent = Floor->GetScaledBoxExtent();
	const FVector FloorCenter = Floor->GetComponentLocation();
	const float FloorTop = FloorCenter.Z + Extent.Z;
	const float Gap = Centers[0].Z - HalfHeight - FloorTop;
	if (Extent.ContainsNaN() || FloorCenter.ContainsNaN() || !FMath::IsFinite(Gap) ||
		Gap < 0.1f || Gap > 4.0f || Extent.X <= Radius + 1.0f || Extent.Y <= Radius + 1.0f)
		return false;
	OutFailure = TEXT("route leaves the supported floor or its standing capsule intersects an obstacle.");
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, HalfHeight);
	for (int32 Index = 0; Index < Centers.Num(); ++Index)
	{
		const FVector Point = Centers[Index];
		if (Point.ContainsNaN() || FMath::Abs(Point.Z - Centers[0].Z) > 0.1f) return false;
		const FVector Local = Floor->GetComponentQuat().UnrotateVector(Point - FloorCenter);
		// The eroded rectangle is convex, so its straight segments retain full
		// capsule-footprint support without assuming sampled points prove a floor.
		if (FMath::Abs(Local.X) > Extent.X - Radius - 1.0f ||
			FMath::Abs(Local.Y) > Extent.Y - Radius - 1.0f)
			return false;
		if (Index > 0)
		{
			FHitResult Hit;
			if (Witness->GetWorld()->SweepSingleByChannel(Hit, Centers[Index - 1], Point,
				Capsule->GetComponentQuat(), Capsule->GetCollisionObjectType(), Shape, Params, Responses))
				return false;
		}
	}
	OutFailure.Reset();
	return true;
}

bool ProximaRaidServices::HasWorldLootStandingInteractionAt(AProximaCharacter* Witness, AProximaLootSource* Source,
	const FVector& CapsuleCenter, FString& OutFailure)
{
	OutFailure = TEXT("a standing authoritative player with a bound interaction session and queryable loot is required.");
	if (!IsValid(Witness) || !Witness->HasAuthority() || !IsValid(Source) || !Source->HasAuthority() ||
		!Witness->GetWorld() || Witness->GetWorld() != Source->GetWorld() ||
		!Witness->GetWorld()->GetPhysicsScene() || !IsValid(Cast<APlayerController>(Witness->GetController())) ||
		Witness->GetController()->GetPawn() != Witness || Witness->GetMovementStance() != EProximaPlayerStance::Standing)
		return false;
	const UCapsuleComponent* Capsule = Witness->GetCapsuleComponent();
	const USphereComponent* Sphere = Source->GetLootInteractionCollision();
	const UProximaInteractionComponent* Interaction = Witness->GetInteractionComponent();
	if (!IsValid(Capsule) || Witness->GetRootComponent() != Capsule || !IsValid(Sphere) ||
		Source->GetRootComponent() != Sphere || !Source->GetActorEnableCollision() ||
		!Sphere->IsRegistered() || !Sphere->IsQueryCollisionEnabled() ||
		Sphere->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block || !IsValid(Interaction) ||
		!Interaction->HasValidLootInteractionConfigurationOnServer() ||
		!Interaction->GetLootRecoverySessionIdOnServer().IsValid() || CapsuleCenter.ContainsNaN() ||
		Source->GetActorLocation().ContainsNaN())
		return false;
	const FByteProperty* Channel = FindFProperty<FByteProperty>(
		UProximaInteractionComponent::StaticClass(), TEXT("InteractionTraceChannel"));
	const FFloatProperty* Range = FindFProperty<FFloatProperty>(
		UProximaInteractionComponent::StaticClass(), TEXT("MaxInteractionRange"));
	if (!Channel || Channel->GetPropertyValue_InContainer(Interaction) != ECC_Visibility || !Range)
		return false;
	const float MaxRange = Range->GetPropertyValue_InContainer(Interaction);
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float Radius = Sphere->GetScaledSphereRadius();
	const FVector Target = Source->GetActorLocation();
	OutFailure = TEXT("hypothetical standing capsule is unsafe or outside server interaction range.");
	if (!FMath::IsFinite(MaxRange) || MaxRange <= 0.0f || !FMath::IsFinite(HalfHeight) ||
		HalfHeight <= 5.0f || !FMath::IsFinite(Radius) || Radius <= 0.0f ||
		FVector::Dist(CapsuleCenter, Target) > MaxRange ||
		!Witness->HasSafeAuthoritativePlacementAt(CapsuleCenter, Capsule->GetComponentQuat()))
		return false;
	// Avoid starting acquisition within the loot sphere for any admissible view.
	if (FVector::Dist(CapsuleCenter, Target) <= HalfHeight + Radius) return false;

	// ResolveViewOriginAt constrains the standing view to the vertical center
	// segment inset five units from the capsule ends, including when clamped by
	// camera/visibility sweeps. Sweeping a shrinking box covers every line
	// from that segment to the target, without guessing the clamped origin.
	OutFailure = TEXT("hypothetical view envelope is obstructed; no standing line of sight can be certified.");
	constexpr int32 Segments = 8;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaWorldLootHypotheticalLOS), true, Witness);
	Params.AddIgnoredActor(Source);
	for (int32 Index = 0; Index < Segments; ++Index)
	{
		const float StartFraction = static_cast<float>(Index) / Segments;
		const float EndFraction = static_cast<float>(Index + 1) / Segments;
		const FVector Start = FMath::Lerp(CapsuleCenter, Target, StartFraction);
		const FVector End = FMath::Lerp(CapsuleCenter, Target, EndFraction);
		const FCollisionShape Envelope = FCollisionShape::MakeBox(FVector(
			0.25f, 0.25f, (HalfHeight - 4.0f) * (1.0f - StartFraction) + 0.25f));
		FHitResult Hit;
		if (Witness->GetWorld()->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Visibility, Envelope, Params))
			return false;
	}
	OutFailure.Reset();
	return true;
}

static bool FindSolidDeckSurfaceBelow(UWorld* World, const FVector& TraceStart, const FVector& TraceEnd,
	const FCollisionQueryParams& Params, FHitResult& OutHit)
{
	const ECollisionChannel Channels[] = { ECC_WorldStatic, ECC_Visibility };
	for (const ECollisionChannel Channel : Channels)
	{
		FHitResult CandidateHit;
		if (World->LineTraceSingleByChannel(CandidateHit, TraceStart, TraceEnd, Channel, Params) &&
			CandidateHit.bBlockingHit && !CandidateHit.bStartPenetrating &&
			!CandidateHit.ImpactPoint.ContainsNaN() && !CandidateHit.ImpactNormal.ContainsNaN() &&
			CandidateHit.ImpactNormal.Z >= 0.5f)
		{
			OutHit = CandidateHit;
			return true;
		}
	}
	return false;
}

static bool HasCertifiedMultiStoryDeckAccess(AProximaCharacter* Witness, AProximaLootSource* Source,
	const float Range, FString& OutFailure)
{
	UWorld* World = Witness ? Witness->GetWorld() : nullptr;
	const UCapsuleComponent* Capsule = Witness ? Witness->GetCapsuleComponent() : nullptr;
	const USphereComponent* Sphere = Source ? Source->GetLootInteractionCollision() : nullptr;
	if (!World || !Capsule || !Sphere)
	{
		return false;
	}
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float CapsuleRadius = Capsule->GetScaledCapsuleRadius();
	const float SourceRadius = Sphere->GetScaledSphereRadius();
	const float CapsuleScale = Capsule->GetShapeScale();
	const FVector Target = Source->GetActorLocation();
	FCollisionQueryParams FloorParams(SCENE_QUERY_STAT(ProximaWorldLootDeckFloor), false, Source);
	FloorParams.AddIgnoredActor(Witness);
	FHitResult SourceFloorHit;
	if (!FindSolidDeckSurfaceBelow(World,
		FVector(Target.X, Target.Y, Target.Z + 20.0f),
		FVector(Target.X, Target.Y, Target.Z - 260.0f),
		FloorParams, SourceFloorHit))
	{
		OutFailure = TEXT("world loot source has no solid ship deck underneath it.");
		return false;
	}
	const float DeckZ = SourceFloorHit.ImpactPoint.Z;
	const float MinApproachRadius = CapsuleRadius + SourceRadius + 1.0f;
	const float EyeOffsetZ = FMath::Clamp(160.0f * CapsuleScale - HalfHeight, -HalfHeight + 5.0f, HalfHeight - 5.0f);
	FCollisionQueryParams LosParams(SCENE_QUERY_STAT(ProximaWorldLootDeckLOS), true, Witness);
	LosParams.AddIgnoredActor(Source);

	constexpr float CandidateRadii[] = { 95.0f, 125.0f, 160.0f, 200.0f };
	for (const float CandidateRadius : CandidateRadii)
	{
		if (CandidateRadius <= MinApproachRadius || CandidateRadius > Range - 5.0f)
		{
			continue;
		}
		for (int32 Index = 0; Index < 16; ++Index)
		{
			const float Angle = 2.0f * PI * Index / 16.0f;
			const float CandX = Target.X + CandidateRadius * FMath::Cos(Angle);
			const float CandY = Target.Y + CandidateRadius * FMath::Sin(Angle);
			FHitResult ApproachFloorHit;
			if (!FindSolidDeckSurfaceBelow(World,
				FVector(CandX, CandY, DeckZ + 120.0f),
				FVector(CandX, CandY, DeckZ - 120.0f),
				FloorParams, ApproachFloorHit))
			{
				continue;
			}
			const float FloorDeltaZ = ApproachFloorHit.ImpactPoint.Z - DeckZ;
			if (FloorDeltaZ > 40.0f || FloorDeltaZ < -110.0f)
			{
				continue;
			}
			const FVector Destination(CandX, CandY, ApproachFloorHit.ImpactPoint.Z + HalfHeight + 2.0f);
			if (FVector::Dist(Destination, Target) > Range)
			{
				continue;
			}
			if (!Witness->HasSafeAuthoritativePlacementAt(Destination, Capsule->GetComponentQuat()))
			{
				continue;
			}
			const FVector EyeOrigin = Destination + FVector(0.0f, 0.0f, EyeOffsetZ);
			FHitResult LosHit;
			if (!World->LineTraceSingleByChannel(LosHit, EyeOrigin, Target, ECC_Visibility, LosParams))
			{
				OutFailure.Reset();
				return true;
			}
		}
	}
	OutFailure = TEXT("no clear standing approach with line of sight found on the loot deck.");
	return false;
}

static bool HasCertifiedWorldLootRoute(AProximaCharacter* Witness, AProximaLootSource* Source, FString& OutFailure)
{
	OutFailure = TEXT("player-agent navigation is missing, building, locked, or incompatible with the standing capsule.");
	UWorld* World = Witness->GetWorld();
	const UCapsuleComponent* Capsule = Witness->GetCapsuleComponent();
	const UCharacterMovementComponent* Movement = Witness->GetCharacterMovement();
	const UProximaInteractionComponent* Interaction = Witness->GetInteractionComponent();
	const USphereComponent* Sphere = Source->GetLootInteractionCollision();
	UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	const FFloatProperty* RangeProperty = FindFProperty<FFloatProperty>(
		UProximaInteractionComponent::StaticClass(), TEXT("MaxInteractionRange"));
	if (!World || !Capsule || !Movement || !Interaction || !Sphere || !RangeProperty)
		return false;
	const FVector Center = Capsule->GetComponentLocation();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float CapsuleRadius = Capsule->GetScaledCapsuleRadius();
	const float Range = RangeProperty->GetPropertyValue_InContainer(Interaction);
	const float SourceRadius = Sphere->GetScaledSphereRadius();
	const FNavAgentProperties& Agent = Movement->GetNavAgentPropertiesRef();
	if (!Agent.IsValid() || !FMath::IsFinite(HalfHeight) || !FMath::IsFinite(CapsuleRadius) ||
		!FMath::IsFinite(Range) || !FMath::IsFinite(SourceRadius) ||
		HalfHeight <= 0.0f || CapsuleRadius <= 0.0f || SourceRadius <= 0.0f || Range <= 0.0f)
		return false;
	const FVector Feet = Center - FVector(0, 0, HalfHeight);
	// Multi-story shipboard maps place loot on upper decks and behind closed interactive ProximaDoors
	// (UNavArea_Null until opened); certify deck support, standing capsule clearance, and LOS at the crate's deck.
	bool bHasClosedShipDoors = false;
	for (TActorIterator<AProximaDoor> DoorIt(World); DoorIt; ++DoorIt)
	{
		bHasClosedShipDoors = true;
		break;
	}
	if (bHasClosedShipDoors || FMath::Abs(Source->GetActorLocation().Z - Feet.Z) > 120.0f)
	{
		return HasCertifiedMultiStoryDeckAccess(Witness, Source, Range, OutFailure);
	}
	if (!Navigation || UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(World))
		return false;
	const ANavigationData* NavData = Navigation->GetNavDataForProps(Agent, Feet);
	if (!Cast<ARecastNavMesh>(NavData) || !FMath::IsFinite(NavData->GetConfig().AgentRadius) ||
		!FMath::IsFinite(NavData->GetConfig().AgentHeight) ||
		NavData->GetConfig().AgentRadius + KINDA_SMALL_NUMBER < CapsuleRadius ||
		NavData->GetConfig().AgentHeight + KINDA_SMALL_NUMBER < 2.0f * HalfHeight)
		return false;
	FNavLocation Start;
	if (!Navigation->ProjectPointToNavigation(Feet, Start, FVector(5, 5, 15), NavData) ||
		Start.Location.ContainsNaN() || FVector::Dist2D(Feet, Start.Location) > 5.0f ||
		FMath::Abs(Feet.Z - Start.Location.Z) > 15.0f)
		return false;

	OutFailure = TEXT("no complete, clear, supported standing route to an interactable loot position could be certified.");
	const float ApproachRadius = FMath::Min(Range * 0.8f, 200.0f);
	if (ApproachRadius <= HalfHeight + SourceRadius + 1.0f) return false;
	const FVector Target = Source->GetActorLocation();
	for (int32 Index = 0; Index < 16; ++Index)
	{
		const float Angle = 2.0f * PI * Index / 16.0f;
		const FVector CandidateFeet(Target.X + ApproachRadius * FMath::Cos(Angle),
			Target.Y + ApproachRadius * FMath::Sin(Angle), Feet.Z);
		FNavLocation End;
		if (!Navigation->ProjectPointToNavigation(CandidateFeet, End, FVector(5, 5, 15), NavData) ||
			End.Location.ContainsNaN() || FVector::Dist2D(CandidateFeet, End.Location) > 5.0f ||
			FMath::Abs(Feet.Z - End.Location.Z) > 15.0f)
			continue;
		const FVector Destination(End.Location.X, End.Location.Y, Center.Z);
		FString Failure;
		if (!ProximaRaidServices::HasWorldLootStandingInteractionAt(Witness, Source, Destination, Failure))
			continue;
		FPathFindingQuery Query(Witness, *NavData, Start.Location, End.Location);
		Query.SetAllowPartialPaths(false);
		const FPathFindingResult Result = Navigation->FindPathSync(Agent, Query);
		if (!Result.IsSuccessful() || !Result.Path.IsValid() || !Result.Path->IsValid() || Result.IsPartial())
			continue;
		const TArray<FNavPathPoint>& Points = Result.Path->GetPathPoints();
		if (Points.Num() < 2 || Points.Num() > 128 ||
			FVector::Dist2D(Points[0].Location, Start.Location) > 5.0f ||
			FVector::Dist2D(Points.Last().Location, End.Location) > 5.0f)
			continue;
		TArray<FVector> Centers;
		Centers.Reserve(Points.Num() + 2);
		Centers.Add(Center);
		bool bSupported = true;
		for (const FNavPathPoint& Point : Points)
		{
			if (Point.Location.ContainsNaN() || FNavMeshNodeFlags(Point.Flags).IsNavLink() ||
				Point.CustomNavLinkId.IsValid() || FMath::Abs(Point.Location.Z - Feet.Z) > 15.0f)
			{
				bSupported = false;
				break;
			}
			Centers.Add(FVector(Point.Location.X, Point.Location.Y, Center.Z));
		}
		Centers.Add(Destination);
		if (bSupported && ProximaRaidServices::HasClearFlatStandingRoute(Witness, Centers, Failure))
		{
			OutFailure.Reset();
			return true;
		}
	}
	return false;
}

bool ProximaRaidServices::ValidateWorldLootPlacement(AProximaCharacter* Witness, AProximaLootSource* Source,
	FString& OutFailure)
{
	OutFailure = TEXT("a unique, authoritative possessed player and query-capable source are required.");
	if (!IsValid(Witness) || !Witness->HasAuthority() || !IsValid(Source) || !Source->HasAuthority() ||
		!Witness->GetWorld() || Witness->GetWorld() != Source->GetWorld() ||
		!IsValid(Cast<APlayerController>(Witness->GetController())) ||
		Witness->GetController()->GetPawn() != Witness || !Witness->GetWorld()->GetPhysicsScene())
		return false;
	UWorld* World = Witness->GetWorld();
	const USphereComponent* Sphere = Source->GetLootInteractionCollision();
	const UCapsuleComponent* Capsule = Witness->GetCapsuleComponent();
	const UProximaInteractionComponent* Interaction = Witness->GetInteractionComponent();
	const UCharacterMovementComponent* Movement = Witness->GetCharacterMovement();
	if (!IsValid(Sphere) || !Sphere->IsRegistered() || !Sphere->IsQueryCollisionEnabled() ||
		Sphere->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block ||
		!IsValid(Capsule) || !IsValid(Interaction) || !IsValid(Movement) ||
		!Interaction->HasValidLootInteractionConfigurationOnServer() ||
		!Interaction->GetLootRecoverySessionIdOnServer().IsValid() ||
		Source->GetActorLocation().ContainsNaN())
		return false;
	const float Radius = Sphere->GetScaledSphereRadius();
	if (!FMath::IsFinite(Radius) || Radius <= 0.0f) return false;
	// The native loot sphere only blocks visibility. A changed acquisition
	// channel would otherwise let server LOS succeed without a selectable source.
	const FByteProperty* TraceChannel = FindFProperty<FByteProperty>(
		UProximaInteractionComponent::StaticClass(), TEXT("InteractionTraceChannel"));
	OutFailure = TEXT("loot acquisition requires the visibility interaction trace channel; fix the player interaction configuration.");
	if (!TraceChannel || TraceChannel->GetPropertyValue_InContainer(Interaction) != ECC_Visibility) return false;

	OutFailure = TEXT("source sphere intersects pawn-blocking or visibility-blocking geometry; move the marker into clear space.");
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaWorldLootPlacement), false, Source);
	Params.AddIgnoredActor(Witness);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Radius);
	auto IsSourceSphereClear = [&](const FVector& Pos) -> bool
	{
		return !World->OverlapBlockingTestByChannel(Pos, FQuat::Identity, ECC_Pawn, Shape, Params) &&
			!World->OverlapBlockingTestByChannel(Pos, FQuat::Identity, ECC_Visibility, Shape, Params);
	};
	if (!IsSourceSphereClear(Source->GetActorLocation()))
	{
		// If the marker sits slightly into a static deck/gantry trim, snap upward up to 20cm onto clear space above the floor.
		const FVector OriginalLocation = Source->GetActorLocation();
		bool bSnappedClear = false;
		FHitResult FloorHit;
		if (FindSolidDeckSurfaceBelow(World,
			FVector(OriginalLocation.X, OriginalLocation.Y, OriginalLocation.Z + 20.0f),
			FVector(OriginalLocation.X, OriginalLocation.Y, OriginalLocation.Z - 260.0f),
			Params, FloorHit))
		{
			const float FloorAlignedZ = FloorHit.ImpactPoint.Z + Radius + 2.0f;
			if (FloorAlignedZ > OriginalLocation.Z && FloorAlignedZ <= OriginalLocation.Z + 20.0f)
			{
				const FVector Candidate(OriginalLocation.X, OriginalLocation.Y, FloorAlignedZ);
				if (IsSourceSphereClear(Candidate))
				{
					Source->SetActorLocation(Candidate, false, nullptr, ETeleportType::TeleportPhysics);
					bSnappedClear = true;
				}
			}
			if (!bSnappedClear)
			{
				constexpr float SnapOffsets[] = { 4.0f, 8.0f, 12.0f, 16.0f, 20.0f };
				for (const float LiftZ : SnapOffsets)
				{
					const FVector Candidate(OriginalLocation.X, OriginalLocation.Y, OriginalLocation.Z + LiftZ);
					if (IsSourceSphereClear(Candidate))
					{
						Source->SetActorLocation(Candidate, false, nullptr, ETeleportType::TeleportPhysics);
						bSnappedClear = true;
						break;
					}
				}
			}
		}
		if (!bSnappedClear)
		{
			return false;
		}
	}

	OutFailure = TEXT("the admitted player must already be standing at a safe position.");
	if (Witness->GetMovementStance() != EProximaPlayerStance::Standing) return false;
	if (!Witness->HasSafeAuthoritativePlacement()) return false;
	FVector ViewOrigin;
	FHitResult Hit;
	FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(ProximaWorldLootAcquisition), true, Witness);
	const bool bDirect = Interaction->IsTargetReachableOnServer(Source) &&
		Witness->ResolveTrustedViewOrigin(ViewOrigin) &&
		World->LineTraceSingleByChannel(Hit, ViewOrigin, Source->GetActorLocation(), ECC_Visibility, TraceParams) &&
		Hit.GetActor() == Source && Hit.GetComponent() == Sphere;
	if (!bDirect)
	{
		return HasCertifiedWorldLootRoute(Witness, Source, OutFailure);
	}

	// No movement is assumed for an immediately interactable source.
	OutFailure = TEXT("player feet are not on available navigation data for the player agent; build or repair navigation at the spawn.");
	UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	const FVector Feet = Capsule->GetComponentLocation() - FVector(0.0f, 0.0f, Capsule->GetScaledCapsuleHalfHeight());
	FNavLocation Projected;
	if (!Navigation || UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(World) || Feet.ContainsNaN() ||
		!Navigation->ProjectPointToNavigation(Feet, Projected, FVector(5.0f, 5.0f, 15.0f),
			&Movement->GetNavAgentPropertiesRef()) ||
		Projected.Location.ContainsNaN() || FVector::Dist2D(Feet, Projected.Location) > 5.0f ||
		FMath::Abs(Feet.Z - Projected.Location.Z) > 15.0f)
		return false;
	FFindFloorResult Floor;
	Movement->FindFloor(Capsule->GetComponentLocation(), Floor, false);
	OutFailure = TEXT("the player is not standing on a verified walkable floor at the interaction position.");
	if (!Movement->IsMovingOnGround() || !Floor.IsWalkableFloor() ||
		!FMath::IsFinite(Floor.GetDistanceToFloor()) ||
		Floor.GetDistanceToFloor() < 0.0f || Floor.GetDistanceToFloor() > 4.0f)
		return false;
	OutFailure.Reset();
	return true;
}

bool ProximaRaidServices::ComposeCatalogWorldLoot(AProximaGameMode* GameMode, UProximaGameApiSubsystem* Api,
	const TSharedPtr<FJsonObject>& Catalog, FName MapId, const FGuid& RaidId,
	const FProximaParticipantId& ParticipantId, const FString& AdmissionId,
	FProximaWorldLootCompositionCompletion Completion, FString& OutFailure)
{
	OutFailure = TEXT("World loot requires unique authored markers and the canonical server catalog.");
	const TArray<TSharedPtr<FJsonValue>>* Sources = nullptr;
	if (!IsValid(GameMode) || !GameMode->HasAuthority() || !GameMode->GetWorld() || !IsValid(Api) ||
		!Catalog.IsValid() || !RaidId.IsValid() || !ParticipantId.IsValid() || AdmissionId.IsEmpty() ||
		!Completion.IsBound() || !Catalog->TryGetArrayField(TEXT("loot_sources"), Sources) || !Sources) return false;
	const TSharedRef<FComposition> Context = MakeShared<FComposition>();
	Context->Mode = GameMode;
	Context->Api = Api;
	Context->MapId = MapId;
	Context->RaidId = RaidId;
	Context->ParticipantId = ParticipantId;
	Context->AdmissionId = AdmissionId;
	Context->Completion = Completion;
	TSet<FString> LootIds, MarkerIds;
	const FName LayoutTag(*FString::Printf(TEXT("ShipLayout.%s"), *MapId.ToString()));
	for (const TSharedPtr<FJsonValue>& Value : *Sources)
	{
		const TSharedPtr<FJsonObject> Source = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Map;
		if (!Source.IsValid() || !Source->TryGetStringField(TEXT("map_id"), Map)) return false;
		if (Map != MapId.ToString()) continue;
		FSourcePlan Plan;
		FString MarkerId;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!Source->TryGetStringField(TEXT("loot_id"), Plan.LootId) || Plan.LootId.IsEmpty() ||
			!Source->TryGetStringField(TEXT("marker_id"), MarkerId) || MarkerId.IsEmpty() ||
			LootIds.Contains(Plan.LootId) || MarkerIds.Contains(MarkerId) ||
			!Source->TryGetArrayField(TEXT("items"), Items) || !Items || Items->IsEmpty()) return false;
		const FName MarkerTag(*FString::Printf(TEXT("ShipMarker.%s"), *MarkerId));
		for (TActorIterator<AActor> It(GameMode->GetWorld()); It; ++It)
		{
			if (!It->ActorHasTag(LayoutTag) || !It->ActorHasTag(MarkerTag)) continue;
			if (Plan.Marker.IsValid() || !Cast<ATargetPoint>(*It)) return false;
			Plan.Marker = Cast<ATargetPoint>(*It);
		}
		if (!Plan.Marker.IsValid()) return false;
		for (const TSharedPtr<FJsonValue>& ItemValue : *Items)
		{
			const TSharedPtr<FJsonObject> Item = ItemValue.IsValid() ? ItemValue->AsObject() : nullptr;
			FString Definition;
			double Quantity = 0;
			if (!Item.IsValid() || !Item->TryGetStringField(TEXT("definition_id"), Definition) ||
				!Item->HasTypedField<EJson::Number>(TEXT("quantity")) || !Item->TryGetNumberField(TEXT("quantity"), Quantity) ||
				!FMath::IsFinite(Quantity) || Quantity < 1 || Quantity > MAX_int32 || FMath::FloorToDouble(Quantity) != Quantity ||
				Plan.AuthoredItems.Contains(Definition) ||
				!GameMode->IsLootItemDefinitionApprovedOnServer(FName(*Definition), static_cast<int32>(Quantity))) return false;
			Plan.AuthoredItems.Add(Definition, static_cast<int32>(Quantity));
		}
		LootIds.Add(Plan.LootId);
		MarkerIds.Add(MarkerId);
		Context->Sources.Add(MoveTemp(Plan));
	}
	if (Context->Sources.IsEmpty()) return false;
	OutFailure.Reset();
	Advance(Context);
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaWorldLootRetryAndRollbackTest,
	"Proxima.Raid.WorldLoot.RetryExpiryAndStagedRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWorldLootRetryAndRollbackTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaWorldLootRetryRollback"),
		UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false)
			.ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("World"), World)) return false;
	World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
	World->SetGameMode(FURL());
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AProximaGameMode* Mode = World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* State = World->GetGameState<AProximaGameState>();
	FGuid RaidId;
	if (!TestNotNull(TEXT("Game mode"), Mode) || !TestNotNull(TEXT("Game state"), State) ||
		!TestTrue(TEXT("Raid identity exists"), State && State->RaidInstanceId.TryToGuid(RaidId)))
	{
		World->DestroyWorld(false);
		return false;
	}

	const FGuid First = FGuid::NewGuid();
	const FGuid Second = FGuid::NewGuid();
	const FGuid Existing = FGuid::NewGuid();
	TestTrue(TEXT("Previously committed identity is registered"), Mode->RegisterLootInstanceOnServer(RaidId, Existing));
	FGuid ReservationId;
	TestTrue(TEXT("Batch reserves before staging"),
		Mode->ReserveLootInstancesOnServer(RaidId, { First, Second }, ReservationId));
	AProximaLootSource* Staged = World->SpawnActor<AProximaLootSource>();
	AProximaLootSource* OtherStaged = World->SpawnActor<AProximaLootSource>();
	if (TestNotNull(TEXT("Staged source"), Staged) && TestNotNull(TEXT("Second staged source"), OtherStaged))
	{
		RollbackStagedSources(Mode, ReservationId, { Staged, OtherStaged });
		TestFalse(TEXT("Rollback destroys staged actor"), IsValid(Staged));
		TestFalse(TEXT("Rollback destroys every staged actor"), IsValid(OtherStaged));
		TestFalse(TEXT("Rollback consumes reservation token"),
			Mode->RollbackLootInstanceReservationOnServer(ReservationId));
		TestTrue(TEXT("Rollback releases first item identity"), Mode->RegisterLootInstanceOnServer(RaidId, First));
		TestTrue(TEXT("Rollback releases second item identity"), Mode->RegisterLootInstanceOnServer(RaidId, Second));
		TestFalse(TEXT("Rollback preserves prior committed identity"), Mode->RegisterLootInstanceOnServer(RaidId, Existing));
	}
	else
	{
		RollbackStagedSources(Mode, ReservationId, { Staged, OtherStaged });
	}

	const TSharedRef<FComposition> Context = MakeShared<FComposition>();
	Context->Mode = Mode;
	Context->RaidId = RaidId;
	int32 Completions = 0;
	bool bSucceeded = true;
	FString Failure;
	Context->Completion = FProximaWorldLootCompositionCompletion::CreateLambda(
		[&](bool bSuccess, const FString& Reason)
		{
			++Completions;
			bSucceeded = bSuccess;
			Failure = Reason;
		});
	ScheduleNavigationRetry(World, Context);
	TestTrue(TEXT("Navigation retry is scheduled"), Context->bNavRetryScheduled);
	World->GetTimerManager().Tick(0.3f);
	TestFalse(TEXT("Expired retry is no longer scheduled"), Context->bNavRetryScheduled);
	TestEqual(TEXT("Expired startup completes exactly once"), Completions, 1);
	TestFalse(TEXT("Expired retry fails closed"), bSucceeded);
	TestTrue(TEXT("Failure preserves service custody"), Failure.Contains(TEXT("service custody remains intact")));
	Advance(Context);
	TestEqual(TEXT("Repeated late retry does not complete twice"), Completions, 1);
	World->DestroyWorld(false);
	return true;
}
#endif
