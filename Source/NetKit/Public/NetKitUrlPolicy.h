#pragma once

#include "CoreMinimal.h"

/**
 * Transport checks shared by the HTTP client, the WebSocket client and the texture loader.
 * Tokens and passwords travel in requests, so they must never go over an unencrypted connection.
 */
namespace NetKit
{
	enum class EUrlKind : uint8
	{
		Http,		// https://, or http:// only to a loopback host
		WebSocket,	// wss://, or ws:// only to a loopback host
	};

	// localhost, *.localhost, 127.x.x.x and ::1.
	NETKIT_API bool IsLoopbackHost(const FString& Host);

	// True if the URL may be used. Encrypted schemes always pass; plain ones only for loopback hosts,
	// unless bAllowInsecure is on (tests only). OutReason explains a refusal (pt-BR, user facing).
	NETKIT_API bool CheckUrl(const FString& Url, EUrlKind Kind, bool bAllowInsecure, FString& OutReason);
}
