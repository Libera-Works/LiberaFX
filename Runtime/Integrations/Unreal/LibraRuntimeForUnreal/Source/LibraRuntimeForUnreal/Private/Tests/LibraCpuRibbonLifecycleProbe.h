#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "LibraEffectComponent.h"
#include "LibraRuntimeTypes.h"
#include "LibraCpuRibbonLifecycleProbe.generated.h"

enum class ELibraCpuRibbonLifecycleProbeAction : uint8
{
    None,
    Deactivate,
    Unregister,
};

// Automation-only probe for the private shared CPU Ribbon/Sprite fixture.
// Dynamic delegates need a reflected handler; runtime code never creates it.
// The action is one-shot and runs inside the public Component's callback.
UCLASS(Transient, NotBlueprintable, NotBlueprintType, HideDropdown)
class ULibraCpuRibbonLifecycleProbe : public UObject
{
    GENERATED_BODY()

public:
    TWeakObjectPtr<ULibraEffectComponent> Effect;
    ELibraCpuRibbonLifecycleProbeAction Action = ELibraCpuRibbonLifecycleProbeAction::None;
    int32 Calls = 0;
    ELibraRuntimeResult ResultInCallback = ELibraRuntimeResult::Ok;
    bool bPlayingInCallback = false;
    int32 RenderObjectsInCallback = -1;

    UFUNCTION()
    void HandleEvaluation(ELibraRuntimeResult result, double timeSeconds)
    {
        Run();
    }

    UFUNCTION()
    void HandleHostEvent(const FLibraSpawnableHostEvent& event)
    {
        Run();
    }

private:
    void Run()
    {
        auto* effect = Effect.Get();
        if (!effect || Action == ELibraCpuRibbonLifecycleProbeAction::None)
        {
            return;
        }
        const auto action = Action;
        Action = ELibraCpuRibbonLifecycleProbeAction::None;
        ++Calls;
        if (action == ELibraCpuRibbonLifecycleProbeAction::Deactivate)
        {
            effect->Deactivate();
        }
        else
        {
            effect->UnregisterComponent();
        }
        ResultInCallback = effect->LastResult;
        bPlayingInCallback = effect->bIsPlaying;
        RenderObjectsInCallback = effect->GetRenderObjectCount();
    }
};