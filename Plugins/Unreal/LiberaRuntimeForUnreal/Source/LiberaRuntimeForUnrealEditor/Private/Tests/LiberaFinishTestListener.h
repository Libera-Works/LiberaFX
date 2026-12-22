#pragma once
#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/Object.h"
#include "LiberaFinishTestListener.generated.h"

// The game's side of Libera.Runtime.Finish and Libera.Runtime.GameApi: what the effect tells it, in order.
UCLASS(Hidden, Transient)
class ULiberaFinishTestListener : public UObject
{
    GENERATED_BODY()
public:
    TArray<FString> Heard; // the names of the Output Signals
    TArray<FString> Changed; // the names of the Output Properties
    TArray<FString> Errors;
    TFunction<void(const FLiberaGameIoEvent&)> OnAnySignal; // also those of the instances
    TFunction<void(const FLiberaGameIoEvent&)> OnAnyPropertyEvent;
    TFunction<void()> OnAnyProperty, OnAnyError;

    UFUNCTION()
    void Hear(const FLiberaGameIoEvent& Event)
    {
        if (Event.InstanceId == 0) Heard.Add(Event.Name);
        if (OnAnySignal) OnAnySignal(Event);
    }

    UFUNCTION()
    void HearProperty(const FLiberaGameIoEvent& Event)
    {
        if (Event.InstanceId == 0) Changed.Add(Event.Name);
        if (OnAnyPropertyEvent) OnAnyPropertyEvent(Event);
        if (OnAnyProperty) OnAnyProperty();
    }

    UFUNCTION()
    void HearError(ELiberaRuntimeResult Result, const FString& Message)
    {
        Errors.Add(Message);
        if (OnAnyError) OnAnyError();
    }
};
