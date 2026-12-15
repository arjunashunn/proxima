#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "ProximaVoiceSubsystem.generated.h"

struct FProximaSocialCancellation;
struct FProximaSocialResult;

UENUM(BlueprintType)
enum class EProximaVoiceStatus : uint8
{
	Left, Checking, PermissionDenied, ServiceUnavailable, TransportUnavailable
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaVoiceSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	EProximaVoiceStatus Status = EProximaVoiceStatus::Left;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bSelfMuted = true;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bDeafened = false;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bPushToTalkHeld = false;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bDevicePermission = false;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bSendConsent = false;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bReceiveConsent = false;
	// No provider is connected; these never report intent as media activity.
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bSending = false;
	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Voice")
	bool bReceiving = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FProximaVoiceChanged);
DECLARE_DELEGATE_OneParam(FProximaVoiceCompletion, EProximaVoiceStatus);

// Local presentation/control only. It never joins media or requests microphone access.
UCLASS()
class PROXIMA_API UProximaVoiceSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// Trusted native login host; binding denotes its verified session context and is not sent.
	bool ConfigureAuthenticatedSession(const FString& Origin, const FString& PlayerBearer,
		const FGuid& VerifiedContextBinding, bool bAllowLoopbackDevelopment = false);
	void ClearAuthenticatedSession();

	// A dispatched request completes asynchronously unless cancelled or the session changes.
	bool RequestRaidCheck(const FString& AllocationId, bool bChannelConsent,
		FProximaVoiceCompletion Completion, FName& OutFailure);
	uint64 GetSessionGeneration() const { return SessionGeneration; }

	UFUNCTION(BlueprintPure, Category = "Proxima|Voice")
	FProximaVoiceSnapshot GetVoiceSnapshot() const { return Snapshot; }
	UFUNCTION(BlueprintPure, Category = "Proxima|Voice")
	bool IsParticipantMuted(const FString& AccountId) const { return MutedParticipants.Contains(AccountId); }
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void LeaveVoice();
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetSelfMuted(bool bMuted);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetDeafened(bool bDeafened);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetDevicePermission(bool bGranted);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetSendConsent(bool bGranted);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetReceiveConsent(bool bGranted);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	void SetPushToTalkHeld(bool bHeld);
	UFUNCTION(BlueprintCallable, Category = "Proxima|Voice")
	bool SetParticipantMuted(const FString& AccountId, bool bMuted);

	UPROPERTY(BlueprintAssignable, Category = "Proxima|Voice")
	FProximaVoiceChanged OnVoiceChanged;

private:
	void ResetConnection(EProximaVoiceStatus Status);
	void ResetAuthentication(EProximaVoiceStatus Status);
	void Finish(uint64 RequestGeneration, const FProximaSocialResult& Result, FProximaVoiceCompletion Completion);
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	FString ServiceOrigin;
	FString Bearer;
	FGuid ContextBinding;
	FProximaVoiceSnapshot Snapshot;
	TSet<FString> MutedParticipants;
	TSharedPtr<FProximaSocialCancellation, ESPMode::ThreadSafe> Cancellation;
	uint64 Generation = 0;
	uint64 SessionGeneration = 0;
	FDelegateHandle WorldCleanupHandle;
};
