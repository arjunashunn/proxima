#include "UI/ProximaRaidHUD.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Social/ProximaSocialSubsystem.h"

bool AProximaRaidHUD::IsSocialContext() const
{
	const AProximaGameState* State = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	return IsPrimaryMenuContext() && State && State->FrontendMode == EProximaFrontendMode::Title &&
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social;
}

UProximaSocialSubsystem* AProximaRaidHUD::GetLocalSocialSubsystem() const
{
	APlayerController* Controller = PlayerOwner;
	ULocalPlayer* LocalPlayer = IsValid(Controller) && Controller->IsLocalController()
		? Controller->GetLocalPlayer() : nullptr;
	return LocalPlayer ? LocalPlayer->GetSubsystem<UProximaSocialSubsystem>() : nullptr;
}

UProximaSocialSubsystem* AProximaRaidHUD::SynchronizeSocialSession()
{
	UProximaSocialSubsystem* Social = GetLocalSocialSubsystem();
	if (SocialViewOwner.Get() != Social ||
		(Social && SocialView.SessionGeneration != Social->GetSessionGeneration()))
	{
		const int32 CurrentTab = SocialView.Tab;
		SocialView.Reset();
		SocialView.Tab = CurrentTab;
		SocialViewOwner = Social;
		SocialView.SessionGeneration = Social ? Social->GetSessionGeneration() : 0;
		SocialView.Feedback = TEXT("Social session changed. Refresh to load current data.");
	}
	else if (SocialView.bPending && Social && !Social->IsBusy())
	{
		++SocialView.Generation;
		SocialView.bPending = false;
		SocialView.bLoaded = false;
		SocialView.Entries.Reset();
		SocialView.ConfirmAcceptId.Reset();
		SocialView.Feedback = TEXT("Social request interrupted; its outcome may be unconfirmed. Refresh or retry the pending operation.");
	}
	return Social;
}

void AProximaRaidHUD::RequestSocialView()
{
	if (!IsSocialContext()) { return; }
	UProximaSocialSubsystem* Social = SynchronizeSocialSession();
	if (SocialView.bPending) { return; }
	SocialView.ConfirmAcceptId.Reset();
	SocialView.Entries.Reset();
	SocialView.bLoaded = false;
	EProximaSocialRead Operation;
	if (!SocialView.TryReadOperation(Operation))
	{
		SocialView.Feedback = TEXT("Party and matchmaking are not connected in this client. No queue or party state is available here.");
		return;
	}
	if (!Social || !Social->IsAuthenticated())
	{
		SocialView.Feedback = TEXT("Social service unavailable: authenticated player session required.");
		return;
	}
	if (Social->IsBusy())
	{
		SocialView.Feedback = TEXT("Social service is busy. Refresh when the current request finishes.");
		return;
	}
	const uint64 Generation = ++SocialView.Generation;
	const uint64 SessionGeneration = Social->GetSessionGeneration();
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	const TWeakObjectPtr<UProximaSocialSubsystem> WeakSocial(Social);
	SocialView.bPending = true;
	SocialView.Feedback = TEXT("Loading social data...");
	FName Failure;
	const bool bQueued = Social->Read(Operation, FString(),
		FProximaSocialCompletion::CreateLambda([WeakHud, WeakSocial, Generation, SessionGeneration](const FProximaSocialResult& Result)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			UProximaSocialSubsystem* Current = WeakSocial.Get();
			if (!HUD || !Current || HUD->GetLocalSocialSubsystem() != Current ||
				Current->GetSessionGeneration() != SessionGeneration || !HUD->IsSocialContext() ||
				!HUD->SocialView.IsCurrentResponse(Generation, SessionGeneration))
			{
				return;
			}
			HUD->SocialView.bPending = false;
			HUD->FrontendLayout.Reset();
			if (!Result.bSucceeded)
			{
				HUD->SocialView.Feedback = FString::Printf(TEXT("Social data unavailable (%s). Refresh to retry."),
					Result.ErrorCode.IsNone() ? TEXT("unknown") : *Result.ErrorCode.ToString());
			}
			else if (!HUD->SocialView.ReadBody(Result.Body))
			{
				HUD->SocialView.Feedback = TEXT("Social service returned an invalid list. Refresh to retry.");
			}
			else
			{
				HUD->SocialView.Feedback = TEXT("Social list received. Refresh for current state.");
			}
		}), Failure);
	if (!bQueued && SocialView.Generation == Generation && SocialView.bPending)
	{
		SocialView.bPending = false;
		SocialView.Feedback = FString::Printf(TEXT("Social request not sent (%s). Refresh to retry."),
			Failure.IsNone() ? TEXT("unknown") : *Failure.ToString());
	}
}

