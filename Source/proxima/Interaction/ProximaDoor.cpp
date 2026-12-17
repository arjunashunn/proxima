#include "Interaction/ProximaDoor.h"

#include "Audio/ProximaAudioSubsystem.h"
#include "CollisionQueryParams.h"
#include "Components/BoxComponent.h"
#include "Components/BrushComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/ShapeComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Null.h"
#include "NavigationSystem.h"
#include "NavModifierComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "PhysicsEngine/BodyInstance.h"
#include "UObject/UnrealType.h"

AProximaDoor::AProximaDoor()
{
	bReplicates = true;
	SetReplicateMovement(false);

	DoorRoot = CreateDefaultSubobject<USceneComponent>(TEXT("DoorRoot"));
	SetRootComponent(DoorRoot);

	Hinge = CreateDefaultSubobject<USceneComponent>(TEXT("Hinge"));
	Hinge->SetupAttachment(DoorRoot);

	DoorFrameMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DoorFrameMesh"));
	DoorFrameMesh->SetupAttachment(DoorRoot);
	DoorFrameMesh->SetMobility(EComponentMobility::Movable);
	DoorFrameMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DoorFrameMesh->SetCanEverAffectNavigation(false);

	FrameLeftCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("FrameLeftCollision"));
	FrameRightCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("FrameRightCollision"));
	FrameHeaderCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("FrameHeaderCollision"));
	const auto ConfigureFrameCollision = [this](UBoxComponent* Box, const FVector& Center, const FVector& HalfExtent)
	{
		Box->SetupAttachment(DoorRoot);
		Box->SetMobility(EComponentMobility::Movable);
		Box->SetRelativeLocation(Center);
		Box->SetBoxExtent(HalfExtent);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Box->SetCollisionResponseToAllChannels(ECR_Block);
		Box->SetCanEverAffectNavigation(true);
	};
	ConfigureFrameCollision(FrameLeftCollision, FVector(0.0f, -8.0f, 200.0f), FVector(12.0f, 8.0f, 200.0f));
	ConfigureFrameCollision(FrameRightCollision, FVector(0.0f, 308.0f, 200.0f), FVector(12.0f, 8.0f, 200.0f));
	ConfigureFrameCollision(FrameHeaderCollision, FVector(0.0f, 150.0f, 408.0f), FVector(12.0f, 166.0f, 8.0f));

	DoorMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DoorMesh"));
	DoorMesh->SetupAttachment(Hinge);
	DoorMesh->SetMobility(EComponentMobility::Movable);
	DoorMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DoorMesh->SetCanEverAffectNavigation(false);

	LeafCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("LeafCollision"));
	LeafCollision->SetupAttachment(Hinge);
	LeafCollision->SetMobility(EComponentMobility::Movable);
	LeafCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	LeafCollision->SetCollisionResponseToAllChannels(ECR_Block);
	LeafCollision->SetCanEverAffectNavigation(true);

	NavigationModifier = CreateDefaultSubobject<UNavModifierComponent>(TEXT("NavigationModifier"));
	NavigationModifier->SetAreaClass(UNavArea_Null::StaticClass());
}

void AProximaDoor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (IsValid(DoorFrameMesh))
	{
		DoorFrameMesh->SetStaticMesh(DoorFrameAsset);
	}
	if (IsValid(DoorMesh))
	{
		DoorMesh->SetStaticMesh(DoorMeshAsset);
	}
	if (IsValid(LeafCollision))
	{
		const auto IsFiniteVector = [](const FVector& Value)
		{
			return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
		};
		const FVector CollisionCenter = !IsFiniteVector(LeafCollisionCenter)
			? FVector(0.0f, 148.0f, 198.0f)
			: LeafCollisionCenter;
		const FVector CollisionHalfExtent = !IsFiniteVector(LeafCollisionHalfExtent)
			? FVector(4.0f, 148.0f, 198.0f)
			: LeafCollisionHalfExtent.GetAbs();
		LeafCollision->SetRelativeLocation(CollisionCenter);
		LeafCollision->SetBoxExtent(FVector(
			FMath::Max(1.0f, CollisionHalfExtent.X),
			FMath::Max(1.0f, CollisionHalfExtent.Y),
			FMath::Max(1.0f, CollisionHalfExtent.Z)), false);
	}
	ApplyDoorState();
}

