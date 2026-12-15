#if WITH_DEV_AUTOMATION_TESTS

#include "Social/ProximaSocialProtocol.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaSocialOriginTest, "Proxima.Social.OriginPolicy",
	EAutomationTestFlags::ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FProximaSocialOriginTest::RunTest(const FString&)
{
	TestTrue(TEXT("TLS origin"), FProximaSocialProtocol::ValidateOrigin(TEXT("https://social.example:443"), false));
	TestTrue(TEXT("Explicit development loopback"), FProximaSocialProtocol::ValidateOrigin(TEXT("http://127.0.0.1:8124"), true));
	TestTrue(TEXT("Explicit IPv6 loopback"), FProximaSocialProtocol::ValidateOrigin(TEXT("http://[::1]:8124"), true));
	const TCHAR* Rejected[] = { TEXT("http://127.0.0.1:8124"), TEXT("http://localhost:8124"),
		TEXT("http://127.0.0.1.evil:8124"), TEXT("http://192.168.1.1"),
		TEXT("https://user:secret@social.example"), TEXT("https://social.example/path"),
		TEXT("https://social.example?token=secret"), TEXT("https://social.example#fragment"),
		TEXT("https://social.example:0"), TEXT("https://social.example:65536"),
		TEXT("https://social.example:"), TEXT("https://social.example\\evil"), TEXT("https://social.example\r\n") };
	for (const TCHAR* Origin : Rejected)
	{
		const bool bDevelopment = FString(Origin) != TEXT("http://127.0.0.1:8124");
		TestFalse(Origin, FProximaSocialProtocol::ValidateOrigin(Origin, bDevelopment));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaSocialMutationTest, "Proxima.Social.MutationContract",
	EAutomationTestFlags::ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FProximaSocialMutationTest::RunTest(const FString&)
{
	FString Route, Json, RetryRoute, RetryJson;
	TestTrue(TEXT("Build friend acceptance"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::AcceptFriend, TEXT("request-1"), TEXT(""), TEXT("operation-1"), Route, Json));
	TestEqual(TEXT("Acceptance route"), Route, FString(TEXT("/v1/friends/requests/respond")));
	TSharedPtr<FJsonObject> Body;
	TestTrue(TEXT("Valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Body));
	if (Body)
	{
		TestEqual(TEXT("Request identity, not acting identity"), Body->GetStringField(TEXT("requestId")), FString(TEXT("request-1")));
		TestEqual(TEXT("Explicit acceptance"), Body->GetStringField(TEXT("response")), FString(TEXT("ACCEPT")));
		TestFalse(TEXT("No client authentication identity"), Body->HasField(TEXT("actorAccountId")));
	}
	TestTrue(TEXT("Replay same mutation"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::AcceptFriend, TEXT("request-1"), TEXT(""), TEXT("operation-1"), RetryRoute, RetryJson));
	TestEqual(TEXT("Replay payload stable"), RetryJson, Json);
	TestFalse(TEXT("Reject unrelated payload"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::AcceptFriend, TEXT("request-1"), TEXT("unexpected"), TEXT("operation-1"), Route, Json));
	TestFalse(TEXT("Reject header-like input"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::RequestFriend, TEXT("target\r\nbad"), TEXT(""), TEXT("operation-1"), Route, Json));
	TestFalse(TEXT("Owner action needs target"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::InviteGuildMember, TEXT("guild-1"), TEXT(""), TEXT("operation-1"), Route, Json));
	TestTrue(TEXT("Owner invitation payload"), FProximaSocialProtocol::BuildMutation(
		EProximaSocialMutation::InviteGuildMember, TEXT("guild-1"), TEXT("account-2"), TEXT("operation-1"), Route, Json));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaSocialPrivacyTest, "Proxima.Social.ResponsePrivacy",
	EAutomationTestFlags::ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FProximaSocialPrivacyTest::RunTest(const FString&)
{
	const FProximaSocialResult Hidden = FProximaSocialProtocol::ParseResponse(404,
		TEXT("{\"ok\":false,\"error\":{\"code\":\"BLOCKED\",\"message\":\"private\"}}"));
	TestFalse(TEXT("Denied"), Hidden.bSucceeded);
	TestEqual(TEXT("No block disclosure"), Hidden.ErrorCode, FName(TEXT("NOT_FOUND_OR_HIDDEN")));
	TestFalse(TEXT("No raw error body"), Hidden.Body.IsValid());
	TestTrue(TEXT("Original definitive denial can release its journal"),
		FProximaSocialProtocol::IsDefinitiveFirstDenial(true, Hidden));
	TestFalse(TEXT("Denial after recovery cannot disprove a prior commit"),
		FProximaSocialProtocol::IsDefinitiveFirstDenial(false, Hidden));
	const FProximaSocialResult Unknown = FProximaSocialProtocol::ParseResponse(500,
		TEXT("{\"ok\":false,\"error\":{\"code\":\"arbitrary-sensitive-text\"}}"));
	TestEqual(TEXT("Unknown code sanitized"), Unknown.ErrorCode, FName(TEXT("SERVICE_UNAVAILABLE")));
	TestTrue(TEXT("Server failure retryable"), Unknown.bRetryable);
	TestFalse(TEXT("Server failure must retain the original operation"),
		FProximaSocialProtocol::IsDefinitiveFirstDenial(true, Unknown));
	TestFalse(TEXT("Redirect is not success"), FProximaSocialProtocol::ParseResponse(302, TEXT("{\"ok\":true}")).bSucceeded);
	TestFalse(TEXT("Malformed response is not success"), FProximaSocialProtocol::ParseResponse(200, TEXT("{}")).bSucceeded);
	TestEqual(TEXT("Malformed 401 still invalidates rejected credential"),
		FProximaSocialProtocol::ParseResponse(401, TEXT("not-json")).ErrorCode, FName(TEXT("UNAUTHENTICATED")));
	TestTrue(TEXT("Real list envelope"), FProximaSocialProtocol::ParseResponse(200, TEXT("{\"ok\":true,\"friends\":[]}")).bSucceeded);
	return true;
}

#endif
