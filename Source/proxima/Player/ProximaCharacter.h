#pragma once

#include "CoreMinimal.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Core/ProximaTypes.h"
#include "InputActionValue.h"
#include "GameFramework/Character.h"
#include "ProximaCharacter.generated.h"

class UCameraComponent;
class UPointLightComponent;
class USpotLightComponent;
class UStaticMeshComponent;
class UProximaExtractionComponent;
class UProximaHealthComponent;
class UProximaInteractionComponent;
class UProximaInputConfig;
class UProximaCharacterMovement;
class UProximaInventoryComponent;
class UProximaInventoryContainerComponent;
class UProximaThreatWarningComponent;
class UProximaWeaponComponent;
class UPlayerInput;
class APlayerCameraManager;

UENUM(BlueprintType)
enum class EProximaPlayerStance : uint8
{
	Standing,
	Crouched,
	Prone
};

UENUM(BlueprintType)
enum class EProximaPlayerGait : uint8
{
	Walk,
	Run
};

UCLASS()
class PROXIMA_API AProximaCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AProximaCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void Tick(float DeltaTime) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void UnPossessed() override;
	virtual void Restart() override;
	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
	virtual bool IsMoveInputIgnored() const override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category = "Locomotion")
	EProximaPlayerStance GetMovementStance() const { return MovementStance; }

	UFUNCTION(BlueprintPure, Category = "Locomotion")
	EProximaPlayerGait GetMovementGait() const { return MovementGait; }

	UFUNCTION(BlueprintPure, Category = "Locomotion")
	int32 GetCurrentDeckIndex() const { return FMath::Max(0, FMath::FloorToInt((GetActorLocation().Z + 50.0f) / 450.0f)); }

	UFUNCTION(BlueprintPure, Category = "Locomotion")
	FText GetCurrentDeckDisplayName() const;

	// Shared camera, interaction and player-shot origin; does not accept a client-supplied position.
	bool ResolveTrustedViewOrigin(FVector& OutOrigin) const;
	// Trusted server pre-activation check; never moves or repairs the pawn.
	bool HasSafeAuthoritativePlacement() const;
	// Trusted teleport callers must check the exact destination capsule pose before moving.
	bool HasSafeAuthoritativePlacementAt(const FVector& CapsuleCenter, const FQuat& CapsuleRotation) const;
	// Local modal input takeover cancels held sprint through ordinary movement prediction.
	void CancelHeldRunInput();

	// Trusted server-side callers may use these directly. Player input travels in saved movement moves.
	bool SetMovementStanceOnServer(EProximaPlayerStance NewStance);
	bool SetMovementGaitOnServer(EProximaPlayerGait NewGait);

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	UProximaInteractionComponent* GetInteractionComponent() const { return InteractionComponent; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	UProximaHealthComponent* GetHealthComponent() const { return HealthComponent; }

	UFUNCTION(BlueprintPure, Category = "Inventory")
	UProximaInventoryComponent* GetInventoryComponent() const { return InventoryComponent; }
	UProximaInventoryContainerComponent* GetRaidInventoryDestination() const { return RaidInventoryDestination; }

	bool InitializeRaidInventoryOnServer(const FGuid& RaidId, int32 MaxItemSlots);

	UFUNCTION(BlueprintPure, Category = "Weapons")
	UProximaWeaponComponent* GetWeaponComponent() const { return WeaponComponent; }

	UFUNCTION(BlueprintPure, Category = "Weapons")
	int32 GetReserveAmmoCount() const;

	UFUNCTION(BlueprintPure, Category = "Medical")
	int32 GetMedicalPatchCount() const;

	UFUNCTION(BlueprintPure, Category = "Utility")
	bool IsHandlampActive() const { return bHandlampActive; }

	UFUNCTION(BlueprintCallable, Category = "Utility")
	void ToggleHandlamp();

	UFUNCTION(BlueprintPure, Category = "Weapons|Viewmodel")
	UStaticMeshComponent* GetFirstPersonWeaponMesh() const { return FirstPersonWeaponMesh; }

	UFUNCTION(BlueprintPure, Category = "Utility")
	USpotLightComponent* GetHandlampLight() const { return HandlampLight; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Threat")
	UProximaThreatWarningComponent* GetThreatWarningComponent() const { return ThreatWarningComponent; }

	// The server caller must provide an identity issued by the approved participant authority.
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Raid")
	bool BindRaidParticipantIdentity(const FProximaParticipantId& ParticipantId);

	// Trusted server setup: pass the existing equipment and shot policies; both remain mandatory.
	bool InstallRaidWeaponPolicies(const FGuid& RaidId, const FGuid& WeaponId, FProximaWeaponEligibilityCheck WeaponPolicy,
		FProximaHitscanShotValidator ShotPolicy);
	FProximaHitscanShotValidator MakeRaidShotValidator();

protected:
	virtual void BeginPlay() override;
	virtual void PostInitializeComponents() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnRep_Controller() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> FirstPersonCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapons|Viewmodel")
	TObjectPtr<UStaticMeshComponent> FirstPersonWeaponMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapons|Viewmodel")
	TObjectPtr<UPointLightComponent> MuzzleFlashLight;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Utility")
	TObjectPtr<USpotLightComponent> HandlampLight;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction")
	TObjectPtr<UProximaInteractionComponent> InteractionComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Combat")
	TObjectPtr<UProximaHealthComponent> HealthComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory")
	TObjectPtr<UProximaInventoryComponent> InventoryComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Inventory")
	TObjectPtr<UProximaInventoryContainerComponent> RaidInventoryDestination;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapons")
	TObjectPtr<UProximaWeaponComponent> WeaponComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Threat")
	TObjectPtr<UProximaThreatWarningComponent> ThreatWarningComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Raid")
	TObjectPtr<UProximaExtractionComponent> ExtractionComponent;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UProximaInputConfig> InputConfig;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Speed", meta = (ClampMin = "1.0", ClampMax = "1200.0"))
	float WalkSpeed = 300.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Speed", meta = (ClampMin = "1.0", ClampMax = "1200.0"))
	float RunSpeed = 600.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Speed", meta = (ClampMin = "1.0", ClampMax = "1200.0"))
	float CrouchSpeed = 180.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Speed", meta = (ClampMin = "1.0", ClampMax = "1200.0"))
	float CrawlSpeed = 100.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Capsule", meta = (ClampMin = "30.0", ClampMax = "100.0"))
	float CrouchedCapsuleHalfHeight = 60.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Capsule", meta = (ClampMin = "30.0", ClampMax = "60.0"))
	float ProneCapsuleRadius = 32.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Locomotion|Capsule", meta = (ClampMin = "32.0", ClampMax = "70.0"))
	float ProneCapsuleHalfHeight = 36.0f;

	void Move(const FInputActionValue& Value);
	void Look(const FInputActionValue& Value);
	void RequestInteraction();
	void RequestFire();
	void RequestReload();
	void RequestGamepadFaceLeft();
	void RequestRun();
	void RequestWalk();
	void RequestCrouchToggle();
	void RequestProneToggle();
	void RequestStand();
	void RequestUseMedicalItem();
	void RequestToggleHandlamp();

	UFUNCTION(Server, Reliable)
	void ServerRequestUseMedicalItem();

	UFUNCTION()
	void HandleWeaponActionResolved(FGuid RequestId, FName Result);

	UFUNCTION()
	void HandleEliminated(AActor* DamageSource);

	UFUNCTION()
	void OnRep_MovementStance();

	UFUNCTION()
	void OnRep_MovementGait();

private:
	friend class UProximaCharacterMovement;
	friend class FProximaMovementPredictionAutomationTest;
	friend class FProximaTrustedViewOriginAutomationTest;
	bool ApplyMovementIntent(EProximaPlayerStance Stance, EProximaPlayerGait Gait);
	void ApplyMovementCorrection(EProximaPlayerStance Stance, EProximaPlayerGait Gait);
	bool InstallNativeInputMappings();
	void RemoveNativeInputMappings();
	void NativeMoveForward(float Value);
	void NativeMoveRight(float Value);
	void NativeLookYaw(float Value);
	void NativeLookPitch(float Value);
	void NativeGamepadLookYaw(float Value);
	void NativeGamepadLookPitch(float Value);
	bool ResolveViewOriginAt(const FVector& CapsuleCenter, FVector& OutOrigin) const;
	bool IsViewPenetratingSolidWorldGeometry() const;
	float ResolveMouseSensitivity() const;
	void EnsureFirstPersonWeaponMeshLoaded();
	void UpdateFirstPersonWeaponPresentation(float DeltaTime);
	void ClearObstructedViewFade();
	void ApplyEliminationRestrictions();
	bool IsValidMovementRequestOwner() const;
	bool HasValidMovementSpeeds() const;
	bool CanFitCapsuleForStance(EProximaPlayerStance Stance) const;
	void ApplyMovementStance(EProximaPlayerStance Stance, bool bPreserveFeet);
	void ApplyMovementGait();
	TWeakObjectPtr<APlayerCameraManager> ObstructedViewFadeManager;
	bool IsRaidWeaponEligible(const AActor* Actor) const;
	bool IsRaidShotEligible(const FProximaAcceptedShot& Shot) const;
	bool HasActiveWeaponRaid() const;

	UPROPERTY(ReplicatedUsing = OnRep_MovementStance, BlueprintReadOnly, Category = "Locomotion", meta = (AllowPrivateAccess = "true"))
	EProximaPlayerStance MovementStance = EProximaPlayerStance::Standing;

	UPROPERTY(ReplicatedUsing = OnRep_MovementGait, BlueprintReadOnly, Category = "Locomotion", meta = (AllowPrivateAccess = "true"))
	EProximaPlayerGait MovementGait = EProximaPlayerGait::Walk;

	float StandingCapsuleRadius = 42.0f;
	float StandingCapsuleHalfHeight = 96.0f;
	FVector StandingMeshRelativeLocation = FVector::ZeroVector;

	FGuid WeaponPolicyRaidId;
	FGuid WeaponPolicyWeaponId;
	FProximaWeaponEligibilityCheck AdditionalWeaponPolicy;
	FProximaHitscanShotValidator AdditionalShotPolicy;
	TWeakObjectPtr<UInputComponent> BoundPlayerInputComponent;
	TWeakObjectPtr<UProximaInputConfig> BoundInputConfig;
	TWeakObjectPtr<UPlayerInput> NativePlayerInput;
	FName NativeForwardAxis;
	FName NativeRightAxis;
	bool bBoundNativeInput = false;
	bool bHandlampActive = false;
	bool bAttemptedWeaponMeshLoad = false;
	FName LoadedWeaponMeshDefinitionId;
	float WeaponRecoilOffset = 0.0f;
	float WeaponRecoilPitch = 0.0f;
	float WeaponReloadDipAlpha = 0.0f;
	float MuzzleFlashRemainingSeconds = 0.0f;
};
