#include "Player/ProximaCharacter.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "AI/ProximaCivilianActor.h"
#include "AI/ProximaGuardActor.h"
#include "Animation/AnimInstance.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Components/InputComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputCoreTypes.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Engine/World.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Net/UnrealNetwork.h"
#include "Player/ProximaInputConfig.h"
#include "Player/ProximaCharacterMovement.h"
#include "Player/ProximaPlayerSettingsSubsystem.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Weapons/ProximaWeaponComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogProximaPlayer, Log, All);

namespace
{
	const FVector FirstPersonWeaponBaseLocation(42.0f, 16.0f, -15.0f);
	const TCHAR* FallbackWeaponPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C");
	const TCHAR* FallbackWeaponAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C");
	const TCHAR* LegacyWeaponPackagePath = TEXT("/Game/ShipArt/Weapons/SM_PressureRivetCarbine");
	const TCHAR* LegacyWeaponAssetPath = TEXT("/Game/ShipArt/Weapons/SM_PressureRivetCarbine.SM_PressureRivetCarbine");
	const TCHAR* PlayerMannequinMeshPackagePath = TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple");
	const TCHAR* PlayerMannequinMeshAssetPath = TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple");
	const TCHAR* PlayerAnimClassPackagePath = TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed");
	const TCHAR* PlayerAnimClassAssetPath = TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C");
	const TCHAR* PlayerCrewMaterialPackagePath = TEXT("/Game/Characters/ShipCrew/MI_Crew_Player");
	const TCHAR* PlayerCrewMaterialAssetPath = TEXT("/Game/Characters/ShipCrew/MI_Crew_Player.MI_Crew_Player");
	const FName MedicalSealPatchDefinitionId(TEXT("shipboard.medical.seal_patch"));
	constexpr float MedicalSealPatchHealAmount = 35.0f;

	void ResolveWeaponMeshPaths(const FName WeaponDefinitionId, const TCHAR*& OutPackagePath, const TCHAR*& OutAssetPath)
	{
		if (WeaponDefinitionId == FName(TEXT("helios.weapon.ar7c")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_AR7C.SM_Weapon_AR7C");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.br47")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_BR47");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_BR47.SM_Weapon_BR47");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.kx9")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_KX9");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_KX9.SM_Weapon_KX9");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.mcs12")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_MCS12");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_MCS12.SM_Weapon_MCS12");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.dm1_762")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_DM1_762");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_DM1_762.SM_Weapon_DM1_762");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.lr9s")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_LR9S");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_LR9S.SM_Weapon_LR9S");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.hmg556")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_HMG556");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_HMG556.SM_Weapon_HMG556");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.cp9")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP9");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP9.SM_Weapon_CP9");
		}
		else if (WeaponDefinitionId == FName(TEXT("helios.weapon.cp45")))
		{
			OutPackagePath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP45");
			OutAssetPath = TEXT("/Game/ShipArt/Weapons/SM_Weapon_CP45.SM_Weapon_CP45");
		}
		else
		{
			OutPackagePath = FallbackWeaponPackagePath;
			OutAssetPath = FallbackWeaponAssetPath;
		}
	}
}

AProximaCharacter::AProximaCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UProximaCharacterMovement>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = true;
	bUseControllerRotationRoll = false;

	FirstPersonCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCamera->SetupAttachment(GetCapsuleComponent());
	FirstPersonCamera->SetRelativeLocation(FVector::ZeroVector);
	FirstPersonCamera->bUsePawnControlRotation = true;

	FirstPersonWeaponMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FirstPersonWeaponMesh"));
	FirstPersonWeaponMesh->SetupAttachment(FirstPersonCamera);
	FirstPersonWeaponMesh->SetRelativeLocation(FirstPersonWeaponBaseLocation);
	FirstPersonWeaponMesh->SetOnlyOwnerSee(true);
	FirstPersonWeaponMesh->SetCastShadow(false);
	FirstPersonWeaponMesh->bCastDynamicShadow = false;
	FirstPersonWeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FirstPersonWeaponMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	FirstPersonWeaponMesh->SetCanEverAffectNavigation(false);
	FirstPersonWeaponMesh->SetVisibility(false, true);

	MuzzleFlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MuzzleFlashLight"));
	MuzzleFlashLight->SetupAttachment(FirstPersonWeaponMesh);
	MuzzleFlashLight->SetRelativeLocation(FVector(35.0f, 0.0f, 5.0f));
	MuzzleFlashLight->SetIntensity(4500.0f);
	MuzzleFlashLight->SetAttenuationRadius(350.0f);
	MuzzleFlashLight->SetLightColor(FLinearColor(1.0f, 0.72f, 0.35f));
	MuzzleFlashLight->SetCastShadows(false);
	MuzzleFlashLight->SetVisibility(false);

	HandlampLight = CreateDefaultSubobject<USpotLightComponent>(TEXT("HandlampLight"));
	HandlampLight->SetupAttachment(FirstPersonCamera);
	HandlampLight->SetRelativeLocation(FVector(105.0f, 14.0f, -12.0f));
	HandlampLight->SetIntensityUnits(ELightUnits::Lumens);
	HandlampLight->SetIntensity(6500.0f);
	HandlampLight->SetAttenuationRadius(2800.0f);
	HandlampLight->SetInnerConeAngle(14.0f);
	HandlampLight->SetOuterConeAngle(30.0f);
	HandlampLight->SetLightColor(FLinearColor(1.0f, 0.94f, 0.84f));
	HandlampLight->SetVolumetricScatteringIntensity(0.8f);
	HandlampLight->SetCastShadows(true);
	HandlampLight->SetVisibility(false);

	StandingCapsuleRadius = GetCapsuleComponent()->GetUnscaledCapsuleRadius();
	StandingCapsuleHalfHeight = GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
	StandingMeshRelativeLocation = GetMesh()->GetRelativeLocation();

	InteractionComponent = CreateDefaultSubobject<UProximaInteractionComponent>(TEXT("InteractionComponent"));
	HealthComponent = CreateDefaultSubobject<UProximaHealthComponent>(TEXT("HealthComponent"));
	InventoryComponent = CreateDefaultSubobject<UProximaInventoryComponent>(TEXT("InventoryComponent"));
	RaidInventoryDestination = CreateDefaultSubobject<UProximaInventoryContainerComponent>(TEXT("RaidInventoryDestination"));
	WeaponComponent = CreateDefaultSubobject<UProximaWeaponComponent>(TEXT("WeaponComponent"));
	ThreatWarningComponent = CreateDefaultSubobject<UProximaThreatWarningComponent>(TEXT("ThreatWarningComponent"));
	ExtractionComponent = CreateDefaultSubobject<UProximaExtractionComponent>(TEXT("ExtractionComponent"));

	GetCharacterMovement()->bOrientRotationToMovement = false;
	GetCharacterMovement()->MaxWalkSpeed = WalkSpeed;
}

void AProximaCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AProximaCharacter, MovementStance, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(AProximaCharacter, MovementGait, COND_SkipOwner);
}

void AProximaCharacter::PossessedBy(AController* NewController)
{
	if (HasAuthority() && ThreatWarningComponent)
	{
		ThreatWarningComponent->ResetThreatSources();
	}
	Super::PossessedBy(NewController);
	if (HealthComponent && HealthComponent->IsEliminated())
	{
		ApplyEliminationRestrictions();
	}
}

void AProximaCharacter::Restart()
{
	Super::Restart();
	if (bBoundNativeInput && BoundPlayerInputComponent.IsValid() && BoundPlayerInputComponent.Get() == InputComponent && IsLocallyControlled() &&
		!InputConfig && !InstallNativeInputMappings())
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s could not restore its native input mappings on restart."), *GetName());
	}
	if (HealthComponent && HealthComponent->IsEliminated())
	{
		ApplyEliminationRestrictions();
	}
}

bool AProximaCharacter::ResolveTrustedViewOrigin(FVector& OutOrigin) const
{
	OutOrigin = FVector::ZeroVector;
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	return IsValid(Capsule) && ResolveViewOriginAt(Capsule->GetComponentLocation(), OutOrigin);
}

