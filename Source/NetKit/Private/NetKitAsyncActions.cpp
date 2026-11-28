#include "NetKitAsyncActions.h"
#include "NetKitConnection.h"
#include "NetKitHttpClient.h"
#include "NetKitSocketClient.h"
#include "NetKitEnvelope.h"
#include "NetKitJsonObject.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	const TCHAR* VerbText(ENetKitHttpVerb Verb)
	{
		switch (Verb)
		{
		case ENetKitHttpVerb::Post:		return TEXT("POST");
		case ENetKitHttpVerb::Put:		return TEXT("PUT");
		case ENetKitHttpVerb::Patch:	return TEXT("PATCH");
		case ENetKitHttpVerb::Delete:	return TEXT("DELETE");
		case ENetKitHttpVerb::Head:		return TEXT("HEAD");
		default:						return TEXT("GET");
		}
	}

	FNetKitError NoConnection()
	{
		return FNetKitError::Make(0, TEXT("no_connection"), TEXT("Nenhuma conexão NetKit no nó."));
	}
}

// =====================================================================================================================
// HTTP
// =====================================================================================================================

UNetKitHttpRequestAction* UNetKitHttpRequestAction::HttpRequest(UNetKitConnection* InConnection, ENetKitHttpVerb InVerb, const FString& InPath,
	UNetKitJson* Body, const TMap<FString, FString>& InHeaders, bool bInAuthenticated)
{
	UNetKitHttpRequestAction* Action = NewObject<UNetKitHttpRequestAction>();
	Action->Connection = InConnection;
	Action->Verb = InVerb;
	Action->Path = InPath;
	Action->BodyText = Body ? Body->ToJsonString() : FString();
	Action->Headers = InHeaders;
	Action->bAuthenticated = bInAuthenticated;
	return Action;
}

void UNetKitHttpRequestAction::Activate()
{
	UNetKitConnection* Conn = Connection.Get();
	const TSharedPtr<FNetKitHttpClient> Http = Conn ? Conn->GetHttp() : nullptr;
	if (!Http.IsValid())
	{
		OnFailure.Broadcast(nullptr, 0, FString(), NoConnection());
		SetReadyToDestroy();
		return;
	}

	FNetKitHttpRequest Request = FNetKitHttpRequest::Make(VerbText(Verb), Path);
	Request.Body = BodyText;
	Request.Headers = Headers;
	Request.bAuthenticated = bAuthenticated;

	// Keeps the node alive until the answer arrives, also where there is no Game Instance (Editor Utility Widgets).
	TStrongObjectPtr<UNetKitHttpRequestAction> Self(this);
	const TSharedRef<const INetKitEnvelope> Envelope = Http->GetEnvelope();
	Http->Send(Request, [Self, Envelope](const FNetKitHttpResponse& Response)
	{
		UNetKitHttpRequestAction* This = Self.Get();
		if (!Response.bConnected)
		{
			This->OnFailure.Broadcast(nullptr, 0, FString(), Response.Error);
		}
		else
		{
			TSharedPtr<FJsonValue> Data;
			const FNetKitError Error = Envelope->Parse(Response, Data);
			if (Error.IsSet())
			{
				This->OnFailure.Broadcast(nullptr, Response.Status, Response.Body, Error);
			}
			else
			{
				This->OnSuccess.Broadcast(UNetKitJson::Wrap(Data), Response.Status, Response.Body, FNetKitError());
			}
		}
		This->SetReadyToDestroy();
	});
}

// =====================================================================================================================
// WebSocket
// =====================================================================================================================

UNetKitSocketCallAction* UNetKitSocketCallAction::SocketCall(UNetKitConnection* InConnection, const FString& InMethod, UNetKitJson* InData)
{
	UNetKitSocketCallAction* Action = NewObject<UNetKitSocketCallAction>();
	Action->Connection = InConnection;
	Action->Method = InMethod;
	// Copied now: later changes to the Blueprint object don't change what was sent.
	Action->Data = InData ? InData->GetValue() : nullptr;
	return Action;
}

void UNetKitSocketCallAction::Activate()
{
	UNetKitConnection* Conn = Connection.Get();
	const TSharedPtr<FNetKitSocketClient> Socket = Conn ? Conn->GetSocket() : nullptr;
	if (!Socket.IsValid())
	{
		OnFailure.Broadcast(nullptr, NoConnection());
		SetReadyToDestroy();
		return;
	}

	TStrongObjectPtr<UNetKitSocketCallAction> Self(this);
	Socket->Call(Method, Data, [Self](const TSharedPtr<FJsonValue>& Result, const FNetKitError& Error)
	{
		UNetKitSocketCallAction* This = Self.Get();
		if (Error.IsSet())
		{
			This->OnFailure.Broadcast(nullptr, Error);
		}
		else
		{
			This->OnSuccess.Broadcast(UNetKitJson::Wrap(Result), FNetKitError());
		}
		This->SetReadyToDestroy();
	});
}
