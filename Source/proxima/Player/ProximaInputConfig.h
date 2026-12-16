#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "ProximaInputConfig.generated.h"

class UInputAction;
class UInputMappingContext;

UCLASS(BlueprintType)
class PROXIMA_API UProximaInputConfig : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputMappingContext> MappingContext;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> MoveAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> LookAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> InteractAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> FireAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input")
	TObjectPtr<UInputAction> ReloadAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Locomotion")
	TObjectPtr<UInputAction> RunAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Locomotion")
	TObjectPtr<UInputAction> WalkAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Locomotion")
	TObjectPtr<UInputAction> CrouchAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Locomotion")
	TObjectPtr<UInputAction> ProneAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Locomotion")
	TObjectPtr<UInputAction> StandAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Utility")
	TObjectPtr<UInputAction> UseMedicalAction;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Input|Utility")
	TObjectPtr<UInputAction> ToggleHandlampAction;
};