bool AProximaCharacter::ResolveViewOriginAt(const FVector& Center, FVector& OutOrigin) const
{
	OutOrigin = FVector::ZeroVector;
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const UWorld* World = GetWorld();
	if (!IsValid(Capsule) || !Capsule->IsRegistered() || !World || !World->GetPhysicsScene() ||
		static_cast<uint8>(MovementStance) > static_cast<uint8>(EProximaPlayerStance::Prone))
	{
		return false;
	}
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float Radius = Capsule->GetScaledCapsuleRadius();
	const float Scale = Capsule->GetShapeScale();
	constexpr float Clearance = 5.0f;
	if (Center.ContainsNaN() || !FMath::IsFinite(HalfHeight) || !FMath::IsFinite(Radius) ||
		!FMath::IsFinite(Scale) || Scale <= 0.0f || Radius < Clearance || HalfHeight < Clearance)
	{
		return false;
	}
	const float HeightAboveFeet = MovementStance == EProximaPlayerStance::Standing ? 160.0f :
		MovementStance == EProximaPlayerStance::Crouched ? 105.0f : 50.0f;
	const float Offset = FMath::Clamp(HeightAboveFeet * Scale - HalfHeight, -HalfHeight + Clearance, HalfHeight - Clearance);
	const FVector Desired = Center + FVector(0.0f, 0.0f, Offset);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaTrustedViewClearance), false, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Clearance);
	FHitResult Hit;
	FVector Candidate = Desired;
	if (World->SweepSingleByChannel(Hit, Center, Desired, FQuat::Identity, ECC_Camera, Shape, Params))
	{
		if (Hit.bStartPenetrating || Hit.Location.ContainsNaN())
		{
			return false;
		}
		Candidate = Hit.Location;
	}

	int32 IgnoredLootSpheres = 0;
	for (;;)
	{
		Hit = FHitResult();
		if (!World->SweepSingleByChannel(Hit, Center, Candidate, FQuat::Identity, ECC_Visibility, Shape, Params))
		{
			OutOrigin = Candidate;
			return !OutOrigin.ContainsNaN();
		}
		const AProximaLootSource* Loot = Cast<AProximaLootSource>(Hit.GetActor());
		if (IsValid(Loot) && Hit.GetComponent() == Loot->GetLootInteractionCollision())
		{
			if (IgnoredLootSpheres++ >= 32)
			{
				return false;
			}
			Params.AddIgnoredComponent(Hit.GetComponent());
			continue;
		}
		if (Hit.bStartPenetrating || Hit.Location.ContainsNaN())
		{
			return false;
		}
		OutOrigin = Hit.Location;
		return true;
	}
}

bool AProximaCharacter::HasSafeAuthoritativePlacement() const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	return IsValid(Capsule) && HasSafeAuthoritativePlacementAt(Capsule->GetComponentLocation(), Capsule->GetComponentQuat());
}

bool AProximaCharacter::HasSafeAuthoritativePlacementAt(const FVector& Position, const FQuat& Rotation) const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const UWorld* World = GetWorld();
	if (!HasAuthority() || !World || World->GetNetMode() == NM_Client || !World->GetPhysicsScene() ||
		!IsValid(Capsule) || !Capsule->IsRegistered() || !GetActorEnableCollision() ||
		!Capsule->IsQueryCollisionEnabled() || Capsule->GetCollisionObjectType() != ECC_Pawn ||
		Capsule->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block ||
		Capsule->GetCollisionResponseToChannel(ECC_WorldDynamic) != ECR_Block)
	{
		return false;
	}
	const float Radius = Capsule->GetScaledCapsuleRadius();
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	if (Position.ContainsNaN() || Rotation.ContainsNaN() || !Rotation.IsNormalized() ||
		!Rotation.GetUpVector().Equals(FVector::UpVector, KINDA_SMALL_NUMBER) || !FMath::IsFinite(Radius) ||
		!FMath::IsFinite(HalfHeight) || Radius <= 0.0f || HalfHeight < Radius)
	{
		return false;
	}
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaPlayerPlacement), false, this);
	const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
	if (World->OverlapBlockingTestByChannel(Position, Rotation, Capsule->GetCollisionObjectType(),
		FCollisionShape::MakeCapsule(Radius, HalfHeight), Params, Responses))
	{
		return false;
	}
	FVector ViewOrigin;
	return ResolveViewOriginAt(Position, ViewOrigin);
}

void AProximaCharacter::BeginPlay()
{
	Super::BeginPlay();

	if (!IsRunningDedicatedServer())
	{
		if (USkeletalMeshComponent* CharacterMesh = GetMesh();
			IsValid(CharacterMesh) && CharacterMesh->GetSkeletalMeshAsset() == nullptr)
		{
			if (FPackageName::DoesPackageExist(PlayerMannequinMeshPackagePath))
			{
				if (USkeletalMesh* MannyMesh = LoadObject<USkeletalMesh>(nullptr, PlayerMannequinMeshAssetPath))
				{
					CharacterMesh->SetSkeletalMesh(MannyMesh);
					if (FPackageName::DoesPackageExist(PlayerAnimClassPackagePath))
					{
						if (UClass* AnimClass = LoadClass<UAnimInstance>(nullptr, PlayerAnimClassAssetPath))
						{
							CharacterMesh->SetAnimInstanceClass(AnimClass);
						}
					}
					if (FPackageName::DoesPackageExist(PlayerCrewMaterialPackagePath))
					{
						if (UMaterialInterface* CrewMaterial = LoadObject<UMaterialInterface>(nullptr, PlayerCrewMaterialAssetPath))
						{
							const int32 NumMaterials = CharacterMesh->GetNumMaterials();
							for (int32 SlotIndex = 0; SlotIndex < NumMaterials; ++SlotIndex)
							{
								CharacterMesh->SetMaterial(SlotIndex, CrewMaterial);
							}
						}
					}
					CharacterMesh->SetOwnerNoSee(true);
					StandingMeshRelativeLocation = FVector(0.0f, 0.0f, -StandingCapsuleHalfHeight);
					CharacterMesh->SetRelativeLocationAndRotation(
						StandingMeshRelativeLocation, FRotator(0.0f, -90.0f, 0.0f));
					ApplyMovementStance(MovementStance, false);
				}
			}
		}
	}
}

void AProximaCharacter::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);
	UpdateFirstPersonWeaponPresentation(DeltaTime);
}

void AProximaCharacter::EnsureFirstPersonWeaponMeshLoaded()
{
	if (IsRunningDedicatedServer() || !IsValid(FirstPersonWeaponMesh))
	{
		return;
	}
	const FName CurrentDefinitionId = WeaponComponent ? WeaponComponent->GetWeaponDefinitionId() : NAME_None;
	if (bAttemptedWeaponMeshLoad && CurrentDefinitionId == LoadedWeaponMeshDefinitionId &&
		FirstPersonWeaponMesh->GetStaticMesh() != nullptr)
	{
		return;
	}
	if (CurrentDefinitionId != LoadedWeaponMeshDefinitionId)
	{
		bAttemptedWeaponMeshLoad = false;
		LoadedWeaponMeshDefinitionId = CurrentDefinitionId;
	}
	if (bAttemptedWeaponMeshLoad)
	{
		return;
	}
	bAttemptedWeaponMeshLoad = true;

	const TCHAR* PackagePath = nullptr;
	const TCHAR* AssetPath = nullptr;
	ResolveWeaponMeshPaths(CurrentDefinitionId, PackagePath, AssetPath);
	UStaticMesh* MeshAsset = nullptr;
	if (PackagePath && FPackageName::DoesPackageExist(PackagePath))
	{
		MeshAsset = LoadObject<UStaticMesh>(nullptr, AssetPath);
	}
	if (!MeshAsset && FPackageName::DoesPackageExist(FallbackWeaponPackagePath))
	{
		MeshAsset = LoadObject<UStaticMesh>(nullptr, FallbackWeaponAssetPath);
	}
	if (!MeshAsset && FPackageName::DoesPackageExist(LegacyWeaponPackagePath))
	{
		MeshAsset = LoadObject<UStaticMesh>(nullptr, LegacyWeaponAssetPath);
	}
	if (MeshAsset)
	{
		FirstPersonWeaponMesh->SetStaticMesh(MeshAsset);
	}
}

