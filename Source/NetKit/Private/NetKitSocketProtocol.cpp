#include "NetKitSocketProtocol.h"
#include "NetKitJson.h"

ENetKitHandshakeAction INetKitSocketProtocol::OnHandshakeResult(const TSharedPtr<FJsonValue>& /*Data*/, const FNetKitError& Error) const
{
	if (!Error.IsSet())
	{
		return ENetKitHandshakeAction::Ready;
	}
	if (Error.Status == 0)
	{
		// A local timeout leaves the socket open: start over instead of waiting forever.
		return Error.Code == TEXT("timeout") ? ENetKitHandshakeAction::Reconnect : ENetKitHandshakeAction::Wait;
	}
	if (Error.Status == 400 || Error.Status == 401 || Error.Status == 403)
	{
		return ENetKitHandshakeAction::Stop;
	}
	return ENetKitHandshakeAction::Reconnect;
}

// ---------------------------------------------------------------------------------------------------------------------
// JSON-RPC 2.0
// ---------------------------------------------------------------------------------------------------------------------

FString FNetKitJsonRpcProtocol::EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Root->SetNumberField(TEXT("id"), (double)Sequence);
	Root->SetStringField(TEXT("method"), Method);
	if (Data.IsValid() && !Data->IsNull())
	{
		Root->SetField(TEXT("params"), Data);
	}
	OutKey = FString::Printf(TEXT("%lld"), Sequence);
	return NetKitJson::Serialize(Root);
}

FNetKitIncoming FNetKitJsonRpcProtocol::Classify(const TSharedPtr<FJsonObject>& Message) const
{
	const FString Id = NetKitJson::GetIdString(Message, TEXT("id"));
	if (!Id.IsEmpty() && (Message->HasField(TEXT("result")) || Message->HasField(TEXT("error"))))
	{
		return FNetKitIncoming::Response(Id);
	}
	// An error with "id": null answers a request the server could not even parse.
	if (Message->HasField(TEXT("error")))
	{
		return FNetKitIncoming::ResponseToOldest();
	}
	const FString Method = NetKitJson::GetString(Message, TEXT("method"));
	return Method.IsEmpty() ? FNetKitIncoming::Ignore() : FNetKitIncoming::Event(Method);
}

FNetKitError FNetKitJsonRpcProtocol::ParseResponse(const TSharedPtr<FJsonObject>& Message, TSharedPtr<FJsonValue>& OutData) const
{
	if (const TSharedPtr<FJsonObject> ErrorObj = NetKitJson::GetObject(Message, TEXT("error")))
	{
		double Code = 0.0;
		ErrorObj->TryGetNumberField(TEXT("code"), Code);
		FNetKitError Error = FNetKitError::Make((int32)Code, TEXT("jsonrpc_error"), NetKitJson::GetString(ErrorObj, TEXT("message")));
		if (Error.Status == 0) Error.Status = -32603;
		if (Error.Message.IsEmpty()) Error.Message = FString::Printf(TEXT("Erro JSON-RPC %d."), Error.Status);
		Error.DetailsJson = NetKitJson::SerializeValue(ErrorObj->TryGetField(TEXT("data")));
		return Error;
	}
	OutData = Message->TryGetField(TEXT("result"));
	if (!OutData.IsValid())
	{
		OutData = MakeShared<FJsonValueNull>();
	}
	return FNetKitError();
}
