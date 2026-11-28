#include "NetKitUrlPolicy.h"
#include "GenericPlatform/GenericPlatformHttp.h"

namespace NetKit
{
	bool IsLoopbackHost(const FString& InHost)
	{
		FString Host = InHost.ToLower();
		Host.RemoveFromStart(TEXT("["));
		Host.RemoveFromEnd(TEXT("]"));
		return Host == TEXT("localhost")
			|| Host.EndsWith(TEXT(".localhost"))
			|| Host == TEXT("::1")
			|| Host.StartsWith(TEXT("127."));
	}

	bool CheckUrl(const FString& Url, EUrlKind Kind, bool bAllowInsecure, FString& OutReason)
	{
		const TCHAR* Secure = Kind == EUrlKind::Http ? TEXT("https://") : TEXT("wss://");
		const TCHAR* Plain = Kind == EUrlKind::Http ? TEXT("http://") : TEXT("ws://");

		if (Url.StartsWith(Secure, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (!Url.StartsWith(Plain, ESearchCase::IgnoreCase))
		{
			OutReason = FString::Printf(TEXT("Endereço inválido (esperado %s...): %s"), Secure, *Url);
			return false;
		}
		if (IsLoopbackHost(FGenericPlatformHttp::GetUrlDomain(Url)))
		{
			return true;
		}
		if (bAllowInsecure)
		{
			return true;
		}
		OutReason = FString::Printf(TEXT("Conexão sem criptografia bloqueada (use %s): %s"), Secure, *Url);
		return false;
	}
}
