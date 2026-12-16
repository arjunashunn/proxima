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

bool ProximaAccessibility::IsValidColorblindMode(int32 Mode)
{
	return Mode >= 0 && Mode <= 3;
}

int32 ProximaAccessibility::ReadColorblindMode()
{
	const int32 Mode = GetSettings()->ColorblindMode;
	return IsValidColorblindMode(Mode) ? Mode : 0;
}

bool ProximaAccessibility::SaveColorblindMode(int32 Mode)
{
	if (!IsValidColorblindMode(Mode) || IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty())
	{
		return false;
	}
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->ColorblindMode = Mode;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

bool ProximaAccessibility::ReadHighContrastUI()
{
	return GetSettings()->bHighContrastUI;
}

bool ProximaAccessibility::SaveHighContrastUI(bool bEnabled)
{
	if (IsRunningDedicatedServer() || !GConfig || GGameUserSettingsIni.IsEmpty())
	{
		return false;
	}
	UProximaAccessibilitySettings* Settings = GetSettings();
	Settings->bHighContrastUI = bEnabled;
	Settings->SaveConfig(CPF_Config, *GGameUserSettingsIni);
	return true;
}

void ProximaAccessibility::ResolveSemanticColors(int32 ColorblindMode, bool bHighContrast,
	FLinearColor& OutPrimary, FLinearColor& OutAccent, FLinearColor& OutCyan,
	FLinearColor& OutEmerald, FLinearColor& OutDanger)
{
	OutPrimary = bHighContrast ? FLinearColor(1.0f, 1.0f, 1.0f, 1.0f) : FLinearColor(0.92f, 0.96f, 0.96f, 1.0f);
	OutAccent = FLinearColor(0.95f, 0.63f, 0.24f, 1.0f);
	OutCyan = FLinearColor(0.32f, 0.78f, 0.90f, 1.0f);
	OutEmerald = FLinearColor(0.24f, 0.86f, 0.60f, 1.0f);
	OutDanger = FLinearColor(0.94f, 0.26f, 0.22f, 1.0f);

	switch (IsValidColorblindMode(ColorblindMode) ? ColorblindMode : 0)
	{
	case 1: // Deuteranopia (blue/yellow high-separation palette)
		OutAccent = FLinearColor(0.98f, 0.82f, 0.22f, 1.0f);
		OutCyan = FLinearColor(0.30f, 0.74f, 0.98f, 1.0f);
		OutEmerald = FLinearColor(0.36f, 0.86f, 0.98f, 1.0f);
		OutDanger = FLinearColor(0.96f, 0.42f, 0.14f, 1.0f);
		break;
	case 2: // Protanopia (vivid amber/blue/magenta separation)
		OutAccent = FLinearColor(0.98f, 0.84f, 0.28f, 1.0f);
		OutCyan = FLinearColor(0.36f, 0.76f, 1.0f, 1.0f);
		OutEmerald = FLinearColor(0.45f, 0.88f, 1.0f, 1.0f);
		OutDanger = FLinearColor(0.96f, 0.48f, 0.74f, 1.0f);
		break;
	case 3: // Tritanopia (red/cyan high-separation)
		OutAccent = FLinearColor(0.98f, 0.56f, 0.48f, 1.0f);
		OutCyan = FLinearColor(0.26f, 0.90f, 0.88f, 1.0f);
		OutEmerald = FLinearColor(0.30f, 0.94f, 0.84f, 1.0f);
		OutDanger = FLinearColor(0.98f, 0.22f, 0.34f, 1.0f);
		break;
	default:
		break;
	}
	if (bHighContrast)
	{
		OutAccent = OutAccent * 1.08f;
		OutAccent.A = 1.0f;
		OutCyan = OutCyan * 1.08f;
		OutCyan.A = 1.0f;
	}
}
