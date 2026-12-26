#include "LiberaGpuEffectRuntime.h"
#include "Algo/AllOf.h"
#include "Hash/CityHash.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuState.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "Gpu/LiberaGpuDrawBoxes.h"
#include "LiberaGpuSceneColour.h"
#include "LiberaGpuSceneDepth.h"
#include "Render/LiberaRenderViewTokens.h"
#include "Render/LiberaWaterExtent.h"
#include "RendererInterface.h"
#include "EngineModule.h"
#include "PostProcess/PostProcessInputs.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "FXRenderingUtils.h"
#include "SceneTexturesConfig.h"
#include "liberafx/engine/Gpu/LbGpuEmitterDelta.h"

namespace
{
// #274: the steps collected between BeginGpuBatch and EndGpuBatch (game thread only).
int32 GLiberaGpuBatchDepth = 0;
bool GLiberaGpuBatching = true;
TArray<FLiberaGpuBatchEntry> GLiberaGpuBatchQueue;

// The engine streams a texture in for the meshes that show it. Nothing shows a Flow Map, so it asks by itself.
bool FlowMapIsWhole(UTexture2D& texture)
{
    const auto whole = texture.IsFullyStreamedIn();
    if (!whole) texture.SetForceMipLevelsToBeResident(30.f);
    return whole;
}
}

UTexture* ULiberaGpuEffectRuntime::GetFluidOutputTexture(liberafx::gpu_payload::GeneratedOutput output)
{
    using liberafx::gpu_payload::GeneratedOutput;
    if (!State || !State->bFluid2D || !bIsPlaying)
    {
        LastError = TEXT("Generated texture producer is not active.");
        return nullptr;
    }
    // The pool's texture order: Dye, Field, Color (LiberaFluidOutputTexture).
    const auto index = output == GeneratedOutput::Dye ? 0 : output == GeneratedOutput::Field ? 1
        : output == GeneratedOutput::Color ? 2 : INDEX_NONE;
    if (index == INDEX_NONE)
    {
        LastError = TEXT("Unsupported generated draw output.");
        return nullptr;
    }
    FluidOutputTextures.SetNum(3);
    if (!FluidOutputTextures[index])
    {
        auto* texture = NewObject<ULiberaFluidOutputTexture>(this, NAME_None, RF_Transient);
        texture->Initialize(State, index);
        FluidOutputTextures[index] = texture;
    }
    return FluidOutputTextures[index];
}

bool ULiberaGpuEffectRuntime::SetProceduralMaterial(const FLiberaProceduralMaterialBinding& binding, const FString& flowId)
{
    if (RejectSelectedMutation()) return false;
    if (!State || !binding.Program || binding.Count == 0)
    {
        LastError = TEXT("Invalid procedural particle material binding.");
        return false;
    }
    auto state = State;
    TArray<TStrongObjectPtr<UTexture>> retained;
    retained.Emplace(binding.Program);
    for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
    {
        if (!binding.Textures[i]) return false;
        retained.Emplace(binding.Textures[i]);
    }
    InvalidateParticleScope();
    ENQUEUE_RENDER_COMMAND(LiberaGpuMaterialBinding)([state, binding, flowId, retained=MoveTemp(retained)](FRHICommandListImmediate&) {
        if (!liberafx::gpu::generationOpen(state->ScopeEpoch)) return;
        state->ScopeEpoch->invalidate();
        // Transient textures may still have queued InitRHI work. Resolve their
        // references on this queue after initialization, retaining the UObjects.
        auto& material = flowId.IsEmpty() ? static_cast<FLiberaGpuPixelMaterial&>(*state) : state->RendererMaterials.FindOrAdd(flowId);
        material.PixelProgram=retained[0]->TextureReference.TextureReferenceRHI;
        for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i) material.PixelTextures[i]=retained[i+1]->TextureReference.TextureReferenceRHI;
        material.PixelCount=binding.Count;material.PixelOutput=binding.Result;material.PixelTime=binding.Time;material.PixelEmission=binding.Emission;
    });
    return true;
}

class FLiberaGpuViewExtension final : public FSceneViewExtensionBase
{
public:
    FLiberaGpuViewExtension(const FAutoRegister& autoRegister,
        TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe> state, FSceneInterface* scene)
        : FSceneViewExtensionBase(autoRegister), State(MoveTemp(state)), Scene(scene) {}

    bool bWater = false; // Game thread: AddWater.

