#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "ProximaSocialSubsystem.generated.h"

class FJsonObject;
struct FProximaSocialCancellation;
struct FProximaSocialJournalLease;

enum class EProximaSocialRead : uint8
{
	Friends, IncomingRequests, OutgoingRequests, Guilds, GuildInvitations, GuildTransfers, GuildMembers
};

enum class EProximaSocialMutation : uint8
{
	// Persisted wire-journal ordinals: append only, never reuse or reorder values.
	RequestFriend = 0, AcceptFriend = 1, DeclineFriend = 2, WithdrawFriend = 3,
	RemoveFriend = 4, Block = 5, Unblock = 6, CreateGuild = 7, InviteGuildMember = 8,
	AcceptGuildInvitation = 9, DeclineGuildInvitation = 10, CancelGuildInvitation = 11,
	LeaveGuild = 12, RemoveGuildMember = 13, ProposeGuildTransfer = 14, AcceptGuildTransfer = 15,
	DeclineGuildTransfer = 16, CancelGuildTransfer = 17, DisbandGuild = 18
};

struct PROXIMA_API FProximaSocialResult
{
	bool bSucceeded = false;
	bool bRetryable = false;
	int32 HttpStatus = 0;
	// Local/sanitized codes only; never raw transport errors or service messages.
	FName ErrorCode = NAME_None;
	TSharedPtr<FJsonObject> Body;
};

DECLARE_DELEGATE_OneParam(FProximaSocialCompletion, const FProximaSocialResult&);
DECLARE_MULTICAST_DELEGATE(FProximaSocialStateChanged);

// Player credentials are deliberately separate from the server GameApi subsystem.
UCLASS()
class PROXIMA_API UProximaSocialSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// Native trusted login host only. Binding identifies verified account + session/revision,
	// is non-secret, and must remain stable for recovery but change on context changes.
	// This is a local recovery scope, NEVER authentication sent to the server.
	bool ConfigureAuthenticatedSession(const FString& Origin, const FString& PlayerBearer,
		const FGuid& VerifiedContextBinding, bool bAllowLoopbackDevelopment = false);
	void ClearAuthenticatedSession();

	bool IsAuthenticated() const { return !Bearer.IsEmpty(); }
	bool IsBusy() const { return bBusy; }
	bool HasPendingMutation() const { return !PendingKey.IsEmpty(); }
	bool IsJournalBlocked() const { return bJournalBlocked; }
	uint64 GetSessionGeneration() const { return SessionGeneration; }
	// Primary is request/account/guild/invitation/transfer ID (or guild name).
	// Secondary is the target account for Invite/RemoveMember/ProposeTransfer.
	// False means dispatch rejected synchronously; OutFailure is sanitized.
	bool Read(EProximaSocialRead Operation, const FString& GuildId,
		FProximaSocialCompletion Completion, FName& OutFailure);
	bool Mutate(EProximaSocialMutation Operation, const FString& Primary, const FString& Secondary,
		FProximaSocialCompletion Completion, FName& OutFailure);
	bool RetryPendingMutation(FProximaSocialCompletion Completion, FName& OutFailure);
	// Cancellation leaves ambiguous mutations recoverable, never implies rollback.
	void CancelRequest();

	FProximaSocialStateChanged OnStateChanged;

private:
	bool Start(const FString& Route, const FString& Json, bool bMutation,
		FProximaSocialCompletion Completion, FName& OutFailure);
	void Finish(uint64 RequestGeneration, bool bMutation, bool bOriginalAttempt, FProximaSocialResult Result,
		FProximaSocialCompletion Completion);
	bool LoadJournal();
	bool SaveJournal() const;
	bool RemoveJournal();
	FString JournalPath() const;
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	FString ServiceOrigin;
	FString Bearer;
	FGuid ContextBinding;
	FString PendingRoute;
	FString PendingJson;
	FString PendingKey;
	EProximaSocialMutation PendingOperation = EProximaSocialMutation::RequestFriend;
	FString PendingPrimary;
	FString PendingSecondary;
	uint64 Generation = 0;
	uint64 SessionGeneration = 0;
	bool bBusy = false;
	bool bJournalBlocked = false;
	bool bPendingAttempted = false;
	TSharedPtr<FProximaSocialCancellation, ESPMode::ThreadSafe> Cancellation;
	TSharedPtr<FProximaSocialJournalLease> JournalLease;
	FDelegateHandle WorldCleanupHandle;
	TWeakObjectPtr<UWorld> RequestWorld;
};
