#include "NetKitJsonObject.h"
#include "NetKitJson.h"
#include "NetKitModule.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Blueprint/BlueprintExceptionInfo.h"

// =====================================================================================================================
// Creating
// =====================================================================================================================

UNetKitJson* UNetKitJson::Wrap(const TSharedPtr<FJsonValue>& InValue)
{
	UNetKitJson* Json = NewObject<UNetKitJson>();
	Json->Value = InValue.IsValid() ? InValue : MakeShared<FJsonValueNull>();
	return Json;
}

UNetKitJson* UNetKitJson::Parse(const FString& Text, bool& bOk)
{
	TSharedPtr<FJsonValue> Parsed;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	bOk = FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid();
	return bOk ? Wrap(Parsed) : nullptr;
}

UNetKitJson* UNetKitJson::MakeObject() { return Wrap(MakeShared<FJsonValueObject>(MakeShared<FJsonObject>())); }
UNetKitJson* UNetKitJson::MakeArray() { return Wrap(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>())); }
UNetKitJson* UNetKitJson::MakeString(const FString& InValue) { return Wrap(MakeShared<FJsonValueString>(InValue)); }
UNetKitJson* UNetKitJson::MakeNumber(double InValue) { return Wrap(MakeShared<FJsonValueNumber>(InValue)); }
UNetKitJson* UNetKitJson::MakeBool(bool InValue) { return Wrap(MakeShared<FJsonValueBoolean>(InValue)); }
UNetKitJson* UNetKitJson::MakeNull() { return Wrap(MakeShared<FJsonValueNull>()); }

// =====================================================================================================================
// Reading
// =====================================================================================================================

ENetKitJsonType UNetKitJson::GetType() const
{
	if (!Value.IsValid()) return ENetKitJsonType::None;
	switch (Value->Type)
	{
	case EJson::Null:		return ENetKitJsonType::Null;
	case EJson::String:		return ENetKitJsonType::String;
	case EJson::Number:		return ENetKitJsonType::Number;
	case EJson::Boolean:	return ENetKitJsonType::Boolean;
	case EJson::Array:		return ENetKitJsonType::Array;
	case EJson::Object:		return ENetKitJsonType::Object;
	default:				return ENetKitJsonType::None;
	}
}

bool UNetKitJson::IsNull() const
{
	return !Value.IsValid() || Value->IsNull();
}

FString UNetKitJson::AsString() const
{
	FString Out;
	if (Value.IsValid()) Value->TryGetString(Out);
	return Out;
}

double UNetKitJson::AsNumber() const
{
	double Out = 0.0;
	if (Value.IsValid()) Value->TryGetNumber(Out);
	return Out;
}

int64 UNetKitJson::AsInteger() const
{
	int64 Out = 0;
	if (Value.IsValid()) Value->TryGetNumber(Out);
	return Out;
}

bool UNetKitJson::AsBool() const
{
	bool Out = false;
	if (Value.IsValid()) Value->TryGetBool(Out);
	return Out;
}

TSharedPtr<FJsonObject> UNetKitJson::AsObject() const
{
	const TSharedPtr<FJsonObject>* Object = nullptr;
	return (Value.IsValid() && Value->TryGetObject(Object)) ? *Object : nullptr;
}

bool UNetKitJson::HasField(const FString& Name) const
{
	const TSharedPtr<FJsonObject> Object = AsObject();
	return Object.IsValid() && Object->HasField(Name);
}

TArray<FString> UNetKitJson::GetFieldNames() const
{
	TArray<FString> Names;
	if (const TSharedPtr<FJsonObject> Object = AsObject())
	{
		// The key type is FJsonObject::FStringType, not necessarily FString.
		Names.Reserve(Object->Values.Num());
		for (const auto& Pair : Object->Values)
		{
			Names.Add(FString(Pair.Key));
		}
	}
	return Names;
}

UNetKitJson* UNetKitJson::GetField(const FString& Name) const
{
	const TSharedPtr<FJsonObject> Object = AsObject();
	return Wrap(Object.IsValid() ? Object->TryGetField(Name) : nullptr);
}

FString UNetKitJson::GetStringField(const FString& Name, const FString& Default) const
{
	FString Out = Default;
	if (const TSharedPtr<FJsonObject> Object = AsObject()) Object->TryGetStringField(Name, Out);
	return Out;
}

double UNetKitJson::GetNumberField(const FString& Name, double Default) const
{
	double Out = Default;
	if (const TSharedPtr<FJsonObject> Object = AsObject()) Object->TryGetNumberField(Name, Out);
	return Out;
}

int64 UNetKitJson::GetIntegerField(const FString& Name, int64 Default) const
{
	int64 Out = Default;
	if (const TSharedPtr<FJsonObject> Object = AsObject()) Object->TryGetNumberField(Name, Out);
	return Out;
}

bool UNetKitJson::GetBoolField(const FString& Name, bool Default) const
{
	bool Out = Default;
	if (const TSharedPtr<FJsonObject> Object = AsObject()) Object->TryGetBoolField(Name, Out);
	return Out;
}

TArray<UNetKitJson*> UNetKitJson::GetItems() const
{
	TArray<UNetKitJson*> Items;
	const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
	if (Value.IsValid() && Value->TryGetArray(Array))
	{
		Items.Reserve(Array->Num());
		for (const TSharedPtr<FJsonValue>& Item : *Array)
		{
			Items.Add(Wrap(Item));
		}
	}
	return Items;
}

int32 UNetKitJson::Num() const
{
	const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
	if (Value.IsValid() && Value->TryGetArray(Array))
	{
		return Array->Num();
	}
	const TSharedPtr<FJsonObject> Object = AsObject();
	return Object.IsValid() ? Object->Values.Num() : 0;
}

