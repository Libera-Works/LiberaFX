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
using liberafx::gpu::Fluid3DSceneLight;

// A directional light of the level that shines. Unreal's intensity is the light that arrives (lux); a white matte surface shows
// 1 / pi of it. The atmosphere's part of the colour is known to the renderer only.
bool UseLight(const UDirectionalLightComponent& light, Fluid3DSceneLight& out)
{
    if (!light.IsRegistered() || !light.IsVisible() || !light.bAffectsWorld || (light.GetOwner() && light.GetOwner()->IsHidden())) return false;
    const auto colour = light.GetColoredLightBrightness() / UE_PI;
    if (colour.GetMax() <= 0) return false;
    const auto towards = -light.GetComponentTransform().GetUnitAxis(EAxis::X);
    out.known = liberafx::gpu::kLbFluid3DSunKnown; // a sky light's colour is made on the GPU: the fluid's own light from all around
    out.towards[0] = float(towards.X); out.towards[1] = float(towards.Y); out.towards[2] = float(towards.Z);
    out.sun[0] = colour.R; out.sun[1] = colour.G; out.sun[2] = colour.B;
    return true;
}

Fluid3DSceneLight FindLight(const UWorld& world)
{
    auto result = Fluid3DSceneLight{};
    result.known = liberafx::gpu::kLbFluid3DSunKnown;
    auto strongest = 0.0f;
    for (TObjectIterator<UDirectionalLightComponent> light; light; ++light)
    {
        auto candidate = Fluid3DSceneLight{};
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
    Fluid3DSceneLight Value;
};
}

TOptional<Fluid3DSceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const liberafx::gpu::Fluid3DSettings& settings)
{
    check(IsInGameThread());
    const auto* world = owner.GetWorld();
    if (!world || !liberafx::gpu::fluid3DWantsSceneLight(settings)) return {};
    static auto told = false;
    if (!std::exchange(told, true))
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX: the colour of a sky light cannot be read; a lit Fluid 3D uses its own \"light from all around\"."));
    if (const auto* chosen = owner.Effect().FluidLight.Get())
    {
        // The author chose this light: switched off it gives none.
        auto result = Fluid3DSceneLight{};
        result.known = liberafx::gpu::kLbFluid3DSunKnown;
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

TOptional<Fluid3DSceneLight> LiberaFluidSceneLight(const FLiberaEffectPlay& owner, const FLiberaGpuEffectRuntime& fluid)
{
    const auto* settings = fluid.GetFluid3DSettings();
    return settings ? LiberaFluidSceneLight(owner, *settings) : TOptional<Fluid3DSceneLight>{};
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
