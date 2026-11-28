#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "NetKitTypes.h"
#include "NetKitSocketProtocol.h"
#include "NetKitSocketProtocolBase.generated.h"

class UNetKitJson;

/**
 * A WebSocket message format written in Blueprint (or C++). Pick it in the profile (Protocol = Custom).
 * Override what differs from the default, which is { "type": Method, "data": ... } with responses matched by type:
 *  - Encode Request: the text to send and the key its response will be matched by.
 *  - Classify: what an incoming message is (response to which key, event, or ignore).
 *  - Parse Response: the data, or the server's error.
 *  - Make Handshake: a login sent right after connecting (Token holds what Set Token received).
 */
UCLASS(Blueprintable, BlueprintType)
class NETKIT_API UNetKitSocketProtocol : public UObject
{
	GENERATED_BODY()

public:
	// What the connection received in Set Token (for the handshake).
	UPROPERTY(BlueprintReadOnly, Category = "NetKit|Protocol")
	FString Token;

	// Default: {"type": Method, "data": Data}; OutKey = Method.
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	FString EncodeRequest(const FString& Method, UNetKitJson* Data, int64 Sequence, FString& OutKey) const;

	// Default: messages with "status" are responses (key = type); without it, events named by "type".
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	ENetKitMessageKind Classify(UNetKitJson* Message, FString& OutKey) const;

	// True = success with OutData. Default: status 2xx -> "data"; otherwise the "error" object.
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	bool ParseResponse(UNetKitJson* Message, UNetKitJson*& OutData, FNetKitError& OutError) const;

	// True to send a handshake right after connecting. Default: none.
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	bool MakeHandshake(FString& OutMethod, UNetKitJson*& OutData) const;

	// Default: empty (no heartbeat unless the profile sets one).
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	FString GetHeartbeatMessage() const;

	// Default: true (responses matched by type only make sense in order).
	UFUNCTION(BlueprintNativeEvent, Category = "NetKit|Protocol")
	bool RespondsInOrder() const;
};

/** Bridges a UNetKitSocketProtocol to the C++ interface used by FNetKitSocketClient. Game thread only. */
class NETKIT_API FNetKitBlueprintProtocol : public INetKitSocketProtocol
{
public:
	explicit FNetKitBlueprintProtocol(UNetKitSocketProtocol* InObject) : Object(InObject) {}

	virtual FString EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const override;
	virtual FNetKitIncoming Classify(const TSharedPtr<FJsonObject>& Message) const override;
	virtual FNetKitError ParseResponse(const TSharedPtr<FJsonObject>& Message, TSharedPtr<FJsonValue>& OutData) const override;
	virtual bool MakeHandshake(FString& OutMethod, TSharedPtr<FJsonValue>& OutData) const override;
	virtual FString GetHeartbeatMessage() const override;
	virtual bool RespondsInOrder() const override;

private:
	// Owned by the connection (UPROPERTY), which outlives the socket.
	TWeakObjectPtr<UNetKitSocketProtocol> Object;
};
