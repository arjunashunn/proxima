#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaPlayerSettingsSubsystem.generated.h"

class UGameUserSettings;

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaPlayerGraphicsSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Settings")
	bool bVSync = false;

	// Zero disables the limit; enabled limits must be at least one frame per second.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Settings")
	float FrameRateLimit = 0.0f;

	// -1 leaves custom quality levels unchanged; 0-4 select an engine preset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Settings")
	int32 OverallQuality = -1;

	// Read-only snapshot for conflict detection, not a request to change individual levels.
	UPROPERTY()
	TArray<int32> QualityLevels;

	UPROPERTY()
	float ResolutionQuality = 0.0f;
};

namespace ProximaPlayerSettings
{
	inline constexpr float DefaultMouseSensitivity = 1.0f;
	inline constexpr float MinMouseSensitivity = 0.1f;
	inline constexpr float MaxMouseSensitivity = 5.0f;

	PROXIMA_API FProximaPlayerGraphicsSettings Read(const UGameUserSettings& Settings);
	// Validates the entire request before mutating Settings; does not apply or save it.
	PROXIMA_API bool Stage(UGameUserSettings& Settings, const FProximaPlayerGraphicsSettings& Requested);
	PROXIMA_API float ReadMouseSensitivity();
	PROXIMA_API bool SaveMouseSensitivity(float InSensitivity, float& OutClamped);
}

/**
 * Local, machine-wide graphics and control preferences backed by the engine's user settings.
 * The return value from ApplyAndSave means accepted, not verified persistence.
 */
UCLASS()
class PROXIMA_API UProximaPlayerSettingsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	UFUNCTION(BlueprintCallable, Category = "Proxima|Settings")
	bool ReadGraphicsSettings(FProximaPlayerGraphicsSettings& OutSettings) const;

	UFUNCTION(BlueprintCallable, Category = "Proxima|Settings")
	bool ApplyAndSaveGraphicsSettings(const FProximaPlayerGraphicsSettings& Requested);

	UFUNCTION(BlueprintPure, Category = "Proxima|Settings")
	float GetMouseSensitivity() const { return MouseSensitivity; }

	UFUNCTION(BlueprintCallable, Category = "Proxima|Settings")
	bool SetMouseSensitivity(float InSensitivity);

private:
	UGameUserSettings* GetLocalSettings() const;
	float MouseSensitivity = ProximaPlayerSettings::DefaultMouseSensitivity;
};