void AProximaCharacter::UpdateFirstPersonWeaponPresentation(const float DeltaTime)
{
	if (IsRunningDedicatedServer() || !IsValid(FirstPersonWeaponMesh))
	{
		return;
	}

	if (IsLocallyControlled() && IsValid(FirstPersonCamera))
	{
		FVector ViewOrigin;
		if (!ResolveTrustedViewOrigin(ViewOrigin))
		{
			ViewOrigin = GetActorLocation() + FVector(0.0f, 0.0f, BaseEyeHeight);
		}
		FirstPersonCamera->SetWorldLocation(ViewOrigin);
		if (IsValid(GetController()))
		{
			FirstPersonCamera->SetWorldRotation(GetControlRotation());
		}
	}

	const bool bLocalLiving = IsLocallyControlled() && (!HealthComponent || !HealthComponent->IsEliminated());
	const EProximaWeaponState WeaponState = WeaponComponent ? WeaponComponent->GetWeaponState() : EProximaWeaponState::Unconfigured;
	const bool bShouldShowWeapon = bLocalLiving &&
		(WeaponState == EProximaWeaponState::Ready || WeaponState == EProximaWeaponState::Reloading);

	if (bShouldShowWeapon)
	{
		EnsureFirstPersonWeaponMeshLoaded();
	}
	const bool bHasMesh = FirstPersonWeaponMesh->GetStaticMesh() != nullptr;
	if (FirstPersonWeaponMesh->IsVisible() != (bShouldShowWeapon && bHasMesh))
	{
		FirstPersonWeaponMesh->SetVisibility(bShouldShowWeapon && bHasMesh, false);
	}

	if (!bLocalLiving)
	{
		if (IsValid(MuzzleFlashLight) && MuzzleFlashLight->IsVisible())
		{
			MuzzleFlashLight->SetVisibility(false);
		}
		MuzzleFlashRemainingSeconds = 0.0f;
		return;
	}

	const float ClampedDelta = FMath::Clamp(DeltaTime, 0.0f, 0.1f);
	WeaponRecoilOffset = FMath::FInterpTo(WeaponRecoilOffset, 0.0f, ClampedDelta, 14.0f);
	WeaponRecoilPitch = FMath::FInterpTo(WeaponRecoilPitch, 0.0f, ClampedDelta, 14.0f);
	const float TargetReloadDip = WeaponState == EProximaWeaponState::Reloading ? 1.0f : 0.0f;
	WeaponReloadDipAlpha = FMath::FInterpTo(WeaponReloadDipAlpha, TargetReloadDip, ClampedDelta, 8.0f);

	const FVector AnimatedLocation = FirstPersonWeaponBaseLocation +
		FVector(-WeaponRecoilOffset, 0.0f, -8.0f * WeaponReloadDipAlpha);
	const FRotator AnimatedRotation(WeaponRecoilPitch - 24.0f * WeaponReloadDipAlpha, 0.0f, -10.0f * WeaponReloadDipAlpha);
	FirstPersonWeaponMesh->SetRelativeLocationAndRotation(AnimatedLocation, AnimatedRotation);

	if (MuzzleFlashRemainingSeconds > 0.0f)
	{
		MuzzleFlashRemainingSeconds -= ClampedDelta;
		if (MuzzleFlashRemainingSeconds <= 0.0f && IsValid(MuzzleFlashLight))
		{
			MuzzleFlashRemainingSeconds = 0.0f;
			MuzzleFlashLight->SetVisibility(false);
		}
	}
}

void AProximaCharacter::HandleWeaponActionResolved(const FGuid RequestId, const FName Result)
{
	if (IsRunningDedicatedServer() || !IsLocallyControlled())
	{
		return;
	}
	if (Result == FName(TEXT("Accepted")))
	{
		WeaponRecoilOffset = 8.0f;
		WeaponRecoilPitch = 4.0f;
		MuzzleFlashRemainingSeconds = 0.06f;
		if (IsValid(MuzzleFlashLight))
		{
			MuzzleFlashLight->SetVisibility(true);
		}
	}
}

int32 AProximaCharacter::GetReserveAmmoCount() const
{
	if (!IsValid(InventoryComponent) || !IsValid(WeaponComponent))
	{
		return 0;
	}
	return InventoryComponent->GetAccessibleItemQuantity(WeaponComponent->GetAmmoDefinitionId());
}

int32 AProximaCharacter::GetMedicalPatchCount() const
{
	if (!IsValid(InventoryComponent))
	{
		return 0;
	}
	return InventoryComponent->GetAccessibleItemQuantity(MedicalSealPatchDefinitionId);
}

void AProximaCharacter::ToggleHandlamp()
{
	if (HealthComponent && HealthComponent->IsEliminated())
	{
		bHandlampActive = false;
	}
	else
	{
		bHandlampActive = !bHandlampActive;
	}
	if (IsValid(HandlampLight))
	{
		HandlampLight->SetVisibility(bHandlampActive);
	}
}

float AProximaCharacter::ResolveMouseSensitivity() const
{
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UProximaPlayerSettingsSubsystem* Settings = GameInstance->GetSubsystem<UProximaPlayerSettingsSubsystem>())
		{
			return FMath::Clamp(Settings->GetMouseSensitivity(),
				ProximaPlayerSettings::MinMouseSensitivity, ProximaPlayerSettings::MaxMouseSensitivity);
		}
	}
	return ProximaPlayerSettings::DefaultMouseSensitivity;
}

bool AProximaCharacter::IsViewPenetratingSolidWorldGeometry() const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const UWorld* World = GetWorld();
	if (!IsValid(Capsule) || !Capsule->IsRegistered() || !World || !World->GetPhysicsScene())
	{
		return false;
	}
	const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
	const float Scale = Capsule->GetShapeScale();
	constexpr float Clearance = 5.0f;
	const FVector Center = Capsule->GetComponentLocation();
	if (Center.ContainsNaN() || !FMath::IsFinite(HalfHeight) || !FMath::IsFinite(Scale) ||
		Scale <= 0.0f || HalfHeight < Clearance)
	{
		return false;
	}
	const float HeightAboveFeet = MovementStance == EProximaPlayerStance::Standing ? 160.0f :
		MovementStance == EProximaPlayerStance::Crouched ? 105.0f : 50.0f;
	const float Offset = FMath::Clamp(HeightAboveFeet * Scale - HalfHeight, -HalfHeight + Clearance, HalfHeight - Clearance);
	const FVector Desired = Center + FVector(0.0f, 0.0f, Offset);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(ProximaSolidWorldClearance), false, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(Clearance);

	auto CheckChannel = [&](const ECollisionChannel Channel) -> bool
	{
		FCollisionQueryParams ChannelParams = Params;
		for (int32 Ignored = 0; Ignored < 32; ++Ignored)
		{
			FHitResult Hit;
			if (!World->SweepSingleByChannel(Hit, Center, Desired, FQuat::Identity, Channel, Shape, ChannelParams))
			{
				return false;
			}
			const AActor* HitActor = Hit.GetActor();
			if (const AProximaLootSource* Loot = Cast<AProximaLootSource>(HitActor);
				IsValid(Loot) && Hit.GetComponent() == Loot->GetLootInteractionCollision())
			{
				ChannelParams.AddIgnoredComponent(Hit.GetComponent());
				continue;
			}
			if (IsValid(HitActor) && (HitActor->IsA<AProximaCivilianActor>() || HitActor->IsA<AProximaGuardActor>()))
			{
				ChannelParams.AddIgnoredActor(HitActor);
				continue;
			}
			return Hit.bStartPenetrating;
		}
		return false;
	};

	return CheckChannel(ECC_Camera) || CheckChannel(ECC_Visibility);
}

