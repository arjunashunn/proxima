#include "Social/ProximaSocialSubsystem.h"

#include "Social/ProximaSocialProtocol.h"
#include "Social/ProximaSocialTransport.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

void UProximaSocialSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UProximaSocialSubsystem::HandleWorldCleanup);
}

void UProximaSocialSubsystem::HandleWorldCleanup(UWorld* World, bool, bool)
{
	if (World && (World == RequestWorld.Get() || World == GetWorld())) { CancelRequest(); }
}

bool UProximaSocialSubsystem::ConfigureAuthenticatedSession(const FString& Origin, const FString& PlayerBearer,
	const FGuid& VerifiedContextBinding, bool bAllowLoopbackDevelopment)
{
	check(IsInGameThread());
	ClearAuthenticatedSession();
	if (!GetLocalPlayer() || IsRunningDedicatedServer() || !VerifiedContextBinding.IsValid() ||
		!FProximaSocialProtocol::ValidateOrigin(Origin, bAllowLoopbackDevelopment) ||
		PlayerBearer.IsEmpty() || PlayerBearer.Len() > 8192 || !FProximaSocialTransport::IsSupported()) { return false; }
	for (TCHAR C : PlayerBearer)
	{
		// Header-safe opaque bearer bytes only; no whitespace/control/Unicode.
		if (C <= 32 || C >= 127) { return false; }
	}
	ServiceOrigin = Origin;
	Bearer = PlayerBearer;
	ContextBinding = VerifiedContextBinding;
	const FString Path = FPaths::ConvertRelativePathToFull(JournalPath());
	if (IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true))
	{ JournalLease = FProximaSocialTransport::AcquireJournalLease(Path + TEXT(".lock")); }
	bJournalBlocked = !JournalLease.IsValid() || !LoadJournal();
	OnStateChanged.Broadcast();
	return !bJournalBlocked;
}

void UProximaSocialSubsystem::CancelRequest()
{
	check(IsInGameThread());
	++Generation;
	if (Cancellation.IsValid()) { Cancellation->bCancelled.store(true); Cancellation.Reset(); }
	RequestWorld.Reset();
	bBusy = false;
	OnStateChanged.Broadcast();
}

void UProximaSocialSubsystem::ClearAuthenticatedSession()
{
	check(IsInGameThread());
	// Invalidate before notification, so observers cannot dispatch with old credentials.
	++Generation;
	++SessionGeneration;
	if (Cancellation.IsValid()) { Cancellation->bCancelled.store(true); Cancellation.Reset(); }
	RequestWorld.Reset();
	Bearer.Reset();
	ServiceOrigin.Reset();
	ContextBinding.Invalidate();
	JournalLease.Reset();
	PendingRoute.Reset();
	PendingJson.Reset();
	PendingKey.Reset();
	PendingPrimary.Reset();
	PendingSecondary.Reset();
	bPendingAttempted = false;
	bBusy = false;
	bJournalBlocked = false;
	OnStateChanged.Broadcast();
}

void UProximaSocialSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	OnStateChanged.Clear();
	ClearAuthenticatedSession();
	Super::Deinitialize();
}

FString UProximaSocialSubsystem::JournalPath() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Social"), ContextBinding.ToString(EGuidFormats::DigitsLower) + TEXT(".json"));
}

bool UProximaSocialSubsystem::SaveJournal() const
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetStringField(TEXT("binding"), ContextBinding.ToString(EGuidFormats::DigitsLower));
	Root->SetStringField(TEXT("origin"), ServiceOrigin);
	Root->SetNumberField(TEXT("operation"), static_cast<int32>(PendingOperation));
	Root->SetStringField(TEXT("primary"), PendingPrimary);
	Root->SetStringField(TEXT("secondary"), PendingSecondary);
	Root->SetStringField(TEXT("key"), PendingKey);
	FString Json;
	const FString Path = JournalPath();
	const FString Staging = Path + TEXT(".pending");
	IFileManager& Files = IFileManager::Get();
	return FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json)) &&
		Files.MakeDirectory(*FPaths::GetPath(Path), true) &&
		FFileHelper::SaveStringToFile(Json, *Staging, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
		Files.Move(*Path, *Staging, true, true);
}

