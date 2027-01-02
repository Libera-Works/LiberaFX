#include "LiberaPostProcessScreen.h"

#include "Algo/AnyOf.h"
#include "Engine/BlendableInterface.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "FXRenderingUtils.h"
#include "LiberaEditorServices.h"
#include "LiberaPostProcessMaterials.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRadialBlurPass.h"
#include "Render/LiberaRenderTargetPass.h"
#include "Render/LiberaRenderTargets.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "liberafx/Numbers.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UObject/Package.h"

using namespace liberafx::post_process;

namespace
{
constexpr uint64 kLbKeepFrames = 300;
constexpr int32 kLbBlurPart = 4; // the buffer of the radial blur is a quarter of the view in each direction

const ModuleEntry* On(const FLiberaPostProcessScreen::FValues& values, Module module)
{
    const auto& entry = values[static_cast<int32>(module) - 1];
    return entry.module == module ? &entry : nullptr;
}

const TStaticArray<FName, kLbModuleProperties>& Names()
{
    static const auto names = []
    {
        auto list = TStaticArray<FName, kLbModuleProperties>{};
        for (auto index = 0u; index < kLbModuleProperties; ++index) list[index] = LiberaPostProcessMaterials::ParameterName(kLbModulePropertyTable[index]);
        return list;
    }();
    return names;
}

bool ReadsBuffer(const UMaterialInterface& material, const TCHAR* name = LiberaPostProcessMaterials::DistortionBuffer)
{
    UTexture* texture = nullptr;
    return material.GetTextureParameterValue(FName(name), texture);
}

// Whether the view needs the material: one of the modules that it reads is on, or it reads none. reads: whether it reads any.
bool IsNeeded(const UMaterialInterface& material, const FLiberaPostProcessScreen::FValues& values, bool* reads = nullptr)
{
    auto any = ReadsBuffer(material);
    if (reads) *reads = true;
    if (any && On(values, Module::Distortion)) return true;
    for (auto index = 0u; index < kLbModuleProperties; ++index)
    {
        auto scalar = 0.0f;
        auto vector = FLinearColor{};
        const auto& property = kLbModulePropertyTable[index];
        if (!(property.count == 1 ? material.GetScalarParameterValue(Names()[index], scalar) : material.GetVectorParameterValue(Names()[index], vector))) continue;
        if (On(values, property.module)) return true;
        any = true;
    }
    if (reads) *reads = any;
    return !any;
}

void SetValues(UMaterialInstanceDynamic& material, const FLiberaPostProcessScreen::FValues& values)
{
    for (auto index = 0u; index < kLbModuleProperties; ++index)
    {
        const auto& property = kLbModulePropertyTable[index];
        const auto* entry = On(values, property.module);
        const auto lane = [&](uint32 at) { return entry && at < property.count ? entry->values[property.first + at] : 0.0f; };
        auto scalar = 0.0f;
        auto vector = FLinearColor{};
        if (property.count == 1)
        {
            if (material.GetScalarParameterValue(Names()[index], scalar)) material.SetScalarParameterValue(Names()[index], lane(0));
        }
        else if (material.GetVectorParameterValue(Names()[index], vector))
            material.SetVectorParameterValue(Names()[index], FLinearColor(lane(0), lane(1), lane(2), 1));
    }
    const auto strength = FName(LiberaPostProcessMaterials::DistortionStrength);
    auto scalar = 0.0f;
    const auto* distortion = On(values, Module::Distortion);
    if (material.GetScalarParameterValue(strength, scalar)) material.SetScalarParameterValue(strength, distortion ? distortion->values[0] : 0.0f);
}
} // namespace

