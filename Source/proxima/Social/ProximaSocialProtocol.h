#pragma once

#include "Social/ProximaSocialSubsystem.h"

struct PROXIMA_API FProximaSocialProtocol
{
	static bool ValidateOrigin(const FString& Origin, bool bAllowLoopbackDevelopment);
	static bool BuildMutation(EProximaSocialMutation Operation, const FString& Primary,
		const FString& Secondary, const FString& Key, FString& Route, FString& Json);
	static bool BuildRead(EProximaSocialRead Operation, const FString& GuildId, FString& Route, FString& Json);
	static FProximaSocialResult ParseResponse(int32 Status, const FString& Json);
	static bool IsDefinitiveFirstDenial(bool bOriginalAttempt, const FProximaSocialResult& Result);
};