bool UProximaSocialSubsystem::LoadJournal()
{
	const FString Path = JournalPath();
	IFileManager& Files = IFileManager::Get();
	// A crash during first-write/replace requires operator review; never mint a new key.
	if (Files.FileExists(*(Path + TEXT(".pending")))) { return false; }
	if (!Files.FileExists(*Path)) { return true; }
	if (Files.FileSize(*Path) > 8192) { return false; }
	FString Json, Binding, Origin, Primary, Secondary, Key;
	double Version = 0, Operation = -1;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Json, *Path) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() ||
		Root->Values.Num() != 7 || !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
		!Root->TryGetStringField(TEXT("binding"), Binding) || Binding != ContextBinding.ToString(EGuidFormats::DigitsLower) ||
		!Root->TryGetStringField(TEXT("origin"), Origin) || Origin != ServiceOrigin ||
		!Root->TryGetNumberField(TEXT("operation"), Operation) ||
		Operation < 0 || Operation > static_cast<int32>(EProximaSocialMutation::DisbandGuild) ||
		Operation != FMath::FloorToDouble(Operation) ||
		!Root->TryGetStringField(TEXT("primary"), Primary) || !Root->TryGetStringField(TEXT("secondary"), Secondary) ||
		!Root->TryGetStringField(TEXT("key"), Key)) { return false; }
	const EProximaSocialMutation Kind = static_cast<EProximaSocialMutation>(static_cast<int32>(Operation));
	FString Route, Payload;
	if (!FProximaSocialProtocol::BuildMutation(Kind, Primary, Secondary, Key, Route, Payload)) { return false; }
	PendingOperation = Kind;
	PendingPrimary = MoveTemp(Primary);
	PendingSecondary = MoveTemp(Secondary);
	PendingKey = MoveTemp(Key);
	PendingRoute = MoveTemp(Route);
	PendingJson = MoveTemp(Payload);
	// A persisted operation may already have reached the server before a crash.
	bPendingAttempted = true;
	return true;
}

bool UProximaSocialSubsystem::RemoveJournal()
{
	if (!IFileManager::Get().Delete(*JournalPath(), false, true)) { return false; }
	PendingKey.Reset();
	PendingJson.Reset();
	PendingRoute.Reset();
	PendingPrimary.Reset();
	PendingSecondary.Reset();
	bPendingAttempted = false;
	return true;
}

bool UProximaSocialSubsystem::Read(EProximaSocialRead Operation, const FString& GuildId,
	FProximaSocialCompletion Completion, FName& OutFailure)
{
	FString Route, Json;
	if (!FProximaSocialProtocol::BuildRead(Operation, GuildId, Route, Json))
	{ OutFailure = TEXT("INVALID_ARGUMENT"); return false; }
	return Start(Route, Json, false, MoveTemp(Completion), OutFailure);
}

bool UProximaSocialSubsystem::Mutate(EProximaSocialMutation Operation, const FString& Primary, const FString& Secondary,
	FProximaSocialCompletion Completion, FName& OutFailure)
{
	check(IsInGameThread());
	OutFailure = NAME_None;
	if (!IsAuthenticated()) { OutFailure = TEXT("UNAUTHENTICATED"); return false; }
	if (bBusy) { OutFailure = TEXT("BUSY"); return false; }
	if (bJournalBlocked) { OutFailure = TEXT("JOURNAL_UNAVAILABLE"); return false; }
	if (HasPendingMutation()) { OutFailure = TEXT("MUTATION_PENDING"); return false; }
	FString Route, Json;
	const FString Key = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	if (!FProximaSocialProtocol::BuildMutation(Operation, Primary, Secondary, Key, Route, Json))
	{ OutFailure = TEXT("INVALID_ARGUMENT"); return false; }
	PendingOperation = Operation;
	PendingPrimary = Primary;
	PendingSecondary = Secondary;
	PendingKey = Key;
	PendingRoute = Route;
	PendingJson = Json;
	bPendingAttempted = false;
	if (!SaveJournal())
	{
		bJournalBlocked = true;
		OutFailure = TEXT("JOURNAL_UNAVAILABLE");
		OnStateChanged.Broadcast();
		return false;
	}
	return Start(Route, Json, true, MoveTemp(Completion), OutFailure);
}