    // #470: a new view, or one that grew, has the picture of the water's extent from its first frame on.
    void SetupViewFamily(FSceneViewFamily& family) override
    {
        if (bWater && family.Scene == Scene && family.RenderTarget) LiberaWaterExtent::Expect(family.RenderTarget->GetSizeXY());
    }
    void BeginRenderViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily&, FSceneView&) override {}

    // W7c: programs reading Scene Depth capture this view's depth for their next step.
    void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& graph, FSceneView& view, const FRenderTargetBindingSlots&,
        TRDGUniformBufferRef<FSceneTextureUniformParameters> sceneTextures) override
    {
        if (!State->bUsesSceneDepth || !sceneTextures || !view.Family || view.Family->Scene != Scene ||
            view.bIsSceneCapture || view.bIsReflectionCapture || view.bIsPlanarReflection) return;
        LiberaCaptureSceneDepth(graph, view, sceneTextures->GetParameters()->SceneDepthTexture, State->SceneDepth);
    }

    // #470: the translucent things of all views are drawn; the next family of views may have no water.
    void PrePostProcessPass_RenderThread(FRDGBuilder& graph, const FSceneView&, const FPostProcessingInputs&) override { LiberaWaterExtent::Clear(graph); }
    void PostRenderView_RenderThread(FRDGBuilder& graph, FSceneView&) override { LiberaWaterExtent::Clear(graph); }

    // #470: water comes after the opaque things and before the translucent ones, into the scene's light and depth as they are then.
    void RenderWater(const FPostOpaqueRenderParameters& scene)
    {
        // FViewInfo is the renderer's own class; FSceneView is its first base.
        const auto& view = *reinterpret_cast<const FSceneView*>(scene.View);
        if (!scene.View || !scene.GraphBuilder || !scene.ColorTexture || !view.Family || view.Family->Scene != Scene || !State->Volume || !CanDraw(view)) return;
        auto token = FPrimitiveComponentId{};
        token.PrimIDValue = State->ViewToken.load(std::memory_order_relaxed);
        if (!LiberaRenderViews::Draws(view, token)) return;
        auto& graph = *scene.GraphBuilder;
        auto* depth = scene.SceneTexturesUniformParams ? scene.SceneTexturesUniformParams->GetParameters()->SceneDepthTexture
            : scene.MobileSceneTexturesUniformParams ? scene.MobileSceneTexturesUniformParams->GetParameters()->SceneDepthTexture : nullptr;
        const auto& rect = scene.ViewportRect;
        // The part that this view is drawn into: the engine's textures stay larger after a larger view.
        const auto size = FIntPoint::DivideAndRoundUp(rect.Max, 2);
        auto* extent = LiberaWaterExtent::Begin(graph, size);
        State->Volume->AddVolumePass(graph, view, State->HostOrigin, scene.ColorTexture, rect, *State->ProfileName,
            LiberaCompensatedLight(LiberaSceneColourLight(view), State->Volume->Settings.exposureCompensation),
            FLiberaFluid3DScene::Of(view, State->HostOrigin, depth, rect, rect), extent, FIntRect(rect.Min / 2, size));
        if (extent) LiberaWaterExtent::End(graph, extent);
        WaterView = {&view, view.Family->FrameNumber};
    }

    void SubscribeToPostProcessingPass(EPostProcessingPass pass, const FSceneView& view,
        FPostProcessingPassDelegateArray& callbacks, bool enabled) override
    {
        if (!view.Family || view.Family->Scene != Scene || !CanDraw(view)) return;
        // Into the scene's light, before bloom, exposure and tone mapping, as the engine's own translucency
        // (docs/design/fluid-3d.md §5.2). Unreal calls this pass whether or not motion blur is on.
        if (pass == EPostProcessingPass::MotionBlur)
            callbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FLiberaGpuViewExtension::RenderLight));
        // A view without post processing and the mobile renderer have no such pass: there we draw into the finished picture.
        if (pass == EPostProcessingPass::Tonemap)
            callbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FLiberaGpuViewExtension::RenderDisplay));
    }

    FScreenPassTexture RenderLight(FRDGBuilder& graph, const FSceneView& view, const FPostProcessMaterialInputs& inputs)
    {
        DrawnView = &view;
        return Render(graph, view, inputs, LiberaSceneColourLight(view));
    }

    FScreenPassTexture RenderDisplay(FRDGBuilder& graph, const FSceneView& view, const FPostProcessMaterialInputs& inputs)
    {
        if (std::exchange(DrawnView, nullptr) == &view) return inputs.ReturnUntouchedSceneColorForPostProcessing(graph);
        return Render(graph, view, inputs, 1.0f);
    }

    // light: what the scene colour stores for 1.0 of light at this point.
    FScreenPassTexture Render(FRDGBuilder& graph, const FSceneView& view, const FPostProcessMaterialInputs& inputs, float light)
    {
        if (view.Family && WaterView == std::pair{&view, view.Family->FrameNumber}) return inputs.ReturnUntouchedSceneColorForPostProcessing(graph);
        auto sceneColor = FScreenPassTexture::CopyFromSlice(graph, inputs.GetInput(EPostProcessMaterialInput::SceneColor));
        auto output = inputs.OverrideOutput;
        if (!output.IsValid())
            output = FScreenPassRenderTarget::CreateFromInput(graph, sceneColor, ERenderTargetLoadAction::ENoAction, TEXT("LiberaGpu.Billboards"));
        if (sceneColor.Texture != output.Texture)
            AddDrawTexturePass(graph, FScreenPassViewInfo(view), sceneColor, output);
        // #128: a view that does not draw this scope's Render View gets nothing from it.
        auto token = FPrimitiveComponentId{};
        token.PrimIDValue = State->ViewToken.load(std::memory_order_relaxed);
        if (!LiberaRenderViews::Draws(view, token)) return output;
        if (State->Volume)
        {
            // The depth has the size of the scene textures; the picture may have been made larger since.
            const auto& textures = inputs.SceneTextures;
            auto* depth = textures.SceneTextures ? textures.SceneTextures->GetParameters()->SceneDepthTexture
                : textures.MobileSceneTextures ? textures.MobileSceneTextures->GetParameters()->SceneDepthTexture : nullptr;
            State->Volume->AddVolumePass(graph, view, State->HostOrigin, output.Texture, output.ViewRect, *State->ProfileName,
                LiberaCompensatedLight(light, State->Volume->Settings.exposureCompensation),
                FLiberaFluid3DScene::Of(view, State->HostOrigin, depth, UE::FXRenderingUtils::GetRawViewRectUnsafe(view), output.ViewRect));
            return output;
        }
        auto consumer = TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>{};
        if (State->PrivateSelection.load())
        {
            const auto selected = LiberaLoadSelected(*State);
            if (!selected || !selected->Host || selected->Host->terminal() || selected->Selector == 0) return output;
            consumer = MakeShared<FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>(selected->Owner,
                liberafx::gpu::captureGeneration(selected->Admission), selected->Selector);
            if (!consumer->CanSubmit()) return output;
        }
        else consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(State->ParticleResources);
        if (!consumer) return output;
        const auto resourceOwner = consumer->Owner;
        auto particles = resourceOwner->ParticleBuffer() ? graph.RegisterExternalBuffer(resourceOwner->ParticleBuffer()) : nullptr;
        // Sprite and model steps draw through engine instancing (LiberaGpuModelRenderer.cpp), not here.
        if (particles && consumer->Selector == 0)
        {
            // W6-2: Ribbon renderers of these particles, from the points the last step built.
            static const FLiberaGpuFlowStep topologyStep{};
            auto lodTokens = TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe>{};
            {
                FScopeLock lock(&State->LodTokensLock);
                lodTokens = State->LodTokens;
            }
            // #146/#185: a renderer whose quality / LOD entry this view hides draws nothing in it.
            const auto lodDraws = [&](int32 entry) {
                auto lod = FPrimitiveComponentId{};
                if (lodTokens && lodTokens->IsValidIndex(entry)) lod.PrimIDValue = (*lodTokens)[entry];
                return LiberaRenderViews::Draws(view, lod);
            };
            for (auto index = 0; index < State->Topologies.Num(); ++index)
            {
                const auto& topology = State->Topologies[index];
                // #140: built only for Topology Points, never drawn; #181: a surface draws with its material elsewhere.
                if (topology.Draw.bPublishOnly || topology.Draw.bSurface || !lodDraws(topology.Draw.LodEntry)) continue;
                const auto render = State->RenderView(view, topologyStep);
                AddLiberaGpuTopologyDrawPass(graph, view, topology, render, output.Texture, output.ViewRect, *State->ProfileName,
                    LiberaCompensatedLight(light, topology.Draw.ExposureCompensation));
            }
        }
        if (State->bFluid2D && State->bFluidVisible && State->FluidOutput)
        {
            auto parameters = graph.AllocParameters<FLiberaFluidPlanePassParameters>();
            parameters->Shader.LiberaFluid2DSurfaceViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedWorldToClip());
            parameters->Shader.LiberaFluid2DSurfaceModelToWorld = State->FluidDomainToHost().GetTransposed();
            // #144 stage 5: the plane is relative to O; O + PreViewTranslation in double, rounded once.
            parameters->Shader.LiberaFluid2DSurfacePreViewTranslation = State->TranslatedOrigin(view.ViewMatrices.GetPreViewTranslation());
            parameters->Shader.LiberaFluid2DSurfaceDomainSize = FVector2f(State->FluidSettings.domainWidth * State->FluidSizeScale,
                State->FluidSettings.domainHeight * State->FluidSizeScale);
            parameters->Shader.LiberaFluid2DSurfaceDye = graph.RegisterExternalTexture(State->FluidOutput.GetReference());
            parameters->Shader.LiberaFluid2DSurfaceLinear = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            parameters->RenderTargets[0] = FRenderTargetBinding(output.Texture, ERenderTargetLoadAction::ELoad);
            auto surface = FLiberaFluidSurfaceParameters{};
            surface.Model = State->FluidSettings.model;
            if (surface.Model == 2) surface.Cells = FIntPoint(FMath::Min(State->FluidSettings.width - 1, 128u), FMath::Min(State->FluidSettings.height - 1, 128u));
            surface.Grid = FVector2f(State->FluidSettings.width, State->FluidSettings.height);
            surface.Domain = FVector2f(State->FluidSettings.domainWidth, State->FluidSettings.domainHeight);
            surface.InitialDepth = State->FluidSettings.initialWaterDepth; surface.HeightScale = State->FluidSizeScale;
            surface.IgnitionTemperature = State->FluidSettings.ignitionTemperature;
            surface.Camera = view.IsPerspectiveProjection()
                ? FVector4f(FVector3f(view.ViewMatrices.GetViewOrigin() + view.ViewMatrices.GetPreViewTranslation()), 1)
                : FVector4f(-FVector3f(view.ViewMatrices.GetViewToWorld().GetUnitAxis(EAxis::Z)), 0);
            surface.EffectToHost = State->FluidEffectToHost;
            surface.Light = LiberaCompensatedLight(light, State->FluidSettings.exposureCompensation);
            surface.Fields = State->FluidFieldOutput ? graph.RegisterExternalTexture(State->FluidFieldOutput.GetReference()) : nullptr;
            AddLiberaFluidPlaneRasterPass(graph, parameters, output.ViewRect,
                view.GetFeatureLevel(), *State->ProfileName, &surface);
        }
        return output;
    }

private:
    // Our shaders are made for SM5. A world can go below it while the effect plays (the editor's mobile preview, #549).
    static bool CanDraw(const FSceneView& view) { return view.GetFeatureLevel() >= ERHIFeatureLevel::SM5; }

    TSharedRef<FLiberaGpuState, ESPMode::ThreadSafe> State;
    FSceneInterface* Scene;
    // Render thread: the view RenderLight has drawn into, until its RenderDisplay.
    const FSceneView* DrawnView = nullptr;
    // Render thread: the view and the frame that RenderWater has drawn into.
    std::pair<const FSceneView*, uint32> WaterView{nullptr, 0};
};

