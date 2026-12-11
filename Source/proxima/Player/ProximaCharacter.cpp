#include "Player/ProximaCharacter.h"

#include "Camera/CameraComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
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
	if (HasAuthority() && WeaponComponent)
	{
		WeaponComponent->DisableWeapon(TEXT("EndPlay"));
	}
	Super::EndPlay(EndPlayReason);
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
	const APlayerController* Controller = Cast<APlayerController>(GetController());
	if (Shot.Attacker != this || Shot.RaidInstanceId != WeaponPolicyRaidId ||
		Shot.WeaponInstanceId != WeaponPolicyWeaponId || !IsRaidWeaponEligible(this) ||
		!IsValid(Controller) || Controller->GetPawn() != this || GetOwner() != Controller ||
		Shot.AimDirection.ContainsNaN() || !Shot.AimDirection.IsUnit() ||
		Controller->GetControlRotation().ContainsNaN() ||
		!FVector(Shot.AimDirection).Equals(Controller->GetControlRotation().Vector(), KINDA_SMALL_NUMBER) ||
		!AdditionalShotPolicy.IsBound() || !AdditionalShotPolicy.Execute(Shot))
	{
		return false;
	}
	return IsRaidWeaponEligible(this) && GetController() == Controller && Controller->GetPawn() == this &&
		GetOwner() == Controller && !Controller->GetControlRotation().ContainsNaN() &&
		FVector(Shot.AimDirection).Equals(Controller->GetControlRotation().Vector(), KINDA_SMALL_NUMBER);
}

void AProximaCharacter::ApplyEliminationRestrictions()
{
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

	UEnhancedInputComponent* EnhancedInput = Cast<UEnhancedInputComponent>(PlayerInputComponent);
	if (!EnhancedInput)
	{
		UE_LOG(LogProximaPlayer, Error, TEXT("%s requires an Enhanced Input component."), *GetName());
		return;
	}
	if (!InputConfig || !InputConfig->MappingContext)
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
		InteractionComponent->RequestInteraction();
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
