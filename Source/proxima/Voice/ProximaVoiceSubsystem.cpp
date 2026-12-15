#include "Voice/ProximaVoiceSubsystem.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Serialization/JsonSerializer.h"
#include "Social/ProximaSocialProtocol.h"
#include "Social/ProximaSocialTransport.h"

namespace
{
	bool ValidText(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 512 || Value.TrimStartAndEnd() != Value) { return false; }
		for (TCHAR C : Value) { if (C < 32 || C == 127) { return false; } }
		return true;
	}
}

void UProximaVoiceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UProximaVoiceSubsystem::HandleWorldCleanup);
}

void UProximaVoiceSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	OnVoiceChanged.Clear();
	ClearAuthenticatedSession();
	Super::Deinitialize();
}

bool UProximaVoiceSubsystem::ConfigureAuthenticatedSession(const FString& Origin, const FString& PlayerBearer,
	const FGuid& VerifiedContextBinding, bool bAllowLoopbackDevelopment)
{
	check(IsInGameThread());
	ResetAuthentication(EProximaVoiceStatus::Left);
	if (!GetLocalPlayer() || IsRunningDedicatedServer() || !VerifiedContextBinding.IsValid() ||
		!FProximaSocialProtocol::ValidateOrigin(Origin, bAllowLoopbackDevelopment) ||
		!FProximaSocialTransport::IsSupported() || !ValidText(PlayerBearer))
	{ OnVoiceChanged.Broadcast(); return false; }
	for (TCHAR C : PlayerBearer)
	{
		if (C <= 32 || C >= 127) { OnVoiceChanged.Broadcast(); return false; }
	}
	ServiceOrigin = Origin;
	Bearer = PlayerBearer;
	ContextBinding = VerifiedContextBinding;
	OnVoiceChanged.Broadcast();
	return true;
}

void UProximaVoiceSubsystem::ResetConnection(EProximaVoiceStatus Status)
{
	++Generation;
	if (Cancellation.IsValid()) { Cancellation->bCancelled.store(true); Cancellation.Reset(); }
	Snapshot.Status = Status;
	Snapshot.bPushToTalkHeld = false;
	Snapshot.bDevicePermission = false;
	Snapshot.bSendConsent = false;
	Snapshot.bReceiveConsent = false;
	Snapshot.bSending = false;
	Snapshot.bReceiving = false;
}

void UProximaVoiceSubsystem::ResetAuthentication(EProximaVoiceStatus Status)
{
	ResetConnection(Status);
	++SessionGeneration;
	Bearer.Reset();
	ServiceOrigin.Reset();
	ContextBinding.Invalidate();
	MutedParticipants.Reset();
	Snapshot.bSelfMuted = true;
	Snapshot.bDeafened = false;
}

void UProximaVoiceSubsystem::ClearAuthenticatedSession()
{
	check(IsInGameThread());
	ResetAuthentication(EProximaVoiceStatus::Left);
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::LeaveVoice()
{
	check(IsInGameThread());
	ResetConnection(EProximaVoiceStatus::Left);
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::HandleWorldCleanup(UWorld* World, bool, bool)
{
	if (World && World == GetWorld()) { LeaveVoice(); }
}

bool UProximaVoiceSubsystem::RequestRaidCheck(const FString& AllocationId, bool bChannelConsent,
	FProximaVoiceCompletion Completion, FName& OutFailure)
{
	check(IsInGameThread());
	OutFailure = NAME_None;
	if (Bearer.IsEmpty()) { OutFailure = TEXT("UNAUTHENTICATED"); return false; }
	if (!GetLocalPlayer() || !GetWorld() || IsRunningDedicatedServer())
	{ OutFailure = TEXT("PLAYER_UNAVAILABLE"); return false; }
	if (!ValidText(AllocationId) || !bChannelConsent) { OutFailure = TEXT("INVALID_ARGUMENT"); return false; }
	if (Snapshot.Status == EProximaVoiceStatus::Checking) { OutFailure = TEXT("BUSY"); return false; }
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("allocationId"), AllocationId);
	Body->SetBoolField(TEXT("channelConsent"), true);
	FString Json;
	if (!FJsonSerializer::Serialize(Body, TJsonWriterFactory<>::Create(&Json)))
	{ OutFailure = TEXT("INVALID_ARGUMENT"); return false; }

	ResetConnection(EProximaVoiceStatus::Checking);
	const uint64 CurrentGeneration = Generation;
	const TWeakObjectPtr<UProximaVoiceSubsystem> WeakThis(this);
	Cancellation = MakeShared<FProximaSocialCancellation, ESPMode::ThreadSafe>();
	const auto Ticket = Cancellation.ToSharedRef();
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, CurrentGeneration, Ticket, Origin = ServiceOrigin, Token = Bearer,
			Json, Completion = MoveTemp(Completion)]() mutable
		{
			FProximaSocialResult Result = FProximaSocialTransport::Send(
				Origin, TEXT("/v1/voice/raid/check"), Json, Token, Ticket);
			Token.Reset();
			if (Ticket->bCancelled.load()) { return; }
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, CurrentGeneration, Result = MoveTemp(Result), Completion = MoveTemp(Completion)]() mutable
				{
					if (UProximaVoiceSubsystem* Self = WeakThis.Get())
					{ Self->Finish(CurrentGeneration, Result, MoveTemp(Completion)); }
				});
		});
	OnVoiceChanged.Broadcast();
	return true;
}

