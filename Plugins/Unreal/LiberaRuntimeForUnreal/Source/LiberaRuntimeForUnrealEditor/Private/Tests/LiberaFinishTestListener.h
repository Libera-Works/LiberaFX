#pragma once
#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/Object.h"
#include "LiberaFinishTestListener.generated.h"

// The game's side of Libera.Runtime.Finish: the names of the Output Signals it hears, in order.
UCLASS(Hidden, Transient)
class ULiberaFinishTestListener : public UObject
{
    GENERATED_BODY()
public:
    TArray<FString> Heard;

    UFUNCTION()
    void Hear(const FLiberaGameIoEvent& Event)
    {
        if (Event.InstanceId == 0) Heard.Add(Event.PortName);
    }
};
