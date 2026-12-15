#pragma once

#include "Social/ProximaSocialSubsystem.h"
#include <atomic>

struct FProximaSocialCancellation
{
	std::atomic<bool> bCancelled{ false };
};

struct FProximaSocialJournalLease
{
	void* Handle = nullptr;
	~FProximaSocialJournalLease();
};

struct FProximaSocialTransport
{
	static bool IsSupported();
	static TSharedPtr<FProximaSocialJournalLease> AcquireJournalLease(const FString& Path);
	// Runs on a worker; no UObject access or logging. Native timeouts bound cancellation latency.
	static FProximaSocialResult Send(const FString& Origin, const FString& Route, const FString& Json,
		const FString& PlayerBearer, const TSharedRef<FProximaSocialCancellation, ESPMode::ThreadSafe>& Cancellation);
};
