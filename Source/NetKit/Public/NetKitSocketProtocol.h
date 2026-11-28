#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "NetKitTypes.h"

// What an incoming message is, for FNetKitSocketClient.
struct FNetKitIncoming
{
	enum class EKind : uint8
	{
		// Dropped (e.g. a pong).
		Ignore,
		// Answers the oldest request sent with Key.
		Response,
		// Answers the oldest request, whatever its key (e.g. a generic "invalid message" error).
		ResponseToOldest,
		// Sent by the server on its own; Key is the event name.
		Event,
	};

	EKind Kind = EKind::Ignore;
	FString Key;

	static FNetKitIncoming Ignore() { return FNetKitIncoming(); }
	static FNetKitIncoming Response(const FString& InKey) { FNetKitIncoming R; R.Kind = EKind::Response; R.Key = InKey; return R; }
	static FNetKitIncoming ResponseToOldest() { FNetKitIncoming R; R.Kind = EKind::ResponseToOldest; return R; }
	static FNetKitIncoming Event(const FString& Name) { FNetKitIncoming R; R.Kind = EKind::Event; R.Key = Name; return R; }
};

/**
 * The message format of one server over WebSocket. Set on FNetKitSocketClient::SetProtocol; the client then does the
 * handshake, matches responses and raises events by itself, and FNetKitSocketClient::Call works.
 * Implementations: FNetKitJsonRpcProtocol below, FRoccoSocketProtocol in RoccoViewerAPI ({type, data} matched by type).
 */
class NETKIT_API INetKitSocketProtocol
{
public:
	virtual ~INetKitSocketProtocol() = default;

	/**
	 * Builds a request. OutKey is what its response will be matched by: an id made from Sequence (unique per client),
	 * or Method itself for servers that answer in send order. Data null = no data field; a JSON null = explicit null.
	 */
	virtual FString EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const = 0;

	virtual FNetKitIncoming Classify(const TSharedPtr<FJsonObject>& Message) const = 0;

	// A matched response: returns the server's error, or sets OutData (a JSON null when there is nothing).
	virtual FNetKitError ParseResponse(const TSharedPtr<FJsonObject>& Message, TSharedPtr<FJsonValue>& OutData) const = 0;

	// Request sent right after connecting (e.g. a login with a token). False = none: Ready as soon as the socket opens.
	virtual bool MakeHandshake(FString& OutMethod, TSharedPtr<FJsonValue>& OutData) const { return false; }

	// Default: accepted -> Ready; 400/401/403 -> Stop; local timeout -> Reconnect; socket dropped -> Wait; others -> Reconnect.
	virtual ENetKitHandshakeAction OnHandshakeResult(const TSharedPtr<FJsonValue>& Data, const FNetKitError& Error) const;

	// Sent every heartbeat interval, outside the request bookkeeping. Empty = none.
	virtual FString GetHeartbeatMessage() const { return FString(); }

	// The server answers in send order (a later match is logged as out of order).
	virtual bool RespondsInOrder() const { return false; }

	// A response error that means the credentials are gone (reconnecting with them won't help).
	virtual bool IsAuthLost(const FNetKitError& Error) const { return Error.Status == 401; }
};

/**
 * JSON-RPC 2.0: { "jsonrpc": "2.0", "id": 7, "method": "...", "params": ... }
 * -> { "id": 7, "result": ... } or { "id": 7, "error": { "code", "message", "data" } }.
 * A message with "method" and no "id" is an event (a notification). No handshake.
 * Error.Status gets the JSON-RPC code (negative for protocol errors) and Error.Code = "jsonrpc_error".
 */
class NETKIT_API FNetKitJsonRpcProtocol : public INetKitSocketProtocol
{
public:
	virtual FString EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const override;
	virtual FNetKitIncoming Classify(const TSharedPtr<FJsonObject>& Message) const override;
	virtual FNetKitError ParseResponse(const TSharedPtr<FJsonObject>& Message, TSharedPtr<FJsonValue>& OutData) const override;
};