void FLiberaPostProcessScreen::SetupView(FSceneView& View, const ALiberaPostProcessController* Controller, const FValues& Values, FBlur&& Blur)
{
    check(IsInGameThread());
    if (bControlled != (Controller != nullptr))
    {
        bControlled = Controller != nullptr;
        ENQUEUE_RENDER_COMMAND(LiberaPostProcessControlled)([Self = AsShared(), On = bControlled](FRHICommandListImmediate&) { Self->bRenderControlled = On; });
    }
    if (!Controller)
    {
        LastValues.Reset();
        return;
    }
    LastValues.Add(View.PlayerIndex, Values);

    // The materials of a view are instances that belong to it, so each view has its own values.
    using FNode = FPostProcessMaterialNode;
    auto there = TSet<const UMaterialInterface*>{};
    auto shows = bToldUnseen || Controller->Materials.ContainsByPredicate([](const auto& material) { return material != nullptr; });
    FBlendableEntry* at = nullptr;
    while (auto* node = View.FinalPostProcessSettings.BlendableManager.IterateBlendables<FNode>(at))
    {
        const auto* material = node->GetMaterialInterface();
        const auto* own = Cast<UMaterialInstanceDynamic>(material);
        there.Add(own ? own->Parent.Get() : material);
        auto reads = false;
        if (!shows && material && (!IsNeeded(*material, Values, &reads) || reads)) shows = true; // one of a volume
    }
    if (!shows && Algo::AnyOf(Values, [](const auto& entry) { return entry.module != Module{}; }))
    {
        bToldUnseen = true;
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: effects change the screen, but the LIBERA Post Process Controller '%s' has none of the materials that show it, ")
            TEXT("so nothing is seen of that. Add them to its Materials: a Controller that is placed anew has them. This is said once for each world."), *Controller->GetName());
    }
    for (const auto& material : Controller->Materials)
    {
        if (!material || there.Contains(material) || !IsNeeded(*material, Values)) continue;
        if (auto* editor = ILiberaEditorServices::Get(); editor && !editor->IsScreenReady(*material, View.GetFeatureLevel())) continue;
        material->OverrideBlendableSettings(View, 1);
    }
    UTextureRenderTarget2D* blur = nullptr;
    if (!Blur.Places.IsEmpty())
        blur = BufferFor(View.GetViewKey(), EBuffer::RadialBlur, FIntPoint::DivideAndRoundUp(View.UnscaledViewRect.Size(), kLbBlurPart), PF_FloatRGBA);
    const auto look = FLinearColor(Blur.Opacity, FMath::Clamp(Controller->RadialBlurTaps, int32(LIBERA_RADIAL_BLUR_FEWEST_TAPS), int32(LIBERA_RADIAL_BLUR_MOST_TAPS)), 0, 0);
    if (blur || BlurredViews.Contains(View.GetViewKey()))
    {
        if (blur) BlurredViews.Add(View.GetViewKey());
        else BlurredViews.Remove(View.GetViewKey());
        ENQUEUE_RENDER_COMMAND(LiberaPostProcessBlur)([Self = AsShared(), ViewKey = View.GetViewKey(), Places = MoveTemp(Blur.Places)](FRHICommandListImmediate&) mutable
        {
            if (Places.IsEmpty()) Self->RenderBlur.Remove(ViewKey);
            else Self->RenderBlur.Add(ViewKey, MoveTemp(Places));
        });
    }
    const auto* slots = ULiberaRenderTargetSubsystem::Find(Controller->GetWorld());
    const auto format = slots && slots->KeepsFront() ? PF_FloatRGBA : PF_G16R16F; // #525: B, when the slot keeps it
    at = nullptr;
    while (auto* node = View.FinalPostProcessSettings.BlendableManager.IterateBlendables<FNode>(at))
    {
        auto* material = Cast<UMaterialInstanceDynamic>(node->GetMaterialInterface());
        if (!material) continue;
        SetValues(*material, Values);
        if (ReadsBuffer(*material, LiberaPostProcessMaterials::RadialBlurBuffer))
        {
            // Without places nothing of the last buffer is seen.
            material->SetVectorParameterValue(FName(LiberaPostProcessMaterials::RadialBlurLook), blur ? look : FLinearColor(0, 8, 0, 0));
            if (blur) material->SetTextureParameterValue(FName(LiberaPostProcessMaterials::RadialBlurBuffer), blur);
        }
        if (!On(Values, Module::Distortion) || !ReadsBuffer(*material)) continue;
        if (auto* buffer = BufferFor(View.GetViewKey(), EBuffer::Distortion, View.UnscaledViewRect.Size(), format))
            material->SetTextureParameterValue(FName(LiberaPostProcessMaterials::DistortionBuffer), buffer);
    }
    Prune();
}

