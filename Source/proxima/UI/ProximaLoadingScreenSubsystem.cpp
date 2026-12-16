#include "UI/ProximaLoadingScreenSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "MoviePlayer.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "Styling/CoreStyle.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProximaLoadingScreen"

FProximaLoadingScreenBriefing FProximaLoadingScreenBriefing::ForDestinationPackage(const FString& DestinationPackage)
{
	FProximaLoadingScreenBriefing Info;
	Info.ControlsHint = TEXT("WASD Move  |  Shift Sprint  |  C Crouch  |  Z Prone  |  E Interact  |  LMB Fire  |  R Reload  |  Tab Loot  |  Esc Pause");

	FName MapId = NAME_None;
	if (UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(DestinationPackage, MapId))
	{
		if (MapId == FName(TEXT("ship_maintenance_bay")))
		{
			Info.SectorTitle = TEXT("MAINTENANCE BAY — DECK 04");
			Info.BriefingLine = TEXT("Pressurized repair yard and parcel station. Security watch active; Iven Daro holds the dispatch post.");
			return Info;
		}
		if (MapId == FName(TEXT("ship_transit_concourse")))
		{
			Info.SectorTitle = TEXT("TRANSIT CONCOURSE — DECK 02");
			Info.BriefingLine = TEXT("Inter-deck passenger corridor and dispatch lockers. Long sightlines with armed concourse watch.");
			return Info;
		}
		if (MapId == FName(TEXT("ship_reclamation_plant")))
		{
			Info.SectorTitle = TEXT("RECLAMATION PLANT — DECK 06");
			Info.BriefingLine = TEXT("Air-loop filtration bays and lithium recovery racks. Tight industrial cover and dense salvage.");
			return Info;
		}
	}

	Info.SectorTitle = TEXT("SHIPBOARD SECTOR TRANSIT");
	Info.BriefingLine = TEXT("Pressurizing inter-deck transfer corridor aboard Generation Ship Proxima.");
	return Info;
}

bool FProximaLoadingScreenIntent::Arm(UWorld* World, const FString& Destination)
{
	Reset();
	if (!IsValid(World) || !FPackageName::IsValidLongPackageName(Destination))
	{
		return false;
	}
	SourceWorld = World;
	DestinationPackage = Destination;
	return true;
}

bool FProximaLoadingScreenIntent::Consume(UWorld* World, const FString& Destination)
{
	if (!SourceWorld.IsValid())
	{
		Reset();
		return false;
	}
	if (SourceWorld.Get() != World)
	{
		return false;
	}
	const bool bMatches = DestinationPackage.Equals(Destination, ESearchCase::CaseSensitive);
	Reset();
	return bMatches;
}

void FProximaLoadingScreenIntent::Reset()
{
	SourceWorld.Reset();
	DestinationPackage.Reset();
}

void UProximaLoadingScreenSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PreLoadHandle = FCoreUObjectDelegates::PreLoadMapWithContext.AddUObject(
		this, &UProximaLoadingScreenSubsystem::HandlePreLoadMap);
	PostLoadHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(
		this, &UProximaLoadingScreenSubsystem::HandlePostLoadMap);
}

void UProximaLoadingScreenSubsystem::Deinitialize()
{
	FCoreUObjectDelegates::PreLoadMapWithContext.Remove(PreLoadHandle);
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(PostLoadHandle);
	ClearPrepareCallback();
	Intent.Reset();
	ClearFallbackBanner();
	Super::Deinitialize();
}

void UProximaLoadingScreenSubsystem::ArmLocalTravel(UWorld* SourceWorld, const FString& DestinationPackage)
{
	Intent.Reset();
	ClearFallbackBanner();
	if (!IsValid(SourceWorld) || SourceWorld->GetGameInstance() != GetGameInstance() ||
		(SourceWorld->GetNetMode() != NM_Standalone && SourceWorld->GetNetMode() != NM_ListenServer))
	{
		return;
	}
	if (Intent.Arm(SourceWorld, DestinationPackage))
	{
		ActiveBriefing = FProximaLoadingScreenBriefing::ForDestinationPackage(DestinationPackage);
		bFallbackBannerActive = true;
	}
}

bool UProximaLoadingScreenSubsystem::GetActiveFallbackBanner(
	FString& OutSectorTitle, FString& OutBriefing, FString& OutControlsHint) const
{
	if (!bFallbackBannerActive || ActiveBriefing.SectorTitle.IsEmpty())
	{
		return false;
	}
	OutSectorTitle = ActiveBriefing.SectorTitle;
	OutBriefing = ActiveBriefing.BriefingLine;
	OutControlsHint = ActiveBriefing.ControlsHint;
	return true;
}

void UProximaLoadingScreenSubsystem::ClearFallbackBanner()
{
	bFallbackBannerActive = false;
	ActiveBriefing = FProximaLoadingScreenBriefing();
}

