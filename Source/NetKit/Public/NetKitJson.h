#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "JsonObjectConverter.h"

/** Small JSON helpers shared by the transports, envelopes and protocols. */
namespace NetKitJson
{
	// Condensed JSON text.
	NETKIT_API FString Serialize(const TSharedRef<FJsonObject>& Object);
	NETKIT_API FString SerializeValue(const TSharedPtr<FJsonValue>& Value);

	// Null if the text is not a JSON object.
	NETKIT_API TSharedPtr<FJsonObject> Deserialize(const FString& Text);

	NETKIT_API FString GetString(const TSharedPtr<FJsonObject>& Object, const FString& Field);
	NETKIT_API TSharedPtr<FJsonObject> GetObject(const TSharedPtr<FJsonObject>& Object, const FString& Field);

	// A string or integer id as text ("7" for 7). Empty when missing.
	NETKIT_API FString GetIdString(const TSharedPtr<FJsonObject>& Object, const FString& Field);

	// Object -> USTRUCT, by property name (case-insensitive). False if Value is not an object.
	template <typename T>
	bool ToStruct(const TSharedPtr<FJsonValue>& Value, T& Out)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		return Value.IsValid() && Value->TryGetObject(Object) && FJsonObjectConverter::JsonObjectToUStruct(Object->ToSharedRef(), &Out);
	}

	// Array of objects -> TArray<USTRUCT>. False if Value is not an array.
	template <typename T>
	bool ToStruct(const TSharedPtr<FJsonValue>& Value, TArray<T>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		return Value.IsValid() && Value->TryGetArray(Array) && FJsonObjectConverter::JsonArrayToUStruct(*Array, &Out);
	}

	// USTRUCT -> JSON object (to use as a request body).
	template <typename T>
	TSharedPtr<FJsonObject> FromStruct(const T& In)
	{
		return FJsonObjectConverter::UStructToJsonObject(In);
	}
}
