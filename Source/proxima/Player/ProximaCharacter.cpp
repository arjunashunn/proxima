#include "Player/ProximaCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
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
#include "Player/ProximaInputConfig.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Weapons/ProximaWeaponComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogProximaPlayer, Log, All);

AProximaCharacter::AProximaCharacter()
{
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = true;
	bUseControllerRotationRoll = false;

	FirstPersonCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FirstPersonCamera"));
	FirstPersonCamera->SetupAttachment(GetCapsuleComponent());
	FirstPersonCamera->SetRelativeLocation(FVector::ZeroVector);
	FirstPersonCamera->bUsePawnControlRotation = true;

	InteractionComponent = CreateDefaultSubobject<UProximaInteractionComponent>(TEXT("InteractionComponent"));
	HealthComponent = CreateDefaultSubobject<UProximaHealthComponent>(TEXT("HealthComponent"));
	InventoryComponent = CreateDefaultSubobject<UProximaInventoryComponent>(TEXT("InventoryComponent"));
	RaidInventoryDestination = CreateDefaultSubobject<UProximaInventoryContainerComponent>(TEXT("RaidInventoryDestination"));
	WeaponComponent = CreateDefaultSubobject<UProximaWeaponComponent>(TEXT("WeaponComponent"));
	ThreatWarningComponent = CreateDefaultSubobject<UProximaThreatWarningComponent>(TEXT("ThreatWarningComponent"));
	ExtractionComponent = CreateDefaultSubobject<UProximaExtractionComponent>(TEXT("ExtractionComponent"));

	GetCharacterMovement()->bOrientRotationToMovement = false;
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

bool AProximaCharacter::IsMoveInputIgnored() const
{
	return (HealthComponent && HealthComponent->IsEliminated()) || Super::IsMoveInputIgnored();
}

void AProximaCharacter::UnPossessed()
{
	RemoveNativeInputMappings();
	if (InteractionComponent)
	{
		InteractionComponent->ClearInteractionForOwnershipLoss();
	}
	if (HasAuthority())
	{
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
	if (HealthComponent)
	{
		HealthComponent->OnEliminated.AddUniqueDynamic(this, &AProximaCharacter::HandleEliminated);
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
			UE_LOG(LogProximaPlayer, Error, TEXT("%s requires a local player input object to install native defaults."), *GetName());
			return;
		}
		PlayerInputComponent->BindAxis(NativeForwardAxis, this, &AProximaCharacter::NativeMoveForward);
		PlayerInputComponent->BindAxis(NativeRightAxis, this, &AProximaCharacter::NativeMoveRight);
		PlayerInputComponent->BindAxisKey(EKeys::MouseX, this, &AProximaCharacter::NativeLookYaw);
		PlayerInputComponent->BindAxisKey(EKeys::MouseY, this, &AProximaCharacter::NativeLookPitch);
		PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &AProximaCharacter::RequestInteraction);
		PlayerInputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AProximaCharacter::RequestFire);
		PlayerInputComponent->BindKey(EKeys::R, IE_Pressed, this, &AProximaCharacter::RequestReload);
		PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Left, IE_Pressed, this, &AProximaCharacter::RequestInteraction);
		BoundPlayerInputComponent = PlayerInputComponent;
		BoundInputConfig.Reset();
		bBoundNativeInput = true;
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
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::D, 1.0f));
	PlayerInput->AddAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::A, -1.0f));
	NativePlayerInput = PlayerInput;
	return true;
}

void AProximaCharacter::RemoveNativeInputMappings()
{
	if (UPlayerInput* PlayerInput = NativePlayerInput.Get())
	{
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::W, 1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeForwardAxis, EKeys::S, -1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::D, 1.0f));
		PlayerInput->RemoveAxisMapping(FInputAxisKeyMapping(NativeRightAxis, EKeys::A, -1.0f));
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
	AddControllerYawInput(Value);
}

void AProximaCharacter::NativeLookPitch(float Value)
{
	AddControllerPitchInput(-Value);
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
	AddControllerYawInput(LookAxis.X);
	AddControllerPitchInput(LookAxis.Y);
}

void AProximaCharacter::RequestInteraction()
{
	if (InteractionComponent)
	{
		InteractionComponent->RequestAutomaticInteraction();
	}
}

void AProximaCharacter::RequestFire()
{
	if (WeaponComponent)
	{
		WeaponComponent->RequestFire(FGuid::NewGuid(), FVector::ZeroVector);
	}
}

void AProximaCharacter::RequestReload()
{
	if (WeaponComponent)
	{
		WeaponComponent->RequestReload(FGuid::NewGuid());
	}
}
