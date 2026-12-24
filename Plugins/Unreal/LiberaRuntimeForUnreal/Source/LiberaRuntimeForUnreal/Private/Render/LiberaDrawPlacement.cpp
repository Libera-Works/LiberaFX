// Draw order (#130) and bounds (#133) of renderers: Core's descriptions and the scene bounds of a draw.
#include "LiberaDrawPlacement.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaRenderTargets.h"
#include "LiberaRenderCamera.h"
#include "Misc/ScopeLock.h"

#include "liberafx/engine/Renderer/LbRenderViews.h"
#include <string_view>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderView, Log, All);

FName LiberaDrawPlacement::RenderView(const FString& view)
{
    auto name = view.IsEmpty() ? FString(TEXT("Game")) : view;
    const auto utf8 = FTCHARToUTF8(*name);
    if (!liberafx::render_views::validName(std::string_view(utf8.Get(), utf8.Length())))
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
    using liberafx::draw::SlotBlend;
    switch (blend)
    {
    case SlotBlend::Add: return LiberaRenderTargetBlendIndex(TEXT("Add"));
    case SlotBlend::Max: return LiberaRenderTargetBlendIndex(TEXT("Max"));
    case SlotBlend::Alpha: return LiberaRenderTargetBlendIndex(TEXT("Alpha"));
    case SlotBlend::Multiply: return LiberaRenderTargetBlendIndex(TEXT("Multiply"));
    default: return -1;
    }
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

bool LiberaDrawPlacement::OwnerFrame(const UObject* owner, FVector& anchor, FMatrix& effectToWorld)
{
    const auto* component = Cast<ULiberaSpawnableComponent>(owner);
    const auto* actor = component ? component->GetOwner() : nullptr;
    if (!actor) return false;
    const auto* placement = component->OwnerPlacement();
    const auto world = placement ? placement->GetComponentTransform() : actor->GetActorTransform();
    anchor = world.GetLocation();
    effectToWorld = component->EffectToHostMatrix() * world.ToMatrixWithScale();
    return !anchor.ContainsNaN() && !effectToWorld.ContainsNaN();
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

FBox FLiberaDrawPlacement::TrueBox(const UObject* owner, const FBox& measured) const
{
    if (BoundsMode == ELiberaBoundsMode::Legacy) return measured;
    if (BoundsMode == ELiberaBoundsMode::Camera)
    {
        // #128: effect axes and units, no owner rotation or scale; placed at the drawing camera.
        const auto* component = Cast<ULiberaSpawnableComponent>(owner);
        auto location = FVector::ZeroVector;
        auto rotation = FQuat::Identity;
        auto projection = FVector4d{};
        if (!component || !LiberaReadRenderCamera(*component, location, rotation, projection, View) || location.ContainsNaN())
            return measured;
        const auto effectToHost = component->EffectToHostMatrix();
        // #162 one rule (Core's resolveBounds): padding is metres in the world, never scaled by the owner.
        const auto padding = Padding * effectToHost.GetMaximumAxisScale();
        return FBox(Center - Extent, Center + Extent).TransformBy(effectToHost).ShiftBy(location).ExpandBy(padding);
    }
    auto anchor = FVector::ZeroVector;
    auto effectToWorld = FMatrix::Identity;
    if (!LiberaDrawPlacement::OwnerFrame(owner, anchor, effectToWorld)) return measured;
    // #262: a Spawnable instance's Fixed box sits at its anchor (the owner's rotation and scale).
    if (Anchor) effectToWorld.SetOrigin(Anchor->Position);
    // #162 one rule (Core's resolveBounds): padding is metres in the world (the basis' units per metre), never scaled
    // by the owner's scale, while the Fixed box itself follows the owner.
    const auto* component = Cast<ULiberaSpawnableComponent>(owner);
    const auto padding = Padding * (component ? component->EffectToHostMatrix().GetMaximumAxisScale() : 100.0);
    if (BoundsMode == ELiberaBoundsMode::Auto) return measured.ExpandBy(padding);
    return FBox(Center - Extent, Center + Extent).TransformBy(effectToWorld).ExpandBy(padding);
}

bool FLiberaDrawPlacement::WorldToBox(const UObject* owner, FMatrix& matrix, FVector& eye) const
{
    const auto* component = Cast<ULiberaSpawnableComponent>(owner);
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
