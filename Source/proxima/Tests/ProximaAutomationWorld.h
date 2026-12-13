#pragma once

#include "Engine/World.h"

namespace ProximaAutomation
{
	inline UWorld* CreateTestWorld(FName WorldName, const UWorld::InitializationValues& InitializationValues)
	{
		return UWorld::CreateWorld(EWorldType::Game, false, WorldName, nullptr, false, GMaxRHIFeatureLevel, &InitializationValues);
	}
}