void AProximaCharacter::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
	Super::CalcCamera(DeltaTime, OutResult);
	FVector Origin;
	const bool bResolved = ResolveTrustedViewOrigin(Origin);
	if (bResolved)
	{
		OutResult.Location = Origin;
	}
	else if (const UCapsuleComponent* Capsule = GetCapsuleComponent(); IsValid(Capsule))
	{
		const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
		const float Scale = FMath::Max(0.01f, Capsule->GetShapeScale());
		const float HeightAboveFeet = MovementStance == EProximaPlayerStance::Standing ? 160.0f :
			MovementStance == EProximaPlayerStance::Crouched ? 105.0f : 50.0f;
		const float Offset = FMath::Clamp(HeightAboveFeet * Scale - HalfHeight, -HalfHeight + 5.0f, HalfHeight - 5.0f);
		OutResult.Location = Capsule->GetComponentLocation() + FVector(0.0f, 0.0f, Offset);
	}
	else
	{
		OutResult.Location = GetActorLocation();
	}
	if (IsLocallyControlled() && IsValid(FirstPersonCamera))
	{
		const FVector ViewOrigin = bResolved ? Origin : (GetActorLocation() + FVector(0.0f, 0.0f, BaseEyeHeight));
		FirstPersonCamera->SetWorldLocation(ViewOrigin);
		if (IsValid(GetController()))
		{
			FirstPersonCamera->SetWorldRotation(GetControlRotation());
		}
	}
	APlayerController* PlayerController = Cast<APlayerController>(GetController());
	if (IsValid(PlayerController) && PlayerController->IsLocalController())
	{
		OutResult.FOV = ProximaAccessibility::ResolveFieldOfView(OutResult.FOV, true, ProximaAccessibility::ReadFieldOfView());
	}
	APlayerCameraManager* CameraManager = IsValid(PlayerController) && PlayerController->IsLocalController()
		? PlayerController->PlayerCameraManager : nullptr;
	const bool bShouldFadeForWorldGeometry = !bResolved && IsViewPenetratingSolidWorldGeometry();
	if (!bShouldFadeForWorldGeometry || !IsValid(CameraManager))
	{
		ClearObstructedViewFade();
	}
	else
	{
		if (ObstructedViewFadeManager.IsValid() && ObstructedViewFadeManager.Get() != CameraManager)
		{
			ClearObstructedViewFade();
		}
		ObstructedViewFadeManager = CameraManager;
		CameraManager->SetManualCameraFade(1.0f, FLinearColor::Black, false);
	}
}

void AProximaCharacter::ClearObstructedViewFade()
{
	if (APlayerCameraManager* CameraManager = ObstructedViewFadeManager.Get())
	{
		CameraManager->StopCameraFade();
	}
	ObstructedViewFadeManager.Reset();
}

bool AProximaCharacter::IsMoveInputIgnored() const
{
	return (HealthComponent && HealthComponent->IsEliminated()) || Super::IsMoveInputIgnored();
}

bool AProximaCharacter::SetMovementStanceOnServer(const EProximaPlayerStance NewStance)
{
	if (!HasAuthority() || (HealthComponent && HealthComponent->IsEliminated()) ||
		static_cast<uint8>(NewStance) > static_cast<uint8>(EProximaPlayerStance::Prone) || !HasValidMovementSpeeds())
	{
		return false;
	}
	if (MovementStance == NewStance)
	{
		return true;
	}
	if (!CanFitCapsuleForStance(NewStance))
	{
		return false;
	}

	MovementStance = NewStance;
	if (MovementStance != EProximaPlayerStance::Standing)
	{
		MovementGait = EProximaPlayerGait::Walk;
	}
	ApplyMovementStance(MovementStance, true);
	ApplyMovementGait();
	if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
	{
		Movement->SyncTrustedAuthorityState();
	}
	ForceNetUpdate();
	return true;
}

bool AProximaCharacter::SetMovementGaitOnServer(const EProximaPlayerGait NewGait)
{
	if (!HasAuthority() || (HealthComponent && HealthComponent->IsEliminated()) ||
		static_cast<uint8>(NewGait) > static_cast<uint8>(EProximaPlayerGait::Run) || !HasValidMovementSpeeds() ||
		(NewGait == EProximaPlayerGait::Run && MovementStance != EProximaPlayerStance::Standing))
	{
		return false;
	}
	if (MovementGait == NewGait)
	{
		return true;
	}

	MovementGait = NewGait;
	ApplyMovementGait();
	if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
	{
		Movement->SyncTrustedAuthorityState();
	}
	ForceNetUpdate();
	return true;
}

bool AProximaCharacter::IsValidMovementRequestOwner() const
{
	const AProximaGameMode* RaidGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	return HasAuthority() && IsPlayerControlled() && GetController() && GetController()->GetPawn() == this &&
		(!HealthComponent || !HealthComponent->IsEliminated()) && RaidGameMode && RaidGameMode->IsActiveParticipant(this);
}

bool AProximaCharacter::HasValidMovementSpeeds() const
{
	constexpr float MaximumAllowedSpeed = 1200.0f;
	return FMath::IsFinite(WalkSpeed) && WalkSpeed > 0.0f && WalkSpeed <= MaximumAllowedSpeed &&
		FMath::IsFinite(RunSpeed) && RunSpeed > 0.0f && RunSpeed <= MaximumAllowedSpeed &&
		FMath::IsFinite(CrouchSpeed) && CrouchSpeed > 0.0f && CrouchSpeed <= MaximumAllowedSpeed &&
		FMath::IsFinite(CrawlSpeed) && CrawlSpeed > 0.0f && CrawlSpeed <= MaximumAllowedSpeed;
}

bool AProximaCharacter::CanFitCapsuleForStance(const EProximaPlayerStance Stance) const
{
	const UCapsuleComponent* Capsule = GetCapsuleComponent();
	const UWorld* World = GetWorld();
	if (!IsValid(Capsule) || !Capsule->IsRegistered() || !IsValid(World) || !World->GetPhysicsScene())
	{
		return false;
	}
	if (!FMath::IsFinite(StandingCapsuleRadius) || !FMath::IsFinite(StandingCapsuleHalfHeight) ||
		StandingCapsuleRadius <= 0.0f || StandingCapsuleHalfHeight < StandingCapsuleRadius)
	{
		return false;
	}

	float Radius = StandingCapsuleRadius;
	float HalfHeight = StandingCapsuleHalfHeight;
	switch (Stance)
	{
	case EProximaPlayerStance::Standing:
		break;
	case EProximaPlayerStance::Crouched:
		HalfHeight = FMath::Clamp(CrouchedCapsuleHalfHeight, Radius, StandingCapsuleHalfHeight);
		break;
	case EProximaPlayerStance::Prone:
		Radius = FMath::Min(ProneCapsuleRadius, StandingCapsuleRadius);
		HalfHeight = FMath::Clamp(ProneCapsuleHalfHeight, Radius, FMath::Max(CrouchedCapsuleHalfHeight, Radius));
		break;
	default:
		return false;
	}

	if (!FMath::IsFinite(Radius) || !FMath::IsFinite(HalfHeight) || Radius <= 0.0f || HalfHeight < Radius)
	{
		return false;
	}

	const FVector ComponentScale = Capsule->GetComponentScale().GetAbs();
	const float RadiusScale = FMath::Min(ComponentScale.X, ComponentScale.Y);
	const float HalfHeightScale = ComponentScale.Z;
	if (!FMath::IsFinite(RadiusScale) || !FMath::IsFinite(HalfHeightScale) ||
		RadiusScale <= 0.0f || HalfHeightScale <= 0.0f)
	{
		return false;
	}

	const float CurrentHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	const UCharacterMovementComponent* Movement = GetCharacterMovement();
	const FVector GravityDirection = Movement ? Movement->GetGravityDirection().GetSafeNormal() : FVector(0.0f, 0.0f, -1.0f);
	const FVector CapsuleUp = GravityDirection.IsNearlyZero() ? FVector::UpVector : -GravityDirection;
	const FVector CandidateLocation = GetActorLocation() + CapsuleUp * ((HalfHeight - CurrentHalfHeight) * HalfHeightScale);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ProximaStanceFit), false, this);
	const FCollisionShape CandidateShape = FCollisionShape::MakeCapsule(Radius * RadiusScale, HalfHeight * HalfHeightScale);
	return !World->OverlapBlockingTestByChannel(CandidateLocation, Capsule->GetComponentQuat(), ECC_Pawn, CandidateShape, QueryParams);
}

