#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "LiberaPostProcess.generated.h"

class ALiberaPostProcessController;
class FLiberaPostProcessViewExtension;
namespace liberafx { namespace post_process { struct ModuleEntry; struct RadialBlurPoint; } }

/** #526 (docs/design/post-process.md): what the playing effects of the world ask for on the screen, merged for each view, and the world's Controllers. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaPostProcessSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    /** #526: the Controllers of the world, in the order in which they came. False: another one that is on came first, so this one does nothing. */
    bool AddController(ALiberaPostProcessController* Controller);
    void RemoveController(ALiberaPostProcessController* Controller);
    /** The first Controller that is on, or null. */
    const ALiberaPostProcessController* GetController() const;
    /** Merges what the effects ask of the modules in one view, with the Controller's weights: Out has one entry for each module, by number - 1,
        with module 0 where it is off. OutBlur: the places of the radial blur (#556); OutBlurOpacity: how much of the blurred picture covers the sharp one. */
    void MergeModules(const class FSceneView& View, const FVector4d& Projection, const ALiberaPostProcessController& Controller,
        TArrayView<liberafx::post_process::ModuleEntry> Out, TArray<FVector4f>& OutBlur, float& OutBlurOpacity) const;
    /** An effect of the world asks for something and there is no Controller: says once for the world what to place. */
    void ReportMissingController(const class FSceneView& View, const FVector4d& Projection) const;
    bool GetModuleValues(int32 Module, int32 PlayerIndex, TArray<float>& Values) const;
    /** #135, #570: the world time that a primitive which is still seen carries at least; below 0 when that is not known. It is PreviousTime (the
        game's last frame), or an earlier frame while the render thread is behind. */
    double GetNewestRenderedTime(double PreviousTime, double Tolerance) const;

private:
    TArray<TWeakObjectPtr<ALiberaPostProcessController>> Controllers;
    mutable bool bToldMissingController = false;
    TSharedPtr<FLiberaPostProcessViewExtension, ESPMode::ThreadSafe> Extension;
};