// It covers 0 to 1 of the view, whatever resolution the frame ends up with.
UTextureRenderTarget2D* FLiberaPostProcessScreen::BufferFor(uint32 ViewKey, EBuffer Kind, FIntPoint Size, EPixelFormat Format)
{
    if (ViewKey == 0 || Size.X <= 0 || Size.Y <= 0) return nullptr;
    auto& buffer = Buffers.FindOrAdd(Key(ViewKey, Kind));
    buffer.Frame = GFrameCounter;
    if (buffer.Texture.IsValid() && buffer.Texture->SizeX == Size.X && buffer.Texture->SizeY == Size.Y && buffer.Texture->GetFormat() == Format) return buffer.Texture.Get();
    auto* made = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    made->AddressX = made->AddressY = TA_Clamp; // or the outer pixels of the screen read the opposite edge
    made->ClearColor = FLinearColor::Transparent;
    made->InitCustomFormat(Size.X, Size.Y, Format, true);
    made->UpdateResourceImmediate(true);
    buffer.Texture.Reset(made);
    ENQUEUE_RENDER_COMMAND(LiberaPostProcessBuffer)([Self = AsShared(), At = Key(ViewKey, Kind), Resource = made->GameThread_GetRenderTargetResource()](FRHICommandListImmediate&)
        { Self->RenderBuffers.Add(At, Resource); });
    return made;
}

void FLiberaPostProcessScreen::Prune()
{
    for (auto item = Buffers.CreateIterator(); item; ++item)
    {
        if (item->Value.Frame + kLbKeepFrames >= GFrameCounter) continue;
        ENQUEUE_RENDER_COMMAND(LiberaPostProcessBufferGone)([Self = AsShared(), Key = item->Key](FRHICommandListImmediate&) { Self->RenderBuffers.Remove(Key); });
        item.RemoveCurrent(); // the texture goes with a later garbage collection, after the command above
    }
}

FRHITexture* FLiberaPostProcessScreen::RenderBuffer(const FSceneView& View, EBuffer Kind) const
{
    const auto* buffer = RenderBuffers.Find(Key(View.GetViewKey(), Kind));
    return buffer && *buffer ? (*buffer)->GetRenderTargetTexture().GetReference() : nullptr;
}

void FLiberaPostProcessScreen::DrawBlur(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef SceneDepth) const
{
    check(IsInRenderingThread());
    const auto* places = RenderBlur.Find(View.GetViewKey());
    auto* target = RenderBuffer(View, EBuffer::RadialBlur);
    if (!places || !target) return;
    AddLiberaRadialBlurPass(GraphBuilder, View, SceneDepth, *places, target);
    GraphBuilder.UseExternalAccessMode(GraphBuilder.RegisterExternalTexture(CreateRenderTarget(target, TEXT("Libera.RadialBlur"))), ERHIAccess::SRVGraphics);
}

void FLiberaPostProcessScreen::CopyBuffer(FRDGBuilder& GraphBuilder, const FSceneView& View, FRDGTextureRef Slot, float SlotScale) const
{
    check(IsInRenderingThread());
    auto* target = RenderBuffer(View, EBuffer::Distortion);
    if (!target) return;
    const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
    const auto down = [&](int32 value) { return FMath::FloorToInt(value * SlotScale); };
    const auto up = [&](int32 value) { return FMath::CeilToInt(value * SlotScale); };
    // Without a slot this clears it: an effect that has ended leaves nothing behind.
    AddLiberaRenderTargetCopyPass(GraphBuilder, View, Slot, FIntRect(down(rect.Min.X), down(rect.Min.Y), up(rect.Max.X), up(rect.Max.Y)), target, FLinearColor::Transparent);
    // The materials read it outside the render graph's knowledge: from here on it can be sampled.
    GraphBuilder.UseExternalAccessMode(GraphBuilder.RegisterExternalTexture(CreateRenderTarget(target, TEXT("Libera.PostProcess.Buffer"))), ERHIAccess::SRVGraphics);
}