void AProximaRaidHUD::ChangeSocialTab(int32 Direction)
{
	if (!IsSocialContext()) { return; }
	SynchronizeSocialSession();
	if (SocialView.bPending || Direction == 0) { return; }
	SocialView.MoveTab(Direction);
	RequestSocialView();
}

void AProximaRaidHUD::AcceptSocialSelection()
{
	if (!IsSocialContext()) { return; }
	UProximaSocialSubsystem* Social = SynchronizeSocialSession();
	EProximaSocialMutation Operation;
	FString Id;
	if (!Social || !Social->IsAuthenticated())
	{
		SocialView.Feedback = TEXT("Social service unavailable: authenticated player session required.");
		return;
	}
	if (!SocialView.SelectedAcceptOperation(Operation, Id))
	{
		SocialView.Feedback = TEXT("Select an incoming request, invitation, or transfer to accept.");
		return;
	}
	if (Social->IsJournalBlocked() || Social->HasPendingMutation())
	{
		SocialView.Feedback = TEXT("A previous social operation needs recovery; retry it before another change.");
		return;
	}
	if (SocialView.ConfirmAcceptId != Id)
	{
		SocialView.ConfirmAcceptId = Id;
		SocialView.Feedback = SocialView.Tab == 5
			? TEXT("Accept guild ownership transfer? Press Enter / South again to confirm.")
			: SocialView.Tab == 4 ? TEXT("Accept guild invitation? Press Enter / South again to confirm.")
			: TEXT("Accept friend request? Press Enter / South again to confirm.");
		return;
	}
	SocialView.ConfirmAcceptId.Reset();
	SubmitSocialMutation(false);
}

void AProximaRaidHUD::RetrySocialMutation()
{
	if (!IsSocialContext()) { return; }
	SynchronizeSocialSession();
	SubmitSocialMutation(true);
}

void AProximaRaidHUD::SubmitSocialMutation(bool bRetry)
{
	UProximaSocialSubsystem* Social = SynchronizeSocialSession();
	if (!Social || !Social->IsAuthenticated() || Social->IsBusy() || SocialView.bPending)
	{
		SocialView.Feedback = TEXT("Social request unavailable or busy. Refresh and retry.");
		return;
	}
	if (bRetry && !Social->HasPendingMutation())
	{
		SocialView.Feedback = Social->IsJournalBlocked()
			? TEXT("Social recovery journal unavailable; operator recovery is required.")
			: TEXT("No pending social operation to retry.");
		return;
	}
	EProximaSocialMutation Operation;
	FString Id;
	if (!bRetry && !SocialView.SelectedAcceptOperation(Operation, Id)) { return; }
	const uint64 Generation = ++SocialView.Generation;
	const uint64 SessionGeneration = Social->GetSessionGeneration();
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	const TWeakObjectPtr<UProximaSocialSubsystem> WeakSocial(Social);
	SocialView.bPending = true;
	SocialView.Feedback = TEXT("Social request submitted; awaiting confirmation.");
	FProximaSocialCompletion Completion = FProximaSocialCompletion::CreateLambda(
		[WeakHud, WeakSocial, Generation, SessionGeneration](const FProximaSocialResult& Result)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			UProximaSocialSubsystem* Current = WeakSocial.Get();
			if (!HUD || !Current || HUD->GetLocalSocialSubsystem() != Current ||
				Current->GetSessionGeneration() != SessionGeneration || !HUD->IsSocialContext() ||
				!HUD->SocialView.IsCurrentResponse(Generation, SessionGeneration))
			{
				return;
			}
			HUD->SocialView.bPending = false;
			HUD->SocialView.bLoaded = false;
			HUD->SocialView.Entries.Reset();
			HUD->FrontendLayout.Reset();
			HUD->SocialView.Feedback = FProximaSocialView::MutationOutcomeText(Result.bSucceeded,
				Current->IsJournalBlocked(), Current->HasPendingMutation(), Result.ErrorCode);
		});
	FName Failure;
	const bool bQueued = bRetry ? Social->RetryPendingMutation(MoveTemp(Completion), Failure)
		: Social->Mutate(Operation, Id, FString(), MoveTemp(Completion), Failure);
	if (!bQueued && SocialView.Generation == Generation && SocialView.bPending)
	{
		SocialView.bPending = false;
		SocialView.Feedback = FString::Printf(TEXT("Social request not sent (%s)."),
			Failure.IsNone() ? TEXT("unknown") : *Failure.ToString());
	}
}
