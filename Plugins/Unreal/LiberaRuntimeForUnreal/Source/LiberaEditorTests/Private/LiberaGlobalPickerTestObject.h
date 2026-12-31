#pragma once
#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/Object.h"
#include "LiberaGlobalPickerTestObject.generated.h"

// What Libera.Runtime.GlobalPicker edits, and the Blueprint function whose pin it uses.
UCLASS(Blueprintable, HideDropdown, Transient)
class ULiberaGlobalPickerTestObject : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category = "Test")
    FLiberaGlobalId Any;

    UPROPERTY(EditAnywhere, Category = "Test", meta = (LiberaGlobalKind = "InputSignal"))
    FLiberaGlobalId Heard;

    static inline FLiberaGlobalId Kept;

    UFUNCTION(BlueprintCallable, Category = "Test", meta = (LiberaGlobalKind = "OutputSignal"))
    static void Keep(FLiberaGlobalId Id) { Kept = Id; }
};