bool UProximaSocialSubsystem::RetryPendingMutation(FProximaSocialCompletion Completion, FName& OutFailure)
{
	if (!HasPendingMutation()) { OutFailure = TEXT("NO_PENDING_MUTATION"); return false; }
	return Start(PendingRoute, PendingJson, true, MoveTemp(Completion), OutFailure);
}

bool UProximaSocialSubsystem::Start(const FString& Route, const FString& Json, bool bMutation,
	FProximaSocialCompletion Completion, FName& OutFailure)
{
	check(IsInGameThread());
	OutFailure = NAME_None;
	if (!IsAuthenticated()) { OutFailure = TEXT("UNAUTHENTICATED"); return false; }
	if (IsRunningDedicatedServer() || !GetLocalPlayer() || !GetWorld())
	{ OutFailure = TEXT("PLAYER_UNAVAILABLE"); return false; }
	if (bBusy) { OutFailure = TEXT("BUSY"); return false; }
	if (bMutation && bJournalBlocked) { OutFailure = TEXT("JOURNAL_UNAVAILABLE"); return false; }
	bBusy = true;
	RequestWorld = GetWorld();
	const bool bOriginalAttempt = bMutation && !bPendingAttempted;
	if (bMutation) { bPendingAttempted = true; }
	const uint64 CurrentGeneration = ++Generation;
	const TWeakObjectPtr<UProximaSocialSubsystem> WeakThis(this);
	Cancellation = MakeShared<FProximaSocialCancellation, ESPMode::ThreadSafe>();
	const auto Ticket = Cancellation.ToSharedRef();
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, CurrentGeneration, bMutation, bOriginalAttempt, Ticket, Origin = ServiceOrigin, Token = Bearer,
			Route, Json, Completion = MoveTemp(Completion)]() mutable
		{
			FProximaSocialResult Result = FProximaSocialTransport::Send(Origin, Route, Json, Token, Ticket);
			// Credential lifetime is bounded by the native request; never place it in a callback/result.
			Token.Reset();
			if (Ticket->bCancelled.load()) { return; }
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, CurrentGeneration, bMutation, bOriginalAttempt, Result = MoveTemp(Result), Completion = MoveTemp(Completion)]() mutable
				{
					if (UProximaSocialSubsystem* Self = WeakThis.Get())
					{ Self->Finish(CurrentGeneration, bMutation, bOriginalAttempt, MoveTemp(Result), MoveTemp(Completion)); }
				});
		});
	OnStateChanged.Broadcast();
	return true;
}

void UProximaSocialSubsystem::Finish(uint64 RequestGeneration, bool bMutation, bool bOriginalAttempt,
	FProximaSocialResult Result, FProximaSocialCompletion Completion)
{
	check(IsInGameThread());
	if (RequestGeneration != Generation || !IsAuthenticated()) { return; }
	if (!RequestWorld.IsValid() || RequestWorld.Get() != GetWorld()) { CancelRequest(); return; }
	bBusy = false;
	RequestWorld.Reset();
	Cancellation.Reset();
	const bool bAuthenticationRejected = Result.ErrorCode == TEXT("UNAUTHENTICATED");
	const bool bDefinitiveFirstDenial = FProximaSocialProtocol::IsDefinitiveFirstDenial(bOriginalAttempt, Result);
	if (bMutation && (Result.bSucceeded || bDefinitiveFirstDenial) && !RemoveJournal())
	{
		bJournalBlocked = true;
		Result.bSucceeded = false;
		Result.Body.Reset();
		Result.ErrorCode = TEXT("JOURNAL_UNAVAILABLE");
	}
	if (bAuthenticationRejected)
	{
		// Keep the receipt on disk, but never use a rejected credential again.
		Bearer.Reset();
		++SessionGeneration;
	}
	Completion.ExecuteIfBound(Result);
	if (RequestGeneration == Generation) { OnStateChanged.Broadcast(); }
}
