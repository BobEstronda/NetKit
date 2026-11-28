#include "NetKitSocketProtocolBase.h"
#include "NetKitJsonObject.h"
#include "NetKitJson.h"

namespace
{
	TSharedPtr<FJsonValue> ObjectValue(const TSharedPtr<FJsonObject>& Object)
	{
		return Object.IsValid() ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(Object)) : TSharedPtr<FJsonValue>();
	}
}

// =====================================================================================================================
// Default behavior: { type, data }, responses carry "status" and are matched by type
// =====================================================================================================================

FString UNetKitSocketProtocol::EncodeRequest_Implementation(const FString& Method, UNetKitJson* Data, int64 /*Sequence*/, FString& OutKey) const
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("type"), Method);
	if (Data && Data->GetValue().IsValid())
	{
		Root->SetField(TEXT("data"), Data->GetValue());
	}
	OutKey = Method;
	return NetKitJson::Serialize(Root);
}

ENetKitMessageKind UNetKitSocketProtocol::Classify_Implementation(UNetKitJson* Message, FString& OutKey) const
{
	OutKey = Message ? Message->GetStringField(TEXT("type")) : FString();
	if (OutKey.IsEmpty())
	{
		return ENetKitMessageKind::Ignore;
	}
	return Message->HasField(TEXT("status")) ? ENetKitMessageKind::Response : ENetKitMessageKind::Event;
}

bool UNetKitSocketProtocol::ParseResponse_Implementation(UNetKitJson* Message, UNetKitJson*& OutData, FNetKitError& OutError) const
{
	const int32 Status = Message ? (int32)Message->GetIntegerField(TEXT("status"), 200) : 0;
	if (Status >= 200 && Status < 300)
	{
		OutData = Message->GetField(TEXT("data"));
		return true;
	}
	const UNetKitJson* Error = Message ? Message->GetField(TEXT("error")) : nullptr;
	OutError = FNetKitError::Make(Status, Error ? Error->GetStringField(TEXT("code"), TEXT("unknown_error")) : TEXT("unknown_error"),
		Error ? Error->GetStringField(TEXT("message")) : FString());
	if (OutError.Message.IsEmpty())
	{
		OutError.Message = FString::Printf(TEXT("Erro %d."), Status);
	}
	return false;
}

bool UNetKitSocketProtocol::MakeHandshake_Implementation(FString& OutMethod, UNetKitJson*& OutData) const
{
	return false;
}

FString UNetKitSocketProtocol::GetHeartbeatMessage_Implementation() const
{
	return FString();
}

bool UNetKitSocketProtocol::RespondsInOrder_Implementation() const
{
	return true;
}

// =====================================================================================================================
// Bridge to INetKitSocketProtocol
// =====================================================================================================================

FString FNetKitBlueprintProtocol::EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	if (!Proto)
	{
		OutKey = Method;
		return FString();
	}
	return Proto->EncodeRequest(Method, Data.IsValid() ? UNetKitJson::Wrap(Data) : nullptr, Sequence, OutKey);
}

FNetKitIncoming FNetKitBlueprintProtocol::Classify(const TSharedPtr<FJsonObject>& Message) const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	if (!Proto)
	{
		return FNetKitIncoming::Ignore();
	}
	FString Key;
	switch (Proto->Classify(UNetKitJson::Wrap(ObjectValue(Message)), Key))
	{
	case ENetKitMessageKind::Response:			return FNetKitIncoming::Response(Key);
	case ENetKitMessageKind::ResponseToOldest:	return FNetKitIncoming::ResponseToOldest();
	case ENetKitMessageKind::Event:				return FNetKitIncoming::Event(Key);
	default:									return FNetKitIncoming::Ignore();
	}
}

FNetKitError FNetKitBlueprintProtocol::ParseResponse(const TSharedPtr<FJsonObject>& Message, TSharedPtr<FJsonValue>& OutData) const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	if (!Proto)
	{
		return FNetKitError::Make(0, TEXT("no_protocol"), TEXT("O protocolo do WebSocket não existe mais."));
	}
	UNetKitJson* Data = nullptr;
	FNetKitError Error;
	if (Proto->ParseResponse(UNetKitJson::Wrap(ObjectValue(Message)), Data, Error))
	{
		OutData = Data ? Data->GetValue() : MakeShared<FJsonValueNull>();
		return FNetKitError();
	}
	if (!Error.IsSet())
	{
		Error = FNetKitError::Make(0, TEXT("unknown_error"), TEXT("O protocolo recusou a resposta."));
	}
	return Error;
}

bool FNetKitBlueprintProtocol::MakeHandshake(FString& OutMethod, TSharedPtr<FJsonValue>& OutData) const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	UNetKitJson* Data = nullptr;
	if (!Proto || !Proto->MakeHandshake(OutMethod, Data))
	{
		return false;
	}
	OutData = Data ? Data->GetValue() : nullptr;
	return true;
}

FString FNetKitBlueprintProtocol::GetHeartbeatMessage() const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	return Proto ? Proto->GetHeartbeatMessage() : FString();
}

bool FNetKitBlueprintProtocol::RespondsInOrder() const
{
	const UNetKitSocketProtocol* Proto = Object.Get();
	return Proto ? Proto->RespondsInOrder() : false;
}
