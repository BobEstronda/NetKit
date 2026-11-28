#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "NetKitTypes.h"

struct FNetKitHttpResponse;

/**
 * Where the data and the error are in a server's HTTP response. Set on FNetKitHttpClient::SetEnvelope
 * and used by SendJson / SendStruct. Only called for responses that reached the server (bConnected).
 */
class NETKIT_API INetKitEnvelope
{
public:
	virtual ~INetKitEnvelope() = default;

	// Returns the server's error, or sets OutData (a JSON null when there is nothing) and returns an unset error.
	virtual FNetKitError Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const = 0;
};

/**
 * The body is the data (plain REST). An empty body is a JSON null.
 * Errors: any non-2xx status; the message comes from "message", "detail" (problem+json), "title" or "error" when present.
 */
class NETKIT_API FNetKitJsonEnvelope : public INetKitEnvelope
{
public:
	FString InvalidJsonMessage = TEXT("Resposta do servidor não é um JSON válido.");

	virtual FNetKitError Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const override;
};

/**
 * { "data": ... } on success and { "error": { "code", "message", "details" } } on failure.
 * The field names can be changed for servers with the same shape and other names.
 */
class NETKIT_API FNetKitDataErrorEnvelope : public INetKitEnvelope
{
public:
	FString DataField = TEXT("data");
	FString ErrorField = TEXT("error");
	FString CodeField = TEXT("code");
	FString MessageField = TEXT("message");
	FString DetailsField = TEXT("details");
	FString InvalidJsonMessage = TEXT("Resposta do servidor não é um JSON válido.");

	virtual FNetKitError Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const override;
};
