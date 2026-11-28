#include "NetKitAuth.h"
#include "NetKitHttpClient.h"
#include "Misc/Base64.h"

void FNetKitBearerAuth::Apply(FNetKitHttpRequest& Request) const
{
	if (!Token.IsEmpty())
	{
		Request.Headers.Add(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *Token));
	}
}

void FNetKitBearerAuth::Refresh(TFunction<void(bool)> OnDone)
{
	if (!Refresher)
	{
		OnDone(false);
		return;
	}
	TWeakPtr<FNetKitBearerAuth> WeakThis = AsShared();
	Refresher([WeakThis, OnDone = MoveTemp(OnDone)](const FString& NewToken)
	{
		const TSharedPtr<FNetKitBearerAuth> This = WeakThis.Pin();
		if (This.IsValid() && !NewToken.IsEmpty())
		{
			This->Token = NewToken;
			OnDone(true);
			return;
		}
		OnDone(false);
	});
}

void FNetKitApiKeyAuth::Apply(FNetKitHttpRequest& Request) const
{
	if (!bQuery)
	{
		Request.Headers.Add(Name, Key);
		return;
	}
	const TCHAR* Separator = Request.Path.Contains(TEXT("?")) ? TEXT("&") : TEXT("?");
	Request.Path += FString::Printf(TEXT("%s%s=%s"), Separator, *FNetKitHttpClient::UrlEncode(Name), *FNetKitHttpClient::UrlEncode(Key));
}

FNetKitBasicAuth::FNetKitBasicAuth(const FString& User, const FString& Password)
{
	const FTCHARToUTF8 Utf8(*(User + TEXT(":") + Password));
	HeaderValue = TEXT("Basic ") + FBase64::Encode(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

void FNetKitBasicAuth::Apply(FNetKitHttpRequest& Request) const
{
	Request.Headers.Add(TEXT("Authorization"), HeaderValue);
}
