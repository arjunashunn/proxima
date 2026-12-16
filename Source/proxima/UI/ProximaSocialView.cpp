#include "UI/ProximaSocialView.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

void FProximaSocialView::Reset()
{
	++Generation;
	Tab = 0;
	Selected = 0;
	SessionGeneration = 0;
	bLoaded = false;
	bPending = false;
	Feedback.Reset();
	ConfirmAcceptId.Reset();
	Entries.Reset();
}

void FProximaSocialView::MoveTab(int32 Direction)
{
	if (Direction == 0) { return; }
	Tab = (Tab + TabCount + (Direction > 0 ? 1 : -1)) % TabCount;
	Selected = 0;
	++Generation;
	bLoaded = false;
	bPending = false;
	Feedback.Reset();
	ConfirmAcceptId.Reset();
	Entries.Reset();
}

void FProximaSocialView::MoveSelection(int32 Direction)
{
	if (!Entries.IsEmpty() && Direction != 0)
	{
		Selected = FMath::Clamp(Selected + (Direction > 0 ? 1 : -1), 0, Entries.Num() - 1);
		ConfirmAcceptId.Reset();
	}
}

bool FProximaSocialView::TryReadOperation(EProximaSocialRead& OutOperation) const
{
	switch (Tab)
	{
	case 0: OutOperation = EProximaSocialRead::Friends; return true;
	case 1: OutOperation = EProximaSocialRead::IncomingRequests; return true;
	case 2: OutOperation = EProximaSocialRead::OutgoingRequests; return true;
	case 3: OutOperation = EProximaSocialRead::Guilds; return true;
	case 4: OutOperation = EProximaSocialRead::GuildInvitations; return true;
	case 5: OutOperation = EProximaSocialRead::GuildTransfers; return true;
	default: return false;
	}
}

const TCHAR* FProximaSocialView::TabText() const
{
	switch (Tab)
	{
	case 1: return TEXT("INCOMING FRIEND REQUESTS");
	case 2: return TEXT("OUTGOING FRIEND REQUESTS");
	case 3: return TEXT("GUILDS");
	case 4: return TEXT("GUILD INVITATIONS");
	case 5: return TEXT("GUILD TRANSFERS");
	case 6: return TEXT("PARTY / MATCHMAKING");
	default: return TEXT("FRIENDS");
	}
}

bool FProximaSocialView::ReadBody(const TSharedPtr<FJsonObject>& Body)
{
	EProximaSocialRead Operation;
	if (!TryReadOperation(Operation)) { return false; }
	const TCHAR* ArrayName = Tab == 0 ? TEXT("friends") : Tab <= 2 ? TEXT("requests") :
		Tab == 3 ? TEXT("guilds") : Tab == 4 ? TEXT("invitations") : TEXT("transfers");
	const TCHAR* IdName = Tab == 0 ? TEXT("accountId") : Tab <= 2 ? TEXT("requestId") :
		Tab == 3 ? TEXT("guildId") : Tab == 4 ? TEXT("invitationId") : TEXT("transferId");
	const TCHAR* LabelName = Tab <= 2 ? TEXT("accountId") : TEXT("name");
	bool bOk = false;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk) || !bOk ||
		!Body->TryGetArrayField(ArrayName, Values) || !Values || Values->Num() > 4096)
	{
		return false;
	}
	TArray<FProximaSocialViewEntry> Parsed;
	TSet<FString> Ids;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		FProximaSocialViewEntry Entry;
		if (!Object.IsValid() ||
			!Object->HasTypedField<EJson::String>(IdName) || !Object->TryGetStringField(IdName, Entry.Id) ||
			Entry.Id.TrimStartAndEnd().IsEmpty() || Entry.Id.Len() > 128 || Ids.Contains(Entry.Id) ||
			!Object->HasTypedField<EJson::String>(LabelName) || !Object->TryGetStringField(LabelName, Entry.Label) ||
			Entry.Label.TrimStartAndEnd().IsEmpty() || Entry.Label.Len() > 128)
		{
			return false;
		}
		if (Tab >= 3)
		{
			FString GuildId;
			if (!Object->HasTypedField<EJson::String>(TEXT("guildId")) ||
				!Object->TryGetStringField(TEXT("guildId"), GuildId) ||
				GuildId.TrimStartAndEnd().IsEmpty() || GuildId.Len() > 128)
			{
				return false;
			}
			Entry.Label = FString::Printf(TEXT("[%s] %s"), *GuildId, *Entry.Label);
		}
		Ids.Add(Entry.Id);
		Parsed.Add(MoveTemp(Entry));
	}
	Entries = MoveTemp(Parsed);
	Selected = FMath::Clamp(Selected, 0, FMath::Max(0, Entries.Num() - 1));
	bLoaded = true;
	return true;
}

bool FProximaSocialView::SelectedAcceptOperation(EProximaSocialMutation& OutOperation, FString& OutId) const
{
	OutId.Reset();
	if (!bLoaded || bPending || !Entries.IsValidIndex(Selected)) { return false; }
	switch (Tab)
	{
	case 1: OutOperation = EProximaSocialMutation::AcceptFriend; break;
	case 4: OutOperation = EProximaSocialMutation::AcceptGuildInvitation; break;
	case 5: OutOperation = EProximaSocialMutation::AcceptGuildTransfer; break;
	default: return false;
	}
	OutId = Entries[Selected].Id;
	return true;
}

bool FProximaSocialView::IsCurrentResponse(uint64 RequestGeneration, uint64 CurrentSessionGeneration) const
{
	return bPending && Generation == RequestGeneration && SessionGeneration == CurrentSessionGeneration;
}

FString FProximaSocialView::MutationOutcomeText(bool bSucceeded, bool bJournalBlocked, bool bPending, FName ErrorCode)
{
	if (bSucceeded) { return TEXT("Social operation confirmed. Refresh the list."); }
	if (bJournalBlocked) { return TEXT("Social recovery journal unavailable; operator recovery is required."); }
	const FString Code = ErrorCode.IsNone() ? TEXT("unknown") : ErrorCode.ToString();
	return bPending
		? FString::Printf(TEXT("Social outcome unconfirmed (%s); retry the same operation."), *Code)
		: FString::Printf(TEXT("Social request denied (%s). Refresh the list."), *Code);
}
