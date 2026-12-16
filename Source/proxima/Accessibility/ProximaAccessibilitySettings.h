#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ProximaAccessibilitySettings.generated.h"

// Machine-wide settings, stored separately from engine graphics values.
UCLASS(Config=GameUserSettings)
class PROXIMA_API UProximaAccessibilitySettings : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Config)
	int32 MenuTextScalePercent = 100;

	UPROPERTY(Config)
	bool bCaptionsEnabled = false;

	// Zero preserves the camera's authored field of view.
	UPROPERTY(Config)
	int32 FieldOfViewDegrees = 0;

	UPROPERTY(Config)
	int32 MouseSensitivityPercent = 100;
};

namespace ProximaAccessibility
{
	PROXIMA_API bool IsValidMenuTextScale(int32 Percent);
	PROXIMA_API int32 ReadMenuTextScale();
	// Saves through UE's config API, which does not report disk-write failure.
	PROXIMA_API bool SaveMenuTextScale(int32 Percent);
	PROXIMA_API bool ReadCaptionsEnabled();
	PROXIMA_API bool SaveCaptionsEnabled(bool bEnabled);
	PROXIMA_API bool IsValidFieldOfView(int32 Degrees);
	PROXIMA_API int32 ReadFieldOfView();
	PROXIMA_API bool SaveFieldOfView(int32 Degrees);
	PROXIMA_API float ResolveFieldOfView(float CameraFOV, bool bLocalView, int32 Requested);
	PROXIMA_API bool IsValidMouseSensitivity(int32 Percent);
	PROXIMA_API int32 ReadMouseSensitivity();
	PROXIMA_API bool SaveMouseSensitivity(int32 Percent);
	PROXIMA_API float ResolveMouseSensitivity(int32 Percent);
}