void AProximaDoor::BeginPlay()
{
	Super::BeginPlay();
	ApplyDoorState();
}

bool AProximaDoor::ValidateDoorRuntimeBindingsOnServer(FString& OutFailure) const
{
	OutFailure = TEXT("Door has missing or invalid native components or no authoritative physics scene.");
	if (!HasAuthority() || !GetWorld() || !GetWorld()->GetPhysicsScene() ||
		!IsValid(DoorRoot) || !IsValid(Hinge) || !IsValid(DoorMesh) || !IsValid(DoorFrameMesh) ||
		!IsValid(LeafCollision) || !IsValid(FrameLeftCollision) || !IsValid(FrameRightCollision) ||
		!IsValid(FrameHeaderCollision) || !IsValid(NavigationModifier) ||
		!GetActorScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER) ||
		!Hinge->GetRelativeLocation().Equals(FVector::ZeroVector, 0.1f) ||
		!Hinge->GetRelativeScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER) ||
		!LeafCollision->GetRelativeScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER))
	{
		OutFailure = TEXT("Door requires valid native components, an authoritative physics scene, unit positive scale, and an origin hinge pivot.");
		return false;
	}
	OutFailure = TEXT("DoorMeshAsset and DoorFrameAsset must be assigned to their native components and expected pivots.");
	const FRotator ExpectedHingeRotation = ClosedRelativeRotation +
		FRotator(0.0f, bIsOpen ? OpenYawDegrees : 0.0f, 0.0f);
	if (!IsValid(DoorMeshAsset) || !IsValid(DoorFrameAsset) ||
		DoorMesh->GetStaticMesh() != DoorMeshAsset || DoorFrameMesh->GetStaticMesh() != DoorFrameAsset ||
		DoorMesh->GetAttachParent() != Hinge || DoorFrameMesh->GetAttachParent() != DoorRoot ||
		LeafCollision->GetAttachParent() != Hinge ||
		!DoorMesh->GetRelativeTransform().Equals(FTransform::Identity, 0.1f) ||
		!DoorFrameMesh->GetRelativeTransform().Equals(FTransform::Identity, 0.1f) ||
		!ClosedRelativeRotation.Equals(FRotator::ZeroRotator, 0.1f) ||
		!FMath::IsFinite(OpenYawDegrees) || FMath::Abs(OpenYawDegrees) < 1.0f ||
		FMath::Abs(OpenYawDegrees) > 180.0f ||
		!Hinge->GetRelativeRotation().Equals(ExpectedHingeRotation, 0.1f))
	{
		return false;
	}

	const auto IsBounds = [](const UStaticMesh* Mesh, const FVector& ExpectedMin, const FVector& ExpectedMax)
	{
		if (!IsValid(Mesh)) return false;
		const FBox Bounds = Mesh->GetBoundingBox();
		return Bounds.IsValid && !Bounds.Min.ContainsNaN() && !Bounds.Max.ContainsNaN() &&
			Bounds.Min.Equals(ExpectedMin, 1.0f) && Bounds.Max.Equals(ExpectedMax, 1.0f);
	};
	OutFailure = TEXT("Door mesh bounds do not match the approved leaf/frame opening contract.");
	if (!IsBounds(DoorMeshAsset, FVector(-4.0f, 0.0f, 0.0f), FVector(4.0f, 296.0f, 396.0f)) ||
		!IsBounds(DoorFrameAsset, FVector(-12.0f, -16.0f, 0.0f), FVector(12.0f, 316.0f, 416.0f)))
	{
		return false;
	}

	OutFailure = TEXT("Door meshes must leave collision to the native query boxes, which block pawn and visibility.");
	if (DoorMesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision ||
		DoorFrameMesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision ||
		!LeafCollision->GetUnscaledBoxExtent().Equals(FVector(4.0f, 148.0f, 198.0f), 1.0f) ||
		!LeafCollision->GetRelativeLocation().Equals(FVector(0.0f, 148.0f, 198.0f), 1.0f) ||
		!LeafCollision->GetRelativeRotation().IsNearlyZero(1.0f) ||
		!LeafCollision->IsQueryCollisionEnabled() ||
		LeafCollision->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
		LeafCollision->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
	{
		return false;
	}

	const UBoxComponent* FrameBoxes[] = {FrameLeftCollision.Get(), FrameRightCollision.Get(), FrameHeaderCollision.Get()};
	const FVector ExpectedFrameCenters[] =
		{FVector(0.0f, -8.0f, 200.0f), FVector(0.0f, 308.0f, 200.0f), FVector(0.0f, 150.0f, 408.0f)};
	const FVector ExpectedFrameExtents[] =
		{FVector(12.0f, 8.0f, 200.0f), FVector(12.0f, 8.0f, 200.0f), FVector(12.0f, 166.0f, 8.0f)};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(FrameBoxes); ++Index)
	{
		const UBoxComponent* FrameBox = FrameBoxes[Index];
		OutFailure = TEXT("Door leaf/frame collision must be query-enabled and block pawn and visibility.");
		if (!IsValid(FrameBox) || !FrameBox->IsQueryCollisionEnabled() ||
			FrameBox->GetAttachParent() != DoorRoot ||
			!FrameBox->GetRelativeLocation().Equals(ExpectedFrameCenters[Index], 1.0f) ||
			!FrameBox->GetRelativeRotation().IsNearlyZero(1.0f) ||
			!FrameBox->GetUnscaledBoxExtent().Equals(ExpectedFrameExtents[Index], 1.0f) ||
			FrameBox->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
			FrameBox->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
		{
			return false;
		}
	}

	OutFailure = TEXT("Door full-swing collision clearance is obstructed or cannot be verified.");
	if (CheckMotionClearanceOnServer(!bIsOpen) != EDoorClearance::Clear)
	{
		return false;
	}

	bool bHasDynamicRecastNavMesh = false;
	for (TActorIterator<ARecastNavMesh> It(GetWorld()); It; ++It)
	{
		if (It->GetRuntimeGenerationMode() == ERuntimeGenerationType::Dynamic)
		{
			bHasDynamicRecastNavMesh = true;
			break;
		}
	}
	if (!bHasDynamicRecastNavMesh)
	{
		const ARecastNavMesh* DefaultNavMesh = GetDefault<ARecastNavMesh>();
		if (DefaultNavMesh && DefaultNavMesh->GetRuntimeGenerationMode() == ERuntimeGenerationType::Dynamic &&
			GetWorld()->GetNavigationSystem() != nullptr)
		{
			bHasDynamicRecastNavMesh = true;
		}
	}
	if (!bHasDynamicRecastNavMesh)
	{
		OutFailure = TEXT("At least one Recast navmesh must use RuntimeGeneration=Dynamic for door state changes.");
		return false;
	}

	OutFailure.Reset();
	return true;
}

