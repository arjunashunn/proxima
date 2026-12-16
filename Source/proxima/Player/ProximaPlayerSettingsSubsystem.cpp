#include "Player/ProximaPlayerSettingsSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
	const TCHAR* ControlsSettingsSection = TEXT("Proxima.Controls");
	const TCHAR* MouseSensitivityKey = TEXT("MouseSensitivity");
}

float ProximaPlayerSettings::ReadMouseSensitivity()
{
	float Loaded = DefaultMouseSensitivity;
	if (GConfig && GConfig->GetFloat(ControlsSettingsSection, MouseSensitivityKey, Loaded, GGameUserSettingsIni) &&
		FMath::IsFinite(Loaded))
	{
		return FMath::Clamp(Loaded, MinMouseSensitivity, MaxMouseSensitivity);
	}
	return DefaultMouseSensitivity;
}

bool ProximaPlayerSettings::SaveMouseSensitivity(const float InSensitivity, float& OutClamped)
{
	if (!FMath::IsFinite(InSensitivity))
	{
		return false;
	}
	OutClamped = FMath::Clamp(InSensitivity, MinMouseSensitivity, MaxMouseSensitivity);
	if (GConfig)
	{
		GConfig->SetFloat(ControlsSettingsSection, MouseSensitivityKey, OutClamped, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	return true;
}

FProximaPlayerGraphicsSettings ProximaPlayerSettings::Read(const UGameUserSettings& Settings)
{
	FProximaPlayerGraphicsSettings Result;
	Result.bVSync = Settings.IsVSyncEnabled();
	Result.FrameRateLimit = Settings.GetFrameRateLimit();
	Result.OverallQuality = Settings.GetOverallScalabilityLevel();
	Result.QualityLevels = {
		Settings.GetViewDistanceQuality(), Settings.GetAntiAliasingQuality(), Settings.GetShadowQuality(),
		Settings.GetGlobalIlluminationQuality(), Settings.GetReflectionQuality(), Settings.GetPostProcessingQuality(),
		Settings.GetTextureQuality(), Settings.GetVisualEffectQuality(), Settings.GetFoliageQuality(),
		Settings.GetShadingQuality(), Settings.GetLandscapeQuality()
	};
	float Normalized = 0.0f;
	float MinScale = 0.0f;
	float MaxScale = 0.0f;
	Settings.GetResolutionScaleInformationEx(Normalized, Result.ResolutionQuality, MinScale, MaxScale);
	return Result;
}

bool ProximaPlayerSettings::Stage(UGameUserSettings& Settings, const FProximaPlayerGraphicsSettings& Requested)
{
	// UE's tick limiter waits for 1 / FPS; reject caps that can stall a frame for over a second.
	if (!FMath::IsFinite(Requested.FrameRateLimit) ||
		(Requested.FrameRateLimit != 0.0f && Requested.FrameRateLimit < 1.0f) ||
		Requested.OverallQuality < -1 || Requested.OverallQuality > 4)
	{
		return false;
	}

	Settings.SetVSyncEnabled(Requested.bVSync);
	Settings.SetFrameRateLimit(Requested.FrameRateLimit);
	if (Requested.OverallQuality >= 0)
	{
		Settings.SetOverallScalabilityLevel(Requested.OverallQuality);
	}
	return true;
}

bool UProximaPlayerSettingsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

void UProximaPlayerSettingsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	MouseSensitivity = ProximaPlayerSettings::ReadMouseSensitivity();
}

bool UProximaPlayerSettingsSubsystem::SetMouseSensitivity(const float InSensitivity)
{
	float Clamped = MouseSensitivity;
	if (!ProximaPlayerSettings::SaveMouseSensitivity(InSensitivity, Clamped))
	{
		return false;
	}
	MouseSensitivity = Clamped;
	return true;
}

UGameUserSettings* UProximaPlayerSettingsSubsystem::GetLocalSettings() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	return !IsRunningDedicatedServer() && GameInstance && GameInstance->GetFirstGamePlayer() && GEngine && GEngine->IsInitialized()
		? GEngine->GetGameUserSettings() : nullptr;
}

bool UProximaPlayerSettingsSubsystem::ReadGraphicsSettings(FProximaPlayerGraphicsSettings& OutSettings) const
{
	const UGameUserSettings* Settings = GetLocalSettings();
	if (!Settings)
	{
		return false;
	}
	OutSettings = ProximaPlayerSettings::Read(*Settings);
	return true;
}

bool UProximaPlayerSettingsSubsystem::ApplyAndSaveGraphicsSettings(const FProximaPlayerGraphicsSettings& Requested)
{
	UGameUserSettings* Settings = GetLocalSettings();
	if (!Settings || !ProximaPlayerSettings::Stage(*Settings, Requested))
	{
		return false;
	}
	Settings->ApplyNonResolutionSettings();
	Settings->SaveSettings();
	return true;
}
