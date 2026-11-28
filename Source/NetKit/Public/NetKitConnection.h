#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "NetKitTypes.h"
#include "NetKitConnection.generated.h"

class UNetKitConnectionProfile;
class UNetKitSocketProtocol;
class UNetKitJson;
class FNetKitHttpClient;
class FNetKitSocketClient;
class FNetKitBearerAuth;
class INetKitAuth;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNetKitOnSocketState, ENetKitSocketState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNetKitOnSocketMessage, UNetKitJson*, Message);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FNetKitOnSocketEvent, const FString&, Name, UNetKitJson*, Message);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FNetKitOnSocketClosed, int32, Code, const FString&, Reason, bool, bWillReconnect);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNetKitOnHandshake, UNetKitJson*, Data);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FNetKitOnError, const FNetKitError&, Error);

/**
 * One server, ready to use from Blueprint: HTTP client + WebSocket configured from a UNetKitConnectionProfile.
 * Requests: the "NetKit HTTP Request" and "NetKit Socket Call" nodes. Events: the On... dispatchers below.
 * C++: GetHttp() / GetSocket() give the underlying clients.
 */
UCLASS(BlueprintType)
class NETKIT_API UNetKitConnection : public UObject
{
	GENERATED_BODY()

public:
	// A connection of its own (kept alive by whoever holds it). Get NetKit Connection shares one per profile instead.
	UFUNCTION(BlueprintCallable, Category = "NetKit", meta = (DefaultToSelf = "Owner"))
	static UNetKitConnection* CreateNetKitConnection(UObject* Owner, UNetKitConnectionProfile* Profile);

	// Applies the profile (keeps the token). Called by Create; call again after editing the profile.
	UFUNCTION(BlueprintCallable, Category = "NetKit")
	void ApplyProfile(UNetKitConnectionProfile* InProfile);

	UFUNCTION(BlueprintPure, Category = "NetKit")
	UNetKitConnectionProfile* GetProfile() const { return Profile; }

	// ---- credentials (runtime only, never stored in the profile) ----

	// Bearer token for HTTP (Auth Type = Bearer), the WebSocket handshake of a custom protocol, and Send Token On Connect.
	UFUNCTION(BlueprintCallable, Category = "NetKit")
	void SetToken(const FString& Token);

	UFUNCTION(BlueprintPure, Category = "NetKit")
	bool HasToken() const;

	// Auth Type = Basic.
	UFUNCTION(BlueprintCallable, Category = "NetKit")
	void SetBasicCredentials(const FString& User, const FString& Password);

	// Auth Type = Api Key: replaces the key from the profile.
	UFUNCTION(BlueprintCallable, Category = "NetKit")
	void SetApiKey(const FString& Key);

	// ---- addresses ----

	UFUNCTION(BlueprintCallable, Category = "NetKit|HTTP")
	void SetBaseUrl(const FString& Url);

	UFUNCTION(BlueprintPure, Category = "NetKit|HTTP")
	FString GetBaseUrl() const;

	// ---- WebSocket ----

	// Opens the WebSocket (empty Url = the profile's). False if the address is empty or refused (see Error).
	UFUNCTION(BlueprintCallable, Category = "NetKit|WebSocket", meta = (AdvancedDisplay = "Url"))
	bool ConnectSocket(FNetKitError& Error, const FString& Url = TEXT(""));

	UFUNCTION(BlueprintCallable, Category = "NetKit|WebSocket")
	void DisconnectSocket();

	UFUNCTION(BlueprintPure, Category = "NetKit|WebSocket")
	ENetKitSocketState GetSocketState() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|WebSocket")
	bool IsSocketReady() const;

	// Sends a message as is, without waiting for a response (False if the socket isn't open).
	UFUNCTION(BlueprintCallable, Category = "NetKit|WebSocket")
	bool SendSocketMessage(UNetKitJson* Message);

	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnSocketState OnSocketStateChanged;

	// Every JSON message received (responses included).
	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnSocketMessage OnSocketMessage;

	// A message the server sent on its own (needs a protocol).
	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnSocketEvent OnSocketEvent;

	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnSocketClosed OnSocketClosed;

	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnHandshake OnHandshakeSucceeded;

	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnError OnHandshakeFailed;

	// The server said the credentials are gone (401): the socket won't reconnect until Connect Socket.
	UPROPERTY(BlueprintAssignable, Category = "NetKit|WebSocket")
	FNetKitOnError OnAuthLost;

	// ---- C++ ----
	TSharedPtr<FNetKitHttpClient> GetHttp() const { return Http; }
	TSharedPtr<FNetKitSocketClient> GetSocket() const { return Socket; }

	virtual void BeginDestroy() override;

private:
	void EnsureClients();
	void ApplyAuth();
	void BindSocket();
	void UnbindSocket();

	UPROPERTY()
	TObjectPtr<UNetKitConnectionProfile> Profile;

	UPROPERTY()
	TObjectPtr<UNetKitSocketProtocol> CustomProtocolObject;

	TSharedPtr<FNetKitHttpClient> Http;
	TSharedPtr<FNetKitSocketClient> Socket;
	TSharedPtr<FNetKitBearerAuth> Bearer;
	FString Token;
	FString BasicHeader;
	FString RuntimeApiKey;
};

/** Shares one UNetKitConnection per profile in the game. */
UCLASS()
class NETKIT_API UNetKitSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// The connection for this profile, created on first use and shared by every Blueprint that asks for it.
	UFUNCTION(BlueprintCallable, Category = "NetKit", meta = (WorldContext = "WorldContextObject"))
	static UNetKitConnection* GetNetKitConnection(const UObject* WorldContextObject, UNetKitConnectionProfile* Profile);

	UNetKitConnection* GetConnection(UNetKitConnectionProfile* Profile);

	virtual void Deinitialize() override;

private:
	UPROPERTY()
	TMap<TObjectPtr<UNetKitConnectionProfile>, TObjectPtr<UNetKitConnection>> Connections;
};
