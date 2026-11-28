#pragma once

#include "CoreMinimal.h"
#include "NetKitTypes.generated.h"

/**
 * Error produced by a NetKit transport (network failure, timeout, refused URL, local limit)
 * or by the code that interprets the server's answer. On success IsSet() == false.
 */
USTRUCT(BlueprintType)
struct NETKIT_API FNetKitError
{
	GENERATED_BODY()

	// HTTP / protocol status. 0 = no answer (network failure, closed socket, local timeout).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NetKit")
	int32 Status = 0;

	// Short machine-readable code, e.g. network_error, timeout, insecure_url, not_connected.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NetKit")
	FString Code;

	// Human-readable message (pt-BR in this project).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NetKit")
	FString Message;

	// Extra details serialized as JSON (empty when absent).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "NetKit")
	FString DetailsJson;

	bool IsSet() const { return Status != 0 || !Code.IsEmpty(); }
	FString ToString() const { return FString::Printf(TEXT("[%d %s] %s"), Status, *Code, *Message); }

	static FNetKitError Make(int32 InStatus, const FString& InCode, const FString& InMessage)
	{
		FNetKitError E; E.Status = InStatus; E.Code = InCode; E.Message = InMessage; return E;
	}
};

UENUM(BlueprintType)
enum class ENetKitSocketState : uint8
{
	Disconnected,
	Connecting,
	// Connected, waiting for the handshake to finish.
	Handshaking,
	// Requests flow.
	Ready,
	// Dropped and will try again.
	Reconnecting,
};

// What to do with the handshake answer.
UENUM(BlueprintType)
enum class ENetKitHandshakeAction : uint8
{
	// Accepted: queued requests go out.
	Ready,
	// Refused for good (bad credentials): no reconnect until the next Connect.
	Stop,
	// Temporary (busy, server not ready): close and try again later.
	Reconnect,
	// Nothing to do (the socket dropped; the reconnect sends a new handshake).
	Wait,
};

// What an incoming WebSocket message is (Blueprint protocols).
UENUM(BlueprintType)
enum class ENetKitMessageKind : uint8
{
	// Dropped (e.g. a pong).
	Ignore,
	// Answers the oldest request sent with Key.
	Response,
	// Answers the oldest request, whatever its key.
	ResponseToOldest,
	// Sent by the server on its own; Key is the event name.
	Event,
};

UENUM(BlueprintType)
enum class ENetKitHttpVerb : uint8
{
	Get		UMETA(DisplayName = "GET"),
	Post	UMETA(DisplayName = "POST"),
	Put		UMETA(DisplayName = "PUT"),
	Patch	UMETA(DisplayName = "PATCH"),
	Delete	UMETA(DisplayName = "DELETE"),
	Head	UMETA(DisplayName = "HEAD"),
};

UENUM(BlueprintType)
enum class ENetKitAuthType : uint8
{
	None,
	// Authorization: Bearer <token>; the token is set at runtime (Set Token).
	Bearer,
	// A fixed key in a header (AuthName = header name).
	ApiKeyHeader,
	// A fixed key in the query string (AuthName = parameter name). Ends up in server logs: prefer the header.
	ApiKeyQuery,
	// Authorization: Basic; user and password set at runtime (Set Basic Credentials).
	Basic,
};

UENUM(BlueprintType)
enum class ENetKitEnvelopeType : uint8
{
	// The body is the data (plain REST).
	Json,
	// { data } on success, { error: { code, message, details } } on failure (field names configurable).
	DataError,
};

UENUM(BlueprintType)
enum class ENetKitSocketProtocolType : uint8
{
	// No protocol: listen to On Socket Message and use Send Socket Message.
	None,
	// JSON-RPC 2.0 (id, method, params / result, error).
	JsonRpc,
	// A Blueprint or C++ subclass of NetKitSocketProtocol (Custom Protocol).
	Custom,
};
