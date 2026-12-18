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

struct PROXIMA_API FProximaFrontendLayout
{
	static constexpr int32 StashPageSize = 6;
	static constexpr int32 ObjectivePageSize = 3;
	TArray<FProximaFrontendHitRegion> HitRegions;
	FBox2D PreviewViewportBounds = FBox2D(ForceInit);
	FVector2D CanvasSize = FVector2D::ZeroVector;
	FVector2D LastCanvasMousePos = FVector2D(-1.0, -1.0);
	bool bHasCanvasMousePos = false;
	int32 PageTag = INDEX_NONE;
	int32 ModeTag = INDEX_NONE;
	void Reset();
	void SetMousePosition(const FVector2D& CanvasPos);
	void ClearMousePosition();
	bool IsHovered(const FBox2D& Bounds) const;
	bool IsHoveredRect(float X, float Y, float W, float H) const;
	void Add(const FBox2D& Bounds, EProximaFrontendHitAction Action, int32 Index = INDEX_NONE);
	const FProximaFrontendHitRegion* HitTest(const FVector2D& Point) const;
	bool IsCurrent(int32 Page, int32 Mode) const;
	static bool ViewportToCanvas(const FVector2D& Mouse, const FVector2D& Viewport,
		const FVector2D& Origin, const FVector2D& PlayerSize, const FVector2D& Canvas, FVector2D& Out);

	// Helios Arc glassmorphism reusable widget helpers
	static void DrawHeliosPanel(AHUD& HUD, float X, float Y, float W, float H,
		const FLinearColor& BgColor, const FLinearColor& BorderColor,
		const FLinearColor& AccentTopColor, bool bCornerTicks = true);
	static void DrawHeliosButton(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
		const FString& Label, float Scale, bool bSelected, bool bHovered,
		bool bPrimaryCta = false, bool bEnabled = true, bool bCenterText = false);
	static void DrawHeliosSelector(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
		const FString& Label, const FString& ValueText, float Scale, bool bSelected,
		bool bHovered, int32 HoverSide, FBox2D& OutLeftHit, FBox2D& OutRightHit, bool bEnabled = true);
	static void DrawHeliosToggle(AHUD& HUD, UFont& Font, float X, float Y, float W, float H,
		const FString& Label, bool bOn, float Scale, bool bSelected, bool bHovered,
		FBox2D& OutToggleHit, bool bEnabled = true);
	static void DrawAspectFitItemIcon(AHUD& HUD, UFont& Font, UTexture2D* Icon,
		const FString& DefinitionId, const FString& CategoryHint,
		float X, float Y, float BoxW, float BoxH);

	static void DrawShell(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		bool bTranslucentOverlay = false, UTexture2D* EmblemTexture = nullptr);
	static void DrawSelectedItem(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
		int32 SelectedSlot, int32 SelectedItem);
	void DrawInventory(AHUD& HUD, UCanvas& Canvas, UFont& Font, float Scale,
		const FProximaFrontendProfile& Profile, const UProximaFrontendIconRegistry* Icons,
		int32 SelectedSlot, int32 SelectedItem, int32 StashOffset, bool bPending);
};
