#pragma once

#include "CoreMinimal.h"

// Tracks only a request submitted by this HUD; the key's durable store is owned by Core.
struct FProximaMissionRetry
{
	FString AccountId;
	FString ProviderId;
	FString MissionId;
	FString RequestKey;
	bool bConfirmRetry = false;

	bool IsPending() const
	{
		return !AccountId.IsEmpty() && !ProviderId.IsEmpty() && !MissionId.IsEmpty() && !RequestKey.IsEmpty();
	}

	bool MatchesView(const FString& Account, const FString& Provider) const
	{
		return IsPending() && AccountId == Account && ProviderId == Provider;
	}

	bool MatchesRequest(const FString& Account, const FString& Mission, const FString& Key) const
	{
		return IsPending() && AccountId == Account && MissionId == Mission && RequestKey == Key;
	}

	void Reset()
	{
		AccountId.Reset();
		ProviderId.Reset();
		MissionId.Reset();
		RequestKey.Reset();
		bConfirmRetry = false;
	}
};