namespace
{
// Render thread: the effects whose water is drawn before the translucent things. One callback serves all, while there is one.
TArray<TWeakPtr<FLiberaGpuViewExtension, ESPMode::ThreadSafe>> GLiberaWaters;
FDelegateHandle GLiberaWaterCallback;
int32 GLiberaWaterCount = 0; // game thread

void AddWater(const TSharedRef<FLiberaGpuViewExtension, ESPMode::ThreadSafe>& extension)
{
    extension->bWater = true;
    ++GLiberaWaterCount;
    ENQUEUE_RENDER_COMMAND(LiberaGpuAddWater)([water = TWeakPtr<FLiberaGpuViewExtension, ESPMode::ThreadSafe>(extension)](FRHICommandListImmediate&)
    {
        if (!GLiberaWaterCallback.IsValid())
            GLiberaWaterCallback = GetRendererModule().RegisterPostOpaqueRenderDelegate(FPostOpaqueRenderDelegate::CreateLambda([](FPostOpaqueRenderParameters& scene)
            {
                GLiberaWaters.RemoveAll([](const auto& item) { return !item.IsValid(); });
                for (const auto& item : GLiberaWaters)
                    if (const auto extension = item.Pin()) extension->RenderWater(scene);
            }));
        GLiberaWaters.Add(water);
    });
}

void RemoveWater()
{
    if (--GLiberaWaterCount > 0) return;
    LiberaWaterExtent::None();
    ENQUEUE_RENDER_COMMAND(LiberaGpuNoWater)([](FRHICommandListImmediate&)
    {
        GetRendererModule().RemovePostOpaqueRenderDelegate(GLiberaWaterCallback);
        GLiberaWaterCallback.Reset();
        GLiberaWaters.Reset();
    });
}
}

ULiberaGpuEffectRuntime::ULiberaGpuEffectRuntime() = default;

ULiberaGpuEffectRuntime::~ULiberaGpuEffectRuntime() = default;

double ULiberaGpuEffectRuntime::GetSimulationTime() const
{
    if (State && State->PrivateSelection.load())
    {
        const auto selected = LiberaLoadSelected(*State);
        return selected ? selected->Elapsed : 0;
    }
    return Elapsed;
}

bool ULiberaGpuEffectRuntime::RejectSelectedMutation()
{
    if (!State || !State->PrivateSelection.load())
    {
        return false;
    }
    check(IsInGameThread());
    LastError = TEXT("Private selected verification freezes renderer/simulation inputs; reset before changing them.");
    return true;
}

TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> ULiberaGpuEffectRuntime::GetSceneViewExtension() const
{
    return ViewExtension;
}

