#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "LiberaPostProcess.generated.h"

struct FPostProcessSettings;
class ALiberaPostProcessController;
class FLiberaPostProcessViewExtension;
namespace liberafx { namespace post_process { struct ModuleEntry; } }

/** #112 Post Process (docs/design/post-process.md): applies one merged Post Process block (16 floats) to a view's
    final settings. Exposure, saturation, contrast, tint, vignette, chromatic aberration, flash (as a colour
    offset) and bloom map to Unreal settings; radial blur and the distortion scale go through the Libera pass (FLiberaPostProcessViewExtension,
    AddLiberaPostProcessPass). */
LIBERARUNTIMEFORUNREAL_API void ApplyLiberaPostProcess(FPostProcessSettings& Settings, const float Block[16]);

/** Registers the view extension that merges every playing Libera effect's Post Process Screens per view. */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaPostProcessSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    /** The merged block for one camera (Unreal location, rotation and host projection: mode 0 perspective /
        1 orthographic, vertical FOV radians or orthographic height, aspect, near; LiberaCameraProjection.h, #124);
        false when no Screen takes part. */
    bool MergeForCamera(const FVector& Location, const FRotator& Rotation, const FVector4d& Projection, float OutBlock[16]) const;
    /** #128: the same for one view: only effects whose root Render View the view draws take part. */
    bool MergeForView(const class FSceneView& View, const FVector4d& Projection, float OutBlock[16]) const;

    /** #526: the Controllers of the world, in the order in which they came. False: another one that is on came first, so this one does nothing. */
    bool AddController(ALiberaPostProcessController* Controller);
    void RemoveController(ALiberaPostProcessController* Controller);
    /** The first Controller that is on, or null. */
    const ALiberaPostProcessController* GetController() const;
    /** Merges what the effects ask of the modules in one view, with the Controller's weights: Out has one entry for each module, by number - 1,
        with module 0 where it is off. */
    void MergeModules(const class FSceneView& View, const FVector4d& Projection, const ALiberaPostProcessController& Controller,
        TArrayView<liberafx::post_process::ModuleEntry> Out) const;
    /** An effect of the world asks for something and there is no Controller: says once for the world what to place. */
    void ReportMissingController(const class FSceneView& View, const FVector4d& Projection) const;
    bool GetModuleValues(int32 Module, int32 PlayerIndex, TArray<float>& Values) const;

private:
    TArray<TWeakObjectPtr<ALiberaPostProcessController>> Controllers;
    mutable bool bToldMissingController = false;
    bool Merge(const FVector& Location, const FRotator& Rotation, const FVector4d& Projection, const class FSceneView* View,
        float OutBlock[16]) const;
    TSharedPtr<FLiberaPostProcessViewExtension, ESPMode::ThreadSafe> Extension;
};
