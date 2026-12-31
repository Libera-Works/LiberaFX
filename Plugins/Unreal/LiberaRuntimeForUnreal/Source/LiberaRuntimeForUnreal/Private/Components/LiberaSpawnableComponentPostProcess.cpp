#include "Components/LiberaSpawnableComponent.h"
#include "Components/LiberaHostAccess.h"
#include "Transport/LiberaSharedEffectWorld.h"

#include "Render/LiberaRenderViewTokens.h"
#include "LiberaSpawnableRenderState.h"
#include "SceneView.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"

#include <array>
#include <utility>

bool ULiberaSpawnableComponent::DrawsRootRenderView(const FSceneView& View) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return !RenderState || LiberaRenderViews::Draws(View, RenderState->GetRenderViewToken(FGuid()));
}

/// The last answers. They stay while the step debugger's worker has the host, so that a halt does not take the post process out of the
/// picture; with several cameras it is the answer for the last one that asked.
struct FLiberaPostProcessKept
{
    TArray<liberafx::post_process::ModuleEntry> Modules;
    std::vector<liberafx::post_process::RadialBlurPoint> Blur;
};

bool ULiberaSpawnableComponent::CollectPostProcessModules(const double CameraToWorld[16], const double Projection[4],
    TArray<liberafx::post_process::ModuleEntry>& Out) const
{
    const auto host = AccessHost();
    if (host.Result != ELiberaRuntimeResult::Busy)
    {
        auto entries = std::array<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>{};
        auto count = std::size_t{};
        if (!host || host->postProcessModules(CameraToWorld, Projection, entries, count) != liberafx::Result::Ok) count = 0;
        if (count != 0 && !PostProcessKept) PostProcessKept = MakeShared<FLiberaPostProcessKept, ESPMode::NotThreadSafe>();
        if (PostProcessKept) PostProcessKept->Modules = TArray<liberafx::post_process::ModuleEntry>(entries.data(), static_cast<int32>(count));
    }
    if (!PostProcessKept) return false;
    Out.Append(PostProcessKept->Modules);
    return !PostProcessKept->Modules.IsEmpty();
}

void ULiberaSpawnableComponent::CollectRadialBlur(const double CameraToWorld[16], const double Projection[4],
    std::vector<liberafx::post_process::RadialBlurPoint>& Out) const
{
    const auto host = AccessHost();
    if (host.Result != ELiberaRuntimeResult::Busy)
    {
        auto points = std::vector<liberafx::post_process::RadialBlurPoint>{};
        if (!host || host->radialBlurPoints(CameraToWorld, Projection, points) != liberafx::Result::Ok) points.clear();
        if (!points.empty() && !PostProcessKept) PostProcessKept = MakeShared<FLiberaPostProcessKept, ESPMode::NotThreadSafe>();
        if (PostProcessKept) PostProcessKept->Blur = std::move(points);
    }
    if (PostProcessKept) Out.insert(Out.end(), PostProcessKept->Blur.begin(), PostProcessKept->Blur.end());
}
