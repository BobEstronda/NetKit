#include "NetKitEnvelope.h"
#include "NetKitHttpClient.h"
#include "NetKitJson.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	FString HttpErrorMessage(int32 Status)
	{
		return FString::Printf(TEXT("Erro HTTP %d."), Status);
	}
}

FNetKitError FNetKitJsonEnvelope::Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const
{
	TSharedPtr<FJsonValue> Body;
	if (!Response.Body.TrimStartAndEnd().IsEmpty())
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response.Body);
		FJsonSerializer::Deserialize(Reader, Body);
	}

	if (!Response.IsSuccess())
	{
		FNetKitError Error = FNetKitError::Make(Response.Status, TEXT("http_error"), FString());
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Body.IsValid() && Body->TryGetObject(Object))
		{
			for (const TCHAR* Field : { TEXT("message"), TEXT("detail"), TEXT("title"), TEXT("error") })
			{
				if ((*Object)->TryGetStringField(Field, Error.Message) && !Error.Message.IsEmpty()) break;
			}
			FString Code;
			if ((*Object)->TryGetStringField(TEXT("code"), Code) && !Code.IsEmpty()) Error.Code = Code;
			Error.DetailsJson = NetKitJson::Serialize(Object->ToSharedRef());
		}
		if (Error.Message.IsEmpty())
		{
			Error.Message = HttpErrorMessage(Response.Status);
		}
		return Error;
	}

	if (Response.Body.TrimStartAndEnd().IsEmpty())
	{
		OutData = MakeShared<FJsonValueNull>();
		return FNetKitError();
	}
	if (!Body.IsValid())
	{
		return FNetKitError::Make(Response.Status, TEXT("parse_error"), InvalidJsonMessage);
	}
	OutData = Body;
	return FNetKitError();
}

FNetKitError FNetKitDataErrorEnvelope::Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const
{
	const TSharedPtr<FJsonObject> Root = NetKitJson::Deserialize(Response.Body);

	if (!Response.IsSuccess())
	{
		FNetKitError Error;
		Error.Status = Response.Status;
		if (const TSharedPtr<FJsonObject> ErrorObj = NetKitJson::GetObject(Root, ErrorField))
		{
			Error.Code = NetKitJson::GetString(ErrorObj, CodeField);
			Error.Message = NetKitJson::GetString(ErrorObj, MessageField);
			const TSharedPtr<FJsonValue> Details = ErrorObj->TryGetField(DetailsField);
			if (Details.IsValid() && !Details->IsNull())
			{
				Error.DetailsJson = NetKitJson::SerializeValue(Details);
			}
		}
		if (Error.Code.IsEmpty())
		{
			Error.Code = TEXT("unknown_error");
		}
		if (Error.Message.IsEmpty())
		{
			Error.Message = HttpErrorMessage(Response.Status);
		}
		return Error;
	}

	if (!Root.IsValid())
	{
		return FNetKitError::Make(Response.Status, TEXT("parse_error"), InvalidJsonMessage);
	}
	OutData = Root->TryGetField(DataField);
	if (!OutData.IsValid())
	{
		OutData = MakeShared<FJsonValueNull>();
	}
	return FNetKitError();
}
