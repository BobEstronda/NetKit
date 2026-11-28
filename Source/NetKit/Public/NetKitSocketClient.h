#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "NetKitTypes.h"
#include "NetKitSocketProtocol.h"

class IWebSocket;

/**
 * Generic WebSocket transport for JSON text messages. Plain C++; callbacks and events on the game thread.
 *
 * On its own it handles: connecting, reconnecting with backoff and jitter, the heartbeat, the URL policy,
 * the request/response bookkeeping with timeouts, a local queue with backpressure and the outgoing size limit.
 *
 * The protocol (message format, handshake, how responses are matched) comes from one of two places:
 *
 * A) SetProtocol(INetKitSocketProtocol) - recommended. The client does the handshake, matches responses and raises
 *    OnEvent by itself; Call(Method, Data) sends and parses. See NetKitSocketProtocol.h.
 *
 * B) Manual, without a protocol object - the owner handles it:
 *  - OnOpened: send the handshake with SendHandshake and call MarkReady when it succeeds
 *    (or set bRequireHandshake = false and the client is Ready as soon as the socket opens).
 *  - OnMessage: decide what each message is. A response -> CompleteRequest(Key, Message), where Key is what the
 *    request was sent with: an id, or the message type when the server answers in send order. Anything else is an event.
 *  - Stop(Error) when retrying is pointless (credentials refused); Reconnect() for "try again later".
 */
class NETKIT_API FNetKitSocketClient : public TSharedFromThis<FNetKitSocketClient>
{
public:
	// Message is null when Error is set (timeout, connection lost, local limit...).
	using FOnResponse = TFunction<void(const TSharedPtr<FJsonObject>& /*Message*/, const FNetKitError& /*Error*/)>;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnStateChanged, ENetKitSocketState);
	DECLARE_MULTICAST_DELEGATE(FOnOpened);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMessage, const TSharedPtr<FJsonObject>& /*Message*/, const FString& /*Raw*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnNonJsonMessage, const FString& /*Raw*/);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnClosed, int32 /*Code*/, const FString& /*Reason*/, bool /*bWillReconnect*/);

	// With a protocol (SetProtocol):
	using FOnCall = TFunction<void(const TSharedPtr<FJsonValue>& /*Data, null on error*/, const FNetKitError& /*Error*/)>;
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnHandshakeSucceeded, const TSharedPtr<FJsonValue>& /*Data*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnHandshakeFailed, const FNetKitError& /*Error*/, ENetKitHandshakeAction /*Action*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEvent, const FString& /*Name*/, const TSharedPtr<FJsonObject>& /*Message*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnUnmatchedResponse, const FString& /*Key*/, const TSharedPtr<FJsonObject>& /*Message*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnAuthLost, const FNetKitError& /*Error*/);

	struct FConfig
	{
		// Sent as is every HeartbeatIntervalSeconds while the socket is open, outside the request bookkeeping
		// (e.g. {"type":"ping"}). Empty = no heartbeat.
		FString HeartbeatMessage;
		float HeartbeatIntervalSeconds = 5.f;

		bool bAutoReconnect = true;
		float ReconnectDelaySeconds = 1.f;
		float MaxReconnectDelaySeconds = 30.f;

		float RequestTimeoutSeconds = 25.f;
		// Requests sent and waiting for their response.
		int32 MaxPendingRequests = 32;
		// Requests waiting locally for a free slot. Beyond this, SendRequest fails with 429 right away.
		int32 MaxQueuedRequests = 256;
		// Outgoing limit in UTF-8 bytes (0 = none).
		int32 MaxMessageBytes = 0;
		// Incoming text message limit of the engine socket.
		uint64 ReceiveMemoryLimitBytes = 8ull * 1024ull * 1024ull;

		// false = Ready as soon as the socket opens (the server needs no handshake message).
		bool bRequireHandshake = true;
		// The server answers in send order: a response matching a later request is logged as out of order.
		bool bResponsesInOrder = false;

		// Sec-WebSocket-Protocol (empty = none) and extra headers on the opening request (e.g. Authorization).
		FString SubProtocol;
		TMap<FString, FString> UpgradeHeaders;

		bool bLogTraffic = false;
	};

	FNetKitSocketClient();
	~FNetKitSocketClient();

	void SetConfig(const FConfig& InConfig) { Config = InConfig; }
	const FConfig& GetConfig() const { return Config; }

	// Message format of the server. Set before Connect. Null = manual mode (OnMessage + CompleteRequest).
	void SetProtocol(TSharedPtr<INetKitSocketProtocol> InProtocol);
	TSharedPtr<INetKitSocketProtocol> GetProtocol() const { return Protocol; }

	// Needs a protocol: encodes Method + Data, waits for the matched response and parses it.
	// Data null = no data field; a JSON null value = explicit null.
	void Call(const FString& Method, const TSharedPtr<FJsonValue>& Data, FOnCall OnDone);

	// Allows ws:// to any host (tests only). Applies to the next Connect.
	void SetAllowInsecure(bool bInAllowInsecure) { bAllowInsecure = bInAllowInsecure; }

	// Closes the current socket, fails the requests in flight (connection_reset) and opens Url.
	// Returns the error when Url is empty or refused by the URL policy; then nothing is opened.
	FNetKitError Connect(const FString& InUrl);

	// Closes without reconnecting. Requests in flight and queued fail with not_connected.
	void Disconnect();

	ENetKitSocketState GetState() const { return State; }
	bool IsReady() const { return State == ENetKitSocketState::Ready; }
	const FString& GetUrl() const { return Url; }
	int32 GetPendingCount() const { return Pending.Num(); }
	int32 GetQueuedCount() const { return Outbox.Num(); }

	// ---- sending ----

	// Sends Payload and waits for the response the owner matches with CompleteRequest(Key, ...).
	// Before Ready (and while the server has MaxPendingRequests in flight) it waits in the local queue, in order.
	void SendRequest(const FString& Key, const FString& Payload, FOnResponse OnResponse);

	// Sends right away, before Ready (the handshake). bRedactLog keeps the payload (credentials) out of the traffic log.
	void SendHandshake(const FString& Key, const FString& Payload, FOnResponse OnResponse, bool bRedactLog = true);

	// Fire and forget, outside the bookkeeping. False if the socket is not open or the message is too big.
	bool SendRaw(const FString& Payload);

	// ---- called by the owner ----

	// Resolves the oldest request sent with Key. False if there is none (the message is something else).
	bool CompleteRequest(const FString& Key, const TSharedPtr<FJsonObject>& Message);
	// Resolves the oldest request, whatever its key (e.g. a generic "error" answer).
	bool CompleteOldest(const TSharedPtr<FJsonObject>& Message);

	// Handshake done: sends what was queued.
	void MarkReady();
	// Closes and tries again later with a new socket (e.g. the handshake answered 429).
	void Reconnect();
	// Closes for good: requests in flight and queued fail with Error, no reconnect until the next Connect.
	void Stop(const FNetKitError& Error);
	// The connection stays, but a drop won't reconnect (e.g. the token expired mid-session).
	void BlockReconnect() { bReconnectBlocked = true; }
	bool IsReconnectBlocked() const { return bReconnectBlocked; }

	// Asked before every reconnect. Returning false cancels it; the guard may call Stop with its own error first.
	TFunction<bool()> ReconnectGuard;

	FOnStateChanged OnStateChanged;
	// The socket opened (send the handshake here).
	FOnOpened OnOpened;
	// Every JSON message received. Responses still need CompleteRequest.
	FOnMessage OnMessage;
	FOnNonJsonMessage OnNonJsonMessage;
	FOnClosed OnClosed;

	// ---- with a protocol ----
	// The handshake was accepted (Data = its response). Fired after the state goes to Ready.
	FOnHandshakeSucceeded OnHandshakeSucceeded;
	// The handshake failed; Action is what the client did about it.
	FOnHandshakeFailed OnHandshakeFailed;
	// A message the server sent on its own.
	FOnEvent OnEvent;
	// A response with no matching request (late, after a timeout, or duplicated).
	FOnUnmatchedResponse OnUnmatchedResponse;
	// A response said the credentials are gone (INetKitSocketProtocol::IsAuthLost): reconnect is blocked.
	FOnAuthLost OnAuthLost;

