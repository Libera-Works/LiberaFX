#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LiberaRuntimeTypes.h"

#include "LiberaName.generated.h"

class ULiberaEffectComponent;

/** #593 (docs/design/names.md): the name of a property or a Signal with its number. Make it once, for example as a member of the
    class, and give it to Set Property or Send Signal in each frame: the effect looks for the number, and no text is read. The
    number is made when the text is set or loaded; only the text is saved. An empty name is the same as an empty text. */
USTRUCT(BlueprintType, meta = (HasNativeMake = "/Script/LiberaRuntimeForUnreal.LiberaNameLibrary.MakeLiberaName"))
struct LIBERARUNTIMEFORUNREAL_API FLiberaName
{
    GENERATED_BODY()

    FLiberaName() = default;
    explicit FLiberaName(const TCHAR* text) : Text(text), Id(IdOf(text)) {}
    explicit FLiberaName(const FString& text) : FLiberaName(*text) {}

    const FString& GetText() const { return Text; }
    // The 64-bit number of the name, the same in every engine; 0: no name. A tool that wrote the text alone (a table of rows from
    // JSON) left no number: then it is made here.
    uint64 GetId() const { return Id != 0 || Text.IsEmpty() ? Id : IdOf(*Text); }
    bool IsEmpty() const { return Text.IsEmpty(); }
    static uint64 IdOf(const TCHAR* text);

    friend bool operator==(const FLiberaName& left, const FLiberaName& right) { return left.GetId() == right.GetId(); }
    friend uint32 GetTypeHash(const FLiberaName& name) { return ::GetTypeHash(name.GetId()); }

    // For Unreal's property system: each way a text comes in makes the number.
    bool ImportTextItem(const TCHAR*& buffer, int32 portFlags, UObject* parent, FOutputDevice* errorText);
    void PostSerialize(const FArchive& archive);
    bool NetSerialize(FArchive& archive, UPackageMap* map, bool& success);
    bool Identical(const FLiberaName* other, uint32 portFlags) const;

private:
    UPROPERTY()
    FString Text;
    uint64 Id = 0;
};

template <>
struct TStructOpsTypeTraits<FLiberaName> : public TStructOpsTypeTraitsBase2<FLiberaName>
{
    enum
    {
        WithCopy = true,
        WithIdentical = true,
        WithImportTextItem = true,
        WithPostSerialize = true,
        WithNetSerializer = true,
    };
};

// A name on its way into a call. A text and a FLiberaName both become one, so there is one way behind it. It keeps neither:
// use it as a parameter only.
struct FLiberaNameRef
{
    const TCHAR* Text = TEXT("");
    uint64 Id = 0;
    bool bWhole = true; // false: the text has a zero character inside

    FLiberaNameRef() = default;
    FLiberaNameRef(const FLiberaName& name) : Text(*name.GetText()), Id(name.GetId()) {}
    explicit FLiberaNameRef(const FString& text)
        : Text(*text), Id(FLiberaName::IdOf(*text)), bWhole(text.Len() == FCString::Strlen(*text)) {}
    bool IsEmpty() const { return *Text == 0; }
};

/** #593: Set Property and Send Signal with a Libera Name in place of a text. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaNameLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Makes the number of a name. Keep the result in a variable; made again in each frame it saves nothing. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Make Libera Name", BlueprintThreadSafe))
    static FLiberaName MakeLiberaName(const FString& Text);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Values (Name)"))
    static ELiberaRuntimeResult SetPropertyValuesByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const TArray<double>& Values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Float (Name)"))
    static ELiberaRuntimeResult SetPropertyFloatByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, double Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Bool (Name)"))
    static ELiberaRuntimeResult SetPropertyBoolByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, bool Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Color (Name)"))
    static ELiberaRuntimeResult SetPropertyColorByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FLinearColor Color);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Location (Name)"))
    static ELiberaRuntimeResult SetPropertyLocationByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FVector Location);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Transform (Name)"))
    static ELiberaRuntimeResult SetPropertyTransformByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const FTransform& Transform);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Set Property Spatial (Name)"))
    static ELiberaRuntimeResult SetPropertySpatialByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, ELiberaSpatialValueKind Kind, const TArray<double>& Values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal (Name)"))
    static ELiberaRuntimeResult SendSignalByName(ULiberaEffectComponent* Effect, const FLiberaName& Name);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Values (Name)"))
    static ELiberaRuntimeResult SendSignalValuesByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const TArray<double>& Values);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Float (Name)"))
    static ELiberaRuntimeResult SendSignalFloatByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, double Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Color (Name)"))
    static ELiberaRuntimeResult SendSignalColorByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FLinearColor Color);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Location (Name)"))
    static ELiberaRuntimeResult SendSignalLocationByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FVector Location);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Transform (Name)"))
    static ELiberaRuntimeResult SendSignalTransformByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const FTransform& Transform);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Send Signal Spatial (Name)"))
    static ELiberaRuntimeResult SendSignalSpatialByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, ELiberaSpatialValueKind Kind, const TArray<double>& Values);
};
