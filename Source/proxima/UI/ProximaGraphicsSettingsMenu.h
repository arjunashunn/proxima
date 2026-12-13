#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Player/ProximaPlayerSettingsSubsystem.h"
#include "ProximaGraphicsSettingsMenu.generated.h"

class APlayerController;
class AProximaRaidHUD;
class UCanvas;
class UInputComponent;

enum class EProximaGraphicsMenuRow : uint8
{
	VSync,
	FrameLimit,
	Quality,
	Apply,
	Count
};

// An edit buffer; it never applies or saves engine state.
struct PROXIMA_API FProximaGraphicsMenuState
{
	void Reset(const FProximaPlayerGraphicsSettings& Current);
	void Move(int32 Direction);
	void Adjust(int32 Direction);
	bool HasChanges() const;
	bool BuildRequest(const FProximaPlayerGraphicsSettings& Current, FProximaPlayerGraphicsSettings& OutRequest) const;

	EProximaGraphicsMenuRow Selected = EProximaGraphicsMenuRow::VSync;
	FProximaPlayerGraphicsSettings Original;
	FProximaPlayerGraphicsSettings Edited;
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
	bool IsOpen() const { return bOpen; }

private:
	friend class FProximaGraphicsMenuInputTest;
	friend class FProximaFrontendModeInputTest;

	void RefreshInput();
	void RemoveInput();
	void Toggle();
	void ToggleLoot();
	void Dismiss();
	void Close();
	bool RequestClose();
	void CancelDiscardConfirmation();
	void Up();
	void Down();
	void Left();
	void Right();
	void Accept();
	void CancelHeldRunInput() const;
	UProximaPlayerSettingsSubsystem* GetSettings() const;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> MenuInput;
	TWeakObjectPtr<APlayerController> InputOwner;
	FProximaGraphicsMenuState State;
	FText Feedback;
	bool bOpen = false;
	bool bAvailable = false;
	bool bDiscardConfirmationPending = false;
};
