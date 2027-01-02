#include "LiberaSceneLight.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaEffectComponent.h"
#include "Components/LiberaEffectPlay.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"

namespace
{
using liberafx::SceneLight;

// A directional light of the level that shines. Unreal's intensity is the light that arrives (lux); a white matte surface shows
// 1 / pi of it. The atmosphere's part of the colour is known to the renderer only.
bool UseLight(const UDirectionalLightComponent& light, SceneLight& out)
{
    if (!light.IsRegistered() || !light.IsVisible() || !light.bAffectsWorld || (light.GetOwner() && light.GetOwner()->IsHidden())) return false;
    const auto colour = light.GetColoredLightBrightness() / UE_PI;
    if (colour.GetMax() <= 0) return false;
    const auto towards = -light.GetComponentTransform().GetUnitAxis(EAxis::X);
    out.known = liberafx::kLbSceneSunKnown; // a sky light's colour is made on the GPU: the fluid's own light from all around
    out.towards[0] = float(towards.X); out.towards[1] = float(towards.Y); out.towards[2] = float(towards.Z);
    out.sun[0] = colour.R; out.sun[1] = colour.G; out.sun[2] = colour.B;
    return true;
}

SceneLight FindLight(const UWorld& world)
{
    auto result = SceneLight{};
    result.known = liberafx::kLbSceneSunKnown;
    auto strongest = 0.0f;
    for (TObjectIterator<UDirectionalLightComponent> light; light; ++light)
    {
        auto candidate = SceneLight{};
        if (light->GetWorld() != &world || !UseLight(**light, candidate)) continue;
        const auto brightness = FMath::Max3(candidate.sun[0], candidate.sun[1], candidate.sun[2]);
        if (brightness <= strongest) continue;
        strongest = brightness;
        result = candidate;
    }
    return result;
}

struct FWorldLight
{
    TWeakObjectPtr<const UWorld> World;
    uint64 Frame = 0;
    SceneLight Value;
};
}

auto LiberaReadSceneLight(const FLiberaEffectPlay& owner) -> SceneLight
{
    check(IsInGameThread());
    const auto* world = owner.GetWorld();
    if (!world) return {};
    if (const auto* chosen = owner.Effect().SceneLight.Get())
    {
        // The author chose this light: switched off it gives none.
        auto result = SceneLight{};
        result.known = liberafx::kLbSceneSunKnown;
        if (const auto* light = Cast<UDirectionalLightComponent>(chosen->GetLightComponent())) UseLight(*light, result);
        return result;
    }
    static TArray<FWorldLight, TInlineAllocator<4>> worlds;
    worlds.RemoveAllSwap([](const FWorldLight& item) { return !item.World.IsValid(); });
    auto* known = worlds.FindByPredicate([&](const FWorldLight& item) { return item.World == world; });
    if (known && known->Frame == GFrameCounter) return known->Value;
    if (!known) known = &worlds.AddDefaulted_GetRef();
    *known = {world, GFrameCounter, FindLight(*world)};
    return known->Value;
}

TOptional<SceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const liberafx::gpu::Fluid3DSettings& settings)
{
    if (!owner.GetWorld() || !liberafx::gpu::fluid3DWantsSceneLight(settings)) return {};
    static auto told = false;
    if (!std::exchange(told, true))
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX: the colour of a sky light cannot be read; a lit Fluid 3D uses its own \"light from all around\"."));
    return LiberaReadSceneLight(owner);
}

TOptional<SceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const FLiberaGpuEffectRuntime& fluid)
{
    const auto* settings = fluid.GetFluid3DSettings();
    return settings ? LiberaFluidSceneLight(owner, *settings) : TOptional<SceneLight>{};
}

uint64 LiberaLightWorld(const FLiberaEffectPlay& owner)
{
    const auto* world = owner.GetWorld();
    return world ? uint64{world->GetUniqueID()} + 1 : 0;
}

uint64 LiberaLightPlay(const FLiberaEffectPlay& owner)
{
    return static_cast<uint64>(reinterpret_cast<UPTRINT>(&owner));
}
