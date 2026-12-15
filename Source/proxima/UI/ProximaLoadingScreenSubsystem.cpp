#include "UI/ProximaLoadingScreenSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "MoviePlayer.h"
#include "Styling/CoreStyle.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProximaLoadingScreen"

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
	Super::Deinitialize();
}

void UProximaLoadingScreenSubsystem::ArmLocalTravel(UWorld* SourceWorld, const FString& DestinationPackage)
{
	Intent.Reset();
	if (!IsValid(SourceWorld) || SourceWorld->GetGameInstance() != GetGameInstance() ||
		(SourceWorld->GetNetMode() != NM_Standalone && SourceWorld->GetNetMode() != NM_ListenServer))
	{
		return;
	}
	Intent.Arm(SourceWorld, DestinationPackage);
}

void UProximaLoadingScreenSubsystem::HandlePreLoadMap(const FWorldContext& Context, const FString& MapName)
{
	if (Context.OwningGameInstance != GetGameInstance() || !Intent.Consume(Context.World(), MapName))
	{
		return;
	}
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
	FLoadingScreenAttributes Attributes;
	Attributes.bAutoCompleteWhenLoadingCompletes = true;
	Attributes.bWaitForManualStop = false;
	Attributes.bAllowEngineTick = false;
	Attributes.WidgetLoadingScreen =
		SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.012f, 0.020f, 0.028f, 1.0f))
		.Padding(24.0f)
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 0.0f, 0.0f, 16.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Title", "PROXIMA"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 32))
					.ColorAndOpacity(FLinearColor(0.95f, 0.63f, 0.24f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Loading", "LOADING MAP"))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 20))
					.ColorAndOpacity(FLinearColor(0.92f, 0.95f, 0.94f, 1.0f))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.0f, 12.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Admission", "Map loading does not confirm raid admission."))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 14))
					.ColorAndOpacity(FLinearColor(0.66f, 0.73f, 0.74f, 1.0f))
				]
			]
		];
	MoviePlayer->SetupLoadingScreen(Attributes);
}

#undef LOCTEXT_NAMESPACE