FText AProximaDoor::GetInteractionPrompt_Implementation() const
{
	if (bLocked)
	{
		return NSLOCTEXT("ProximaDoor", "LockedPrompt", "Locked");
	}
	return bIsOpen
		? NSLOCTEXT("ProximaDoor", "ClosePrompt", "Close")
		: NSLOCTEXT("ProximaDoor", "OpenPrompt", "Open");
}

bool AProximaDoor::CanInteract_Implementation(AActor* InteractingActor) const
{
	return HasAuthority() && !bLocked && IsValid(Cast<APawn>(InteractingActor));
}

bool AProximaDoor::Interact_Implementation(AActor* InteractingActor)
{
	APawn* InteractingPawn = Cast<APawn>(InteractingActor);
	return IsValid(InteractingPawn) && SetDoorOpenOnServer(InteractingPawn, !bIsOpen);
}

bool AProximaDoor::SetDoorOpenOnServer(APawn* InteractingPawn, const bool bOpen)
{
	if (!HasAuthority())
	{
		return false;
	}
	bLastInteractionObstructed = false;
	if (!CanInteract_Implementation(InteractingPawn) ||
		!FMath::IsFinite(OpenYawDegrees) || FMath::Abs(OpenYawDegrees) < 1.0f ||
		FMath::Abs(OpenYawDegrees) > 180.0f)
	{
		return false;
	}
	if (bIsOpen == bOpen)
	{
		return true;
	}
	const EDoorClearance Clearance = CheckMotionClearanceOnServer(bOpen);
	if (Clearance != EDoorClearance::Clear)
	{
		bLastInteractionObstructed = Clearance == EDoorClearance::Obstructed;
		return false;
	}

	bIsOpen = bOpen;
	ApplyDoorState();
	ForceNetUpdate();
	MulticastDoorAudio(bOpen);
	return true;
}