void AProximaCharacter::ApplyMovementStance(const EProximaPlayerStance Stance, const bool bPreserveFeet)
{
	UCapsuleComponent* Capsule = GetCapsuleComponent();
	USkeletalMeshComponent* CharacterMesh = GetMesh();
	if (!IsValid(Capsule) || !IsValid(CharacterMesh))
	{
		return;
	}

	float Radius = StandingCapsuleRadius;
	float HalfHeight = StandingCapsuleHalfHeight;
	switch (Stance)
	{
	case EProximaPlayerStance::Crouched:
		HalfHeight = FMath::Clamp(CrouchedCapsuleHalfHeight, Radius, StandingCapsuleHalfHeight);
		break;
	case EProximaPlayerStance::Prone:
		Radius = FMath::Min(ProneCapsuleRadius, StandingCapsuleRadius);
		HalfHeight = FMath::Clamp(ProneCapsuleHalfHeight, Radius, FMath::Max(CrouchedCapsuleHalfHeight, Radius));
		break;
	case EProximaPlayerStance::Standing:
	default:
		break;
	}

	const float PreviousHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	if (bPreserveFeet && !FMath::IsNearlyEqual(PreviousHalfHeight, HalfHeight))
	{
		const float HalfHeightScale = FMath::Abs(Capsule->GetComponentScale().Z);
		const UCharacterMovementComponent* Movement = GetCharacterMovement();
		const FVector GravityDirection = Movement ? Movement->GetGravityDirection().GetSafeNormal() : FVector(0.0f, 0.0f, -1.0f);
		const FVector CapsuleUp = GravityDirection.IsNearlyZero() ? FVector::UpVector : -GravityDirection;
		const FVector NewLocation = GetActorLocation() + CapsuleUp * ((HalfHeight - PreviousHalfHeight) * HalfHeightScale);
		SetActorLocation(NewLocation, false, nullptr, ETeleportType::TeleportPhysics);
	}
	Capsule->SetCapsuleSize(Radius, HalfHeight, true);

	FVector MeshLocation = StandingMeshRelativeLocation;
	MeshLocation.Z += StandingCapsuleHalfHeight - HalfHeight;
	CharacterMesh->SetRelativeLocation(MeshLocation);
}

void AProximaCharacter::ApplyMovementGait()
{
	UCharacterMovementComponent* Movement = GetCharacterMovement();
	if (!IsValid(Movement) || !HasValidMovementSpeeds())
	{
		return;
	}

	float NewSpeed = WalkSpeed;
	switch (MovementStance)
	{
	case EProximaPlayerStance::Crouched:
		NewSpeed = CrouchSpeed;
		break;
	case EProximaPlayerStance::Prone:
		NewSpeed = CrawlSpeed;
		break;
	case EProximaPlayerStance::Standing:
	default:
		NewSpeed = MovementGait == EProximaPlayerGait::Run ? RunSpeed : WalkSpeed;
		break;
	}

	if (FMath::IsFinite(NewSpeed) && NewSpeed > 0.0f)
	{
		Movement->MaxWalkSpeed = NewSpeed;
	}
}

void AProximaCharacter::OnRep_MovementStance()
{
	ApplyMovementStance(MovementStance, false);
	ApplyMovementGait();
}

void AProximaCharacter::OnRep_MovementGait()
{
	ApplyMovementGait();
}

bool AProximaCharacter::ApplyMovementIntent(const EProximaPlayerStance Stance, const EProximaPlayerGait Gait)
{
	if (static_cast<uint8>(Stance) > static_cast<uint8>(EProximaPlayerStance::Prone) ||
		static_cast<uint8>(Gait) > static_cast<uint8>(EProximaPlayerGait::Run) ||
		(Gait == EProximaPlayerGait::Run && Stance != EProximaPlayerStance::Standing) ||
		!HasValidMovementSpeeds() || (HealthComponent && HealthComponent->IsEliminated()) ||
		(Stance != MovementStance && !CanFitCapsuleForStance(Stance)))
	{
		return false;
	}
	if (HasAuthority())
	{
		return IsValidMovementRequestOwner() && SetMovementStanceOnServer(Stance) && SetMovementGaitOnServer(Gait);
	}
	if (GetLocalRole() != ROLE_AutonomousProxy || !IsLocallyControlled())
	{
		return false;
	}
	if (MovementStance != Stance)
	{
		MovementStance = Stance;
		ApplyMovementStance(Stance, true);
	}
	MovementGait = Gait;
	ApplyMovementGait();
	return true;
}

void AProximaCharacter::ApplyMovementCorrection(const EProximaPlayerStance Stance, const EProximaPlayerGait Gait)
{
	if (GetLocalRole() == ROLE_AutonomousProxy && IsLocallyControlled())
	{
		MovementStance = Stance;
		MovementGait = Gait;
		ApplyMovementStance(Stance, false);
		ApplyMovementGait();
	}
}

void AProximaCharacter::UnPossessed()
{
	ClearObstructedViewFade();
	RemoveNativeInputMappings();
	if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
	{
		Movement->ResetIntentForOwnershipLoss();
	}
	if (InteractionComponent)
	{
		InteractionComponent->ClearInteractionForOwnershipLoss();
	}
	if (HasAuthority())
	{
		SetMovementGaitOnServer(EProximaPlayerGait::Walk);
		if (ThreatWarningComponent)
		{
			ThreatWarningComponent->ResetThreatSources();
		}
		if (WeaponComponent)
		{
			WeaponComponent->InterruptReload();
		}
	}
	Super::UnPossessed();
}

void AProximaCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearObstructedViewFade();
	RemoveNativeInputMappings();
	if (InteractionComponent)
	{
		InteractionComponent->ClearInteractionForOwnershipLoss();
	}
	if (HasAuthority() && WeaponComponent)
	{
		WeaponComponent->DisableWeapon(TEXT("EndPlay"));
	}
	Super::EndPlay(EndPlayReason);
}

void AProximaCharacter::OnRep_Controller()
{
	Super::OnRep_Controller();
	const APlayerController* PlayerController = Cast<APlayerController>(GetController());
	if (!PlayerController || PlayerController->GetPawn() != this || PlayerController->PlayerInput != NativePlayerInput.Get())
	{
		if (!PlayerController || !PlayerController->IsLocalController() || PlayerController->GetPawn() != this)
		{
			if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
			{
				Movement->ResetIntentForOwnershipLoss();
			}
		}
		ClearObstructedViewFade();
		RemoveNativeInputMappings();
		if (InteractionComponent)
		{
			if (!PlayerController || !PlayerController->IsLocalController() || PlayerController->GetPawn() != this)
			{
				InteractionComponent->ClearInteractionForOwnershipLoss();
			}
			else
			{
				InteractionComponent->ClearInteractionTarget();
			}
		}
	}
	if (PlayerController && PlayerController->GetPawn() == this && PlayerController->IsLocalController() && bBoundNativeInput && BoundPlayerInputComponent.IsValid() &&
		BoundPlayerInputComponent.Get() == InputComponent && !InputConfig && !InstallNativeInputMappings())
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s could not restore its native input mappings after controller replication."), *GetName());
	}
}

