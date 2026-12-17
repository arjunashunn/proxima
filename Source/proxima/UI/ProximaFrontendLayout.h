#pragma once

#include "CoreMinimal.h"

class AHUD;
class UCanvas;
class UFont;
class UProximaFrontendIconRegistry;
class UTexture2D;
struct FProximaFrontendProfile;

enum class EProximaFrontendHitAction : uint8
{
	MainOption,
	HubTab,
	Back,
	Slot,
	SlotClear,
	EquipSelected,
	StashItem,
	StashPrevious,
	StashNext,
	Refresh,
	Save,
	MissionPrevious,
	MissionNext,
	ObjectivePrevious,
	ObjectiveNext,
	MissionAccept,
	MissionRetry,
	RaidOption,
	RaidLaunch,
	SectorTierFilter,
	InsuranceToggle,
	InsuranceClaim,
	MatchmakingToggle,
	CommerceSubTab,
	TraderVendorSelect,
	TraderCategory,
	TraderItem,
	TraderBuy,
	TraderSell,
	TraderPrevPage,
	TraderNextPage,
	MarketListing,
	MarketBuy,
	MarketListStash,
	MarketCancel,
	MarketPrevPage,
	MarketNextPage,
	HideoutSubTab,
	HideoutStation,
	HideoutUpgrade,
	CraftStationFilter,
	CraftRecipe,
	CraftExecute,
	CraftPrevPage,
	CraftNextPage,
	FactionsSubTab,
	QuestTierFilter,
	QuestEntry,
	QuestAccept,
	QuestClaim,
	QuestPrevPage,
	QuestNextPage,
	FactionEntry,
	VoiceCycleChannel,
	VoiceTogglePtt,
	SocialAddFriend,
	SocialCreateGuild,
	SocialPreviousTab,
	SocialNextTab,
	SocialPreviousEntry,
	SocialNextEntry,
	SocialAccept,
	SocialRetry,
	ReturnToTitle,
	ExitWhileWaiting
};

struct FProximaFrontendHitRegion
{
	FBox2D Bounds;
	EProximaFrontendHitAction Action = EProximaFrontendHitAction::Back;
	int32 Index = INDEX_NONE;
};

struct FProximaFrontendLayout
{
	static constexpr int32 StashPageSize = 6;
	static constexpr int32 ObjectivePageSize = 3;
	TArray<FProximaFrontendHitRegion> HitRegions;
	FBox2D PreviewViewportBounds = FBox2D(ForceInit);
	FVector2D CanvasSize = FVector2D::ZeroVector;
	int32 PageTag = INDEX_NONE;
	int32 ModeTag = INDEX_NONE;
	void Reset();
	void Add(const FBox2D& Bounds, EProximaFrontendHitAction Action, int32 Index = INDEX_NONE);
	const FProximaFrontendHitRegion* HitTest(const FVector2D& Point) const;
	bool IsCurrent(int32 Page, int32 Mode) const;
	static bool ViewportToCanvas(const FVector2D& Mouse, const FVector2D& Viewport,
		const FVector2D& Origin, const FVector2D& PlayerSize, const FVector2D& Canvas, FVector2D& Out);
	static void DrawShell(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		bool bTranslucentOverlay = false, UTexture2D* EmblemTexture = nullptr);
	static void DrawSelectedItem(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
		int32 SelectedSlot, int32 SelectedItem);
	void DrawInventory(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
		int32 SelectedSlot, int32 SelectedItem, int32 StashOffset, bool bPending);
};
