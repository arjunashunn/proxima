#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProximaLoadingScreenSubsystem.generated.h"

class UWorld;
class IGameMoviePlayer;
struct FWorldContext;

struct FProximaLoadingScreenIntent
{
	bool Arm(UWorld* World, const FString& Destination);
	bool Consume(UWorld* World, const FString& Destination);
	void Reset();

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
};