void AProximaCharacter::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (IsValid(GetCapsuleComponent()))
	{
		StandingCapsuleRadius = GetCapsuleComponent()->GetUnscaledCapsuleRadius();
		StandingCapsuleHalfHeight = GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
	}
	if (IsValid(GetMesh()))
	{
		StandingMeshRelativeLocation = GetMesh()->GetRelativeLocation();
	}
	ApplyMovementStance(MovementStance, false);
	if (!HasValidMovementSpeeds())
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s has invalid locomotion speed settings; movement requests will fail closed."), *GetName());
	}
	ApplyMovementGait();
	if (HealthComponent)
	{
		HealthComponent->OnEliminated.AddUniqueDynamic(this, &AProximaCharacter::HandleEliminated);
	}
	if (WeaponComponent)
	{
		WeaponComponent->OnActionResolved.AddUniqueDynamic(this, &AProximaCharacter::HandleWeaponActionResolved);
	}
	if (HasAuthority() && WeaponComponent &&
		!WeaponComponent->InstallRequiredEligibilityValidator(FProximaWeaponEligibilityCheck::CreateUObject(this, &AProximaCharacter::IsRaidWeaponEligible)))
	{
		WeaponComponent->DisableWeapon(TEXT("PlayerPolicyUnavailable"));
		UE_LOG(LogProximaPlayer, Error, TEXT("%s could not install its required weapon policy."), *GetName());
	}
}

bool AProximaCharacter::BindRaidParticipantIdentity(const FProximaParticipantId& ParticipantId)
{
	if (!HasAuthority() || !ExtractionComponent || !ExtractionComponent->BindParticipantIdentity(ParticipantId))
	{
		return false;
	}

	return ExtractionComponent->SetParticipantEligible(true);
}

bool AProximaCharacter::InitializeRaidInventoryOnServer(const FGuid& RaidId, const int32 MaxItemSlots)
{
	if (!HasAuthority() || !RaidId.IsValid() || !IsValid(InventoryComponent) ||
		InventoryComponent->IsInitialized() || !IsValid(RaidInventoryDestination) ||
		RaidInventoryDestination->GetOwner() != this || RaidInventoryDestination->GetContainerId().IsValid() ||
		!RaidInventoryDestination->SetMaxItemSlotsOnServer(MaxItemSlots))
	{
		return false;
	}

	return InventoryComponent->InitializeInventory(RaidId) &&
		RaidInventoryDestination->InitializeContainer(FGuid::NewGuid(), RaidId, this) &&
		InventoryComponent->RegisterContainer(RaidInventoryDestination) &&
		InventoryComponent->AssignPrimaryDestination(RaidInventoryDestination);
}

bool AProximaCharacter::InstallRaidWeaponPolicies(const FGuid& RaidId, const FGuid& WeaponId, FProximaWeaponEligibilityCheck WeaponPolicy,
	FProximaHitscanShotValidator ShotPolicy)
{
	if (!HasAuthority() || !IsValid(WeaponComponent) || WeaponComponent->GetOwner() != this ||
		!WeaponComponent->bRequiredEligibilityValidatorInstalled || WeaponPolicyRaidId.IsValid() ||
		!RaidId.IsValid() || !WeaponId.IsValid() || !WeaponPolicy.IsBound() || !ShotPolicy.IsBound() ||
		!WeaponComponent->EnsureEligibilityValidator(WeaponPolicy))
	{
		return false;
	}
	WeaponPolicyRaidId = RaidId;
	WeaponPolicyWeaponId = WeaponId;
	AdditionalWeaponPolicy = MoveTemp(WeaponPolicy);
	AdditionalShotPolicy = MoveTemp(ShotPolicy);
	return true;
}

FProximaHitscanShotValidator AProximaCharacter::MakeRaidShotValidator()
{
	if (!HasAuthority() || !WeaponPolicyRaidId.IsValid() || !WeaponPolicyWeaponId.IsValid() ||
		!AdditionalWeaponPolicy.IsBound() || !AdditionalShotPolicy.IsBound())
	{
		return FProximaHitscanShotValidator();
	}
	return FProximaHitscanShotValidator::CreateUObject(this, &AProximaCharacter::IsRaidShotEligible);
}

bool AProximaCharacter::HasActiveWeaponRaid() const
{
	const UWorld* World = GetWorld();
	const AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
	const AProximaGameState* GameState = World ? World->GetGameState<AProximaGameState>() : nullptr;
	FGuid CurrentRaidId;
	return HasAuthority() && WeaponPolicyRaidId.IsValid() && GameMode && GameState &&
		GameState->RaidInstanceId.TryToGuid(CurrentRaidId) && CurrentRaidId == WeaponPolicyRaidId &&
		GameMode->IsActiveParticipant(this) && IsValid(WeaponComponent) &&
		WeaponComponent->MatchesConfiguration(WeaponPolicyRaidId, WeaponPolicyWeaponId);
}

bool AProximaCharacter::IsRaidWeaponEligible(const AActor* Actor) const
{
	return Actor == this && HasActiveWeaponRaid() && AdditionalWeaponPolicy.IsBound() &&
		AdditionalWeaponPolicy.Execute(Actor) && HasActiveWeaponRaid();
}

bool AProximaCharacter::IsRaidShotEligible(const FProximaAcceptedShot& Shot) const
{
	const APlayerController* PlayerController = Cast<APlayerController>(GetController());
	if (Shot.Attacker != this || Shot.RaidInstanceId != WeaponPolicyRaidId ||
		Shot.WeaponInstanceId != WeaponPolicyWeaponId || !IsRaidWeaponEligible(this) ||
		!IsValid(PlayerController) || PlayerController->GetPawn() != this || GetOwner() != PlayerController ||
		Shot.AimDirection.ContainsNaN() || !Shot.AimDirection.IsUnit() ||
		PlayerController->GetControlRotation().ContainsNaN() ||
		!FVector(Shot.AimDirection).Equals(PlayerController->GetControlRotation().Vector(), KINDA_SMALL_NUMBER) ||
		!AdditionalShotPolicy.IsBound() || !AdditionalShotPolicy.Execute(Shot))
	{
		return false;
	}
	return IsRaidWeaponEligible(this) && GetController() == PlayerController && PlayerController->GetPawn() == this &&
		GetOwner() == PlayerController && !PlayerController->GetControlRotation().ContainsNaN() &&
		FVector(Shot.AimDirection).Equals(PlayerController->GetControlRotation().Vector(), KINDA_SMALL_NUMBER);
}

void AProximaCharacter::ApplyEliminationRestrictions()
{
	if (InteractionComponent)
	{
		InteractionComponent->ClearInteractionTarget();
	}
	bHandlampActive = false;
	if (IsValid(HandlampLight))
	{
		HandlampLight->SetVisibility(false);
	}
	if (IsValid(FirstPersonWeaponMesh))
	{
		FirstPersonWeaponMesh->SetVisibility(false, true);
	}
	if (IsValid(MuzzleFlashLight))
	{
		MuzzleFlashLight->SetVisibility(false);
	}
	StopJumping();
	ConsumeMovementInputVector();
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
		Movement->DisableMovement();
	}
	SetActorEnableCollision(false);
}

void AProximaCharacter::HandleEliminated(AActor* DamageSource)
{
	if (!HealthComponent || !HealthComponent->IsEliminated())
	{
		return;
	}

	ApplyEliminationRestrictions();
	if (!HasAuthority())
	{
		return;
	}

	if (ThreatWarningComponent)
	{
		ThreatWarningComponent->ResetThreatSources();
	}

	if (WeaponComponent)
	{
		WeaponComponent->DisableWeapon(TEXT("Eliminated"));
	}

	if (ExtractionComponent)
	{
		if (AProximaGameMode* RaidGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr)
		{
			RaidGameMode->FinalizeParticipantOutcome(ExtractionComponent, EProximaRaidOutcome::Killed, TEXT("Eliminated"));
		}
	}
}

void AProximaCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	if (!PlayerInputComponent)
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s cannot bind a null input component."), *GetName());
		return;
	}

	if (BoundPlayerInputComponent.Get() == PlayerInputComponent)
	{
		if ((bBoundNativeInput && InputConfig) || (!bBoundNativeInput && BoundInputConfig.Get() != InputConfig))
		{
			UE_LOG(LogProximaPlayer, Error, TEXT("%s input config changed on an already-bound input component; a fresh input component is required."), *GetName());
			return;
		}
		if (bBoundNativeInput && !InstallNativeInputMappings())
		{
			UE_LOG(LogProximaPlayer, Error, TEXT("%s could not restore its native input mappings."), *GetName());
		}
		return;
	}

	RemoveNativeInputMappings();
	if (!InputConfig)
	{
		if (!InstallNativeInputMappings())
		{
			UE_LOG(LogProximaPlayer, Warning, TEXT("%s requires a local player input object to install native defaults."), *GetName());
			return;
		}
		PlayerInputComponent->BindAxis(NativeForwardAxis, this, &AProximaCharacter::NativeMoveForward);
		PlayerInputComponent->BindAxis(NativeRightAxis, this, &AProximaCharacter::NativeMoveRight);
		PlayerInputComponent->BindAxisKey(EKeys::MouseX, this, &AProximaCharacter::NativeLookYaw);
		PlayerInputComponent->BindAxisKey(EKeys::MouseY, this, &AProximaCharacter::NativeLookPitch);
		PlayerInputComponent->BindAxisKey(EKeys::Gamepad_RightX, this, &AProximaCharacter::NativeGamepadLookYaw);
		PlayerInputComponent->BindAxisKey(EKeys::Gamepad_RightY, this, &AProximaCharacter::NativeGamepadLookPitch);
		PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &AProximaCharacter::RequestInteraction);
		PlayerInputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AProximaCharacter::RequestFire);
		PlayerInputComponent->BindKey(EKeys::R, IE_Pressed, this, &AProximaCharacter::RequestReload);
		PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Left, IE_Pressed, this, &AProximaCharacter::RequestGamepadFaceLeft);
		PlayerInputComponent->BindKey(EKeys::Gamepad_RightTrigger, IE_Pressed, this, &AProximaCharacter::RequestFire);
		PlayerInputComponent->BindKey(EKeys::Gamepad_LeftTrigger, IE_Pressed, this, &AProximaCharacter::RequestWalk);
		PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Top, IE_Pressed, this, &AProximaCharacter::RequestReload);
		PlayerInputComponent->BindKey(EKeys::Gamepad_LeftThumbstick, IE_Pressed, this, &AProximaCharacter::RequestRun);
		PlayerInputComponent->BindKey(EKeys::Gamepad_LeftThumbstick, IE_Released, this, &AProximaCharacter::RequestWalk);
		PlayerInputComponent->BindKey(EKeys::Gamepad_RightThumbstick, IE_Pressed, this, &AProximaCharacter::RequestProneToggle);
		PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Right, IE_Pressed, this, &AProximaCharacter::RequestCrouchToggle);
		PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed, this, &AProximaCharacter::RequestStand);
		PlayerInputComponent->BindKey(EKeys::Gamepad_DPad_Up, IE_Pressed, this, &AProximaCharacter::RequestToggleHandlamp);
		PlayerInputComponent->BindKey(EKeys::Gamepad_DPad_Down, IE_Pressed, this, &AProximaCharacter::RequestUseMedicalItem);
		PlayerInputComponent->BindKey(EKeys::LeftShift, IE_Pressed, this, &AProximaCharacter::RequestRun);
		PlayerInputComponent->BindKey(EKeys::LeftShift, IE_Released, this, &AProximaCharacter::RequestWalk);
		PlayerInputComponent->BindKey(EKeys::LeftAlt, IE_Pressed, this, &AProximaCharacter::RequestWalk);
		PlayerInputComponent->BindKey(EKeys::C, IE_Pressed, this, &AProximaCharacter::RequestCrouchToggle);
		PlayerInputComponent->BindKey(EKeys::Z, IE_Pressed, this, &AProximaCharacter::RequestProneToggle);
		PlayerInputComponent->BindKey(EKeys::LeftControl, IE_Pressed, this, &AProximaCharacter::RequestProneToggle);
		PlayerInputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AProximaCharacter::RequestStand);
		PlayerInputComponent->BindKey(EKeys::X, IE_Pressed, this, &AProximaCharacter::RequestStand);
		PlayerInputComponent->BindKey(EKeys::H, IE_Pressed, this, &AProximaCharacter::RequestUseMedicalItem);
		PlayerInputComponent->BindKey(EKeys::Four, IE_Pressed, this, &AProximaCharacter::RequestUseMedicalItem);
		PlayerInputComponent->BindKey(EKeys::L, IE_Pressed, this, &AProximaCharacter::RequestToggleHandlamp);
		PlayerInputComponent->BindKey(EKeys::T, IE_Pressed, this, &AProximaCharacter::RequestToggleHandlamp);
		BoundPlayerInputComponent = PlayerInputComponent;
		BoundInputConfig.Reset();
		bBoundNativeInput = true;
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
			if (PC->IsLocalController() && !PC->bShowMouseCursor && GetWorld() && GetWorld()->GetGameViewport() &&
				GameState && GameState->FrontendMode == EProximaFrontendMode::Raid)
			{
				PC->SetInputMode(FInputModeGameOnly());
			}
		}
		return;
	}

	UEnhancedInputComponent* EnhancedInput = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!EnhancedInput)
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s requires an Enhanced Input component."), *GetName());
		return;
	}
	if (!InputConfig->MappingContext)
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s requires an input config and mapping context."), *GetName());
		return;
	}

	bool bMappingInstalled = false;
	if (APlayerController* PlayerController = Cast<APlayerController>(GetController()))
	{
		if (ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer())
		{
			if (UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			{
				Subsystem->AddMappingContext(InputConfig->MappingContext, 0);
				bMappingInstalled = true;
			}
		}
	}
	if (!bMappingInstalled && IsLocallyControlled())
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s could not install its input mapping context."), *GetName());
		return;
	}

	if (InputConfig->MoveAction && InputConfig->MoveAction->ValueType == EInputActionValueType::Axis2D)
	{
		EnhancedInput->BindAction(InputConfig->MoveAction, ETriggerEvent::Triggered, this, &AProximaCharacter::Move);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s needs a 2D move action."), *GetName());
	}

	if (InputConfig->LookAction && InputConfig->LookAction->ValueType == EInputActionValueType::Axis2D)
	{
		EnhancedInput->BindAction(InputConfig->LookAction, ETriggerEvent::Triggered, this, &AProximaCharacter::Look);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s needs a 2D look action."), *GetName());
	}

	if (InputConfig->InteractAction)
	{
		EnhancedInput->BindAction(InputConfig->InteractAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestInteraction);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s has no interaction action."), *GetName());
	}

	if (InputConfig->FireAction && InputConfig->FireAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->FireAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestFire);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s needs a boolean fire action."), *GetName());
	}

	if (InputConfig->ReloadAction && InputConfig->ReloadAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->ReloadAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestReload);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s needs a boolean reload action."), *GetName());
	}

	if (InputConfig->RunAction && InputConfig->RunAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->RunAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestRun);
		EnhancedInput->BindAction(InputConfig->RunAction, ETriggerEvent::Completed, this, &AProximaCharacter::RequestWalk);
		EnhancedInput->BindAction(InputConfig->RunAction, ETriggerEvent::Canceled, this, &AProximaCharacter::RequestWalk);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s needs a boolean run action."), *GetName());
	}

	if (InputConfig->WalkAction && InputConfig->WalkAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->WalkAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestWalk);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s has no boolean walk action."), *GetName());
	}

	if (InputConfig->CrouchAction && InputConfig->CrouchAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->CrouchAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestCrouchToggle);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s has no boolean crouch action."), *GetName());
	}

	if (InputConfig->ProneAction && InputConfig->ProneAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->ProneAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestProneToggle);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s has no boolean prone action."), *GetName());
	}

	if (InputConfig->StandAction && InputConfig->StandAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->StandAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestStand);
	}
	else
	{
		UE_LOG(LogProximaPlayer, Warning, TEXT("%s has no boolean stand action."), *GetName());
	}

	if (InputConfig->UseMedicalAction && InputConfig->UseMedicalAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->UseMedicalAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestUseMedicalItem);
	}

	if (InputConfig->ToggleHandlampAction && InputConfig->ToggleHandlampAction->ValueType == EInputActionValueType::Boolean)
	{
		EnhancedInput->BindAction(InputConfig->ToggleHandlampAction, ETriggerEvent::Started, this, &AProximaCharacter::RequestToggleHandlamp);
	}
	BoundPlayerInputComponent = PlayerInputComponent;
	BoundInputConfig = InputConfig;
	bBoundNativeInput = false;
}

