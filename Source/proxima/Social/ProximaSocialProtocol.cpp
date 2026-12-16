#include "Social/ProximaSocialProtocol.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	bool SafeValue(const FString& Value, int32 Max = 256)
	{
		if (Value.IsEmpty() || Value.Len() > Max || Value.TrimStartAndEnd() != Value) { return false; }
		for (TCHAR C : Value) { if (C < 32 || C == 127) { return false; } }
		return true;
	}

	bool Encode(const TSharedRef<FJsonObject>& Object, FString& Json)
	{
		Json.Reset();
		return FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Json)) && Json.Len() <= 4096;
	}
}

bool FProximaSocialProtocol::ValidateOrigin(const FString& Origin, bool bAllowLoopbackDevelopment)
{
	const bool bHttps = Origin.StartsWith(TEXT("https://"), ESearchCase::CaseSensitive);
	const bool bHttp = Origin.StartsWith(TEXT("http://"), ESearchCase::CaseSensitive);
	if ((!bHttps && !bHttp) || Origin.Len() > 512) { return false; }
	FString Host = Origin.Mid(bHttps ? 8 : 7);
	if (Host.IsEmpty()) { return false; }
	for (TCHAR C : Host)
	{
		if (!((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') ||
			(C >= '0' && C <= '9') || C == '.' || C == '-' || C == ':' || C == '[' || C == ']'))
		{ return false; }
	}
	FString Port;
	if (Host.StartsWith(TEXT("[")))
	{
		if (!Host.StartsWith(TEXT("[::1]"))) { return false; }
		const FString Tail = Host.Mid(5);
		if (!Tail.IsEmpty() && !Tail.StartsWith(TEXT(":"))) { return false; }
		Port = Tail.IsEmpty() ? FString() : Tail.Mid(1);
		if (Tail == TEXT(":")) { return false; }
		Host = TEXT("[::1]");
	}
	else
	{
		int32 Colon;
		if (Host.FindChar(':', Colon))
		{
			Port = Host.Mid(Colon + 1);
			Host = Host.Left(Colon);
			if (Port.IsEmpty()) { return false; }
		}
		if (Host.IsEmpty() || Host.Contains(TEXT(":")) || Host.Contains(TEXT("[")) || Host.Contains(TEXT("]")) ||
			Host.StartsWith(TEXT(".")) || Host.EndsWith(TEXT(".")) || Host.Contains(TEXT(".."))) { return false; }
	}
	if (!Port.IsEmpty())
	{
		if (Port.Len() > 5) { return false; }
		for (TCHAR C : Port) { if (C < '0' || C > '9') { return false; } }
		const int32 Number = FCString::Atoi(*Port);
		if (Number < 1 || Number > 65535) { return false; }
	}
	return bHttps || (bAllowLoopbackDevelopment && (Host == TEXT("127.0.0.1") || Host == TEXT("[::1]")));
}

bool FProximaSocialProtocol::BuildMutation(EProximaSocialMutation Operation, const FString& Primary,
	const FString& Secondary, const FString& Key, FString& Route, FString& Json)
{
	if (!SafeValue(Primary, Operation == EProximaSocialMutation::CreateGuild ? 80 : 256) ||
		Key.IsEmpty() || Key.Len() > 128) { return false; }
	for (TCHAR C : Key)
	{
		if (!((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') ||
			C == '.' || C == '_' || C == ':' || C == '-')) { return false; }
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("idempotencyKey"), Key);
	const TCHAR* Field = nullptr;
	const TCHAR* Response = nullptr;
	bool bTarget = false;
	switch (Operation)
	{
	case EProximaSocialMutation::RequestFriend: Route = TEXT("/v1/friends/requests"); Field = TEXT("recipientAccountId"); break;
	case EProximaSocialMutation::AcceptFriend:
	case EProximaSocialMutation::DeclineFriend:
		Route = TEXT("/v1/friends/requests/respond"); Field = TEXT("requestId");
		Response = Operation == EProximaSocialMutation::AcceptFriend ? TEXT("ACCEPT") : TEXT("DECLINE"); break;
	case EProximaSocialMutation::WithdrawFriend: Route = TEXT("/v1/friends/requests/withdraw"); Field = TEXT("requestId"); break;
	case EProximaSocialMutation::RemoveFriend: Route = TEXT("/v1/friends/remove"); Field = TEXT("friendAccountId"); break;
	case EProximaSocialMutation::Block: Route = TEXT("/v1/friends/block"); Field = TEXT("accountId"); break;
	case EProximaSocialMutation::Unblock: Route = TEXT("/v1/friends/unblock"); Field = TEXT("accountId"); break;
	case EProximaSocialMutation::CreateGuild: Route = TEXT("/v1/guilds"); Field = TEXT("name"); break;
	case EProximaSocialMutation::InviteGuildMember: Route = TEXT("/v1/guilds/invitations"); Field = TEXT("guildId"); bTarget = true; break;
	case EProximaSocialMutation::AcceptGuildInvitation:
	case EProximaSocialMutation::DeclineGuildInvitation:
		Route = TEXT("/v1/guilds/invitations/respond"); Field = TEXT("invitationId");
		Response = Operation == EProximaSocialMutation::AcceptGuildInvitation ? TEXT("ACCEPT") : TEXT("DECLINE"); break;
	case EProximaSocialMutation::CancelGuildInvitation: Route = TEXT("/v1/guilds/invitations/cancel"); Field = TEXT("invitationId"); break;
	case EProximaSocialMutation::LeaveGuild: Route = TEXT("/v1/guilds/leave"); Field = TEXT("guildId"); break;
	case EProximaSocialMutation::RemoveGuildMember: Route = TEXT("/v1/guilds/members/remove"); Field = TEXT("guildId"); bTarget = true; break;
	case EProximaSocialMutation::ProposeGuildTransfer: Route = TEXT("/v1/guilds/transfers"); Field = TEXT("guildId"); bTarget = true; break;
	case EProximaSocialMutation::AcceptGuildTransfer:
	case EProximaSocialMutation::DeclineGuildTransfer:
		Route = TEXT("/v1/guilds/transfers/respond"); Field = TEXT("transferId");
		Response = Operation == EProximaSocialMutation::AcceptGuildTransfer ? TEXT("ACCEPT") : TEXT("DECLINE"); break;
	case EProximaSocialMutation::CancelGuildTransfer: Route = TEXT("/v1/guilds/transfers/cancel"); Field = TEXT("transferId"); break;
	case EProximaSocialMutation::DisbandGuild: Route = TEXT("/v1/guilds/disband"); Field = TEXT("guildId"); break;
	default: return false;
	}
	if (bTarget ? !SafeValue(Secondary) : !Secondary.IsEmpty()) { return false; }
	Body->SetStringField(Field, Primary);
	if (bTarget) { Body->SetStringField(TEXT("accountId"), Secondary); }
	if (Response) { Body->SetStringField(TEXT("response"), Response); }
	return Encode(Body, Json);
}

bool FProximaSocialProtocol::BuildRead(EProximaSocialRead Operation, const FString& GuildId, FString& Route, FString& Json)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	if (Operation != EProximaSocialRead::GuildMembers && !GuildId.IsEmpty()) { return false; }
	Json.Reset();
	switch (Operation)
	{
	case EProximaSocialRead::Friends: Route = TEXT("/v1/friends"); return true;
	case EProximaSocialRead::Guilds: Route = TEXT("/v1/guilds"); return true;
	case EProximaSocialRead::GuildInvitations: Route = TEXT("/v1/guilds/invitations"); return true;
	case EProximaSocialRead::GuildTransfers: Route = TEXT("/v1/guilds/transfers"); return true;
	case EProximaSocialRead::IncomingRequests:
	case EProximaSocialRead::OutgoingRequests:
		Route = TEXT("/v1/friends/requests/list");
		Body->SetStringField(TEXT("direction"), Operation == EProximaSocialRead::IncomingRequests ? TEXT("INCOMING") : TEXT("OUTGOING")); break;
	case EProximaSocialRead::GuildMembers:
		if (!SafeValue(GuildId)) { return false; }
		Route = TEXT("/v1/guilds/members/list"); Body->SetStringField(TEXT("guildId"), GuildId); break;
	default: return false;
	}
	return Encode(Body, Json);
}

bool FProximaSocialProtocol::IsDefinitiveFirstDenial(bool bOriginalAttempt, const FProximaSocialResult& Result)
{
	return bOriginalAttempt && Result.HttpStatus >= 400 && Result.HttpStatus < 500 &&
		(Result.ErrorCode == TEXT("UNAUTHENTICATED") || Result.ErrorCode == TEXT("FORBIDDEN") ||
		 Result.ErrorCode == TEXT("NOT_FOUND_OR_HIDDEN") || Result.ErrorCode == TEXT("INVALID_ARGUMENT") ||
		 Result.ErrorCode == TEXT("CONFLICT") || Result.ErrorCode == TEXT("INVALID_STATE") ||
		 Result.ErrorCode == TEXT("OWNER_MUST_TRANSFER_OR_DISBAND"));
}

FProximaSocialResult FProximaSocialProtocol::ParseResponse(int32 Status, const FString& Json)
{
	FProximaSocialResult Result;
	Result.HttpStatus = Status;
	Result.bRetryable = Status == 0 || Status == 408 || Status == 429 || Status >= 500;
	Result.ErrorCode = TEXT("SERVICE_UNAVAILABLE");
	if (Status == 401)
	{
		Result.bRetryable = false;
		Result.ErrorCode = TEXT("UNAUTHENTICATED");
		return Result;
	}
	TSharedPtr<FJsonObject> Body;
	bool bOk = false;
	if (Json.Len() > 131072 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Body) ||
		!Body.IsValid() || !Body->TryGetBoolField(TEXT("ok"), bOk))
	{
		Result.ErrorCode = TEXT("INVALID_RESPONSE");
		return Result;
	}
	if (Status == 200 && bOk)
	{
		Result.bSucceeded = true;
		Result.bRetryable = false;
		Result.ErrorCode = NAME_None;
		Result.Body = Body;
		return Result;
	}
	const TSharedPtr<FJsonObject>* Error = nullptr;
	FString Code;
	if (!bOk && Body->TryGetObjectField(TEXT("error"), Error) && Error && Error->IsValid() &&
		(*Error)->TryGetStringField(TEXT("code"), Code))
	{
		// Never pass arbitrary server text, block state, or unbounded FNames to the UI.
		if (Code == TEXT("BLOCKED") || Code == TEXT("NOT_FOUND_OR_HIDDEN")) { Result.ErrorCode = TEXT("NOT_FOUND_OR_HIDDEN"); }
		else if (Code == TEXT("UNAUTHENTICATED")) { Result.ErrorCode = TEXT("UNAUTHENTICATED"); }
		else if (Code == TEXT("FORBIDDEN")) { Result.ErrorCode = TEXT("FORBIDDEN"); }
		else if (Code == TEXT("CONFLICT")) { Result.ErrorCode = TEXT("CONFLICT"); }
		else if (Code == TEXT("INVALID_STATE")) { Result.ErrorCode = TEXT("INVALID_STATE"); }
		else if (Code == TEXT("INVALID_ARGUMENT")) { Result.ErrorCode = TEXT("INVALID_ARGUMENT"); }
		else if (Code == TEXT("OWNER_MUST_TRANSFER_OR_DISBAND")) { Result.ErrorCode = TEXT("OWNER_MUST_TRANSFER_OR_DISBAND"); }
	}
	return Result;
}

bool FProximaSocialProtocol::IsDefinitiveFirstDenial(bool bOriginalAttempt, const FProximaSocialResult& Result)
{
	return bOriginalAttempt && Result.HttpStatus >= 400 && Result.HttpStatus < 500 &&
		(Result.ErrorCode == TEXT("UNAUTHENTICATED") || Result.ErrorCode == TEXT("FORBIDDEN") ||
		 Result.ErrorCode == TEXT("NOT_FOUND_OR_HIDDEN") || Result.ErrorCode == TEXT("INVALID_ARGUMENT") ||
		 Result.ErrorCode == TEXT("CONFLICT") || Result.ErrorCode == TEXT("INVALID_STATE") ||
		 Result.ErrorCode == TEXT("OWNER_MUST_TRANSFER_OR_DISBAND"));
}