FString UNetKitJson::ToJsonString(bool bPretty) const
{
	if (!Value.IsValid())
	{
		return TEXT("null");
	}
	if (!bPretty)
	{
		return NetKitJson::SerializeValue(Value);
	}
	FString Out;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
	return Out;
}

// =====================================================================================================================
// Writing
// =====================================================================================================================

TSharedRef<FJsonObject> UNetKitJson::EnsureObject()
{
	if (const TSharedPtr<FJsonObject> Object = AsObject())
	{
		return Object.ToSharedRef();
	}
	const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Value = MakeShared<FJsonValueObject>(Object);
	return Object;
}

UNetKitJson* UNetKitJson::SetStringField(const FString& Name, const FString& InValue)
{
	EnsureObject()->SetStringField(Name, InValue);
	return this;
}

UNetKitJson* UNetKitJson::SetNumberField(const FString& Name, double InValue)
{
	EnsureObject()->SetNumberField(Name, InValue);
	return this;
}

UNetKitJson* UNetKitJson::SetBoolField(const FString& Name, bool InValue)
{
	EnsureObject()->SetBoolField(Name, InValue);
	return this;
}

UNetKitJson* UNetKitJson::SetNullField(const FString& Name)
{
	EnsureObject()->SetField(Name, MakeShared<FJsonValueNull>());
	return this;
}

UNetKitJson* UNetKitJson::SetField(const FString& Name, UNetKitJson* InValue)
{
	EnsureObject()->SetField(Name, InValue && InValue->Value.IsValid() ? InValue->Value : MakeShared<FJsonValueNull>());
	return this;
}

UNetKitJson* UNetKitJson::RemoveField(const FString& Name)
{
	if (const TSharedPtr<FJsonObject> Object = AsObject())
	{
		Object->RemoveField(Name);
	}
	return this;
}

UNetKitJson* UNetKitJson::AddItem(UNetKitJson* InValue)
{
	const TSharedPtr<FJsonValue> Item = InValue && InValue->Value.IsValid() ? InValue->Value : MakeShared<FJsonValueNull>();
	if (!Value.IsValid() || Value->Type != EJson::Array)
	{
		Value = MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{ Item });
		return this;
	}
	// FJsonValueArray only hands out a const reference to its (non-const) array. Appending in place keeps the
	// parent object that holds this array in sync (e.g. after Get Field "items" -> Add Item).
	const_cast<TArray<TSharedPtr<FJsonValue>>&>(Value->AsArray()).Add(Item);
	return this;
}

// =====================================================================================================================
// Struct conversion
// =====================================================================================================================

bool UNetKitJsonLibrary::JsonToStructGeneric(UNetKitJson* Json, const UScriptStruct* Struct, void* Data)
{
	const TSharedPtr<FJsonObject> Object = Json ? Json->AsObject() : nullptr;
	if (!Object.IsValid() || !Struct || !Data)
	{
		return false;
	}
	FText Reason;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Object.ToSharedRef(), Struct, Data, 0, 0, false, &Reason))
	{
		UE_LOG(LogNetKit, Warning, TEXT("JSON To Struct (%s): %s"), *Struct->GetName(), *Reason.ToString());
		return false;
	}
	return true;
}

UNetKitJson* UNetKitJsonLibrary::StructToJsonGeneric(const UScriptStruct* Struct, const void* Data)
{
	const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	if (Struct && Data)
	{
		FJsonObjectConverter::UStructToJsonObject(Struct, Data, Object);
	}
	return UNetKitJson::Wrap(MakeShared<FJsonValueObject>(Object));
}

bool UNetKitJsonLibrary::JsonToStruct(UNetKitJson* /*Json*/, int32& /*OutStruct*/)
{
	// Never called: the custom thunk below runs instead.
	check(0);
	return false;
}

UNetKitJson* UNetKitJsonLibrary::StructToJson(const int32& /*Struct*/)
{
	check(0);
	return nullptr;
}

DEFINE_FUNCTION(UNetKitJsonLibrary::execJsonToStruct)
{
	P_GET_OBJECT(UNetKitJson, Json);

	Stack.StepCompiledIn<FStructProperty>(nullptr);
	void* StructPtr = Stack.MostRecentPropertyAddress;
	const FStructProperty* StructProp = CastField<FStructProperty>(Stack.MostRecentProperty);

	P_FINISH;

	bool bOk = false;
	if (!StructProp || !StructPtr)
	{
		FBlueprintExceptionInfo Info(EBlueprintExceptionType::AccessViolation,
			NSLOCTEXT("NetKit", "JsonToStructNoStruct", "JSON To Struct: ligue uma variável de struct no pino Out Struct."));
		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, Info);
	}
	else
	{
		P_NATIVE_BEGIN;
		bOk = JsonToStructGeneric(Json, StructProp->Struct, StructPtr);
		P_NATIVE_END;
	}
	*(bool*)RESULT_PARAM = bOk;
}

DEFINE_FUNCTION(UNetKitJsonLibrary::execStructToJson)
{
	Stack.StepCompiledIn<FStructProperty>(nullptr);
	const void* StructPtr = Stack.MostRecentPropertyAddress;
	const FStructProperty* StructProp = CastField<FStructProperty>(Stack.MostRecentProperty);

	P_FINISH;

	UNetKitJson* Result = nullptr;
	P_NATIVE_BEGIN;
	Result = StructToJsonGeneric(StructProp ? StructProp->Struct : nullptr, StructPtr);
	P_NATIVE_END;
	*(UNetKitJson**)RESULT_PARAM = Result;
}
