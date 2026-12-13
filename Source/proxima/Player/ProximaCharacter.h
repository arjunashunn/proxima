#pragma once

#include "CoreMinimal.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Core/ProximaTypes.h"
#include "InputActionValue.h"
#include "GameFramework/Character.h"
#include "ProximaCharacter.generated.h"

class UCameraComponent;
class UProximaExtractionComponent;
class UProximaHealthComponent;
class UProximaInteractionComponent;
class UProximaInputConfig;
class UProximaInventoryComponent;
class UProximaInventoryContainerComponent;
class UProximaThreatWarningComponent;
class UProximaWeaponComponent;
class UPlayerInput;

UCLASS()
class PROXIMA_API AProximaCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AProximaCharacter();
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void UnPossessed() override;
	virtual void Restart() override;
	virtual bool IsMoveInputIgnored() const override;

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
	virtual void PostInitializeComponents() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnRep_Controller() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> FirstPersonCamera;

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

	void Move(const FInputActionValue& Value);
	void Look(const FInputActionValue& Value);
	void RequestInteraction();
	void RequestFire();
	void RequestReload();

	UFUNCTION()
	void HandleEliminated(AActor* DamageSource);

private:
	bool InstallNativeInputMappings();
	void RemoveNativeInputMappings();
	void NativeMoveForward(float Value);
	void NativeMoveRight(float Value);
	void NativeLookYaw(float Value);
	void NativeLookPitch(float Value);
	void ApplyEliminationRestrictions();
	bool IsRaidWeaponEligible(const AActor* Actor) const;
	bool IsRaidShotEligible(const FProximaAcceptedShot& Shot) const;
	bool HasActiveWeaponRaid() const;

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
};
