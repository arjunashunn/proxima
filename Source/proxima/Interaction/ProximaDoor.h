#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Interaction/ProximaInteractable.h"
#include "ProximaDoor.generated.h"

class USceneComponent;
class UStaticMeshComponent;
class UBoxComponent;
class UNavModifierComponent;
class APawn;
class UStaticMesh;

UCLASS(Blueprintable)
class PROXIMA_API AProximaDoor : public AActor, public IProximaInteractable
{
	GENERATED_BODY()

public:
	AProximaDoor();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	bool IsOpen() const { return bIsOpen; }

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	bool IsLocked() const { return bLocked; }

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	USceneComponent* GetDoorHinge() const { return Hinge; }

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	UStaticMeshComponent* GetDoorFrameMesh() const { return DoorFrameMesh; }

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	UStaticMeshComponent* GetDoorLeafMesh() const { return DoorMesh; }

	UFUNCTION(BlueprintPure, Category = "Interaction|Door")
	UBoxComponent* GetLeafCollision() const { return LeafCollision; }

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Interaction|Door")
	bool ValidateDoorRuntimeBindingsOnServer(FString& OutFailure) const;

	// Server-only state mutation. Normal players reach this through the validated interaction component.
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Interaction|Door")
	bool SetDoorOpenOnServer(APawn* InteractingPawn, bool bOpen);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Interaction|Door")
	bool SetDoorLockedOnServer(bool bLocked);

	// Server-side interaction-result bookkeeping; never accepts a client claim.
	void ResetInteractionAttemptOnServer();
	bool WasLastInteractionObstructedOnServer() const;

	virtual FText GetInteractionPrompt_Implementation() const override;
	virtual bool CanInteract_Implementation(AActor* InteractingActor) const override;
	virtual bool Interact_Implementation(AActor* InteractingActor) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<USceneComponent> DoorRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<USceneComponent> Hinge;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UStaticMeshComponent> DoorFrameMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Assets")
	TObjectPtr<UStaticMesh> DoorFrameAsset;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UBoxComponent> FrameLeftCollision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UBoxComponent> FrameRightCollision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UBoxComponent> FrameHeaderCollision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UStaticMeshComponent> DoorMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Assets")
	TObjectPtr<UStaticMesh> DoorMeshAsset;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UBoxComponent> LeafCollision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	TObjectPtr<UNavModifierComponent> NavigationModifier;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Collision")
	FVector LeafCollisionCenter = FVector(0.0f, 148.0f, 198.0f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Collision", meta = (ClampMin = "1.0"))
	FVector LeafCollisionHalfExtent = FVector(4.0f, 148.0f, 198.0f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Collision", meta = (ClampMin = "0.25", ClampMax = "2.0", Units = "deg"))
	float MaxClearanceStepDegrees = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door|Collision", meta = (ClampMin = "1", ClampMax = "1000000"))
	int32 MaxClearanceInspectionCount = 50000;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	FRotator ClosedRelativeRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door", meta = (ClampMin = "1.0", ClampMax = "180.0"))
	float OpenYawDegrees = 90.0f;

	UPROPERTY(ReplicatedUsing = OnRep_DoorState, EditAnywhere, BlueprintReadOnly, Category = "Interaction|Door")
	bool bLocked = false;

	UPROPERTY(ReplicatedUsing = OnRep_DoorState, BlueprintReadOnly, Category = "Interaction|Door")
	bool bIsOpen = false;

	UFUNCTION()
	void OnRep_DoorState();

private:
	friend class FProximaDoorWorldObstructionTest;
	UFUNCTION(NetMulticast, Unreliable)
	void MulticastDoorAudio(bool bOpened);

	enum class EDoorClearance : uint8 { Clear, Obstructed, Invalid };
	EDoorClearance CheckMotionClearanceOnServer(bool bOpen) const;
	void ApplyDoorState();
	bool bLastInteractionObstructed = false;
};
