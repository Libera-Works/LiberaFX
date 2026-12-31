#include "Components/LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"

#include "Render/LiberaRenderViewTokens.h"
#include "LiberaSpawnableRenderState.h"
#include "SceneView.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <array>

bool ULiberaSpawnableComponent::DrawsRootRenderView(const FSceneView& View) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return !RenderState || LiberaRenderViews::Draws(View, RenderState->GetRenderViewToken(FGuid()));
}

FName ULiberaSpawnableComponent::GetRootRenderView() const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    return RenderState ? RenderState->GetRenderView(FGuid()) : FName(TEXT("Game"));
}

bool ULiberaSpawnableComponent::CollectPostProcessModules(const double CameraToWorld[16], const double Projection[4],
    TArray<liberafx::post_process::ModuleEntry>& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost()) return false;
    auto entries = std::array<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>{};
    auto count = std::size_t{};
    if (NativeHost()->postProcessModules(CameraToWorld, Projection, entries, count) != liberafx::Result::Ok) return false;
    for (auto index = std::size_t{}; index < count; ++index) Out.Add(entries[index]);
    return count != 0;
}

void ULiberaSpawnableComponent::CollectRadialBlur(const double CameraToWorld[16], const double Projection[4],
    std::vector<liberafx::post_process::RadialBlurPoint>& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto points = std::vector<liberafx::post_process::RadialBlurPoint>{};
    if (NativeHost() && NativeHost()->radialBlurPoints(CameraToWorld, Projection, points) == liberafx::Result::Ok) Out.insert(Out.end(), points.begin(), points.end());
}