bool ULiberaGpuEffectRuntime::SetEffect(ULiberaGpuEffectAsset* newEffect)
{
    FString error;
    if (newEffect && !newEffect->ValidateProgram(error))
    {
        LastError = MoveTemp(error);
        return false;
    }
    Stop();
    FluidConfiguration.Reset();
    Fluid3DConfiguration.Reset();
    Effect = newEffect;
    GeneratedTextureSources.Reset();
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetFluid2D(const liberafx::gpu::Fluid2DSettings& settings,
    float sizeScale, const FMatrix44f& localToWorld, bool visible, bool automaticPlane, const FMatrix44f& effectToHost, UTexture2D* texture)
{
    check(IsInGameThread());
    if (!liberafx::gpu::validFluid2DSettings(settings) || (settings.model == 4 && !texture) || !FMath::IsFinite(sizeScale) ||
        sizeScale <= 0 || sizeScale > 10000 || !IsFiniteAffineDrawTransform(localToWorld) ||
        !IsFiniteAffineDrawTransform(effectToHost))
    {
        LastError = TEXT("Invalid 2D fluid settings, sizeScale, or affine presentation transform.");
        return false;
    }
    Stop();
    Effect = nullptr;
    Fluid3DConfiguration.Reset();
    FluidConfiguration = MakeShared<FLiberaGpuFluid2DConfiguration, ESPMode::ThreadSafe>();
    FluidConfiguration->Settings = settings;
    FluidConfiguration->SizeScale = sizeScale;
    FluidConfiguration->LocalToWorld = localToWorld;
    FluidConfiguration->bVisible = visible;
    FluidConfiguration->bAutomaticPlane = automaticPlane;
    FluidConfiguration->EffectToHost = effectToHost;
    FluidConfiguration->Texture = TStrongObjectPtr<UTexture2D>(texture);
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetFluidPresentation(const FMatrix44f& localToWorld, bool visible, const FMatrix44f* effectToHost)
{
    check(IsInGameThread());
    if (!FluidConfiguration || !IsFiniteAffineDrawTransform(localToWorld) ||
        (effectToHost && !IsFiniteAffineDrawTransform(*effectToHost)))
    {
        LastError = TEXT("Fluid presentation requires a configured fluid and finite affine transform.");
        return false;
    }
    FluidConfiguration->LocalToWorld = localToWorld;
    FluidConfiguration->bVisible = visible;
    if (effectToHost) FluidConfiguration->EffectToHost = *effectToHost;
    if (State)
    {
        if (auto* texture = FluidConfiguration->Texture.Get()) State->bFluidTextureWhole.store(FlowMapIsWhole(*texture));
        auto state = State;
        auto nextTransform = localToWorld;
        ENQUEUE_RENDER_COMMAND(LiberaGpuFluidPresentation)(
            [state, nextTransform, effect = FluidConfiguration->EffectToHost,
                visible = visible && FluidConfiguration->bAutomaticPlane](FRHICommandListImmediate&)
            {
                state->FluidLocalToWorld = nextTransform;
                state->FluidEffectToHost = effect;
                state->bFluidVisible = visible;
            });
    }
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::IsFluid2D() const
{
    return FluidConfiguration.IsValid();
}

static bool LiberaFluid3DTransformsValid(const FMatrix44f& domainToHost, const FMatrix44f& effectToHost)
{
    return IsFiniteAffineDrawTransform(domainToHost) && IsFiniteAffineDrawTransform(effectToHost) &&
        FMath::Abs(domainToHost.Determinant()) >= 1.e-8f && FMath::Abs(effectToHost.Determinant()) >= 1.e-8f;
}

bool ULiberaGpuEffectRuntime::SetFluid3D(const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
    const FMatrix44f& effectToHost, bool visible, const FLiberaGpuFieldSource* fieldSource)
{
    check(IsInGameThread());
    if (!liberafx::gpu::validFluid3DSettings(settings) || !LiberaFluid3DTransformsValid(domainToHost, effectToHost))
    {
        LastError = TEXT("Invalid 3D fluid settings or a non-invertible affine domain transform.");
        return false;
    }
    Stop();
    Effect = nullptr;
    FluidConfiguration.Reset();
    Fluid3DConfiguration = MakeShared<FLiberaGpuFluid3DConfiguration, ESPMode::ThreadSafe>();
    Fluid3DConfiguration->Settings = settings;
    Fluid3DConfiguration->DomainToHost = domainToHost;
    Fluid3DConfiguration->EffectToHost = effectToHost;
    Fluid3DConfiguration->bVisible = visible;
    if (fieldSource) Fluid3DConfiguration->FieldSource = *fieldSource;
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetFluidSurfaceEvents(const TArray<FLiberaGpuFluidSurfaceEvents>& events, uint32 seed)
{
    check(IsInGameThread());
    const auto valid = [&](const FLiberaGpuFluidSurfaceEvents& item)
    {
        const auto& settings = Fluid3DConfiguration->Settings;
        return liberafx::gpu::validFluid3DEvents(settings, {item.Publish.Set, item.Amount, item.FromSpeed}) &&
            item.Publish.Slots == liberafx::gpu::fluid3DEventPoints(settings) && item.Publish.RegionWords != 0;
    };
    if (!Fluid3DConfiguration || State || !Algo::AllOf(events, valid))
    {
        LastError = TEXT("The spray of a Fluid 3D needs its configured water, before Play.");
        return false;
    }
    Fluid3DConfiguration->SurfaceEvents = events;
    Fluid3DConfiguration->Seed = seed;
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetFluid3DPresentation(const FMatrix44f& domainToHost, const FMatrix44f& effectToHost, bool visible,
    const liberafx::gpu::Fluid3DSceneLight* light)
{
    check(IsInGameThread());
    if (!Fluid3DConfiguration || !LiberaFluid3DTransformsValid(domainToHost, effectToHost))
    {
        LastError = TEXT("Fluid 3D presentation requires a configured fluid and invertible affine transforms.");
        return false;
    }
    Fluid3DConfiguration->DomainToHost = domainToHost;
    Fluid3DConfiguration->EffectToHost = effectToHost;
    Fluid3DConfiguration->bVisible = visible;
    Fluid3DConfiguration->SceneLight = light ? *light : liberafx::gpu::Fluid3DSceneLight{};
    if (State && State->Volume)
    {
        if (Fluid3DConfiguration->Settings.model == 2) LiberaWaterExtent::Update();
        auto state = State;
        const auto domainToEffect = Fluid3DConfiguration->DomainToEffect();
        ENQUEUE_RENDER_COMMAND(LiberaGpuFluid3DPresentation)(
            [state, domainToHost, domainToEffect, visible, scene = Fluid3DConfiguration->SceneLight](FRHICommandListImmediate&)
            {
                if (!state->Volume) return;
                state->Volume->DomainToHost = domainToHost;
                state->Volume->DomainToEffect = domainToEffect;
                state->Volume->bVisible = visible;
                state->Volume->Light.Scene = scene;
            });
    }
    LastError.Reset();
    return true;
}

const liberafx::gpu::Fluid3DSettings* ULiberaGpuEffectRuntime::GetFluid3DSettings() const
{
    return Fluid3DConfiguration ? &Fluid3DConfiguration->Settings : nullptr;
}

bool ULiberaGpuEffectRuntime::IsFluid3D() const
{
    return Fluid3DConfiguration.IsValid();
}

bool ULiberaGpuEffectRuntime::BindGeneratedTexture(const FString& resourceId,
    ULiberaGpuEffectRuntime* producer, liberafx::gpu_payload::GeneratedOutput output)
{
    if (RejectSelectedMutation()) return false;
    check(IsInGameThread());
    const auto* binding = Effect ? Effect->GetTextures().FindByPredicate(
        [&](const auto& texture) { return texture.Id == resourceId && texture.IsGenerated(); }) : nullptr;
    if (!binding || !producer || !producer->State || !producer->State->bFluid2D ||
        output != binding->GetGeneratedOutput())
    {
        LastError = TEXT("Generated GPU texture binding is invalid or its producer is inactive.");
        return false;
    }
    GeneratedTextureSources.Add(resourceId, producer->State);
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::ConfigureEmitter(float emitterSpawnRate, int32 seed, bool canonicalSimulation)
{
    if (RejectSelectedMutation()) return false;
    if (!FMath::IsFinite(emitterSpawnRate) || emitterSpawnRate < 0)
    {
        LastError = TEXT("GPU spawn rate must be finite and nonnegative.");
        return false;
    }
    InvalidateParticleScope();
    SpawnPerSecond = Effect && Effect->GetAuthoredSpawnRate() >= 0 ? Effect->GetAuthoredSpawnRate() : emitterSpawnRate;
    DynamicSpawnRate = -1;
    EmitterSeed = seed;
    bCanonicalSimulation = canonicalSimulation;
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetDynamicSpawnRate(double rate)
{
    if (RejectSelectedMutation()) return false;
    if (!FMath::IsFinite(rate) || rate < 0 || rate > 1000000)
    {
        LastError = TEXT("GPU spawn rate must be finite and between 0 and 1000000.");
        return false;
    }
    InvalidateParticleScope();
    DynamicSpawnRate = rate;
    return true;
}

void ULiberaGpuEffectRuntime::SetQualityTier(int32 tier)
{
    QualityTier = tier < 0 ? 0u : uint32(FMath::Min(tier, 4)) + 1u;
}

void ULiberaGpuEffectRuntime::SetFinish(FVector2f finish, bool eventSpawnEnded)
{
    Finish = finish;
    bEventSpawnEnded = eventSpawnEnded;
}

void ULiberaGpuEffectRuntime::SetLodTokens(TArray<uint32> tokens)
{
    LodTokens = MoveTemp(tokens);
    if (!State) return;
    FScopeLock lock(&State->LodTokensLock);
    State->LodTokens = MakeShared<const TArray<uint32>, ESPMode::ThreadSafe>(LodTokens);
}

uint64 LiberaGpuLodViewKey(const FSceneView& view)
{
    if (const auto key = view.GetViewKey()) return key;
    // A view without a view state (a scene capture rendered on demand): its owner actor tells it from the other views.
    if (const auto* actor = view.ViewActor.Get())
        return (uint64{2} << 40) | (uint64(actor->GetUniqueID()) << 8) | uint64(uint8(view.StereoViewIndex + 1));
    return (uint64{1} << 40) | (uint64(uint32(view.PlayerIndex) & 0xffff) << 8) | uint64(uint8(view.StereoViewIndex + 1));
}

void ULiberaGpuEffectRuntime::SetRenderViewToken(uint32 token)
{
    RenderViewToken = token;
    if (State) State->ViewToken.store(token, std::memory_order_relaxed);
}

void ULiberaGpuEffectRuntime::SetWorldFieldData(const uint32* words, int32 count)
{
    check(IsInGameThread());
    if (!words || count <= 0) { WorldFieldData.Reset(); return; }
    // A fresh array per frame: the render thread keeps reading the previous one until its tick runs.
    WorldFieldData = MakeShared<const TArray<uint32>, ESPMode::ThreadSafe>(words, count);
}

bool ULiberaGpuEffectRuntime::SetEmitterTransform(const FMatrix44f& matrix)
{
    if (RejectSelectedMutation()) return false;
    check(IsInGameThread());
    if (!IsFiniteAffineDrawTransform(matrix)) { LastError = TEXT("Emitter Matrix must be finite and affine."); return false; }
    InvalidateParticleScope();
    EmitterTransform = matrix;
    return true;
}

bool ULiberaGpuEffectRuntime::SetEffectValues(const FLiberaGpuEffectValues& values)
{
    check(IsInGameThread());
    for (const auto& row : values.Rows)
        if (!FMath::IsFinite(row.X) || !FMath::IsFinite(row.Y) || !FMath::IsFinite(row.Z) || !FMath::IsFinite(row.W))
        {
            LastError = TEXT("Owner Discontinuity values must be finite.");
            return false;
        }
    // Unchanged values (the default every frame without a discontinuity) are no simulation-input mutation.
    if (values == EffectValues) return true;
    if (RejectSelectedMutation()) return false;
    InvalidateParticleScope();
    EffectValues = values;
    return true;
}

void ULiberaGpuEffectRuntime::QueueBurst(uint32 count)
{
    check(IsInGameThread());
    if (!State) return;
    const auto remaining = uint64(State->Capacity) > uint64(PendingBurst) ? uint64(State->Capacity) - uint64(PendingBurst) : 0ull;
    const auto admitted = static_cast<uint32>(FMath::Min<uint64>(remaining, count));
    if (admitted != 0) InvalidateParticleScope();
    PendingBurst += admitted;
}

void ULiberaGpuEffectRuntime::ClearPendingBursts()
{
    if (PendingBurst != 0) InvalidateParticleScope();
    PendingBurst = 0;
}

void ULiberaGpuEffectRuntime::InvalidateParticleScope()
{
    check(IsInGameThread());
    if (State && State->PrivateSelection.load())
    {
        State->SelectionInputs->invalidate(); // Keep committed scope/draw alive.
        return;
    }
    // Never inspect the render-thread-selected physical owner from GT.
    if (State) State->ScopeEpoch->invalidate();
}

bool ULiberaGpuEffectRuntime::SetRenderBasis(const liberafx::CoordinateBasis& basis)
{
    check(IsInGameThread());
    if (!liberafx::validCoordinateBasis(basis))
    {
        LastError = TEXT("The Render Graph coordinate basis is invalid.");
        return false;
    }
    double lanes[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::CanonicalDrawTransform, true, lanes, 16, lanes) !=
        liberafx::Result::Ok)
    {
        LastError = TEXT("The Render Graph coordinate basis cannot convert effect space.");
        return false;
    }
    auto effectToHost = FMatrix44f::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) effectToHost.M[row][column] = float(lanes[row * 4 + column]);
    RenderBasis = basis;
    bHasRenderBasis = true;
    RenderEffectToHost = effectToHost;
    // #162: without a Draw Matrix the Render Graph's draw is identity in effect space, so the host draw is the basis.
    if (!bHasDrawTransform) DrawTransform = AuthoredDrawTransform = effectToHost;
    if (State)
    {
        auto state = State;
        const auto unconnected = !bHasDrawTransform;
        ENQUEUE_RENDER_COMMAND(LiberaGpuSetRenderBasis)([state, basis, effectToHost, unconnected](FRHICommandListImmediate&)
        {
            state->bHasRenderBasis = true;
            state->RenderBasis = basis;
            state->EffectToHost = effectToHost;
            state->UnitsPerMetre = float(basis.unitsPerMetre);
            if (unconnected) state->DrawTransform = effectToHost;
        });
    }
    return true;
}

bool ULiberaGpuEffectRuntime::EmitterAnchor(FVector3f& anchor) const
{
    anchor = FVector3f::ZeroVector;
    if (bCanonicalSimulation) return true;
    const auto* owner = Owner.Get();
    if (!owner) return false;
    const auto location = owner->GetActorLocation();
    if (location.ContainsNaN()) return false;
    double lanes[3]{location.X, location.Y, location.Z};
    if (bHasRenderBasis && liberafx::convertCoordinates(RenderBasis, liberafx::SpatialValueKind::Position, false,
        lanes, 3, lanes) != liberafx::Result::Ok) return false;
    anchor = FVector3f(float(lanes[0]), float(lanes[1]), float(lanes[2]));
    return FMath::IsFinite(anchor.X) && FMath::IsFinite(anchor.Y) && FMath::IsFinite(anchor.Z);
}

bool ULiberaGpuEffectRuntime::SetDrawTransform(const FMatrix44f& drawTransform, bool connected)
{
    if ((!State || !State->bCanonicalSimulation) && RejectSelectedMutation()) return false;
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(LiberaGpu_SetDrawTransform);
    if (connected && !IsFiniteAffineDrawTransform(drawTransform))
    {
        LastError = TEXT("GPU draw Matrix must be finite and affine so its bounds remain conservative.");
        return false;
    }
    auto nextAuthoredTransform = connected ? drawTransform : UnconnectedDrawTransform();
    auto nextDrawTransform = nextAuthoredTransform;
    if (connected)
    {
        auto owner = Owner.Get();
        if (!owner || owner->GetActorLocation().ContainsNaN())
        {
            LastError = TEXT("GPU draw Matrix requires a finite emitter anchor.");
            return false;
        }
        auto anchor = FVector3f::ZeroVector;
        if (!EmitterAnchor(anchor))
        {
            LastError = TEXT("GPU draw Matrix emitter anchor exceeds finite float range.");
            return false;
        }
        nextDrawTransform = RelativeToEmitter(nextAuthoredTransform, anchor);
        if (!IsFiniteAffineDrawTransform(nextDrawTransform))
        {
            LastError = TEXT("GPU draw Matrix relative to its emitter anchor exceeds finite float range.");
            return false;
        }
    }
    InvalidateParticleScope();
    AuthoredDrawTransform = nextAuthoredTransform;
    DrawTransform = nextDrawTransform;
    bHasDrawTransform = connected;
    if (State)
    {
        auto state = State;
        auto nextTransform = DrawTransform;
        ENQUEUE_RENDER_COMMAND(LiberaGpuSetDrawTransform)([state, nextTransform](FRHICommandListImmediate&)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(LiberaGpu_ApplyDrawTransform);
            if (!liberafx::gpu::generationOpen(state->ScopeEpoch)) return;
            state->ScopeEpoch->invalidate();
            state->DrawTransform = nextTransform;
        });
    }
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::SetTopologyDrawTransforms(const TArray<FMatrix44f>& transforms)
{
    check(IsInGameThread());
    if (!Effect || transforms.Num() != Effect->GetTopologyDraws().Num())
    {
        LastError = TEXT("GPU topology Draw Matrices do not match the program's topology draws.");
        return false;
    }
    for (const auto& transform : transforms)
        if (!IsFiniteAffineDrawTransform(transform))
        {
            LastError = TEXT("GPU topology Draw Matrix must be finite and affine.");
            return false;
        }
    if (State)
    {
        auto state = State;
        ENQUEUE_RENDER_COMMAND(LiberaGpuSetTopologyDrawTransforms)([state, transforms](FRHICommandListImmediate&)
        {
            if (!liberafx::gpu::generationOpen(state->ScopeEpoch)) return;
            for (auto index = 0; index < state->Topologies.Num() && index < transforms.Num(); ++index)
                state->Topologies[index].OwnDraw = transforms[index];
        });
    }
    return true;
}

bool ULiberaGpuEffectRuntime::SetTopologySurface(int32 index, const std::shared_ptr<const liberafx::point_set::SurfaceEdges>& edges)
{
    check(IsInGameThread());
    if (!edges)
    {
        LastError = TEXT("The surface of a GPU ribbon could not be read.");
        return false;
    }
    if (TopologyEdges.FindRef(index) != edges)
    {
        auto rows = std::vector<float>{};
        if (liberafx::point_set::packSurface(*edges, rows) != liberafx::Result::Ok)
        {
            LastError = TEXT("The surface of a GPU ribbon has too many points.");
            return false;
        }
        const auto surface = MakeShared<FLiberaGpuTopologySurface, ESPMode::ThreadSafe>();
        surface->Corners = edges->points;
        surface->Rows = TArray<float>(rows.data(), static_cast<int32>(rows.size()));
        TopologyEdges.Add(index, edges);
        TopologySurfaces.Add(index, surface);
    }
    if (State)
    {
        ENQUEUE_RENDER_COMMAND(LiberaGpuSetTopologySurface)([state = State, index, surface = TopologySurfaces.FindRef(index)](FRHICommandListImmediate&)
        {
            if (liberafx::gpu::generationOpen(state->ScopeEpoch) && state->Topologies.IsValidIndex(index)) state->Topologies[index].Surface = surface;
        });
    }
    return true;
}

void ULiberaGpuEffectRuntime::SetTopologyDrawBoxes(const TArray<TOptional<FLiberaGpuDrawBoxPlace>>& places)
{
    check(IsInGameThread());
    if (!State) return;
    ENQUEUE_RENDER_COMMAND(LiberaGpuSetTopologyDrawBoxes)([state = State, places](FRHICommandListImmediate&)
    {
        for (auto index = 0; index < state->Topologies.Num() && index < places.Num(); ++index)
            state->Topologies[index].Box = places[index];
    });
}

void ULiberaGpuEffectRuntime::LoadSoftEffect()
{
    ++LoadGeneration;
    if (LoadHandle) LoadHandle->CancelHandle();
    LoadHandle.Reset();
    if (SoftEffect.IsNull()) return;
    auto generation = LoadGeneration;
    auto weak = TWeakObjectPtr<ULiberaGpuEffectRuntime>(this);
    auto path = SoftEffect.ToSoftObjectPath();
    LoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(path,
        FStreamableDelegate::CreateLambda([weak, generation, path]()
        {
            auto runtime = weak.Get();
            if (!runtime || runtime->LoadGeneration != generation || runtime->SoftEffect.ToSoftObjectPath() != path) return;
            auto loaded = runtime->SoftEffect.Get();
            runtime->LoadHandle.Reset();
            if (!loaded) runtime->LastError = TEXT("GPU effect failed to load.");
            else if (runtime->SetEffect(loaded) && runtime->bAutoPlay) runtime->Play();
        }));
}

bool ULiberaGpuEffectRuntime::ResetEffect()
{
    // Even a rejected reset attempt aborts outstanding candidates. The old
    // scope is closed only once a replacement has passed validation below.
    InvalidateParticleScope();
    auto owner = Owner.Get();
    if (!owner || !owner->GetWorld())
    {
        LastError = TEXT("GPU playback requires a live owner actor and world.");
        return false;
    }
    // The world's level, not the device's: the editor's mobile preview draws below SM5 on a device that can do more (#549).
    if (owner->GetWorld()->GetFeatureLevel() < ERHIFeatureLevel::SM5 || GUsingNullRHI) // #390: without a device a dispatch ends the process
    {
        LastError = TEXT("GPU particle and fluid execution require a graphics device with Shader Model 5.");
        return false;
    }
    auto state = MakeShared<FLiberaGpuState, ESPMode::ThreadSafe>();
    state->ProfileName = GetPathName();
    if (Fluid3DConfiguration)
    {
        const auto& configuration = *Fluid3DConfiguration;
        if (!validFluid3DSettings(configuration.Settings) ||
            !LiberaFluid3DTransformsValid(configuration.DomainToHost, configuration.EffectToHost))
        {
            LastError = TEXT("Configured 3D fluid settings or presentation state became invalid.");
            return false;
        }
        state->Volume = MakeUnique<FLiberaGpuFluid3D>();
        state->Volume->Settings = configuration.Settings;
        state->Volume->DomainToHost = configuration.DomainToHost;
        state->Volume->DomainToEffect = configuration.DomainToEffect();
        state->Volume->bVisible = configuration.bVisible;
        state->Volume->Light.Scene = configuration.SceneLight;
        state->Volume->SurfaceEvents.Seed = configuration.Seed;
        for (const auto& events : configuration.SurfaceEvents)
        {
            const auto publish = MakeShared<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>(events.Publish);
            state->PointSetPublishes.Add(publish);
            state->Volume->SurfaceEvents.Sets.Add({{events.Publish.Set, events.Amount, events.FromSpeed}, publish});
        }
        if (configuration.FieldSource.IsSource())
        {
            state->FieldReadback = MakeUnique<FLiberaGpuFieldReadback>();
            state->FieldReadback->Source = configuration.FieldSource;
        }
        if (configuration.FluidField.IsSource())
        {
            state->FluidField = MakeUnique<FLiberaGpuFluidFieldReadback>();
            state->FluidField->Source = configuration.FluidField;
        }
        // Allocate, fill the initial water and publish before any consumer samples the volume.
        ENQUEUE_RENDER_COMMAND(LiberaGpuInitializeFluid3D)([state](FRHICommandListImmediate& commands)
        {
            state->Dispatch(commands, FLiberaGpuFrame{});
        });
    }
    else if (FluidConfiguration)
    {
        if (!validFluid2DSettings(FluidConfiguration->Settings) ||
            !FMath::IsFinite(FluidConfiguration->SizeScale) || FluidConfiguration->SizeScale <= 0 ||
            FluidConfiguration->SizeScale > 10000 ||
            !IsFiniteAffineDrawTransform(FluidConfiguration->LocalToWorld))
        {
            LastError = TEXT("Configured 2D fluid settings or presentation state became invalid.");
            return false;
        }
        state->bFluid2D = true;
        state->FluidSettings = FluidConfiguration->Settings;
        state->FluidSizeScale = FluidConfiguration->SizeScale;
        if (auto* texture = FluidConfiguration->Texture.Get())
        {
            state->FluidTexture = texture->TextureReference.TextureReferenceRHI;
            state->bFluidTextureWhole.store(FlowMapIsWhole(*texture));
        }
        state->FluidLocalToWorld = FluidConfiguration->LocalToWorld;
        state->FluidEffectToHost = FluidConfiguration->EffectToHost;
        state->bFluidVisible = FluidConfiguration->bVisible && FluidConfiguration->bAutomaticPlane;
        if (FluidConfiguration->FluidField.IsSource())
        {
            state->FluidField = MakeUnique<FLiberaGpuFluidFieldReadback>();
            state->FluidField->Source = FluidConfiguration->FluidField;
        }
        // Allocate and publish before borrowed engine textures are initialized.
        // A zero-duration dispatch establishes water's initial state without injection.
        ENQUEUE_RENDER_COMMAND(LiberaGpuInitializeFluid)([state](FRHICommandListImmediate& commands)
        {
            state->DispatchFluid(commands, FLiberaGpuFrame{});
        });
    }
    else
    {
        FString error;
        if (!Effect || !Effect->ValidateProgram(error))
        {
            LastError = Effect ? MoveTemp(error) : TEXT("No GPU effect is assigned.");
            return false;
        }
        state->Capacity = Effect->GetCapacity();
        state->CustomFloatStride = Effect->GetCustomFloatStride();
        state->BatchFallback = Effect->GetBatchFallback(); // #274
        // #278: one pool per program content, across effects and packages (the packets are compared too, LiberaGpuPool).
        // Batching off (comparisons) keeps the system's own buffers.
        state->BatchKey = !Effect->GetContentHash().IsEmpty()
            ? (CityHash64(reinterpret_cast<const char*>(*Effect->GetContentHash()), Effect->GetContentHash().Len() * sizeof(TCHAR)) | 1ull)
            : reinterpret_cast<uint64>(Effect.Get());
        state->bPooled = GLiberaGpuBatching && state->BatchFallback == liberafx::gpu_batch::Fallback::None;
        state->Kernels = Effect->GetKernels();
        state->Flow = Effect->GetFlow();
        state->Constraints = Effect->GetConstraints();
        state->DrawTransform = DrawTransform;
        state->HostOrigin = HostOrigin;
        state->EffectOrigin = EffectOrigin;
        if (bHasRenderBasis)
        {
            state->bHasRenderBasis = true;
            state->RenderBasis = RenderBasis;
            state->EffectToHost = RenderEffectToHost;
            state->UnitsPerMetre = float(RenderBasis.unitsPerMetre);
        }
        for (const auto& texture : Effect->GetTextures())
        {
            FLiberaGpuRenderTexture binding;
            binding.bBuiltinWhite = texture.bBuiltinWhite;
            binding.bGenerated = texture.IsGenerated();
            binding.bGeneratedFields = texture.GetGeneratedOutput() == liberafx::gpu_payload::GeneratedOutput::Field;
            binding.bGeneratedStraight = texture.GetGeneratedOutput() == liberafx::gpu_payload::GeneratedOutput::Color;
            binding.bSceneDepth = texture.bSceneDepth;
            state->bUsesSceneDepth |= texture.bSceneDepth;
            if (binding.bGenerated)
            {
                const auto* producer = GeneratedTextureSources.Find(texture.Id);
                if (!producer || !producer->IsValid())
                {
                    LastError = TEXT("Generated texture producer is not active in this scope.");
                    return false;
                }
                binding.GeneratedOwner = producer->Pin();
            }
            if (texture.Texture) binding.Reference = texture.Texture->TextureReference.TextureReferenceRHI;
            state->Textures.Add(MoveTemp(binding));
        }
        for (const auto& kernel : state->Kernels)
            state->MaximumRegisters = FMath::Max(state->MaximumRegisters, ComponentPacketWord(kernel.Bytes, 16));
        TopologyValues.Reset();
        for (const auto& draw : Effect->GetTopologyDraws())
        {
            auto& topology = state->Topologies.AddDefaulted_GetRef();
            topology.Draw = draw;
        }
        if (Effect->GetFieldSource().IsSource())
        {
            state->FieldReadback = MakeUnique<FLiberaGpuFieldReadback>();
            state->FieldReadback->Source = Effect->GetFieldSource();
        }
        for (const auto& gather : Effect->GetParticleFields())
            state->ParticleFields.Add(MakeUnique<FLiberaGpuParticleFieldReadback>(gather));
        for (const auto& publish : Effect->GetPointSetPublishes())
            state->PointSetPublishes.Add(MakeShared<FLiberaGpuPointSetPublish, ESPMode::ThreadSafe>(publish));
        state->EventSpawnSet = Effect->GetEventSpawnSet(); // #212
        state->EventSpawnPerEvent = Effect->GetEventSpawnPerEvent();
    }
    if (State)
    {
        const auto previous = LiberaLoadSelected(*State);
        if (previous)
        {
            previous->Admission->close();
            if (previous->Host)
            {
                previous->Host->cancelScope();
            }
        }
        State->ScopeEpoch->close();
    }
    state->ViewToken.store(RenderViewToken, std::memory_order_relaxed);
    if (!LodTokens.IsEmpty())
    {
        FScopeLock lock(&state->LodTokensLock);
        state->LodTokens = MakeShared<const TArray<uint32>, ESPMode::ThreadSafe>(LodTokens);
    }
    State = MoveTemp(state);
    ViewExtension.Reset();
    if (owner->GetWorld()->Scene)
    {
        const auto extension = FSceneViewExtensions::NewExtension<FLiberaGpuViewExtension>(State.ToSharedRef(), owner->GetWorld()->Scene);
        ViewExtension = extension;
        if (bDrawsWater) RemoveWater();
        bDrawsWater = State->Volume && Fluid3DConfiguration->Settings.model == 2;
        if (bDrawsWater) AddWater(extension);
    }
    SpawnCursor = FrameIndex = SpawnTotal = 0;
    Elapsed = SpawnRemainder = 0;
    PendingBurst = 0;
    PreviousEmitterTransform = FMatrix44f::Identity;
    bHasPreviousEmitterTransform = false; // #182
    LastError.Reset();
    return true;
}

bool ULiberaGpuEffectRuntime::Play()
{
    if (!State && !ResetEffect()) return false;
    bIsPlaying = true;
    return true;
}

void ULiberaGpuEffectRuntime::Pause()
{
    InvalidateParticleScope();
    bIsPlaying = false;
}

bool ULiberaGpuEffectRuntime::GetPreviewBounds(FBox& outBounds) const
{
    if (!Effect || !LocalPreviewBounds.IsValid ||
        LocalPreviewBounds.Min.ContainsNaN() || LocalPreviewBounds.Max.ContainsNaN() ||
        !Owner.IsValid() || (!bHasDrawTransform && Owner->GetActorLocation().ContainsNaN()) ||
        LocalPreviewBounds.Min.X > LocalPreviewBounds.Max.X ||
        LocalPreviewBounds.Min.Y > LocalPreviewBounds.Max.Y ||
        LocalPreviewBounds.Min.Z > LocalPreviewBounds.Max.Z) return false;
    if (bHasDrawTransform)
    {
        if (!TransformGpuBounds(LocalPreviewBounds, AuthoredDrawTransform, outBounds)) return false;
    }
    // #162: the box is in effect units around the emitter; the basis turns it into host units.
    else if (!TransformGpuBounds(LocalPreviewBounds, UnconnectedDrawTransform(), outBounds)) return false;
    else outBounds = outBounds.ShiftBy(Owner->GetActorLocation());
    return !outBounds.Min.ContainsNaN() && !outBounds.Max.ContainsNaN();
}

void ULiberaGpuEffectRuntime::Stop()
{
    if (bDrawsWater) RemoveWater();
    bDrawsWater = false;
    if (State)
    {
        if (State->PrivateSelection.load()) check(IsInGameThread());
        const auto selected = LiberaLoadSelected(*State);
        if (selected)
        {
            selected->Admission->close();
            if (selected->Host)
            {
                selected->Host->cancelScope();
            }
        }
        // Immediate cross-thread admission revocation. Already queued leases
        // keep the OLD physical owner; never rewrite their buffers on Stop.
        State->ScopeEpoch->close();
    }
    bIsPlaying = false;
    ++LoadGeneration;
    if (LoadHandle) LoadHandle->CancelHandle();
    LoadHandle.Reset();
    ViewExtension.Reset();
    for (auto& texture : FluidOutputTextures)
    {
        if (texture)
        {
            texture->Invalidate();
        }
    }
    FluidOutputTextures.Reset();
    if (State && State->bFluid2D)
    {
        auto state = State;
        ENQUEUE_RENDER_COMMAND(LiberaGpuStopFluid)([state](FRHICommandListImmediate&)
        {
            state->bFluidVisible = false;
            state->FluidOutput.SafeRelease();
            state->FluidFieldOutput.SafeRelease();
            state->FluidColorOutput.SafeRelease();
            if (state->FluidField) state->FluidField->RemoveGrid();
            state->FluidFields.Reset();
            state->FluidGrid.Reset(); // #123: back to the fluid grid pool
        });
    }
    if (State && State->Volume)
    {
        auto state = State;
        ENQUEUE_RENDER_COMMAND(LiberaGpuStopFluid3D)([state](FRHICommandListImmediate&)
        {
            if (!state->Volume) return;
            state->Volume->bVisible = false;
            if (state->FluidField) state->FluidField->RemoveGrid();
            state->Volume->Fields.Reset();
            state->Volume->Grid.Reset(); // #123: back to the fluid grid pool
            state->Volume->Nodes.SafeRelease();
            state->Volume->VolumeSource.Reset();
            state->Volume->Light.Reset();
        });
    }
    State.Reset();
    PointSetInstalls.Reset();
    PointSetHandOffs.Reset();
    SpawnCursor = FrameIndex = SpawnTotal = 0;
    Elapsed = SpawnRemainder = 0;
    PendingBurst = 0;
    PreviousEmitterTransform = FMatrix44f::Identity;
    bHasPreviousEmitterTransform = false; // #182
    DrawTransform = AuthoredDrawTransform = UnconnectedDrawTransform();
    bHasDrawTransform = false;
}

void ULiberaGpuEffectRuntime::Initialize(AActor* owner)
{
    Stop();
    Owner = owner;
    if (!owner)
    {
        LastError = TEXT("GPU runtime owner is unavailable.");
    }
}

bool ULiberaGpuEffectRuntime::HoldStopped(float deltaTime)
{
    if (!FMath::IsFinite(deltaTime) || deltaTime < 0) return false;
    if (!bQualityStopped)
    {
        // #258: only the particles go: the particle buffer is cleared in place (every slot dead) and the spawn carry,
        // cursor and bursts restart; buffers, materials, renderers and view hooks stay, so stopping and resuming
        // allocates nothing. The clock, frame index and spawn total carry on (same as Unity and Godot). A fluid (#391)
        // keeps its grids and textures too, for those that show it, and begins anew with its next step.
        if (bIsPlaying && State && (State->bFluid2D || State->Volume))
        {
            ENQUEUE_RENDER_COMMAND(LiberaGpuRestartStoppedFluid)([state = State](FRHICommandListImmediate& commands) { state->RestartFluid(commands); });
        }
        else if (bIsPlaying && State)
        {
            InvalidateParticleScope();
            ENQUEUE_RENDER_COMMAND(LiberaGpuClearStoppedParticles)(
                [state = State, resources = State->ParticleResources](FRHICommandListImmediate& commands)
                {
                    if (state->FieldReadback) state->FieldReadback->Forget(); // its points
                    for (const auto& field : state->ParticleFields) field->Forget(); // its grids
                    if (!resources->ParticleBuffer()) return; // never dispatched: already empty
                    resources->PreviousParticles = nullptr; // #250: nothing to mix with any more
                    resources->bBlended = false;
                    FRDGBuilder graph(commands);
                    if (resources->PoolSlot) LiberaGpuClearPoolSlot(graph, *resources->PoolSlot); // #278: its slot only
                    else AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(resources->Particles)), 0u);
                    graph.Execute();
                });
            SpawnCursor = 0;
            SpawnRemainder = 0;
            PendingBurst = 0;
        }
        else
        {
            const auto elapsed = Elapsed;
            const auto frameIndex = FrameIndex;
            const auto spawnTotal = SpawnTotal;
            if (bIsPlaying && !ResetEffect()) return false;
            Elapsed = elapsed;
            FrameIndex = frameIndex;
            SpawnTotal = spawnTotal;
        }
        bQualityStopped = true;
    }
    Elapsed += deltaTime;
    return true;
}

void ULiberaGpuEffectRuntime::Tick(float deltaTime, float emissionDelta)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(LiberaGpu_SubmitFrame);
    bQualityStopped = false;
    if (!bIsPlaying || !State || !FMath::IsFinite(deltaTime) || deltaTime < 0 ||
        !FMath::IsFinite(emissionDelta) || emissionDelta < 0)
    {
        return;
    }
    auto owner = Owner.Get();
    if (!owner || !owner->GetWorld())
    {
        return;
    }
    if (State->bFluid2D || State->Volume)
    {
        Elapsed += deltaTime;
        auto state = State;
        auto frame = FLiberaGpuFrame{};
        frame.Delta = deltaTime;
        frame.WorldFields = WorldFieldData; // Fluid 3D pushing Fields
        ENQUEUE_RENDER_COMMAND(LiberaGpuFluidTick)([state, frame](FRHICommandListImmediate& commandList)
        {
            state->Dispatch(commandList, frame);
        });
        return;
    }
    if (!FMath::IsFinite(SpawnPerSecond) || SpawnPerSecond < 0) return;
#if WITH_DEV_AUTOMATION_TESTS
    if (State->PrivateSelection.load())
    {
        TickSelectedVerification(deltaTime, emissionDelta);
        return;
    }
#endif
    auto position = FVector3f::ZeroVector;
    if (!EmitterAnchor(position))
    {
        return;
    }
    const auto emitting = FMath::Min(emissionDelta, deltaTime);
    const auto amount = SpawnRemainder + (DynamicSpawnRate >= 0 ? DynamicSpawnRate : double(SpawnPerSecond)) * emitting;
    if (!FMath::IsFinite(amount)) { LastError = TEXT("GPU spawn count overflow."); return; }
    InvalidateParticleScope();
    Elapsed += deltaTime;
    const auto bounded = DynamicSpawnRate >= 0 ? amount : FMath::Min(amount, double(State->Capacity));
    const auto whole = FMath::FloorToDouble(bounded);
    auto count = uint32(FMath::Min(whole, double(State->Capacity)));
    SpawnRemainder = bounded - whole;
    if (PendingBurst > 0)
    {
        const auto room = uint32(State->Capacity) > count ? uint32(State->Capacity) - count : 0u;
        count += FMath::Min(room, PendingBurst);
        PendingBurst = 0;
    }
    FLiberaGpuFrame frame;
    frame.SpawnStart = SpawnCursor;
    frame.SpawnCount = count;
    frame.Seed = uint32(EmitterSeed);
    frame.Frame = FrameIndex++;
    frame.SpawnTotal = SpawnTotal;
    frame.Delta = deltaTime;
    frame.Time = float(FMath::Min(Elapsed, double(MAX_flt)));
    frame.Position = position;
    frame.EmitterTransform = EmitterTransform;
    frame.EffectValues = EffectValues;
    {
        // #182: the Emitter Delta Matrix / Position of this step, as the CPU Emitter Input (LbGpuEmitterDelta.h).
        auto delta = liberafx::gpu::LbGpuEmitterDelta{};
        delta.hasPrevious = bHasPreviousEmitterTransform;
        auto current = std::array<float, 16>{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column)
            {
                delta.previous[row * 4 + column] = PreviousEmitterTransform.M[row][column];
                current[row * 4 + column] = EmitterTransform.M[row][column];
            }
        delta.advance(current.data());
        for (auto row = 0; row < FLiberaGpuEffectValues::EmitterDeltaRowCount; ++row)
            frame.EmitterDelta[row] = FVector4f(delta.rows[row * 4], delta.rows[row * 4 + 1], delta.rows[row * 4 + 2], delta.rows[row * 4 + 3]);
        PreviousEmitterTransform = EmitterTransform;
        bHasPreviousEmitterTransform = true;
    }
    frame.WorldFields = WorldFieldData;
    frame.PointSets = PointSetInstalls;
    frame.QualityTier = QualityTier;
    frame.Finish = Finish;
    frame.EventSpawnEnded = bEventSpawnEnded;
    frame.EventSpawnDrops = EventSpawnDrops;
    SpawnCursor = (SpawnCursor + count) % uint32(State->Capacity);
    SpawnTotal += count;
    auto state = State;
    if (GLiberaGpuBatchDepth > 0 && state->bPooled)
    {
        GLiberaGpuBatchQueue.Add({state, frame}); // #274: recorded by EndGpuBatch
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuTick)([state, frame](FRHICommandListImmediate& commandList)
    {
        state->Dispatch(commandList, frame);
    });
}

bool LiberaGpuQueueBatchedRenderStep(const TSharedPtr<FLiberaGpuState, ESPMode::ThreadSafe>& state,
    FLiberaGpuBatchEntry::EKind kind, float alpha)
{
    check(IsInGameThread());
    if (GLiberaGpuBatchDepth == 0 || !state || !state->bPooled) return false;
    auto entry = FLiberaGpuBatchEntry{state, FLiberaGpuFrame{}};
    entry.Kind = kind;
    entry.Alpha = alpha;
    GLiberaGpuBatchQueue.Add(MoveTemp(entry));
    return true;
}

void ULiberaGpuEffectRuntime::BeginGpuBatch()
{
    check(IsInGameThread());
    ++GLiberaGpuBatchDepth;
}

void ULiberaGpuEffectRuntime::EndGpuBatch()
{
    check(IsInGameThread() && GLiberaGpuBatchDepth > 0);
    if (--GLiberaGpuBatchDepth > 0 || GLiberaGpuBatchQueue.IsEmpty()) return;
    if (GLiberaGpuBatchQueue.Num() == 1 && GLiberaGpuBatchQueue[0].Kind == FLiberaGpuBatchEntry::EKind::Step) // nothing to share
    {
        auto entry = MoveTemp(GLiberaGpuBatchQueue[0]);
        GLiberaGpuBatchQueue.Reset();
        ENQUEUE_RENDER_COMMAND(LiberaGpuTick)([state = MoveTemp(entry.State), frame = MoveTemp(entry.Frame)](FRHICommandListImmediate& commandList)
        {
            state->Dispatch(commandList, frame);
        });
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaGpuBatchTick)([entries = MoveTemp(GLiberaGpuBatchQueue)](FRHICommandListImmediate& commandList) mutable
    {
        LiberaGpuDispatchBatches(commandList, MoveTemp(entries));
    });
    GLiberaGpuBatchQueue.Reset();
}

void ULiberaGpuEffectRuntime::SetGpuBatching(bool enabled)
{
    check(IsInGameThread());
    GLiberaGpuBatching = enabled;
}

void ULiberaGpuEffectRuntime::ReadGpuPoolTotals(uint64& pools, uint64& slots, uint64& usedSlots, uint64& bytes, uint64& usedBytes)
{
    const auto totals = LiberaGpuReadPoolTotals();
    pools = totals.Pools;
    slots = totals.Slots;
    usedSlots = totals.UsedSlots;
    bytes = totals.Bytes;
    usedBytes = totals.UsedBytes;
}

auto ULiberaGpuEffectRuntime::ReadGpuPoolAllocations() -> uint64
{
    return LiberaGpuReadPoolTotals().Allocations;
}

void ULiberaGpuEffectRuntime::SetGpuLiveOnly(bool enabled)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(LiberaGpuLiveOnly)([enabled](FRHICommandListImmediate&) { GLiberaGpuLiveOnly = enabled; });
}

void ULiberaGpuEffectRuntime::SetGpuStaged(bool enabled)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(LiberaGpuStaged)([enabled](FRHICommandListImmediate&) { GLiberaGpuStaged = enabled; });
}

bool ULiberaGpuEffectRuntime::IsGpuBatching()
{
    return GLiberaGpuBatching;
}

void ULiberaGpuEffectRuntime::BeginDestroy()
{
    ++LoadGeneration;
    if (LoadHandle) LoadHandle->CancelHandle();
    LoadHandle.Reset();
    Stop();
    Super::BeginDestroy();
}
