#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "Dom/JsonValue.h"
#include "NetKitTypes.h"
#include "NetKitAsyncActions.generated.h"

class UNetKitConnection;
class UNetKitJson;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FNetKitHttpResult, UNetKitJson*, Data, int32, Status, const FString&, Body, const FNetKitError&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FNetKitSocketResult, UNetKitJson*, Data, const FNetKitError&, Error);

/**
 * "NetKit HTTP Request": sends through the connection (base URL, auth, retries) and reads the response with
 * the profile's format. Data = the data part (Json To Struct turns it into your struct); Body = the raw text.
 */
UCLASS()
class NETKIT_API UNetKitHttpRequestAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintAssignable)
	FNetKitHttpResult OnSuccess;

	// Network failure, refused URL, or a non-2xx answer (Status and Error say which).
	UPROPERTY(BlueprintAssignable)
	FNetKitHttpResult OnFailure;

	/**
	 * @param Path            Relative to the profile's Base Url ("/items/42") or absolute.
	 * @param Body            Sent as JSON (empty for GET).
	 * @param bAuthenticated  Signed with the connection's auth (off for a login route).
	 */
	UFUNCTION(BlueprintCallable, Category = "NetKit|HTTP",
		meta = (BlueprintInternalUseOnly = "true", DisplayName = "NetKit HTTP Request", AutoCreateRefTerm = "Headers",
			AdvancedDisplay = "Headers,bAuthenticated"))
	static UNetKitHttpRequestAction* HttpRequest(UNetKitConnection* Connection, ENetKitHttpVerb Verb, const FString& Path,
		UNetKitJson* Body, const TMap<FString, FString>& Headers, bool bAuthenticated = true);

	virtual void Activate() override;

private:
	TWeakObjectPtr<UNetKitConnection> Connection;
	ENetKitHttpVerb Verb = ENetKitHttpVerb::Get;
	FString Path;
	FString BodyText;
	TMap<FString, FString> Headers;
	bool bAuthenticated = true;
};

/**
 * "NetKit Socket Call": sends Method + Data with the profile's WebSocket protocol and waits for the matching response.
 * Before the socket is ready the call waits in the queue.
 */
UCLASS()
class NETKIT_API UNetKitSocketCallAction : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintAssignable)
	FNetKitSocketResult OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FNetKitSocketResult OnFailure;

	UFUNCTION(BlueprintCallable, Category = "NetKit|WebSocket", meta = (BlueprintInternalUseOnly = "true", DisplayName = "NetKit Socket Call"))
	static UNetKitSocketCallAction* SocketCall(UNetKitConnection* Connection, const FString& Method, UNetKitJson* Data);

	virtual void Activate() override;

private:
	TWeakObjectPtr<UNetKitConnection> Connection;
	FString Method;
	TSharedPtr<FJsonValue> Data;
};
