#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaSocialView.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	TSharedPtr<FJsonObject> ParseSocialViewJson(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		return Object;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaSocialViewTest,
	"Proxima.UI.SocialView", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaSocialViewTest::RunTest(const FString& Parameters)
{
	FProximaSocialView View;
	View.SessionGeneration = 7;
	View.bPending = true;
	TestTrue(TEXT("A current request in the same authenticated session can update"),
		View.IsCurrentResponse(View.Generation, 7));
	TestFalse(TEXT("Another authenticated session cannot apply the reply"),
		View.IsCurrentResponse(View.Generation, 8));
	View.bPending = false;
	TestTrue(TEXT("Friends are loaded from the actual response"),
		View.ReadBody(ParseSocialViewJson(TEXT("{\"ok\":true,\"friends\":[{\"relationshipId\":\"r1\",")
			TEXT("\"accountId\":\"account-b\",\"establishedAt\":100}]}"))) &&
		View.Entries.Num() == 1 && View.Entries[0].Label == TEXT("account-b"));
	EProximaSocialMutation Operation;
	FString Id;
	TestFalse(TEXT("Browsing friends does not invent an accept action"), View.SelectedAcceptOperation(Operation, Id));
	const uint64 Generation = View.Generation;
	View.MoveTab(1);
	EProximaSocialRead ReadOperation;
	TestTrue(TEXT("Switching tabs invalidates prior entries and callbacks"),
		View.Generation != Generation && View.Entries.IsEmpty() && !View.bLoaded &&
		View.TryReadOperation(ReadOperation) && ReadOperation == EProximaSocialRead::IncomingRequests);
	View.bPending = true;
	TestFalse(TEXT("A prior tab response cannot update the new tab"), View.IsCurrentResponse(Generation, 7));
	View.bPending = false;
	TestTrue(TEXT("Incoming requests use the service request ID"),
		View.ReadBody(ParseSocialViewJson(TEXT("{\"ok\":true,\"requests\":[{\"requestId\":\"req-1\",")
			TEXT("\"accountId\":\"account-b\",\"createdAt\":100}]}"))) &&
		View.SelectedAcceptOperation(Operation, Id) && Operation == EProximaSocialMutation::AcceptFriend &&
		Id == TEXT("req-1"));
	View.bPending = true;
	TestFalse(TEXT("Pending requests cannot submit another action"), View.SelectedAcceptOperation(Operation, Id));
	View.bPending = false;
	View.MoveTab(1);
	TestTrue(TEXT("Outgoing requests remain browsable"), View.ReadBody(ParseSocialViewJson(
		TEXT("{\"ok\":true,\"requests\":[{\"requestId\":\"req-2\",\"accountId\":\"account-c\",\"createdAt\":100}]}"))));
	TestFalse(TEXT("Outgoing requests are not accepted as incoming"), View.SelectedAcceptOperation(Operation, Id));
	View.MoveTab(1);
	TestTrue(TEXT("Guild names identify their guild"), View.ReadBody(ParseSocialViewJson(
		TEXT("{\"ok\":true,\"guilds\":[{\"guildId\":\"guild-1\",\"name\":\"Crew\",\"role\":\"MEMBER\"}]}"))) &&
		View.Entries.Num() == 1 && View.Entries[0].Label.Contains(TEXT("guild-1")));
	View.MoveTab(1);
	TestTrue(TEXT("Guild invitation actions use the invitation ID"), View.ReadBody(ParseSocialViewJson(
		TEXT("{\"ok\":true,\"invitations\":[{\"invitationId\":\"invite-1\",\"guildId\":\"guild-1\",\"name\":\"Crew\"}]}"))) &&
		View.SelectedAcceptOperation(Operation, Id) && Operation == EProximaSocialMutation::AcceptGuildInvitation &&
		Id == TEXT("invite-1"));
	View.MoveTab(1);
	TestTrue(TEXT("Guild transfer actions use the transfer ID"), View.ReadBody(ParseSocialViewJson(
		TEXT("{\"ok\":true,\"transfers\":[{\"transferId\":\"transfer-1\",\"guildId\":\"guild-1\",\"name\":\"Crew\"}]}"))) &&
		View.SelectedAcceptOperation(Operation, Id) && Operation == EProximaSocialMutation::AcceptGuildTransfer &&
		Id == TEXT("transfer-1"));
	View.MoveTab(1);
	TestFalse(TEXT("Unconnected party/matchmaking does not dispatch a social read"), View.TryReadOperation(ReadOperation));
	TestFalse(TEXT("Unconnected party/matchmaking never accepts fabricated lists"),
		View.ReadBody(ParseSocialViewJson(TEXT("{\"ok\":true,\"friends\":[]}"))));
	View.MoveTab(1);
	TestFalse(TEXT("Malformed response is not an empty list"), View.ReadBody(ParseSocialViewJson(TEXT("{\"ok\":true}"))));
	TestFalse(TEXT("Wrong list item types are rejected"), View.ReadBody(ParseSocialViewJson(
		TEXT("{\"ok\":true,\"friends\":[{\"accountId\":7}]}"))));
	TestTrue(TEXT("A real empty list is distinguishable"), View.ReadBody(ParseSocialViewJson(TEXT("{\"ok\":true,\"friends\":[]}"))) &&
		View.bLoaded && View.Entries.IsEmpty());
	View.Reset();
	TestTrue(TEXT("Reset clears visible social data"), !View.bLoaded && !View.bPending && View.Entries.IsEmpty());
	TestTrue(TEXT("A definitive denial without a pending key is shown as denied"),
		FProximaSocialView::MutationOutcomeText(false, false, false, FName(TEXT("NOT_FOUND_OR_HIDDEN"))).Contains(TEXT("denied")));
	TestTrue(TEXT("An ambiguous retry remains unconfirmed"),
		FProximaSocialView::MutationOutcomeText(false, false, true, FName(TEXT("NOT_FOUND_OR_HIDDEN"))).Contains(TEXT("unconfirmed")));
	TestTrue(TEXT("Journal failure requires operator recovery"),
		FProximaSocialView::MutationOutcomeText(false, true, true, FName(TEXT("JOURNAL_UNAVAILABLE"))).Contains(TEXT("operator recovery")));
	return true;
}

#endif
