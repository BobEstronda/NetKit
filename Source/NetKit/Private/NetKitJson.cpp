#include "NetKitJson.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace NetKitJson
{
	using FCondensedWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	FString Serialize(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = FCondensedWriterFactory::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	FString SerializeValue(const TSharedPtr<FJsonValue>& Value)
	{
		FString Out;
		if (Value.IsValid())
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = FCondensedWriterFactory::Create(&Out);
			FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
		}
		return Out;
	}

	TSharedPtr<FJsonObject> Deserialize(const FString& Text)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root))
		{
			return nullptr;
		}
		return Root;
	}

	FString GetString(const TSharedPtr<FJsonObject>& Object, const FString& Field)
	{
		FString Out;
		if (Object.IsValid())
		{
			Object->TryGetStringField(Field, Out);
		}
		return Out;
	}

	TSharedPtr<FJsonObject> GetObject(const TSharedPtr<FJsonObject>& Object, const FString& Field)
	{
		const TSharedPtr<FJsonObject>* Out = nullptr;
		return (Object.IsValid() && Object->TryGetObjectField(Field, Out)) ? *Out : nullptr;
	}

	FString GetIdString(const TSharedPtr<FJsonObject>& Object, const FString& Field)
	{
		const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Field) : nullptr;
		if (!Value.IsValid())
		{
			return FString();
		}
		if (Value->Type == EJson::Number)
		{
			return FString::Printf(TEXT("%lld"), (int64)Value->AsNumber());
		}
		FString Out;
		Value->TryGetString(Out);
		return Out;
	}
}
