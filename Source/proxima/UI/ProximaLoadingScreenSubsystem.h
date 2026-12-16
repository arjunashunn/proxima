#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaLoadingScreenSubsystem.generated.h"

class UWorld;
class IGameMoviePlayer;
struct FWorldContext;

struct FProximaLoadingScreenBriefing
{
	FString SectorTitle;
	FString BriefingLine;
	FString ControlsHint;

	static FProximaLoadingScreenBriefing ForDestinationPackage(const FString& DestinationPackage);
};

struct FProximaLoadingScreenIntent
{
	bool Arm(UWorld* World, const FString& Destination);
	bool Consume(UWorld* World, const FString& Destination);
	void Reset();
	const FString& GetDestinationPackage() const { return DestinationPackage; }

private:
	TWeakObjectPtr<UWorld> SourceWorld;
	FString DestinationPackage;
};

UCLASS()
class PROXIMA_API UProximaLoadingScreenSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void ArmLocalTravel(UWorld* SourceWorld, const FString& DestinationPackage);
	bool GetActiveFallbackBanner(FString& OutSectorTitle, FString& OutBriefing, FString& OutControlsHint) const;
	void ClearFallbackBanner();

private:
	void HandlePreLoadMap(const FWorldContext& Context, const FString& MapName);
	void HandlePrepareLoadingScreen();
	void HandlePostLoadMap(UWorld* LoadedWorld);
	void ClearPrepareCallback();

	FDelegateHandle PreLoadHandle;
	FDelegateHandle PostLoadHandle;
	FDelegateHandle PrepareHandle;
	IGameMoviePlayer* RegisteredMoviePlayer = nullptr;
	FProximaLoadingScreenIntent Intent;
	FProximaLoadingScreenBriefing ActiveBriefing;
	bool bFallbackBannerActive = false;
};
