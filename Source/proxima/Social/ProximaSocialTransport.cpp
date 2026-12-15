#include "Social/ProximaSocialTransport.h"
#include "Social/ProximaSocialProtocol.h"
#include "HAL/PlatformTime.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/PreWindowsApi.h"
#include <winhttp.h>
#include "Windows/PostWindowsApi.h"
#include "Windows/HideWindowsPlatformTypes.h"
#pragma comment(lib, "winhttp.lib")

namespace
{
	struct FInternetHandle
	{
		HINTERNET Value = nullptr;
		explicit FInternetHandle(HINTERNET In) : Value(In) {}
		~FInternetHandle() { if (Value) { WinHttpCloseHandle(Value); } }
		FInternetHandle(const FInternetHandle&) = delete;
		FInternetHandle& operator=(const FInternetHandle&) = delete;
	};
}
#endif

FProximaSocialJournalLease::~FProximaSocialJournalLease()
{
#if PLATFORM_WINDOWS
	if (Handle) { CloseHandle(Handle); }
#endif
}

TSharedPtr<FProximaSocialJournalLease> FProximaSocialTransport::AcquireJournalLease(const FString& Path)
{
#if PLATFORM_WINDOWS
	HANDLE Handle = CreateFileW(*Path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (Handle == INVALID_HANDLE_VALUE) { return nullptr; }
	auto Lease = MakeShared<FProximaSocialJournalLease>();
	Lease->Handle = Handle;
	return Lease;
#else
	return nullptr;
#endif
}

bool FProximaSocialTransport::IsSupported()
{
#if PLATFORM_WINDOWS
	return true;
#else
	return false;
#endif
}

FProximaSocialResult FProximaSocialTransport::Send(const FString& Origin, const FString& Route, const FString& Json,
	const FString& PlayerBearer, const TSharedRef<FProximaSocialCancellation, ESPMode::ThreadSafe>& Cancellation)
{
	FProximaSocialResult Failure;
	Failure.ErrorCode = TEXT("SERVICE_UNAVAILABLE");
	Failure.bRetryable = true;
	if (!FProximaSocialProtocol::ValidateOrigin(Origin, true) || !Route.StartsWith(TEXT("/v1/")) ||
		Route.Len() > 256 || Json.Len() > 4096 || PlayerBearer.IsEmpty() || PlayerBearer.Len() > 8192)
	{ Failure.ErrorCode = TEXT("INVALID_ARGUMENT"); Failure.bRetryable = false; return Failure; }
	for (TCHAR C : Route)
	{
		if (!((C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '/' || C == '-' || C == '_'))
		{ Failure.ErrorCode = TEXT("INVALID_ARGUMENT"); Failure.bRetryable = false; return Failure; }
	}
	for (TCHAR C : PlayerBearer)
	{
		if (C <= 32 || C >= 127)
		{ Failure.ErrorCode = TEXT("INVALID_ARGUMENT"); Failure.bRetryable = false; return Failure; }
	}
#if PLATFORM_WINDOWS
	const double Deadline = FPlatformTime::Seconds() + 30.0;
	auto Cancelled = [&]() { return Cancellation->bCancelled.load() || FPlatformTime::Seconds() >= Deadline; };
	if (Cancelled()) { return Failure; }
	URL_COMPONENTS Parts{};
	Parts.dwStructSize = sizeof(Parts);
	Parts.dwHostNameLength = static_cast<DWORD>(-1);
	Parts.dwUrlPathLength = static_cast<DWORD>(-1);
	if (!WinHttpCrackUrl(*Origin, Origin.Len(), 0, &Parts)) { return Failure; }
	const FString Host(static_cast<int32>(Parts.dwHostNameLength), Parts.lpszHostName);
	FInternetHandle Session(WinHttpOpen(L"ProximaSocial/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
	if (!Session.Value || !WinHttpSetTimeouts(Session.Value, 5000, 5000, 5000, 5000) || Cancelled()) { return Failure; }
	DWORD SecureProtocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
	SecureProtocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
	if (!WinHttpSetOption(Session.Value, WINHTTP_OPTION_SECURE_PROTOCOLS, &SecureProtocols, sizeof(SecureProtocols)))
	{ return Failure; }
	FInternetHandle Connection(WinHttpConnect(Session.Value, *Host, Parts.nPort, 0));
	if (!Connection.Value || Cancelled()) { return Failure; }
	FInternetHandle Request(WinHttpOpenRequest(Connection.Value, Json.IsEmpty() ? L"GET" : L"POST", *Route,
		nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		Parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
	if (!Request.Value) { return Failure; }
	// Per-request policies are mandatory before attaching a credential. Do not rely
	// on engine-global redirect/proxy-auth settings shared with server transports.
	DWORD RedirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
	DWORD DisabledFeatures = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
	if (!WinHttpSetOption(Request.Value, WINHTTP_OPTION_REDIRECT_POLICY, &RedirectPolicy, sizeof(RedirectPolicy)) ||
		!WinHttpSetOption(Request.Value, WINHTTP_OPTION_DISABLE_FEATURE, &DisabledFeatures, sizeof(DisabledFeatures)) ||
		Cancelled()) { return Failure; }
	const FString Headers = FString(TEXT("Authorization: Bearer ")) + PlayerBearer +
		TEXT("\r\nAccept: application/json\r\nContent-Type: application/json\r\n");
	const FTCHARToUTF8 Utf8(*Json);
	if (!WinHttpSendRequest(Request.Value, *Headers, Headers.Len(),
		Json.IsEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<ANSICHAR*>(Utf8.Get()),
		Utf8.Length(), Utf8.Length(), 0) || Cancelled() || !WinHttpReceiveResponse(Request.Value, nullptr) || Cancelled())
	{ return Failure; }
	DWORD Status = 0;
	DWORD StatusSize = sizeof(Status);
	if (!WinHttpQueryHeaders(Request.Value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &Status, &StatusSize, WINHTTP_NO_HEADER_INDEX)) { return Failure; }
	if (Status == 401) { return FProximaSocialProtocol::ParseResponse(Status, FString()); }
	if (Status >= 300 && Status < 400)
	{
		Failure.HttpStatus = Status;
		Failure.ErrorCode = TEXT("REDIRECT_REJECTED");
		Failure.bRetryable = false;
		return Failure;
	}
	TArray<uint8> Bytes;
	for (;;)
	{
		if (Cancelled()) { return Failure; }
		uint8 Buffer[4096];
		DWORD Read = 0;
		if (!WinHttpReadData(Request.Value, Buffer, sizeof(Buffer), &Read)) { return Failure; }
		if (Read == 0) { break; }
		if (Bytes.Num() + Read > 131072) { Failure.ErrorCode = TEXT("INVALID_RESPONSE"); return Failure; }
		Bytes.Append(Buffer, static_cast<int32>(Read));
	}
	Bytes.Add(0);
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num() - 1);
	return FProximaSocialProtocol::ParseResponse(Status, FString(Decoded.Length(), Decoded.Get()));
#else
	Failure.ErrorCode = TEXT("PLATFORM_UNSUPPORTED");
	Failure.bRetryable = false;
	return Failure;
#endif
}
