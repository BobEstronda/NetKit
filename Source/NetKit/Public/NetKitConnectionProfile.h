#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "NetKitTypes.h"
#include "NetKitConnectionProfile.generated.h"

class UNetKitSocketProtocol;

/**
 * Everything about one server, filled in the Details panel: addresses, auth, response format, WebSocket protocol, limits.
 * Create one with Content Browser > Miscellaneous > Data Asset > NetKitConnectionProfile, then
 * Get NetKit Connection (Profile) in Blueprint.
 *
 * Secrets: tokens and passwords are set at runtime (Set Token / Set Basic Credentials), never stored here.
 * An API key typed here is packaged with the game and can be extracted from it.
 */
UCLASS(BlueprintType)
class NETKIT_API UNetKitConnectionProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	// ---- HTTP ----

	// e.g. https://api.example.com/v1. Paths in the requests are relative to it.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP")
	FString BaseUrl;

	// Sent with every request (e.g. Accept: application/json).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP")
	TMap<FString, FString> DefaultHeaders;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP", meta = (ClampMin = "1"))
	float TimeoutSeconds = 30.f;

	// New attempts for idempotent requests (GET, PUT, DELETE) on network failure or 429/502/503/504.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP", meta = (ClampMin = "0", ClampMax = "5"))
	int32 MaxRetries = 2;

	// How the response is read: plain JSON body, or { data } / { error }.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP")
	ENetKitEnvelopeType ResponseFormat = ENetKitEnvelopeType::Json;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP", meta = (EditCondition = "ResponseFormat == ENetKitEnvelopeType::DataError", EditConditionHides))
	FString DataField = TEXT("data");

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HTTP", meta = (EditCondition = "ResponseFormat == ENetKitEnvelopeType::DataError", EditConditionHides))
	FString ErrorField = TEXT("error");

	// ---- Auth ----

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Autenticação")
	ENetKitAuthType AuthType = ENetKitAuthType::None;

	// Header (ApiKeyHeader) or query parameter (ApiKeyQuery) name, e.g. X-Api-Key.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Autenticação",
		meta = (EditCondition = "AuthType == ENetKitAuthType::ApiKeyHeader || AuthType == ENetKitAuthType::ApiKeyQuery", EditConditionHides))
	FString AuthName = TEXT("X-Api-Key");

	// Packaged with the game: use only for public/limited keys. Or leave empty and call Set Api Key at runtime.
	UPROPERTY(EditAnywhere, Category = "Autenticação",
		meta = (EditCondition = "AuthType == ENetKitAuthType::ApiKeyHeader || AuthType == ENetKitAuthType::ApiKeyQuery", EditConditionHides, PasswordField = true))
	FString ApiKey;

	// ---- WebSocket ----

	// e.g. wss://api.example.com/ws
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	FString WebSocketUrl;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	ENetKitSocketProtocolType Protocol = ENetKitSocketProtocolType::None;

	// A subclass of NetKitSocketProtocol (Blueprint or C++) that describes the message format.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (EditCondition = "Protocol == ENetKitSocketProtocolType::Custom", EditConditionHides))
	TSubclassOf<UNetKitSocketProtocol> CustomProtocol;

	// Sends the Bearer token as Authorization on the opening request (for servers that authenticate the upgrade).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	bool bSendTokenOnConnect = false;

	// Sent as is every interval (empty = the protocol's, or none).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	FString HeartbeatMessage;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "1"))
	float HeartbeatIntervalSeconds = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	bool bAutoReconnect = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "0.1"))
	float ReconnectDelaySeconds = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "1"))
	float MaxReconnectDelaySeconds = 30.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "1"))
	float RequestTimeoutSeconds = 25.f;

	// Requests waiting for a response on the server at once; the rest waits locally, in order.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "1"))
	int32 MaxPendingRequests = 32;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "1"))
	int32 MaxQueuedRequests = 256;

	// Outgoing message limit (0 = none).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket", meta = (ClampMin = "0"))
	int32 MaxMessageKB = 0;

	// Logs every message (category LogNetKit). Handshakes are never logged.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WebSocket")
	bool bLogTraffic = false;

	// ---- Security ----

	// Allows http:// and ws:// to any host. Tests only: tokens and passwords would travel unencrypted.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Segurança")
	bool bAllowInsecureConnections = false;
};
