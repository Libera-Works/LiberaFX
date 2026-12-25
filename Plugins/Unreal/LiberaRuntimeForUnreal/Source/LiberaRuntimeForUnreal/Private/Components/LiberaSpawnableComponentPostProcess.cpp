#include "Components/LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"

#include "Render/LiberaRenderViewTokens.h"
#include "LiberaSpawnableRenderState.h"
#include "SceneView.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"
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

// #112 Post Process (docs/design/post-process.md): the host evaluates the Screens and their falloffs for the camera.
bool ULiberaSpawnableComponent::CollectPostProcess(const double CameraToWorld[16], const double Projection[4],
    TArray<liberafx::post_process::Entry>& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost) return false;
    auto entries = std::array<liberafx::post_process::Entry, 16>{};
    auto count = std::size_t{};
    if (NativeHost->postProcessEntries(CameraToWorld, Projection, entries.data(), entries.size(), count) != liberafx::Result::Ok)
        return false;
    for (auto index = std::size_t{}; index < count; ++index) Out.Add(entries[index]);
    return count != 0;
}

bool ULiberaSpawnableComponent::CollectPostProcessModules(const double CameraToWorld[16], const double Projection[4],
    TArray<liberafx::post_process::ModuleEntry>& Out) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost) return false;
    auto entries = std::array<liberafx::post_process::ModuleEntry, liberafx::post_process::kLbModules>{};
    auto count = std::size_t{};
    if (NativeHost->postProcessModules(CameraToWorld, Projection, entries, count) != liberafx::Result::Ok) return false;
    for (auto index = std::size_t{}; index < count; ++index) Out.Add(entries[index]);
    return count != 0;
}
