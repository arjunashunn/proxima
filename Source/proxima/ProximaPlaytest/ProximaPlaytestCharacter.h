#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "ProximaPlaytestCharacter.generated.h"

class UCameraComponent;
class USpringArmComponent;
class UStaticMeshComponent;

UCLASS()
class PROXIMA_API AProximaPlaytestCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AProximaPlaytestCharacter();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

private:
	void LookYaw(float Value);
	void LookPitch(float Value);
	void StartJump();
	void EndJump();

	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<USpringArmComponent> CameraBoom;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UCameraComponent> Camera;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UStaticMeshComponent> PlaceholderBody;
	UPROPERTY(VisibleAnywhere, Category = "Playtest")
	TObjectPtr<UStaticMeshComponent> PlaceholderHead;
};
