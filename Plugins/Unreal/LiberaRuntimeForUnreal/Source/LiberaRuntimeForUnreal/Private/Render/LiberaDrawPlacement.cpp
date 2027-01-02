// Draw order (#130) and bounds (#133) of renderers: Core's descriptions and the scene bounds of a draw.
#include "LiberaDrawPlacement.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectPlay.h"
#include "Render/LiberaRenderTargets.h"
#include "LiberaDrawViews.h"
#include "LiberaRenderCamera.h"
#include "Misc/ScopeLock.h"

#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "liberafx/engine/Renderer/LbRenderViews.h"
#include <array>
#include <string_view>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderView, Log, All);

FName LiberaDrawPlacement::RenderView(const FString& view, const FString& playView)
{
    const auto scope = FTCHARToUTF8(*view), play = FTCHARToUTF8(*playView);
    const auto utf8 = liberafx::render_views::ofPlay({scope.Get(), std::size_t(scope.Length())}, {play.Get(), std::size_t(play.Length())});
    auto name = FString(FUTF8ToTCHAR(utf8.data(), int32(utf8.size())));
    if (!liberafx::render_views::validName(utf8))
    {
        static FCriticalSection lock;
        static TSet<FString> reported;
        FScopeLock guard(&lock);
        if (!reported.Contains(name))
        {
            reported.Add(name);
            UE_LOG(LogLiberaRenderView, Warning, TEXT("Render View '%s' is not a valid name; the scope draws into Game."), *name);
        }
        name = TEXT("Game");
    }
    return FName(*name);
}

int8 LiberaDrawPlacement::SlotBlendIndex(liberafx::draw::SlotBlend blend)
{
    return int8(int32(blend) - 1); // Slot -1, then ELiberaRenderTargetBlend
}

void LiberaDrawPlacement::FromDescription(const liberafx::draw::Target& target, const liberafx::draw::Bounds& bounds,
    FLiberaDrawPlacement& placement)
{
    using namespace liberafx::draw;
    placement = FLiberaDrawPlacement{};
    placement.Order = static_cast<int32>(target.order);
    if (target.kind == TargetKind::Framebuffer)
    {
        // Render Texture slots are drawn by Libera's own pass in stack order; only Framebuffer draws sort here.
        placement.bSorted = true;
        placement.Group = static_cast<int32>(target.group);
        placement.Priority = target.globalOrder;
    }
    else
    {
        placement.Slot = FName(*FString(UTF8_TO_TCHAR(target.slot.c_str())));
        placement.SlotBlend = SlotBlendIndex(target.blend);
    }
    placement.Padding = bounds.padding;
    placement.BoundsMode = bounds.mode == BoundsMode::Fixed ? ELiberaBoundsMode::Fixed
        : bounds.mode == BoundsMode::Camera ? ELiberaBoundsMode::Camera : ELiberaBoundsMode::Auto;
    placement.Center = FVector(bounds.center[0], bounds.center[1], bounds.center[2]);
    placement.Extent = FVector(bounds.extent[0], bounds.extent[1], bounds.extent[2]);
}

namespace
{
const FLiberaEffectPlay* PlayOf(const UObject* owner)
{
    const auto* component = Cast<ULiberaEffectComponent>(owner);
    return component ? component->FindPlay() : nullptr;
}

// The owner's own transform in the world, without the effect's axes.
bool OwnerWorld(const FLiberaEffectPlay* component, FMatrix& world)
{
    const auto* actor = component ? component->GetOwner() : nullptr;
    if (!actor) return false;
    const auto* placement = component->OwnerPlacement();
    world = (placement ? placement->GetComponentTransform() : actor->GetActorTransform()).ToMatrixWithScale();
    return !world.ContainsNaN();
}

// Core's matrices are for column vectors, Unreal's for rows.
liberafx::host::HostTransform CoreMatrix(const FMatrix& matrix)
{
    auto out = liberafx::host::HostTransform{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) out[row * 4 + column] = matrix.M[column][row];
    return out;
}
}

bool LiberaDrawPlacement::OwnerFrame(const UObject* owner, FVector& anchor, FMatrix& effectToWorld)
{
    const auto* component = PlayOf(owner);
    auto world = FMatrix::Identity;
    if (!OwnerWorld(component, world)) return false;
    anchor = world.GetOrigin();
    effectToWorld = component->EffectToHostMatrix() * world;
    return !anchor.ContainsNaN() && !effectToWorld.ContainsNaN();
}

bool LiberaDrawPlacement::OwnerToWorld(const UObject* owner, liberafx::host::HostTransform& out)
{
    auto world = FMatrix::Identity;
    if (!OwnerWorld(PlayOf(owner), world)) return false;
    out = CoreMatrix(world);
    return true;
}

bool LiberaDrawPlacement::AnchorFrame(const UObject* owner, const FLiberaInstanceAnchor* instance, FVector& anchor,
    FMatrix& effectToWorld)
{
    if (!OwnerFrame(owner, anchor, effectToWorld)) return false;
    if (instance) anchor = instance->Position;
    return true;
}

