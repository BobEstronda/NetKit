#include "NetKitHttpClient.h"
#include "NetKitModule.h"
#include "NetKitUrlPolicy.h"
#include "NetKitAuth.h"
#include "NetKitEnvelope.h"
#include "Containers/Ticker.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

namespace
{
	bool IsAbsoluteUrl(const FString& Path)
	{
		return Path.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase) || Path.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// FNetKitHttpRequest
// ---------------------------------------------------------------------------------------------------------------------

bool FNetKitHttpRequest::IsIdempotentVerb(const FString& Verb)
{
	return Verb == TEXT("GET") || Verb == TEXT("HEAD") || Verb == TEXT("OPTIONS") || Verb == TEXT("PUT") || Verb == TEXT("DELETE");
}

FNetKitHttpRequest FNetKitHttpRequest::Make(const FString& Verb, const FString& Path)
{
	FNetKitHttpRequest Request;
	Request.Verb = Verb;
	Request.Path = Path;
	Request.bIdempotent = IsIdempotentVerb(Verb);
	return Request;
}

// ---------------------------------------------------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------------------------------------------------

FNetKitHttpClient::FNetKitHttpClient(const FString& InBaseUrl)
	: Envelope(MakeShared<FNetKitJsonEnvelope>())
{
	SetBaseUrl(InBaseUrl);
}

void FNetKitHttpClient::SetBaseUrl(const FString& InBaseUrl)
{
	BaseUrl = InBaseUrl;
	BaseUrl.RemoveFromEnd(TEXT("/"));

	BaseUrlError.Reset();
	if (!BaseUrl.IsEmpty() && !NetKit::CheckUrl(BaseUrl, NetKit::EUrlKind::Http, bAllowInsecure, BaseUrlError))
	{
		UE_LOG(LogNetKit, Error, TEXT("HTTP: %s"), *BaseUrlError);
	}
}

void FNetKitHttpClient::SetAllowInsecure(bool bInAllowInsecure)
{
	if (bAllowInsecure != bInAllowInsecure)
	{
		bAllowInsecure = bInAllowInsecure;
		SetBaseUrl(BaseUrl);
	}
}

void FNetKitHttpClient::SetDefaultHeader(const FString& Name, const FString& Value)
{
	if (Value.IsEmpty())
	{
		DefaultHeaders.Remove(Name);
	}
	else
	{
		DefaultHeaders.Add(Name, Value);
	}
}

void FNetKitHttpClient::SetEnvelope(TSharedPtr<const INetKitEnvelope> InEnvelope)
{
	Envelope = InEnvelope.IsValid() ? InEnvelope.ToSharedRef() : TSharedRef<const INetKitEnvelope>(MakeShared<FNetKitJsonEnvelope>());
}

bool FNetKitHttpClient::IsRetryableStatus(int32 Status)
{
	return Status == 0 || Status == 429 || Status == 502 || Status == 503 || Status == 504;
}

FString FNetKitHttpClient::UrlEncode(const FString& Value)
{
	return FGenericPlatformHttp::UrlEncode(Value);
}

bool FNetKitHttpClient::ResolveUrl(const FString& Path, FString& OutUrl, FNetKitError& OutError) const
{
	if (IsAbsoluteUrl(Path))
	{
		FString Reason;
		if (!NetKit::CheckUrl(Path, NetKit::EUrlKind::Http, bAllowInsecure, Reason))
		{
			UE_LOG(LogNetKit, Warning, TEXT("HTTP: %s"), *Reason);
			OutError = FNetKitError::Make(0, TEXT("insecure_url"), Reason);
			return false;
		}
		OutUrl = Path;
		return true;
	}
	if (BaseUrl.IsEmpty())
	{
		OutError = FNetKitError::Make(0, TEXT("not_configured"), TEXT("URL base da API não configurada."));
		return false;
	}
	if (!BaseUrlError.IsEmpty())
	{
		OutError = FNetKitError::Make(0, TEXT("insecure_url"), BaseUrlError);
		return false;
	}
	OutUrl = BaseUrl + Path;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------------------------------------------------

void FNetKitHttpClient::Send(const FNetKitHttpRequest& Request, FOnResponse OnDone)
{
	// Configuration errors are reported right away, before anything is queued.
	FString Url;
	FNetKitHttpResponse Failure;
	if (!ResolveUrl(Request.Path, Url, Failure.Error))
	{
		if (OnDone) OnDone(Failure);
		return;
	}
	Attempt(MakeShared<const FNetKitHttpRequest>(Request), 0, false, MoveTemp(OnDone));
}

void FNetKitHttpClient::SendJson(const FNetKitHttpRequest& Request, FOnJson OnDone)
{
	const TSharedRef<const INetKitEnvelope> Parser = Envelope;
	const FString Verb = Request.Verb;
	const FString Path = Request.Path;
	Send(Request, [Parser, Verb, Path, OnDone = MoveTemp(OnDone)](const FNetKitHttpResponse& Response)
	{
		if (!Response.bConnected)
		{
			if (OnDone) OnDone(nullptr, Response.Error);
			return;
		}
		TSharedPtr<FJsonValue> Data;
		const FNetKitError Error = Parser->Parse(Response, Data);
		if (Error.IsSet())
		{
			// details usually says which field was refused (400/422). The request body is never logged: it may carry a password.
			UE_LOG(LogNetKit, Warning, TEXT("HTTP %s %s: %s%s%s"), *Verb, *Path, *Error.ToString(),
				Error.DetailsJson.IsEmpty() ? TEXT("") : TEXT(" details: "), *Error.DetailsJson.Left(1000));
			if (OnDone) OnDone(nullptr, Error);
			return;
		}
		if (OnDone) OnDone(Data.IsValid() ? Data : MakeShared<FJsonValueNull>(), FNetKitError());
	});
}

void FNetKitHttpClient::Attempt(const TSharedRef<const FNetKitHttpRequest>& Request, int32 AttemptIndex, bool bAfterRefresh, FOnResponse OnDone)
{
	// Signed on every attempt, so a renewed token is used by retries too.
	FNetKitHttpRequest Effective = *Request;
	if (Effective.bAuthenticated && Auth.IsValid())
	{
		Auth->Apply(Effective);
	}

	FString Url;
	FNetKitHttpResponse Failure;
	if (!ResolveUrl(Effective.Path, Url, Failure.Error))
	{
		if (OnDone) OnDone(Failure);
		return;
	}

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(Url);
	Req->SetVerb(Effective.Verb);
	Req->SetTimeout(Effective.TimeoutSeconds > 0.f ? Effective.TimeoutSeconds : TimeoutSeconds);
	for (const TPair<FString, FString>& Header : DefaultHeaders)
	{
		Req->SetHeader(Header.Key, Header.Value);
	}
	for (const TPair<FString, FString>& Header : Effective.Headers)
	{
		Req->SetHeader(Header.Key, Header.Value);
	}
	if (!Effective.Body.IsEmpty())
	{
		if (!Effective.ContentType.IsEmpty())
		{
			Req->SetHeader(TEXT("Content-Type"), Effective.ContentType);
		}
		Req->SetContentAsString(Effective.Body);
	}

	// Request->Path (not the signed one): a key in the query must not reach the log.
	UE_LOG(LogNetKit, Verbose, TEXT("HTTP %s %s"), *Request->Verb, *Request->Path);

	TWeakPtr<FNetKitHttpClient> WeakThis = AsShared();
	Req->OnProcessRequestComplete().BindLambda(
		[WeakThis, Request, AttemptIndex, bAfterRefresh, OnDone = MoveTemp(OnDone)](FHttpRequestPtr /*HttpRequest*/, FHttpResponsePtr Response, bool bConnected) mutable
		{
			const int32 Status = (bConnected && Response.IsValid()) ? Response->GetResponseCode() : 0;
			const TSharedPtr<FNetKitHttpClient> This = WeakThis.Pin();

			// Only requests that are safe to send twice are retried (a POST that creates something is not).
			if (IsRetryableStatus(Status) && Request->bIdempotent && This.IsValid() && AttemptIndex < This->MaxRetries)
			{
				float Delay = 0.5f * FMath::Pow(2.f, (float)AttemptIndex) * FMath::FRandRange(0.8f, 1.2f);
				if (Response.IsValid())
				{
					const int32 RetryAfter = FCString::Atoi(*Response->GetHeader(TEXT("Retry-After")));
					if (RetryAfter > 0) Delay = FMath::Min((float)RetryAfter, 30.f);
				}
				UE_LOG(LogNetKit, Log, TEXT("HTTP %s %s: status %d, nova tentativa em %.1f s."), *Request->Verb, *Request->Path, Status, Delay);
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
					[WeakThis, Request, AttemptIndex, bAfterRefresh, OnDone = MoveTemp(OnDone)](float) mutable
					{
						if (const TSharedPtr<FNetKitHttpClient> Client = WeakThis.Pin())
						{
							Client->Attempt(Request, AttemptIndex + 1, bAfterRefresh, MoveTemp(OnDone));
						}
						return false;
					}), Delay);
				return;
			}

			// 401: renew the credentials once and repeat this request with them.
			if (Status == 401 && Request->bAuthenticated && !bAfterRefresh && This.IsValid() && This->Auth.IsValid() && This->Auth->CanRefresh())
			{
				UE_LOG(LogNetKit, Log, TEXT("HTTP %s %s: 401, renovando a credencial."), *Request->Verb, *Request->Path);
				FNetKitHttpResponse Unauthorized;
				Unauthorized.Attempts = AttemptIndex + 1;
				Unauthorized.bConnected = true;
				Unauthorized.Status = Status;
				Unauthorized.Body = Response->GetContentAsString();
				This->QueueRefresh([WeakThis, Request, Unauthorized, OnDone = MoveTemp(OnDone)](bool bRenewed) mutable
				{
					const TSharedPtr<FNetKitHttpClient> Client = WeakThis.Pin();
					if (bRenewed && Client.IsValid())
					{
						Client->Attempt(Request, 0, true, MoveTemp(OnDone));
					}
					else if (OnDone)
					{
						OnDone(Unauthorized);
					}
				});
				return;
			}

			FNetKitHttpResponse Result;
			Result.Attempts = AttemptIndex + 1;

			if (!bConnected || !Response.IsValid())
			{
				UE_LOG(LogNetKit, Warning, TEXT("HTTP %s %s: falha de rede"), *Request->Verb, *Request->Path);
				Result.Error = FNetKitError::Make(0, TEXT("network_error"), TEXT("Não foi possível falar com o servidor. Verifique a conexão."));
				if (OnDone) OnDone(Result);
				return;
			}

			Result.bConnected = true;
			Result.Status = Status;
			Result.Body = Response->GetContentAsString();
			for (const FString& Line : Response->GetAllHeaders())
			{
				FString Name, Value;
				if (Line.Split(TEXT(":"), &Name, &Value))
				{
					Result.Headers.Add(Name.TrimStartAndEnd(), Value.TrimStartAndEnd());
				}
			}
			if (OnDone) OnDone(Result);
		});

	Req->ProcessRequest();
}

void FNetKitHttpClient::QueueRefresh(TFunction<void(bool)> Waiter)
{
	RefreshWaiters.Add(MoveTemp(Waiter));
	if (bRefreshing)
	{
		return;
	}
	bRefreshing = true;

	// The auth object stays alive for the whole refresh, even if SetAuth replaces it meanwhile.
	const TSharedRef<INetKitAuth> RefreshingAuth = Auth.ToSharedRef();
	TWeakPtr<FNetKitHttpClient> WeakThis = AsShared();
	RefreshingAuth->Refresh([WeakThis, RefreshingAuth](bool bRenewed)
	{
		const TSharedPtr<FNetKitHttpClient> This = WeakThis.Pin();
		if (!This.IsValid())
		{
			return;
		}
		UE_LOG(LogNetKit, Log, TEXT("HTTP: credencial %s."), bRenewed ? TEXT("renovada") : TEXT("não renovada"));
		This->bRefreshing = false;
		TArray<TFunction<void(bool)>> Waiters = MoveTemp(This->RefreshWaiters);
		This->RefreshWaiters.Reset();
		for (TFunction<void(bool)>& W : Waiters)
		{
			W(bRenewed);
		}
	});
}