void AProximaDoor::MulticastDoorAudio_Implementation(bool bOpened)
{
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	UGameInstance* Instance = GetGameInstance();
	UProximaAudioSubsystem* Audio = Instance ? Instance->GetSubsystem<UProximaAudioSubsystem>() : nullptr;
	if (Audio)
	{
		Audio->PostWorld(bOpened ? EProximaAudioEvent::DoorOpened : EProximaAudioEvent::DoorClosed,
			FGuid::NewGuid().ToString(EGuidFormats::Digits), GetActorLocation());
	}
}

void AProximaDoor::ResetInteractionAttemptOnServer()
{
	if (HasAuthority())
	{
		bLastInteractionObstructed = false;
	}
}

bool AProximaDoor::WasLastInteractionObstructedOnServer() const
{
	return HasAuthority() && bLastInteractionObstructed;
}

AProximaDoor::EDoorClearance AProximaDoor::CheckMotionClearanceOnServer(const bool bOpen) const
{
	const UWorld* World = GetWorld();
	if (!HasAuthority() || !IsValid(World) || !World->GetPhysicsScene() || !IsValid(DoorRoot) || !IsValid(Hinge) ||
		!IsValid(LeafCollision) || !LeafCollision->IsRegistered() || !LeafCollision->IsQueryCollisionEnabled() ||
		ClosedRelativeRotation.ContainsNaN() || !FMath::IsFinite(OpenYawDegrees) ||
		!FMath::IsFinite(MaxClearanceStepDegrees) || MaxClearanceStepDegrees < 0.25f || MaxClearanceStepDegrees > 2.0f ||
		MaxClearanceInspectionCount < 1 || MaxClearanceInspectionCount > 1000000)
	{
		UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at guard1 (Auth=%d Reg=%d Query=%d Step=%.2f MaxInspect=%d)"),
			*GetName(), HasAuthority(), IsValid(LeafCollision) ? LeafCollision->IsRegistered() : 0,
			IsValid(LeafCollision) ? LeafCollision->IsQueryCollisionEnabled() : 0,
			MaxClearanceStepDegrees, MaxClearanceInspectionCount);
		return EDoorClearance::Invalid;
	}

	const auto IsPositiveUniformScale = [](const FVector& Scale)
	{
		return FMath::IsFinite(Scale.X) && FMath::IsFinite(Scale.Y) && FMath::IsFinite(Scale.Z) &&
			Scale.X > 0.0 && FMath::IsNearlyEqual(Scale.X, Scale.Y) && FMath::IsNearlyEqual(Scale.X, Scale.Z);
	};
	const FTransform RootTransform = DoorRoot->GetComponentTransform();
	const FTransform LeafTransform = LeafCollision->GetRelativeTransform();
	const FVector HingeScale = Hinge->GetRelativeScale3D();
	if (!IsPositiveUniformScale(RootTransform.GetScale3D()) || !IsPositiveUniformScale(HingeScale) ||
		!IsPositiveUniformScale(LeafTransform.GetScale3D()) || RootTransform.ContainsNaN() ||
		LeafTransform.ContainsNaN() || Hinge->GetRelativeLocation().ContainsNaN())
	{
		UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at guard2 (scale/transform)"), *GetName());
		return EDoorClearance::Invalid;
	}

	const FVector HalfExtent = LeafCollision->GetUnscaledBoxExtent();
	double Radius = 0.0;
	const FQuat ClosedRotation = ClosedRelativeRotation.Quaternion();
	for (int32 X = -1; X <= 1; X += 2)
	{
		for (int32 Y = -1; Y <= 1; Y += 2)
		{
			for (int32 Z = -1; Z <= 1; Z += 2)
			{
				const FVector Corner = ClosedRotation.RotateVector(LeafTransform.TransformPosition(
					FVector(X * HalfExtent.X, Y * HalfExtent.Y, Z * HalfExtent.Z)));
				Radius = FMath::Max(Radius, FVector2D(Corner.X, Corner.Y).Size());
			}
		}
	}
	Radius *= HingeScale.X * RootTransform.GetScale3D().X;
	if (!FMath::IsFinite(Radius) || Radius <= 0.0 || Radius > 100000.0)
	{
		return EDoorClearance::Invalid;
	}

	// Each inflated midpoint box encloses the full angular interval, not just sampled poses.
	const int32 Steps = FMath::CeilToInt(FMath::Abs(OpenYawDegrees) / MaxClearanceStepDegrees);
	const float DeltaYaw = (bOpen ? OpenYawDegrees : -OpenYawDegrees) / Steps;
	const float StartYaw = bIsOpen ? OpenYawDegrees : 0.0f;
	const double Inflation = 2.0 * Radius * FMath::Sin(FMath::DegreesToRadians(FMath::Abs(DeltaYaw)) / 4.0);
	const FVector WorldHalfExtent = HalfExtent * LeafTransform.GetScale3D() * HingeScale * RootTransform.GetScale3D();
	if (WorldHalfExtent.ContainsNaN() || WorldHalfExtent.GetMin() <= 0.0 || !FMath::IsFinite(Inflation))
	{
		return EDoorClearance::Invalid;
	}
	const auto BlocksLeaf = [this](const UPrimitiveComponent* Other)
	{
		return IsValid(Other) && Other->GetOwner() != this &&
			LeafCollision->GetCollisionResponseToChannel(Other->GetCollisionObjectType()) == ECR_Block &&
			Other->GetCollisionResponseToChannel(LeafCollision->GetCollisionObjectType()) == ECR_Block;
	};

	// Physics-only bodies are absent from scene queries; retain their physical bounds for each swing slice.
	int32 Inspected = 0;
	const double BroadRadius = (LeafTransform.GetLocation().Size() +
		(HalfExtent * LeafTransform.GetScale3D()).Size()) * HingeScale.X * RootTransform.GetScale3D().X;
	if (!FMath::IsFinite(BroadRadius) || BroadRadius <= 0.0 || BroadRadius > 100000.0)
	{
		return EDoorClearance::Invalid;
	}
	const FVector HingePosition = RootTransform.TransformPosition(Hinge->GetRelativeLocation());
	const FBox SwingBounds = FBox::BuildAABB(HingePosition, FVector(BroadRadius + Inflation));
	TArray<FBox> PhysicsOnlyBounds;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (++Inspected > MaxClearanceInspectionCount)
		{
			return EDoorClearance::Invalid;
		}
		const AActor* Actor = *It;
		if (!IsValid(Actor) || Actor == this)
		{
			continue;
		}
		TInlineComponentArray<UPrimitiveComponent*> Components;
		Actor->GetComponents(Components);
		for (const UPrimitiveComponent* Component : Components)
		{
			if (++Inspected > MaxClearanceInspectionCount)
			{
				return EDoorClearance::Invalid;
			}
			if (!IsValid(Component) || !Component->IsRegistered())
			{
				continue;
			}
			const FBox CompBounds = Component->Bounds.GetBox();
			if (CompBounds.IsValid && !CompBounds.Min.ContainsNaN() && !CompBounds.Max.ContainsNaN() &&
				!CompBounds.Intersect(SwingBounds))
			{
				continue;
			}
			const auto InspectBody = [this, &Inspected, &SwingBounds, &PhysicsOnlyBounds](const FBodyInstance* Body)
			{
				if (++Inspected > MaxClearanceInspectionCount)
				{
					return false;
				}
				if (!Body || !Body->IsValidBodyInstance() || Body->GetCollisionEnabled() != ECollisionEnabled::PhysicsOnly ||
					LeafCollision->GetCollisionResponseToChannel(Body->GetObjectType()) != ECR_Block ||
					Body->GetResponseToChannel(LeafCollision->GetCollisionObjectType()) != ECR_Block)
				{
					return true;
				}
				const FBox BodyBounds = Body->GetBodyBounds();
				if (!BodyBounds.IsValid || BodyBounds.Min.ContainsNaN() || BodyBounds.Max.ContainsNaN() ||
					BodyBounds.GetExtent().GetMax() <= UE_SMALL_NUMBER)
				{
					return false;
				}
				if (BodyBounds.Intersect(SwingBounds))
				{
					PhysicsOnlyBounds.Add(BodyBounds);
				}
				return true;
			};
			if (const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Component))
			{
				for (const FBodyInstance* Body : Skeletal->Bodies)
				{
					if (!InspectBody(Body))
					{
						UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at Skeletal %s.%s"),
							*GetName(), *Actor->GetName(), *Component->GetName());
						return EDoorClearance::Invalid;
					}
				}
			}
			else if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Component))
			{
				// Query-enabled HISM instances are tested by the exact swept-box overlap pass below.
				if (Instances->GetCollisionEnabled() != ECollisionEnabled::PhysicsOnly || !BlocksLeaf(Instances))
				{
					continue;
				}
				for (const FBodyInstance* Body : Instances->GetInstanceBodies())
				{
					if (!Body || !Body->IsValidBodyInstance() || Body->GetCollisionEnabled() != ECollisionEnabled::PhysicsOnly ||
						LeafCollision->GetCollisionResponseToChannel(Body->GetObjectType()) != ECR_Block ||
						Body->GetResponseToChannel(LeafCollision->GetCollisionObjectType()) != ECR_Block)
					{
						continue;
					}
					const FBox BodyBounds = Body->GetBodyBounds();
					if (!BodyBounds.IsValid || BodyBounds.Min.ContainsNaN() || BodyBounds.Max.ContainsNaN() ||
						BodyBounds.GetExtent().GetMax() <= UE_SMALL_NUMBER)
					{
						UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at HISM body %s.%s"),
							*GetName(), *Actor->GetName(), *Component->GetName());
						return EDoorClearance::Invalid;
					}
					if (!BodyBounds.Intersect(SwingBounds))
					{
						continue;
					}
					if (++Inspected > MaxClearanceInspectionCount)
					{
						UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at HISM inspect cap"), *GetName());
						return EDoorClearance::Invalid;
					}
					PhysicsOnlyBounds.Add(BodyBounds);
				}
			}
			else if (!InspectBody(Component->GetBodyInstance()))
			{
				UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at InspectBody %s.%s"),
					*GetName(), *Actor->GetName(), *Component->GetName());
				return EDoorClearance::Invalid;
			}
			else if (!Component->IsA<UShapeComponent>() && !Component->IsA<UStaticMeshComponent>() &&
				!Component->IsA<UBrushComponent>() &&
				Component->GetCollisionEnabled() == ECollisionEnabled::PhysicsOnly && BlocksLeaf(Component))
			{
				// Unknown multi-body primitives must provide conservative component bounds.
				const FBox Bounds = Component->Bounds.GetBox();
				if (!Bounds.IsValid || Bounds.Min.ContainsNaN() || Bounds.Max.ContainsNaN())
				{
					UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at UnknownPrim %s.%s"),
						*GetName(), *Actor->GetName(), *Component->GetName());
					return EDoorClearance::Invalid;
				}
				if (Bounds.Intersect(SwingBounds))
				{
					PhysicsOnlyBounds.Add(Bounds);
				}
			}
		}
	}
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaDoorMotion), true, this);
	QueryParams.AddIgnoredComponent(LeafCollision.Get());
	QueryParams.AddIgnoredComponent(FrameLeftCollision.Get());
	QueryParams.AddIgnoredComponent(FrameRightCollision.Get());
	QueryParams.AddIgnoredComponent(FrameHeaderCollision.Get());
	const FCollisionObjectQueryParams ObjectTypes(FCollisionObjectQueryParams::AllObjects);
	const FVector SwingAxis = RootTransform.GetRotation().GetUpVector();
	// Trim vertical, latch, and hinge-jamb margins so coplanar deck tops and thick doorway jambs do not trigger false obstructions.
	constexpr double VerticalClearanceMarginCm = 4.0;
	constexpr double LatchClearanceMarginCm = 6.0;
	constexpr double HingeClearanceMarginCm = 32.0;
	const bool bHasHingeOffsetY = FMath::Abs(LeafTransform.GetLocation().Y) > UE_SMALL_NUMBER;
	const double LeafOffsetSignY = LeafTransform.GetLocation().Y < 0.0 ? -1.0 : 1.0;
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const float MidYaw = StartYaw + (Index + 0.5f) * DeltaYaw;
		const FQuat HingeRotation = (ClosedRelativeRotation + FRotator(0.0f, MidYaw, 0.0f)).Quaternion();
		const FTransform HingeWorld = FTransform(HingeRotation, Hinge->GetRelativeLocation(), HingeScale) * RootTransform;
		const FTransform BoxWorld = LeafTransform * HingeWorld;
		const FQuat BoxRotation = BoxWorld.GetRotation();
		const auto AxisInflation = [Inflation, &SwingAxis](const FVector& BoxAxis)
		{
			const double Parallel = FVector::DotProduct(BoxAxis, SwingAxis);
			return Inflation * FMath::Sqrt(FMath::Max(0.0, 1.0 - Parallel * Parallel));
		};
		const FVector Padding(AxisInflation(BoxRotation.GetAxisX()), AxisInflation(BoxRotation.GetAxisY()),
			AxisInflation(BoxRotation.GetAxisZ()));
		const double HingeInset = bHasHingeOffsetY
			? FMath::Min(HingeClearanceMarginCm + Padding.Y, WorldHalfExtent.Y * 0.5)
			: FMath::Min(LatchClearanceMarginCm + Padding.Y, WorldHalfExtent.Y * 0.25);
		const double LatchInset = FMath::Min(LatchClearanceMarginCm + Padding.Y, WorldHalfExtent.Y * 0.25);
		const double VerticalInset = FMath::Min(VerticalClearanceMarginCm + Padding.Z, WorldHalfExtent.Z * 0.25);
		const FVector SliceExtent(
			FMath::Max(0.5, WorldHalfExtent.X + Padding.X),
			FMath::Max(0.5, WorldHalfExtent.Y + Padding.Y - 0.5 * (HingeInset + LatchInset)),
			FMath::Max(0.5, WorldHalfExtent.Z + Padding.Z - VerticalInset));
		const double CenterShiftY = LeafOffsetSignY * 0.5 * (HingeInset - LatchInset);
		const FVector SliceCenter = BoxWorld.GetLocation() + BoxRotation.GetAxisY() * CenterShiftY;
		const FCollisionShape SweptSlice = FCollisionShape::MakeBox(SliceExtent);
		const FBox SliceBounds = FBox(-SliceExtent, SliceExtent)
			.TransformBy(FTransform(BoxRotation, SliceCenter));
		const FVector BoxAxes[] = { BoxRotation.GetAxisX(), BoxRotation.GetAxisY(), BoxRotation.GetAxisZ() };
		const FVector WorldAxes[] = { FVector::ForwardVector, FVector::RightVector, FVector::UpVector };
		const auto IntersectsSlice = [&SliceCenter, &BoxAxes, &WorldAxes, &SliceExtent](const FBox& Bounds)
		{
			const FVector Delta = Bounds.GetCenter() - SliceCenter;
			const FVector Extent = Bounds.GetExtent();
			const auto Separates = [&Delta, &Extent, &BoxAxes, &SliceExtent](const FVector& Axis)
			{
				if (Axis.SizeSquared() < UE_SMALL_NUMBER)
				{
					return false;
				}
				const double Distance = FMath::Abs(FVector::DotProduct(Delta, Axis));
				const double WorldRadius = Extent.X * FMath::Abs(Axis.X) + Extent.Y * FMath::Abs(Axis.Y) +
					Extent.Z * FMath::Abs(Axis.Z);
				const double SliceRadius = SliceExtent.X * FMath::Abs(FVector::DotProduct(BoxAxes[0], Axis)) +
					SliceExtent.Y * FMath::Abs(FVector::DotProduct(BoxAxes[1], Axis)) +
					SliceExtent.Z * FMath::Abs(FVector::DotProduct(BoxAxes[2], Axis));
				return Distance > WorldRadius + SliceRadius + 1.e-6;
			};
			for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
			{
				if (Separates(WorldAxes[AxisIndex]) || Separates(BoxAxes[AxisIndex]))
				{
					return false;
				}
				for (int32 OtherIndex = 0; OtherIndex < 3; ++OtherIndex)
				{
					if (Separates(FVector::CrossProduct(WorldAxes[AxisIndex], BoxAxes[OtherIndex])))
					{
						return false;
					}
				}
			}
			return true;
		};
		for (const FBox& BodyBounds : PhysicsOnlyBounds)
		{
			if (++Inspected > MaxClearanceInspectionCount)
			{
				UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance INVALID at PhysicsOnlyBounds cap"), *GetName());
				return EDoorClearance::Invalid;
			}
			if (BodyBounds.Intersect(SliceBounds) && IntersectsSlice(BodyBounds))
			{
				UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' clearance OBSTRUCTED by PhysicsOnlyBounds at step %d"), *GetName(), Index);
				return EDoorClearance::Obstructed;
			}
		}
		TArray<FOverlapResult> Overlaps;
		World->OverlapMultiByObjectType(Overlaps, SliceCenter, BoxRotation, ObjectTypes, SweptSlice, QueryParams);
		for (const FOverlapResult& Overlap : Overlaps)
		{
			const UPrimitiveComponent* Other = Overlap.GetComponent();
			if (IsValid(Other) && Other->IsQueryCollisionEnabled() && BlocksLeaf(Other))
			{
				UE_LOG(LogTemp, Warning, TEXT("ProximaDoor '%s' swing step %d (yaw=%.1f) blocked by %s.%s"),
					*GetName(), Index, MidYaw,
					Other->GetOwner() ? *Other->GetOwner()->GetName() : TEXT("None"),
					*Other->GetName());
				return EDoorClearance::Obstructed;
			}
		}
	}
	return EDoorClearance::Clear;
}