bool AProximaCharacter::InstallNativeInputMappings()
{
	APlayerController* PlayerController = Cast<APlayerController>(GetController());
	UPlayerInput* PlayerInput = PlayerController ? PlayerController->PlayerInput : nullptr;
	if (!PlayerInput || PlayerController->GetPawn() != this || !PlayerController->IsLocalController())
	{
		RemoveNativeInputMappings();
		return false;
	}
	if (NativePlayerInput.Get() == PlayerInput)
	{
		return true;
	}

	RemoveNativeInputMappings();
	if (NativeForwardAxis.IsNone())
	{
		NativeForwardAxis = FName(*FString::Printf(TEXT("Proxima_Native_Forward_%u"), GetUniqueID()));
		NativeRightAxis = FName(*FString::Printf(TEXT("Proxima_Native_Right_%u"), GetUniqueID()));
	}
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::W, 1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::S, -1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::Gamepad_LeftY, 1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::D, 1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::A, -1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::Gamepad_LeftX, 1.0f));
	NativePlayerInput = PlayerInput;
	return true;
}

void AProximaCharacter::RemoveNativeInputMappings()
{
	if (UPlayerInput* PlayerInput = NativePlayerInput.Get())
	{
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::W, 1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::S, -1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::Gamepad_LeftY, 1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::D, 1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::A, -1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::Gamepad_LeftX, 1.0f));
	}
	NativePlayerInput.Reset();
}

void AProximaCharacter::NativeMoveForward(float Value)
{
	AddMovementInput(GetActorForwardVector(), Value);
}

void AProximaCharacter::NativeMoveRight(float Value)
{
	AddMovementInput(GetActorRightVector(), Value);
}

void AProximaCharacter::NativeLookYaw(float Value)
{
	AddControllerYawInput(Value * ResolveMouseSensitivity());
}

void AProximaCharacter::NativeLookPitch(float Value)
{
	AddControllerPitchInput(-Value * ResolveMouseSensitivity());
}

void AProximaCharacter::NativeGamepadLookYaw(float Value)
{
	if (GetWorld())
	{
		AddControllerYawInput(Value * 45.0f * ResolveMouseSensitivity() * GetWorld()->GetDeltaSeconds());
	}
}

void AProximaCharacter::NativeGamepadLookPitch(float Value)
{
	if (GetWorld())
	{
		AddControllerPitchInput(-Value * 45.0f * ResolveMouseSensitivity() * GetWorld()->GetDeltaSeconds());
	}
}

void AProximaCharacter::Move(const FInputActionValue& Value)
{
	const FVector2D Movement = Value.Get<FVector2D>();
	AddMovementInput(GetActorForwardVector(), Movement.Y);
	AddMovementInput(GetActorRightVector(), Movement.X);
}

void AProximaCharacter::Look(const FInputActionValue& Value)
{
	const FVector2D LookAxis = Value.Get<FVector2D>();
	const float Sensitivity = ResolveMouseSensitivity();
	AddControllerYawInput(LookAxis.X * Sensitivity);
	AddControllerPitchInput(LookAxis.Y * Sensitivity);
}

FText AProximaCharacter::GetCurrentDeckDisplayName() const
{
	switch (GetCurrentDeckIndex())
	{
	case 0:
		return NSLOCTEXT("ProximaDeck", "Deck0", "DECK 0 — CONDUIT");
	case 1:
		return NSLOCTEXT("ProximaDeck", "Deck1", "DECK 1 — MAIN");
	case 2:
		return NSLOCTEXT("ProximaDeck", "Deck2", "DECK 2 — GANTRY");
	case 3:
		return NSLOCTEXT("ProximaDeck", "Deck3", "DECK 3 — OVERHEAD");
	default:
		return FText::FromString(FString::Printf(TEXT("DECK %d — UPPER"), GetCurrentDeckIndex()));
	}
}

void AProximaCharacter::RequestInteraction()
{
	if (InteractionComponent)
	{
		InteractionComponent->RequestAutomaticInteraction();
	}
}

void AProximaCharacter::RequestGamepadFaceLeft()
{
	if (InteractionComponent && !InteractionComponent->GetInteractionPrompt().IsEmpty())
	{
		RequestInteraction();
		return;
	}
	RequestReload();
}

void AProximaCharacter::RequestFire()
{
	if (WeaponComponent)
	{
		const FVector Aim = GetControlRotation().Vector().GetSafeNormal();
		WeaponComponent->RequestFire(FGuid::NewGuid(), FVector_NetQuantizeNormal(Aim));
	}
}

void AProximaCharacter::RequestReload()
{
	if (WeaponComponent)
	{
		WeaponComponent->RequestReload(FGuid::NewGuid());
	}
}

void AProximaCharacter::RequestUseMedicalItem()
{
	if (!IsLocallyControlled() || (HealthComponent && HealthComponent->IsEliminated()))
	{
		return;
	}
	if (HasAuthority())
	{
		ServerRequestUseMedicalItem_Implementation();
	}
	else
	{
		ServerRequestUseMedicalItem();
	}
}

void AProximaCharacter::ServerRequestUseMedicalItem_Implementation()
{
	const UWorld* World = GetWorld();
	const AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!HasAuthority() || !GameMode || !GameMode->IsActiveParticipant(this) ||
		!IsValid(HealthComponent) || !HealthComponent->HasAuthoritativeHealthPolicy() ||
		HealthComponent->IsEliminated() ||
		HealthComponent->GetHealth() <= 0.0f || HealthComponent->GetHealth() >= HealthComponent->GetMaxHealth() ||
		!IsValid(InventoryComponent))
	{
		return;
	}

	int32 Consumed = 0;
	if (!InventoryComponent->ConsumeVerifiedItemQuantityOnServer(MedicalSealPatchDefinitionId, 1, Consumed) || Consumed != 1)
	{
		return;
	}

	HealthComponent->ApplyMedicalRecoveryOnServer(FGuid::NewGuid(), MedicalSealPatchHealAmount);
}

void AProximaCharacter::RequestToggleHandlamp()
{
	if (IsLocallyControlled())
	{
		ToggleHandlamp();
	}
}

void AProximaCharacter::RequestRun()
{
	if (!IsMoveInputIgnored() && IsLocallyControlled())
	{
		if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
		{
			Movement->RequestRun(true);
		}
	}
}

void AProximaCharacter::RequestWalk()
{
	if (IsLocallyControlled())
	{
		if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
		{
			Movement->RequestRun(false);
		}
	}
}

void AProximaCharacter::CancelHeldRunInput()
{
	const APlayerController* PlayerController = Cast<APlayerController>(GetController());
	if (IsValid(PlayerController) && PlayerController->IsLocalController() && PlayerController->GetPawn() == this)
	{
		RequestWalk();
	}
}

void AProximaCharacter::RequestCrouchToggle()
{
	if (IsLocallyControlled() && !IsMoveInputIgnored())
	{
		if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
		{
			const uint8 CurrentStance = Movement->GetDesiredIntent() & 3u;
			Movement->RequestStance(static_cast<uint8>(CurrentStance == static_cast<uint8>(EProximaPlayerStance::Crouched)
				? EProximaPlayerStance::Standing : EProximaPlayerStance::Crouched));
		}
	}
}

void AProximaCharacter::RequestProneToggle()
{
	if (IsLocallyControlled() && !IsMoveInputIgnored())
	{
		if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
		{
			const uint8 CurrentStance = Movement->GetDesiredIntent() & 3u;
			Movement->RequestStance(static_cast<uint8>(CurrentStance == static_cast<uint8>(EProximaPlayerStance::Prone)
				? EProximaPlayerStance::Standing : EProximaPlayerStance::Prone));
		}
	}
}

void AProximaCharacter::RequestStand()
{
	if (IsLocallyControlled() && !IsMoveInputIgnored())
	{
		if (UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(GetCharacterMovement()))
		{
			Movement->RequestStance(static_cast<uint8>(EProximaPlayerStance::Standing));
		}
	}
}
