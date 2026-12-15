#include "ProximaPlaytest/ProximaPlaytestGameMode.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

#if !UE_BUILD_SHIPPING
namespace
{
	void ExecuteRaidCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		if (Args.Num() != 1 || (!Args[0].Equals(TEXT("restart"), ESearchCase::IgnoreCase) &&
			!Args[0].Equals(TEXT("end"), ESearchCase::IgnoreCase)))
		{
			Output.Logf(TEXT("Usage: raid restart | raid end"));
			return;
		}

		if (!World || World->WorldType != EWorldType::Game || World->GetNetMode() != NM_Standalone ||
			!World->GetAuthGameMode<AProximaPlaytestGameMode>())
		{
			Output.Logf(TEXT("Raid debug commands are available only in the standalone playtest mode."));
			return;
		}

		if (Args[0].Equals(TEXT("restart"), ESearchCase::IgnoreCase))
		{
			if (!World->NextURL.IsEmpty() || World->IsInSeamlessTravel() ||
				!World->ServerTravel(TEXT("?restart"), false))
			{
				Output.Logf(TEXT("Could not restart the playtest."));
			}
			return;
		}

		APlayerController* Controller = World->GetFirstPlayerController();
		if (!Controller)
		{
			Output.Logf(TEXT("Could not end the playtest: no local player controller."));
			return;
		}
		Controller->ConsoleCommand(TEXT("quit"));
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice RaidCommand(
		TEXT("raid"),
		TEXT("Standalone playtest only: raid restart | raid end"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&ExecuteRaidCommand));
}
#endif
