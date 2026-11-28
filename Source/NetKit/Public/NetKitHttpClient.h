#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "NetKitTypes.h"
#include "NetKitJson.h"

class INetKitAuth;
class INetKitEnvelope;

struct FNetKitHttpRequest
{
	FString Verb = TEXT("GET");
	// Relative to the client's base URL ("/projects") or absolute ("https://host/path").
	FString Path;
	// Added on top of the client's default headers (same name replaces it).
	TMap<FString, FString> Headers;
	// Text body, sent as UTF-8. Empty = no body.
	FString Body;
	// Content-Type of Body.
	FString ContentType = TEXT("application/json");
	// Safe to send twice (GET, PUT, DELETE, or a POST the server treats as idempotent). Only these are retried.
	bool bIdempotent = false;
	// Signed with the client's INetKitAuth (false for the login itself, for instance).
	bool bAuthenticated = true;
	// <= 0 uses the client's timeout.
	float TimeoutSeconds = 0.f;

	// GET/HEAD/OPTIONS/PUT/DELETE are idempotent by definition; POST/PATCH are not.
	static bool IsIdempotentVerb(const FString& Verb);
	// Verb + Path with bIdempotent set from the verb.
	static FNetKitHttpRequest Make(const FString& Verb, const FString& Path);
};

struct FNetKitHttpResponse
{
	// HTTP status. 0 = the request never got an answer (see Error).
	int32 Status = 0;
	// The server answered, with any status.
	bool bConnected = false;
	FString Body;
	// Case-insensitive lookup (TMap<FString> compares ignoring case).
	TMap<FString, FString> Headers;
	// Set only when there was no answer: not_configured, insecure_url or network_error.
	FNetKitError Error;
	// 1 = first try, 2+ = retried.
	int32 Attempts = 0;

	bool IsSuccess() const { return Status >= 200 && Status < 300; }
	FString GetHeader(const FString& Name) const { return Headers.FindRef(Name); }
};

/**
 * Generic HTTP transport (plain C++, no UObject). Callbacks run on the game thread.
 * The server-specific parts are pluggable:
 *  - INetKitAuth: how requests are signed, and how a 401 is renewed (NetKitAuth.h).
 *  - INetKitEnvelope: where data and errors are in the response (NetKitEnvelope.h), used by SendJson/SendStruct.
 *
 *   TSharedRef<FNetKitHttpClient> Http = MakeShared<FNetKitHttpClient>(TEXT("https://api.example.com/v1"));
 *   Http->SetAuth(MakeShared<FNetKitBearerAuth>(Token));
 *   Http->SendStruct<FItem>(FNetKitHttpRequest::Make(TEXT("GET"), TEXT("/items/42")),
 *       [](const FItem& Item, const FNetKitError& Error) { ... });
 */
class NETKIT_API FNetKitHttpClient : public TSharedFromThis<FNetKitHttpClient>
{
public:
	using FOnResponse = TFunction<void(const FNetKitHttpResponse& /*Response*/)>;
	using FOnJson = TFunction<void(const TSharedPtr<FJsonValue>& /*Data, null on error*/, const FNetKitError& /*Error*/)>;

	explicit FNetKitHttpClient(const FString& InBaseUrl = FString());

	// Checked with NetKit::CheckUrl: a refused URL makes every relative request fail with insecure_url.
	void SetBaseUrl(const FString& InBaseUrl);
	const FString& GetBaseUrl() const { return BaseUrl; }
	// Empty when the base URL passed the URL policy; otherwise the reason.
	const FString& GetBaseUrlError() const { return BaseUrlError; }

	// Allows http:// to any host (tests only). Checks the base URL again.
	void SetAllowInsecure(bool bInAllowInsecure);
	bool GetAllowInsecure() const { return bAllowInsecure; }

	void SetTimeout(float Seconds) { TimeoutSeconds = Seconds; }

	// Retries of idempotent requests on network failure or a retryable status (0-5).
	void SetMaxRetries(int32 InMaxRetries) { MaxRetries = FMath::Clamp(InMaxRetries, 0, 5); }

	// Sent with every request. An empty value removes the header.
	void SetDefaultHeader(const FString& Name, const FString& Value);

	// Null = requests go unsigned.
	void SetAuth(TSharedPtr<INetKitAuth> InAuth) { Auth = MoveTemp(InAuth); }
	TSharedPtr<INetKitAuth> GetAuth() const { return Auth; }

	// Null = FNetKitJsonEnvelope (the body is the data).
	void SetEnvelope(TSharedPtr<const INetKitEnvelope> InEnvelope);
	TSharedRef<const INetKitEnvelope> GetEnvelope() const { return Envelope; }

	// Raw: status, headers and body. Configuration errors (no base URL, refused URL) call OnDone right away.
	void Send(const FNetKitHttpRequest& Request, FOnResponse OnDone);

	// Through the envelope: the data, or the server's (or the transport's) error.
	void SendJson(const FNetKitHttpRequest& Request, FOnJson OnDone);

	// Through the envelope, converted to a USTRUCT or TArray<USTRUCT> by property name.
	template <typename T>
	void SendStruct(const FNetKitHttpRequest& Request, TFunction<void(const T& /*Result*/, const FNetKitError& /*Error*/)> OnDone)
	{
		SendJson(Request, [OnDone = MoveTemp(OnDone)](const TSharedPtr<FJsonValue>& Data, const FNetKitError& Error)
		{
			T Result{};
			if (Error.IsSet())
			{
				if (OnDone) OnDone(Result, Error);
				return;
			}
			const bool bOk = NetKitJson::ToStruct(Data, Result);
			if (OnDone) OnDone(Result, bOk ? FNetKitError() : FNetKitError::Make(0, TEXT("parse_error"), TEXT("A resposta não tem o formato esperado.")));
		});
	}

	// 0 (no answer), 429, 502, 503 and 504: worth waiting and trying again.
	static bool IsRetryableStatus(int32 Status);

	// Percent-encodes a value for a path segment or query ("a/b c" -> "a%2Fb%20c").
	static FString UrlEncode(const FString& Value);

private:
	bool ResolveUrl(const FString& Path, FString& OutUrl, FNetKitError& OutError) const;
	void Attempt(const TSharedRef<const FNetKitHttpRequest>& Request, int32 AttemptIndex, bool bAfterRefresh, FOnResponse OnDone);
	// One Refresh in flight at a time; every request that got a 401 meanwhile waits for it.
	void QueueRefresh(TFunction<void(bool /*bRenewed*/)> Waiter);

	FString BaseUrl;
	FString BaseUrlError;
	TMap<FString, FString> DefaultHeaders;
	float TimeoutSeconds = 30.f;
	int32 MaxRetries = 2;
	bool bAllowInsecure = false;

	TSharedPtr<INetKitAuth> Auth;
	TSharedRef<const INetKitEnvelope> Envelope;

	bool bRefreshing = false;
	TArray<TFunction<void(bool)>> RefreshWaiters;
};
