#pragma once

#include "CoreMinimal.h"
#include "Social/ProximaSocialSubsystem.h"

struct FProximaSocialViewEntry
{
	FString Id;
	FString Label;
};

struct PROXIMA_API FProximaSocialView
{
	static constexpr int32 TabCount = 7;
	static constexpr int32 PageSize = 4;

	int32 Tab = 0;
	int32 Selected = 0;
	uint64 Generation = 0;
	uint64 SessionGeneration = 0;
	bool bLoaded = false;
	bool bPending = false;
	FString Feedback;
	FString ConfirmAcceptId;
	TArray<FProximaSocialViewEntry> Entries;

	void Reset();
	void MoveTab(int32 Direction);
	void MoveSelection(int32 Direction);
	bool TryReadOperation(EProximaSocialRead& OutOperation) const;
	const TCHAR* TabText() const;
	bool ReadBody(const TSharedPtr<FJsonObject>& Body);
	bool SelectedAcceptOperation(EProximaSocialMutation& OutOperation, FString& OutId) const;
	bool IsCurrentResponse(uint64 RequestGeneration, uint64 CurrentSessionGeneration) const;
	static FString MutationOutcomeText(bool bSucceeded, bool bJournalBlocked, bool bPending, FName ErrorCode);
};
