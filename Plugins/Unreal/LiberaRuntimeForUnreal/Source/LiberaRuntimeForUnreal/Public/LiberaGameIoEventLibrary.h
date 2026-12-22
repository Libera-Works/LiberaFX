#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "LiberaRuntimeTypes.h"

#include "LiberaGameIoEventLibrary.generated.h"

/** #290 (docs/design/game-api.md §9.1): the Output Properties of an effect as they were in the step that sent a Signal. For a
    Signal from inside a Spawnable Group they are those of the instance that sent it. They answer only inside the handler of the
    event, also after Stop there. NotReady: after the handler (a Delay), after a Restart, or for the event of a property.
    NodeNotFound: no such Output Property. InvalidValueType: it has another type. Game thread. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaGameIoEventLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Float (Event)"))
    static ELiberaRuntimeResult GetPropertyFloat(const FLiberaGameIoEvent& Event, const FString& Name, double& Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Bool (Event)"))
    static ELiberaRuntimeResult GetPropertyBool(const FLiberaGameIoEvent& Event, const FString& Name, bool& Value);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Color (Event)"))
    static ELiberaRuntimeResult GetPropertyColor(const FLiberaGameIoEvent& Event, const FString& Name, FLinearColor& Color);

    /** A place in Unreal's world (cm, Z up), as Get Property Location of the effect gives it. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Location (Event)"))
    static ELiberaRuntimeResult GetPropertyLocation(const FLiberaGameIoEvent& Event, const FString& Name, FVector& Location);

    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Transform (Event)"))
    static ELiberaRuntimeResult GetPropertyTransform(const FLiberaGameIoEvent& Event, const FString& Name, FTransform& Transform);

    /** The numbers as the effect has them: 1, 2, 3, 4 or 16 (row-major). */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Game I/O", meta = (DisplayName = "Get Property Values (Event)"))
    static ELiberaRuntimeResult GetPropertyValues(const FLiberaGameIoEvent& Event, const FString& Name, TArray<double>& Values);
};
