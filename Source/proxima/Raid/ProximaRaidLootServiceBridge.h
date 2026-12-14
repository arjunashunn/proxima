#pragma once

#include "CoreMinimal.h"
#include "Core/ProximaTypes.h"

class AProximaCharacter;
class AProximaGameMode;

namespace ProximaRaidServices
{
	bool BindDurableLootTransfer(AProximaGameMode* GameMode, AProximaCharacter* Character,
		const FProximaParticipantId& AuthenticatedParticipantId);
}