void UProximaVoiceSubsystem::Finish(uint64 RequestGeneration, const FProximaSocialResult& Result,
	FProximaVoiceCompletion Completion)
{
	check(IsInGameThread());
	if (RequestGeneration != Generation || Bearer.IsEmpty()) { return; }
	if (Result.HttpStatus == 401)
	{
		ResetAuthentication(EProximaVoiceStatus::PermissionDenied);
		const uint64 CompletionGeneration = Generation;
		OnVoiceChanged.Broadcast();
		if (Generation == CompletionGeneration) { Completion.ExecuteIfBound(EProximaVoiceStatus::PermissionDenied); }
		return;
	}
	FString Transport;
	const bool bUnavailable = Result.bSucceeded && Result.Body.IsValid() &&
		Result.Body->TryGetStringField(TEXT("transport"), Transport) && Transport == TEXT("UNAVAILABLE");
	const EProximaVoiceStatus Status = bUnavailable ? EProximaVoiceStatus::TransportUnavailable :
		Result.HttpStatus == 404 ? EProximaVoiceStatus::PermissionDenied : EProximaVoiceStatus::ServiceUnavailable;
	ResetConnection(Status);
	const uint64 CompletionGeneration = Generation;
	OnVoiceChanged.Broadcast();
	if (Generation == CompletionGeneration) { Completion.ExecuteIfBound(Status); }
}

void UProximaVoiceSubsystem::SetSelfMuted(bool bMuted)
{
	check(IsInGameThread());
	Snapshot.bSelfMuted = bMuted;
	if (bMuted) { Snapshot.bPushToTalkHeld = false; }
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::SetDeafened(bool bDeafened)
{
	check(IsInGameThread());
	Snapshot.bDeafened = bDeafened;
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::SetDevicePermission(bool bGranted)
{
	check(IsInGameThread());
	Snapshot.bDevicePermission = bGranted;
	if (!bGranted) { Snapshot.bPushToTalkHeld = false; }
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::SetSendConsent(bool bGranted)
{
	check(IsInGameThread());
	Snapshot.bSendConsent = bGranted;
	if (!bGranted) { Snapshot.bPushToTalkHeld = false; }
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::SetReceiveConsent(bool bGranted)
{
	check(IsInGameThread());
	Snapshot.bReceiveConsent = bGranted;
	OnVoiceChanged.Broadcast();
}

void UProximaVoiceSubsystem::SetPushToTalkHeld(bool bHeld)
{
	check(IsInGameThread());
	Snapshot.bPushToTalkHeld = bHeld && Snapshot.Status == EProximaVoiceStatus::TransportUnavailable &&
		!Snapshot.bSelfMuted && Snapshot.bDevicePermission && Snapshot.bSendConsent;
	OnVoiceChanged.Broadcast();
}

bool UProximaVoiceSubsystem::SetParticipantMuted(const FString& AccountId, bool bMuted)
{
	check(IsInGameThread());
	if (!ValidText(AccountId) || (bMuted && !MutedParticipants.Contains(AccountId) && MutedParticipants.Num() >= 512))
	{ return false; }
	if (bMuted) { MutedParticipants.Add(AccountId); }
	else { MutedParticipants.Remove(AccountId); }
	OnVoiceChanged.Broadcast();
	return true;
}