private:
	struct FPending
	{
		FString Key;
		FOnResponse Callback;
		double SentAt = 0.0;
	};
	struct FOutgoing
	{
		FString Key;
		FString Payload;
		FOnResponse Callback;
		bool bRedactLog = false;
	};

	void EnsureTicker();
	void OpenSocket();
	void CloseSocket(bool bNotify);
	void SetState(ENetKitSocketState NewState);
	bool CheckSize(const FString& Payload) const;
	void Transmit(FOutgoing&& Msg);
	void FlushOutbox();
	void Resolve(int32 Index, const TSharedPtr<FJsonObject>& Message);
	void FailAll(const FNetKitError& Error, bool bIncludeOutbox);
	void ScheduleReconnect();
	void SendProtocolHandshake(const FString& Method, const TSharedPtr<FJsonValue>& Data);
	void RouteWithProtocol(const TSharedPtr<FJsonObject>& Root);
	bool RespondsInOrder() const;

	void HandleConnected();
	void HandleConnectionError(const FString& Error);
	void HandleClosed(int32 Code, const FString& Reason, bool bWasClean);
	void HandleMessage(const FString& Message);
	bool Tick(float DeltaTime);

	FConfig Config;
	FString Url;
	TSharedPtr<IWebSocket> Socket;
	ENetKitSocketState State = ENetKitSocketState::Disconnected;
	bool bAllowInsecure = false;

	TSharedPtr<INetKitSocketProtocol> Protocol;
	// Cached from the protocol (sent four times a second at most, no need to build it each tick).
	FString ProtocolHeartbeat;
	int64 NextSequence = 1;

	TArray<FPending> Pending;
	TArray<FOutgoing> Outbox;

	bool bUserClosed = false;
	bool bReconnectBlocked = false;
	int32 ReconnectAttempt = 0;
	double NextReconnectTime = 0.0;
	double LastHeartbeatTime = 0.0;

	FTSTicker::FDelegateHandle TickHandle;
};
