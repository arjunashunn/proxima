#pragma once

#include "CoreMinimal.h"
#include "UI/ProximaFrontendData.h"
#include "UI/ProximaMissionRetry.h"

class AProximaGameState;
struct FProximaRaidResult;

enum class EProximaPrimaryMenuPage : uint8
{
	Main,
	CharacterLoadout,
	MissionProviders,
	RaidSelection,
	Social,
	TradersMarketplace,
	HideoutCrafting,
	Loading
};

enum class EProximaPrimaryMenuAction : uint8
{
	None,
	CharacterLoadout,
	MissionProviders,
	RaidSelection,
	TradersMarketplace,
	HideoutCrafting,
	OpenGraphicsSettings,
	Exit,
	Social
};

enum class EProximaDiscardAction : uint8
{
	None,
	Back,
	Refresh
};

struct PROXIMA_API FProximaDiscardConfirmation
{
	bool Confirm(EProximaDiscardAction Action, bool bHasEdits);
	void Reset() { Pending = EProximaDiscardAction::None; }
	EProximaDiscardAction Pending = EProximaDiscardAction::None;
};

struct PROXIMA_API FProximaPrimaryMenuState
{
	static constexpr int32 MainOptionCount = 8;
	static constexpr int32 HubTabCount = 7;

	void Move(int32 Direction, int32 OptionCount = MainOptionCount);
	EProximaPrimaryMenuAction Confirm();
	void Back();
	int32 GetActiveHubTab() const;
	EProximaPrimaryMenuAction SelectHubTab(int32 TabIndex);

	EProximaPrimaryMenuPage Page = EProximaPrimaryMenuPage::Main;
	int32 SelectedOption = 0;
};

struct PROXIMA_API FProximaFrontendTerminalView
{
	bool bVisible = false;
	bool bRejected = false;
	FString Title;
	FString Status;
	FString Outcome;
	FString ItemDetails;

	static FProximaFrontendTerminalView FromState(const AProximaGameState* State, const FProximaRaidResult* PlayerResult = nullptr);
};

struct PROXIMA_API FProximaFrontendViewModel
{
	FProximaPrimaryMenuState PrimaryMenuState;
	FProximaDiscardConfirmation DiscardConfirmation;
	FString PrimaryMenuFeedback;
	FString CatalogStatus;
	FProximaFrontendProfile FrontendProfile;
	FProximaFrontendMissions FrontendMissions;
	FProximaFrontendRaidMapChoices FrontendRaidMaps;
	FProximaFrontendSecurityStatus SecurityStatus;
	FProximaMissionRetry PendingMissionRetry;
	bool bFrontendDataAvailable = false;
	bool bFrontendRaidMapsAvailable = false;
	bool bFrontendRequestPending = false;
	bool bFrontendProfileEdited = false;
	bool bFrontendReturnTravelPending = false;
	bool bFrontendTravelFailureObserved = false;
	bool bWaitingExitConfirmation = false;
	bool bWasAdmissionPending = false;
	bool bMissionViewStale = false;
	bool bMissionAcceptanceNeedsRefresh = false;
	bool bMissionRetryDispatch = false;
	uint64 FrontendRequestGeneration = 0;
	int32 FrontendItemOffset = 0;
	int32 SelectedStashItem = INDEX_NONE;
	int32 FrontendObjectiveOffset = 0;
	TArray<FProximaFrontendSlot> ConfirmedSlots;

	void ClearData();
	void ApplyDataResponse(const FProximaGameApiResponse& Response, bool bProfile, bool bPreserveEditsOnFailure = false);
	void BeginRequest(const FString& Feedback);
	bool IsCurrentRequest(uint64 Generation, bool bVisible) const;
	void HandleDispatchFailure(bool bQueued, uint64 Generation, const FString& Feedback);
	void FinishRaidTravelDispatch(bool bAccepted);
	void FinishReturnTravelDispatch(bool bAccepted);
	static FString MissionAcceptanceFailure(const FProximaGameApiResponse& Response);
	static FString MissionReceiptText(const FProximaMissionReceipt& Receipt);
	bool ApplySecurityResponse(const FProximaGameApiResponse& Response, uint64 Generation,
		const FString& AccountId, bool bVisible);
	bool CanAcceptSelectedMission() const;
	bool CanRetryMissionAcceptance() const;
	bool PrepareMissionRetry();
	void AdjustSlot(int32 Direction);
	void SelectStashItem(int32 ItemIndex);
	void AssignStashItem(int32 ItemIndex);
	void ClearSelectedSlot();
	void UpdateLoadoutEdited();
};
