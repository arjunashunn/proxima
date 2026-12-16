#include "Accessibility/ProximaAccessibilitySettings.h"

#include "Misc/ConfigCacheIni.h"

namespace
{
	UProximaAccessibilitySettings* GetSettings()
	{
		UProximaAccessibilitySettings* Settings = GetMutableDefault<UProximaAccessibilitySettings>();
		static bool bLoaded = false;
		if (!bLoaded && GConfig && !GGameUserSettingsIni.IsEmpty())
		{
			Settings->LoadConfig(Settings->GetClass(), *GGameUserSettingsIni);
			bLoaded = true;
		}
		return Settings;
	}
}

bool ProximaAccessibility::IsValidMenuTextScale(int32 Percent)
{
	return Percent == 100 || Percent == 125 || Percent == 150 || Percent == 200;
}

int32 ProximaAccessibility::ReadMenuTextScale()
{
	const int32 Value = GetSettings()->MenuTextScalePercent;
	return IsValidMenuTextScale(Value) ? Value : 100;
}

bool ProximaAccessibility::SaveMenuTextScale(int32 Percent)
{
	if (!IsValidMenuTextScale(Percent) || IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty())
	{
		return false;
	}
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->MenuTextScalePercent = Percent;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

bool ProximaAccessibility::ReadCaptionsEnabled()
{
	return GetSettings()->bCaptionsEnabled;
}

bool ProximaAccessibility::SaveCaptionsEnabled(bool bEnabled)
{
	if (IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty()) { return false; }
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->bCaptionsEnabled = bEnabled;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

bool ProximaAccessibility::IsValidFieldOfView(int32 Degrees)
{
	return Degrees == 0 || Degrees == 75 || Degrees == 90 || Degrees == 100 || Degrees == 110;
}

int32 ProximaAccessibility::ReadFieldOfView()
{
	const int32 Degrees = GetSettings()->FieldOfViewDegrees;
	return IsValidFieldOfView(Degrees) ? Degrees : 0;
}

bool ProximaAccessibility::SaveFieldOfView(int32 Degrees)
{
	if (!IsValidFieldOfView(Degrees) || IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty()) { return false; }
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->FieldOfViewDegrees = Degrees;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

float ProximaAccessibility::ResolveFieldOfView(float CameraFOV, bool bLocalView, int32 Requested)
{
	return bLocalView && Requested != 0 && IsValidFieldOfView(Requested) ? static_cast<float>(Requested) : CameraFOV;
}

bool ProximaAccessibility::IsValidMouseSensitivity(int32 Percent)
{
	return Percent == 25 || Percent == 50 || Percent == 75 || Percent == 100 ||
		Percent == 125 || Percent == 150 || Percent == 200;
}

int32 ProximaAccessibility::ReadMouseSensitivity()
{
	const int32 Percent = GetSettings()->MouseSensitivityPercent;
	return IsValidMouseSensitivity(Percent) ? Percent : 100;
}

bool ProximaAccessibility::SaveMouseSensitivity(int32 Percent)
{
	if (!IsValidMouseSensitivity(Percent) || IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty())
	{
		return false;
	}
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->MouseSensitivityPercent = Percent;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

float ProximaAccessibility::ResolveMouseSensitivity(int32 Percent)
{
	const int32 SafePercent = IsValidMouseSensitivity(Percent) ? Percent : 100;
	return 0.07f * (static_cast<float>(SafePercent) / 100.0f);
}
