#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Dom/JsonValue.h"
#include "NetKitJsonObject.generated.h"

UENUM(BlueprintType)
enum class ENetKitJsonType : uint8
{
	None,
	Null,
	String,
	Number,
	Boolean,
	Array,
	Object,
};

/**
 * A JSON value for Blueprint: object, array, string, number, bool or null.
 * Getters on the wrong type return the default; the Set and Add functions turn a non-object/array into one.
 * The object is shared: two variables pointing to it see the same changes.
 */
UCLASS(BlueprintType)
class NETKIT_API UNetKitJson : public UObject
{
	GENERATED_BODY()

public:
	// ---- creating ----

	// Parses text. Returns null (and bOk = false) if it isn't valid JSON.
	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON", meta = (DisplayName = "Parse JSON"))
	static UNetKitJson* Parse(const FString& Text, bool& bOk);

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON Object"))
	static UNetKitJson* MakeObject();

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON Array"))
	static UNetKitJson* MakeArray();

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON String"))
	static UNetKitJson* MakeString(const FString& Value);

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON Number"))
	static UNetKitJson* MakeNumber(double Value);

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON Bool"))
	static UNetKitJson* MakeBool(bool Value);

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "Make JSON Null"))
	static UNetKitJson* MakeNull();

	// ---- reading ----

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	ENetKitJsonType GetType() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	bool IsNull() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	FString AsString() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	double AsNumber() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	int64 AsInteger() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	bool AsBool() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	bool HasField(const FString& Name) const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	TArray<FString> GetFieldNames() const;

	// Any field as a JSON value (null if missing).
	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	UNetKitJson* GetField(const FString& Name) const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	FString GetStringField(const FString& Name, const FString& Default = TEXT("")) const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	double GetNumberField(const FString& Name, double Default = 0.0) const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	int64 GetIntegerField(const FString& Name, int64 Default = 0) const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	bool GetBoolField(const FString& Name, bool Default = false) const;

	// Items of an array (empty if this is not an array).
	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	TArray<UNetKitJson*> GetItems() const;

	// Number of items (array) or fields (object).
	UFUNCTION(BlueprintPure, Category = "NetKit|JSON")
	int32 Num() const;

	UFUNCTION(BlueprintPure, Category = "NetKit|JSON", meta = (DisplayName = "To JSON String"))
	FString ToJsonString(bool bPretty = false) const;

	// ---- writing (returns self, to chain) ----

	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* SetStringField(const FString& Name, const FString& Value);

	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* SetNumberField(const FString& Name, double Value);

	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* SetBoolField(const FString& Name, bool Value);

	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* SetNullField(const FString& Name);

	// Any JSON value (object, array...). A null Value sets JSON null.
	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* SetField(const FString& Name, UNetKitJson* Value);

	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* RemoveField(const FString& Name);

	// Appends to an array. A null Value appends JSON null.
	UFUNCTION(BlueprintCallable, Category = "NetKit|JSON")
	UNetKitJson* AddItem(UNetKitJson* Value);

	// ---- C++ ----
	static UNetKitJson* Wrap(const TSharedPtr<FJsonValue>& InValue);
	const TSharedPtr<FJsonValue>& GetValue() const { return Value; }
	TSharedPtr<FJsonObject> AsObject() const;

private:
	// Makes this an object if it isn't one, and returns it.
	TSharedRef<FJsonObject> EnsureObject();

	TSharedPtr<FJsonValue> Value;
};

UCLASS()
class NETKIT_API UNetKitJsonLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Fills any struct (C++ or Blueprint) from a JSON object, by field name (case-insensitive).
	 * Missing fields keep their default; arrays, nested structs, enums (by name) and maps work.
	 */
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "NetKit|JSON", meta = (CustomStructureParam = "OutStruct", DisplayName = "JSON To Struct"))
	static bool JsonToStruct(UNetKitJson* Json, int32& OutStruct);
	DECLARE_FUNCTION(execJsonToStruct);

	// Any struct (C++ or Blueprint) to a JSON object. Field names start in lower case ("ProductId" -> "productId").
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "NetKit|JSON", meta = (CustomStructureParam = "Struct", DisplayName = "Struct To JSON"))
	static UNetKitJson* StructToJson(const int32& Struct);
	DECLARE_FUNCTION(execStructToJson);

	static bool JsonToStructGeneric(UNetKitJson* Json, const UScriptStruct* Struct, void* Data);
	static UNetKitJson* StructToJsonGeneric(const UScriptStruct* Struct, const void* Data);
};
