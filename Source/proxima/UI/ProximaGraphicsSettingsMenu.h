#pragma once

#include "CoreMinimal.h"
#include "Audio/ProximaAudioSubsystem.h"
#include "Components/ActorComponent.h"
#include "Player/ProximaPlayerSettingsSubsystem.h"
#include "ProximaGraphicsSettingsMenu.generated.h"

class APlayerController;
class AProximaRaidHUD;
class UCanvas;
class UInputComponent;
class UProximaLocalizationSubsystem;

enum class EProximaGraphicsMenuRow : uint8
{
	VSync,
	FrameLimit,
	Quality,
	MasterVolume,
	UIVolume,
	WorldVolume,
	FieldOfView,
	MouseSensitivity,
	Captions,
	ColorblindMode,
	HighContrast,
	MenuTextSize,
	Language,
	Apply,
	Count
};

// An edit buffer; it never applies or saves engine state.
struct PROXIMA_API FProximaGraphicsMenuState
{
	void Reset(const FProximaPlayerGraphicsSettings& Current, int32 MenuTextScale = 100,
		const FProximaAudioSettings* Audio = nullptr, bool bHasGraphics = true,
		const FString& Language = FString(), const TArray<FString>& Languages = TArray<FString>(), bool bCaptions = false,
		int32 FieldOfView = 0, bool bCaptionSupported = true, int32 MouseSensitivity = 100,
		int32 Colorblind = 0, bool bHighContrast = false);
	void Move(int32 Direction);
	void Adjust(int32 Direction);
	bool HasChanges() const;
	bool HasGraphicsChanges() const;
	bool HasAudioChanges() const;
	bool HasLanguageChanges() const;
	bool CanMergeMenuTextScale(int32 Current) const;
	bool CanMergeCaptions(bool bCurrent) const;
	bool CanMergeColorblindMode(int32 Current) const;
	bool CanMergeHighContrast(bool bCurrent) const;
	bool CanMergeFieldOfView(int32 Current) const;
	bool CanMergeMouseSensitivity(int32 Current) const;
	bool CanMergeLanguage(const FString& Current) const;
	bool BuildAudioRequest(const FProximaAudioSettings& Current, FProximaAudioSettings& OutRequest) const;
	bool BuildRequest(const FProximaPlayerGraphicsSettings& Current, FProximaPlayerGraphicsSettings& OutRequest) const;

	EProximaGraphicsMenuRow Selected = EProximaGraphicsMenuRow::VSync;
	FProximaPlayerGraphicsSettings Original;
	FProximaPlayerGraphicsSettings Edited;
	int32 OriginalMenuTextScale = 100;
	int32 EditedMenuTextScale = 100;
	bool bGraphicsAvailable = true;
	bool bAudioAvailable = false;
	bool bOriginalCaptions = false;
	bool bEditedCaptions = false;
	bool bCaptionsAvailable = true;
	int32 OriginalColorblindMode = 0;
	int32 EditedColorblindMode = 0;
	bool bOriginalHighContrast = false;
	bool bEditedHighContrast = false;
	int32 OriginalFieldOfView = 0;
	int32 EditedFieldOfView = 0;
	int32 OriginalMouseSensitivity = 100;
	int32 EditedMouseSensitivity = 100;
	FProximaAudioSettings OriginalAudio;
	FProximaAudioSettings EditedAudio;
	TArray<FString> AvailableLanguages;
	FString OriginalLanguage;
	FString EditedLanguage;
};

UCLASS()
class PROXIMA_API UProximaGraphicsSettingsMenu : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaGraphicsSettingsMenu();
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	void Draw(AProximaRaidHUD& HUD, UCanvas& Canvas) const;
	void OpenFromMenu();
	void CloseFromMenu();
	bool RequestCloseFromMenu();
	void OnLootViewClosed();
	void OnPauseMenuStateChanged(bool bPaused);
	bool IsOpen() const { return bOpen; }

private:
	enum class EProximaSettingsHitKind : uint8
	{
		RowLeft,
		RowRight,
		RowToggle,
		RowSlider,
		RowBody,
		ApplyButton,
		ResetButton,
		CloseButton
	};

	struct FProximaSettingsHitRegion
	{
		FBox2D Bounds;
		EProximaSettingsHitKind Kind = EProximaSettingsHitKind::RowBody;
		EProximaGraphicsMenuRow Row = EProximaGraphicsMenuRow::VSync;
	};

	friend class FProximaGraphicsMenuInputTest;
	friend class FProximaFrontendModeInputTest;
	friend class FProximaUiMouseAndHoverTest;

	void RefreshInput();
	void RemoveInput();
	void Toggle();
	void ToggleLoot();
	void CycleVoice();
	void DismissEscape();
	void Dismiss();
	void PointerClick();
	bool HandleCanvasClick(const FVector2D& CanvasPos);
	void ResetPendingChanges();
	void Close();
	bool RequestClose();
	void CancelDiscardConfirmation();
	void Up();
	void Down();
	void Left();
	void Right();
	void ScrollUp();
	void ScrollDown();
	void Accept();
	void CancelHeldRunInput() const;
	UProximaPlayerSettingsSubsystem* GetSettings() const;
	UProximaAudioSubsystem* GetAudio() const;
	UProximaLocalizationSubsystem* GetLocalization() const;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> MenuInput;
	TWeakObjectPtr<APlayerController> InputOwner;
	FProximaGraphicsMenuState State;
	FText Feedback;
	mutable TArray<FProximaSettingsHitRegion> HitRegions;
	mutable FVector2D LastCanvasSize = FVector2D::ZeroVector;
	bool bOpen = false;
	bool bAvailable = false;
	bool bDiscardConfirmationPending = false;
	bool bPreviousMouseCursor = false;
	bool bSavedMouseCursor = false;
};
