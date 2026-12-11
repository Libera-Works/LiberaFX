// Draw order (#130) and bounds (#133) of renderers: Core's descriptions (GPU bindings: JSON) and the scene bounds of a draw.
#include "LiberaDrawPlacement.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableComponent.h"
#include "Render/LiberaRenderTargets.h"
#include "LiberaRenderCamera.h"
#include "Misc/ScopeLock.h"

#include "liberafx/LbRenderViews.h"
#include <string_view>

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderView, Log, All);

namespace
{
constexpr int32 MaximumOrder = 1 << 20;

// A whole number in range, else fallback (absent or malformed draw-order values read as 0, like Godot).
int32 Whole(const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32 minimum, int32 maximum, int32 fallback)
{
    auto number = double{};
    if (!object || !object->TryGetNumberField(name, number) || !FMath::IsFinite(number)) return fallback;
    return static_cast<int32>(FMath::Clamp(FMath::RoundToDouble(number), double(minimum), double(maximum)));
}

bool Vector(const TSharedPtr<FJsonObject>& object, const TCHAR* name, FVector& value)
{
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!object->TryGetArrayField(name, values) || values->Num() != 3) return false;
    for (auto index = 0; index < 3; ++index)
    {
        auto number = double{};
        if (!(*values)[index].IsValid() || !(*values)[index]->TryGetNumber(number) || !FMath::IsFinite(number) ||
            FMath::Abs(number) > 1.0e7) return false;
        value[index] = number;
    }
    return true;
}
}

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

bool LiberaDrawPlacement::Read(const TSharedPtr<FJsonObject>& renderer, const TArray<int32>& groups,
    FLiberaDrawPlacement& placement, FString& error)
{
    placement = FLiberaDrawPlacement{};
    if (!renderer) return true;
    const TSharedPtr<FJsonObject>* target = nullptr;
    auto kind = FString{};
    const auto hasTarget = renderer->TryGetObjectField(TEXT("target"), target) && target->IsValid();
    if (hasTarget)
    {
        (*target)->TryGetStringField(TEXT("kind"), kind);
        placement.Order = Whole(*target, TEXT("order"), 0, MaximumOrder, 0);
        placement.Group = Whole(*target, TEXT("group"), 0, 255, 0);
        // Render Texture slots are drawn by Libera's own pass in stack order; only Framebuffer draws sort here.
        placement.bSorted = kind != TEXT("renderTexture") && (*target)->HasField(TEXT("order"));
        if (kind != TEXT("renderTexture") && groups.IsValidIndex(placement.Group)) placement.Priority = groups[placement.Group];
        // The slot itself is validated where the renderer reads its target (an unknown slot fails the load).
        auto slot = FString{}, blend = FString{};
        if (kind == TEXT("renderTexture") && (*target)->TryGetStringField(TEXT("slot"), slot) && !slot.IsEmpty())
        {
            placement.Slot = FName(*slot);
            if ((*target)->TryGetStringField(TEXT("blend"), blend)) placement.SlotBlend = LiberaRenderTargetBlendIndex(blend);
        }
    }
    if (!renderer->HasField(TEXT("bounds"))) return true;
    const TSharedPtr<FJsonObject>* bounds = nullptr;
    auto mode = FString{};
    if (!renderer->TryGetObjectField(TEXT("bounds"), bounds) || !bounds->IsValid() ||
        !(*bounds)->TryGetStringField(TEXT("mode"), mode) || !(*bounds)->TryGetNumberField(TEXT("padding"), placement.Padding) ||
        !FMath::IsFinite(placement.Padding) || placement.Padding < 0 || placement.Padding > 1.0e6)
    {
        error = TEXT("A renderer's bounds need a mode (auto, fixed or camera) and a non-negative padding in metres.");
        return false;
    }
    if (mode == TEXT("auto"))
    {
        placement.BoundsMode = ELiberaBoundsMode::Auto;
        return true;
    }
    if ((mode != TEXT("fixed") && mode != TEXT("camera")) || !Vector(*bounds, TEXT("center"), placement.Center) ||
        !Vector(*bounds, TEXT("extent"), placement.Extent) || placement.Extent.GetMin() <= 0)
    {
        error = TEXT("Fixed and Camera renderer bounds need a center and a positive extent (three numbers each, metres).");
        return false;
    }
    placement.BoundsMode = mode == TEXT("camera") ? ELiberaBoundsMode::Camera : ELiberaBoundsMode::Fixed;
    return true;
}

bool LiberaDrawPlacement::OwnerFrame(const UObject* owner, FVector& anchor, FMatrix& effectToWorld)
{
    const auto* component = Cast<ULiberaSpawnableComponent>(owner);
    const auto* actor = component ? component->GetOwner() : nullptr;
    if (!actor) return false;
    const auto* root = actor->GetRootComponent();
    const auto world = root ? root->GetComponentTransform() : actor->GetActorTransform();
    anchor = world.GetLocation();
    effectToWorld = component->EffectToHostMatrix() * world.ToMatrixWithScale();
    return !anchor.ContainsNaN() && !effectToWorld.ContainsNaN();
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
        const auto padding = Padding * effectToHost.GetMaximumAxisScale();
        return FBox(Center - Extent, Center + Extent).TransformBy(effectToHost).ShiftBy(location).ExpandBy(padding);
    }
    auto anchor = FVector::ZeroVector;
    auto effectToWorld = FMatrix::Identity;
    if (!LiberaDrawPlacement::OwnerFrame(owner, anchor, effectToWorld)) return measured;
    // Metres in the owner's effect space -> host units: the largest axis scale of effect space in the world.
    const auto padding = Padding * effectToWorld.GetMaximumAxisScale();
    if (BoundsMode == ELiberaBoundsMode::Auto) return measured.ExpandBy(padding);
    return FBox(Center - Extent, Center + Extent).TransformBy(effectToWorld).ExpandBy(padding);
}

FBoxSphereBounds FLiberaDrawPlacement::Resolve(const UObject* owner, const FBoxSphereBounds& measured) const
{
    if (!ChangesBounds()) return measured;
    const auto box = TrueBox(owner, measured.GetBox());
    auto anchor = FVector::ZeroVector;
    auto effectToWorld = FMatrix::Identity;
    if (!bSorted || !LiberaDrawPlacement::OwnerFrame(owner, anchor, effectToWorld)) return FBoxSphereBounds(box);
    return LiberaDrawPlacement::Anchored(anchor, box);
}