void UProximaLoadingScreenSubsystem::HandlePreLoadMap(const FWorldContext& Context, const FString& MapName)
{
	if (Context.OwningGameInstance != GetGameInstance() || !Intent.Consume(Context.World(), MapName))
	{
		return;
	}
	ActiveBriefing = FProximaLoadingScreenBriefing::ForDestinationPackage(MapName);
	bFallbackBannerActive = true;
	ClearPrepareCallback();
	if (!FApp::CanEverRender() || !IsMoviePlayerEnabled() || FPlatformMisc::NumberOfCores() <= 1)
	{
		return;
	}
	IGameMoviePlayer* MoviePlayer = GetMoviePlayer();
	if (!MoviePlayer || !MoviePlayer->IsInitialized() ||
		MoviePlayer->IsMovieCurrentlyPlaying() || MoviePlayer->LoadingScreenIsPrepared())
	{
		return;
	}
	// Prepare only when MoviePlayer actually starts this load, so a failed start leaves no stale screen.
	RegisteredMoviePlayer = MoviePlayer;
	PrepareHandle = MoviePlayer->OnPrepareLoadingScreen().AddUObject(
		this, &UProximaLoadingScreenSubsystem::HandlePrepareLoadingScreen);
}

void UProximaLoadingScreenSubsystem::ClearPrepareCallback()
{
	IGameMoviePlayer* Current = IsMoviePlayerEnabled() ? GetMoviePlayer() : nullptr;
	if (Current && Current == RegisteredMoviePlayer && PrepareHandle.IsValid())
	{
		Current->OnPrepareLoadingScreen().Remove(PrepareHandle);
	}
	PrepareHandle.Reset();
	RegisteredMoviePlayer = nullptr;
}

void UProximaLoadingScreenSubsystem::HandlePostLoadMap(UWorld* LoadedWorld)
{
	ClearPrepareCallback();
	if (IsValid(LoadedWorld) && LoadedWorld->GetGameInstance() == GetGameInstance())
	{
		ClearFallbackBanner();
	}
}

void UProximaLoadingScreenSubsystem::HandlePrepareLoadingScreen()
{
	IGameMoviePlayer* MoviePlayer = IsMoviePlayerEnabled() ? GetMoviePlayer() : nullptr;
	const bool bCanPrepare = MoviePlayer && MoviePlayer == RegisteredMoviePlayer &&
		MoviePlayer->IsInitialized() && !MoviePlayer->IsMovieCurrentlyPlaying() &&
		!MoviePlayer->LoadingScreenIsPrepared();
	ClearPrepareCallback();
	if (!bCanPrepare)
	{
		return;
	}
	const FText SectorText = FText::FromString(ActiveBriefing.SectorTitle.IsEmpty()
		? FString(TEXT("SHIPBOARD SECTOR TRANSIT")) : ActiveBriefing.SectorTitle);
	const FText BriefingText = FText::FromString(ActiveBriefing.BriefingLine.IsEmpty()
		? FString(TEXT("Pressurizing inter-deck transfer corridor aboard Generation Ship Proxima."))
		: ActiveBriefing.BriefingLine);
	const FText ControlsText = FText::FromString(ActiveBriefing.ControlsHint.IsEmpty()
		? FString(TEXT("WASD Move  |  Shift Sprint  |  C Crouch  |  Z Prone  |  E Interact  |  LMB Fire  |  R Reload  |  Tab Loot"))
		: ActiveBriefing.ControlsHint);

	FLoadingScreenAttributes Attributes;
	Attributes.bAutoCompleteWhenLoadingCompletes = true;
	Attributes.bWaitForManualStop = false;
	Attributes.bAllowEngineTick = false;
	Attributes.WidgetLoadingScreen =
		SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.010f, 0.016f, 0.022f, 1.0f))
		.Padding(36.0f)
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Title", "PROXIMA  //  GENERATION SHIP OPERATIONS"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 28))
					.ColorAndOpacity(FLinearColor(0.95f, 0.63f, 0.24f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 4.0f, 0.0f, 14.0f)
				[
					SNew(STextBlock)
					.Text(SectorText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
					.ColorAndOpacity(FLinearColor(0.92f, 0.96f, 0.96f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 20.0f)
				[
					SNew(STextBlock)
					.Text(BriefingText)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 15))
					.ColorAndOpacity(FLinearColor(0.45f, 0.80f, 0.88f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 8.0f, 0.0f, 16.0f)
				[
					SNew(STextBlock)
					.Text(ControlsText)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
					.ColorAndOpacity(FLinearColor(0.76f, 0.82f, 0.84f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 8.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Admission", "Map loading does not confirm raid admission."))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
					.ColorAndOpacity(FLinearColor(0.56f, 0.64f, 0.66f, 1.0f))
				]
			]
		];
	MoviePlayer->SetupLoadingScreen(Attributes);
}

#undef LOCTEXT_NAMESPACE