bool AProximaDoor::SetDoorLockedOnServer(const bool bInLocked)
{
	if (!HasAuthority())
	{
		return false;
	}
	bLocked = bInLocked;
	ForceNetUpdate();
	return true;
}

void AProximaDoor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProximaDoor, bLocked);
	DOREPLIFETIME(AProximaDoor, bIsOpen);
}

void AProximaDoor::OnRep_DoorState()
{
	ApplyDoorState();
}

void AProximaDoor::ApplyDoorState()
{
	if (IsValid(Hinge))
	{
		const float YawOffset = bIsOpen ? OpenYawDegrees : 0.0f;
		Hinge->SetRelativeRotation(ClosedRelativeRotation + FRotator(0.0f, YawOffset, 0.0f));
	}
	if (IsValid(NavigationModifier))
	{
		NavigationModifier->SetAreaClass(bIsOpen ? UNavArea_Default::StaticClass() : UNavArea_Null::StaticClass());
	}
	if (UWorld* World = GetWorld())
	{
		if (FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
		{
			if (IsValid(LeafCollision) && LeafCollision->IsRegistered())
			{
				UNavigationSystemV1::UpdateComponentInNavOctree(*LeafCollision);
			}
			if (IsValid(NavigationModifier) && NavigationModifier->IsRegistered())
			{
				UNavigationSystemV1::UpdateComponentInNavOctree(*NavigationModifier);
			}
			UNavigationSystemV1::UpdateActorInNavOctree(*this);
		}
	}
}
