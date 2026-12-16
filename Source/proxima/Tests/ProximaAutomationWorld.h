#pragma once

#include "Engine/Engine.h"
#include "Engine/World.h"

namespace ProximaAutomation
{
	inline UWorld* CreateTestWorld(FName WorldName, const UWorld::InitializationValues& InitializationValues)
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, WorldName, nullptr, false, GMaxRHIFeatureLevel, &InitializationValues);
		if (World && GEngine)
		{
			static TSet<const UWorld*> RegisteredWorlds;
			static bool bCleanupBound = false;
			if (!bCleanupBound)
			{
				bCleanupBound = true;
				FWorldDelegates::OnPostWorldCleanup.AddLambda([](UWorld* CleanedWorld, bool, bool)
				{
					if (CleanedWorld && RegisteredWorlds.Remove(CleanedWorld) > 0 && GEngine)
					{
						GEngine->DestroyWorldContext(CleanedWorld);
					}
				});
			}
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			RegisteredWorlds.Add(World);
		}
		return World;
	}
}