FBoxSphereBounds LiberaDrawPlacement::Anchored(const FVector& anchor, const FBox& box)
{
    const auto extent = (box.Max - anchor).GetAbs().ComponentMax((anchor - box.Min).GetAbs());
    return FBoxSphereBounds(anchor, extent, extent.Size());
}

// One rule for every engine: Core's resolveBounds (#162, #571). Here is only what Unreal knows: the owner and the cameras.
FBox FLiberaDrawPlacement::TrueBox(const UObject* owner, const FBox& measured) const
{
    if (BoundsMode == ELiberaBoundsMode::Legacy) return measured;
    const auto* component = PlayOf(owner);
    auto world = FMatrix::Identity;
    TArray<std::array<double, 3>, TInlineAllocator<4>> cameras;
    if (BoundsMode == ELiberaBoundsMode::Camera)
    {
        const auto add = [&](const FVector& place) { cameras.Add(std::array<double, 3>{place.X, place.Y, place.Z}); };
        auto location = FVector::ZeroVector;
        auto rotation = FQuat::Identity;
        auto projection = FVector4d{};
        if (!component || !LiberaReadRenderCamera(*component, location, rotation, projection, View)) return measured;
        add(location);
        // A draw with one primitive for several views (split screen, a scene capture) has the box at the camera of each. One that is
        // built for each view is asked for with that view as the current one.
        if (IsInGameThread() && !LiberaDrawViews::Current())
            for (const auto& view : LiberaDrawViews::Of(*component, ViewToken, nullptr, -1)) add(view.Location);
    }
    else if (!OwnerWorld(component, world)) return measured;
    // #262: a Spawnable instance's Fixed box sits at its anchor (the owner's rotation and scale).
    if (Anchor) world.SetOrigin(Anchor->Position);
    using namespace liberafx;
    auto bounds = draw::Bounds{};
    bounds.mode = BoundsMode == ELiberaBoundsMode::Camera ? draw::BoundsMode::Camera
        : BoundsMode == ELiberaBoundsMode::Fixed ? draw::BoundsMode::Fixed : draw::BoundsMode::Auto;
    bounds.padding = Padding;
    bounds.center = {Center.X, Center.Y, Center.Z};
    bounds.extent = {Extent.X, Extent.Y, Extent.Z};
    auto box = host::Box{};
    if (!host::resolveBounds(bounds, CoreMatrix(component->EffectToHostMatrix()), CoreMatrix(world),
            {cameras.GetData(), static_cast<std::size_t>(cameras.Num())}, CoreMatrix(FMatrix::Identity),
            {{measured.Min.X, measured.Min.Y, measured.Min.Z}, {measured.Max.X, measured.Max.Y, measured.Max.Z}}, box))
        return measured;
    return FBox(FVector(box.min[0], box.min[1], box.min[2]), FVector(box.max[0], box.max[1], box.max[2]));
}

bool FLiberaDrawPlacement::WorldToBox(const UObject* owner, FMatrix& matrix, FVector& eye) const
{
    const auto* component = PlayOf(owner);
    if (!component) return false;
    auto rotation = FQuat::Identity;
    auto projection = FVector4d{};
    const auto seen = LiberaReadRenderCamera(*component, eye, rotation, projection, View) && !eye.ContainsNaN();
    auto boxToWorld = FMatrix::Identity;
    if (BoundsMode == ELiberaBoundsMode::Camera)
    {
        if (!seen) return false;
        boxToWorld = component->EffectToHostMatrix().ConcatTranslation(eye);
    }
    else
    {
        auto anchor = FVector::ZeroVector;
        if (!LiberaDrawPlacement::OwnerFrame(owner, anchor, boxToWorld)) return false;
        if (Anchor) boxToWorld.SetOrigin(Anchor->Position);
        if (!seen) eye = boxToWorld.GetOrigin();
    }
    const auto size = boxToWorld.Determinant();
    if (size == 0 || !FMath::IsFinite(size)) return false;
    matrix = boxToWorld.Inverse();
    eye = matrix.TransformPosition(eye);
    return !matrix.ContainsNaN();
}

FBoxSphereBounds FLiberaDrawPlacement::Resolve(const UObject* owner, const FBoxSphereBounds& measured) const
{
    if (!ChangesBounds()) return measured;
    const auto box = TrueBox(owner, measured.GetBox());
    auto anchor = FVector::ZeroVector;
    auto effectToWorld = FMatrix::Identity;
    if (bSorted && BatchAnchor.IsSet()) return LiberaDrawPlacement::Anchored(*BatchAnchor, box); // #265
    if (!bSorted || !LiberaDrawPlacement::AnchorFrame(owner, Anchor.Get(), anchor, effectToWorld)) return FBoxSphereBounds(box);
    return LiberaDrawPlacement::Anchored(anchor, box);
}
