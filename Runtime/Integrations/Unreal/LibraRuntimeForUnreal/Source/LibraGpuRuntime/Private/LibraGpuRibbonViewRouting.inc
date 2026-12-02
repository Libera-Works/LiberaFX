// UE adapter view selection only. This does NOT schedule particle updates:
// simulation remains component-Tick-driven, once per authored step.
#include "MeshEdges.h"

namespace LibraGpuPrivate
{
    struct FRibbonViewRoutingData final : ISceneViewFamilyExtentionData
    {
        inline static const TCHAR* const GSubclassIdentifier = TEXT("LibraGpu.RibbonViewRouting");

        const TCHAR* GetSubclassIdentifier() const override
        {
            return GSubclassIdentifier;
        }

        bool meshEdgesHookInstalled = false;
        bool meshEdgesAuxiliary = false;
    };

    static void prepareRibbonViewFamily(FSceneViewFamily& family)
    {
        check(IsInGameThread());
        if (!family.EngineShowFlags.MeshEdges)
        {
            return; // Normal rendering has no hook/tag allocation.
        }
        const auto routing = family.GetOrCreateExtentionData<FRibbonViewRoutingData>();
        if (routing->meshEdgesHookInstalled)
        {
            return; // Once per family, NOT once per effect/extension.
        }
        auto& callback = GetMeshEdgesViewFamilySettings(family).OnBeforeWireframeRender;
        auto previous = MoveTemp(callback);
        callback = [previous = MoveTemp(previous)](FSceneViewFamily& wireframeFamily)
        {
            check(IsInGameThread());
            // Authoritative UE MeshEdges hook, before CreateSceneRenderer.
            // UE's family copy shares extension data with its renderer family.
            // No State, UObject, proxy or parent-family address is captured.
            wireframeFamily.GetOrCreateExtentionData<FRibbonViewRoutingData>()->meshEdgesAuxiliary = true;
            if (previous)
            {
                previous(wireframeFamily);
            }
        };
        routing->meshEdgesHookInstalled = true;
    }

    static bool isRibbonTargetView(const FSceneView& view)
    {
        // Classify UE's scene/planar/reflection capture flags explicitly.
        // This is a draw decision, NOT a request to update GPU particles.
        // Such auxiliary views must neither render this lane nor kill playback
        // in an otherwise supported main view of the same scene.
        if (view.bIsSceneCapture || view.bIsReflectionCapture || view.bIsPlanarReflection)
        {
            return false;
        }
        const auto routing = view.Family ? view.Family->GetExtentionData<FRibbonViewRoutingData>() : nullptr;
        // Never infer MeshEdges provenance from Wireframe, PostProcessing,
        // SceneCaptureSource, view-state pointers or bIsViewInfo. A real main
        // view can share those values and must retain fail-closed validation.
        return !routing || !routing->meshEdgesAuxiliary;
    }

    static bool shouldRejectRibbonViewFlags(const FSceneView& view, const FEngineShowFlags& flags)
    {
        return isRibbonTargetView(view) &&
            (!flags.PostProcessing || flags.PathTracing || !flags.Materials);
    }
}
