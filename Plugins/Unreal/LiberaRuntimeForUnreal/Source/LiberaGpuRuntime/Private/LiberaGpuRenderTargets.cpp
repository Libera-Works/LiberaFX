// Render targets (docs/design/post-process.md §1.2–§1.4, §2.1, #112, #132): the slot texture of one view and the draws
// into it in order: sprites with the generated LiberaRenderTargetSprite.usf (Shader SDK module RenderTargetSprite),
// meshes with their own materials (LiberaGpuRenderTargetMeshes.cpp).
#include "Render/LiberaRenderTargetPass.h"
#include "LiberaGpuRenderTargetMeshes.h"
#include "LiberaGpuStages.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "FXRenderingUtils.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneRenderTargetParameters.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "TextureResource.h"
#include "liberafx/engine/Gpu/LbInstanceLayout.generated.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaRenderTargetSpriteParameters, )
    // Generated from Core/Shared/Shaders/RenderTargetSprite (render-target-sprite).
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaRenderTargetSpriteInstances)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaRenderTargetSpriteCustom)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaRenderTargetSpriteSceneDepth)
    SHADER_PARAMETER_TEXTURE(Texture2D, LiberaRenderTargetSpriteProgram)
    SHADER_PARAMETER_TEXTURE_ARRAY(Texture2D, LiberaRenderTargetSpriteTexture, [LIBERA_PIXEL_MAX_TEXTURES])
    SHADER_PARAMETER_TEXTURE(Texture2D, LiberaRenderTargetSpriteExtra)
    SHADER_PARAMETER_TEXTURE(Texture2D, LiberaRenderTargetSpriteValues)
    SHADER_PARAMETER_SAMPLER(SamplerState, LiberaRenderTargetSpriteLinear)
    SHADER_PARAMETER_SAMPLER(SamplerState, LiberaRenderTargetSpritePoint)
    SHADER_PARAMETER(FMatrix44f, LiberaRenderTargetSpriteViewProjection)
    SHADER_PARAMETER(FVector4f, LiberaRenderTargetSpriteOrigin)
    SHADER_PARAMETER(FUintVector4, LiberaRenderTargetSpriteInfo)
    SHADER_PARAMETER(FUintVector4, LiberaRenderTargetSpriteProgramInfo)
    SHADER_PARAMETER(FVector4f, LiberaRenderTargetSpriteOptions)
    SHADER_PARAMETER(FVector4f, LiberaRenderTargetSpriteDepthMap)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_RENDER_TARGET_SPRITE_SHADER(ClassName) \
class ClassName final : public FGlobalShader \
{ \
public: \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    using FParameters = FLiberaRenderTargetSpriteParameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { \
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
    } \
};
LIBERA_RENDER_TARGET_SPRITE_SHADER(FLiberaRenderTargetSpriteVS)
LIBERA_RENDER_TARGET_SPRITE_SHADER(FLiberaRenderTargetSpritePS)
#undef LIBERA_RENDER_TARGET_SPRITE_SHADER
IMPLEMENT_GLOBAL_SHADER(FLiberaRenderTargetSpriteVS, "/LiberaGpu/Private/LiberaRenderTargetSprite.usf", "SpriteVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLiberaRenderTargetSpritePS, "/LiberaGpu/Private/LiberaRenderTargetSprite.usf", "SpritePS", SF_Pixel);

namespace
{
FRHITexture* Resolve(const FTextureReferenceRHIRef& reference, FRHITexture* fallback)
{
    auto* texture = reference ? reference->GetReferencedTexture() : nullptr;
    return texture ? texture : fallback;
}

FRHIBlendState* BlendState(ELiberaRenderTargetBlend blend)
{
    switch (blend)
    {
    case ELiberaRenderTargetBlend::Max:
        return TStaticBlendState<CW_RGBA, BO_Max, BF_One, BF_One, BO_Max, BF_One, BF_One>::GetRHI();
    case ELiberaRenderTargetBlend::Multiply:
        return TStaticBlendState<CW_RGBA, BO_Add, BF_Zero, BF_SourceColor, BO_Add, BF_Zero, BF_SourceAlpha>::GetRHI();
    case ELiberaRenderTargetBlend::Alpha:
        return TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
    default:
        return TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>::GetRHI();
    }
}

FIntRect Scaled(const FIntRect& rect, float scale)
{
    if (scale >= 1.0f) return rect;
    return FIntRect(FIntPoint(FMath::FloorToInt(rect.Min.X * scale), FMath::FloorToInt(rect.Min.Y * scale)),
        FIntPoint(FMath::Max(FMath::CeilToInt(rect.Max.X * scale), 1), FMath::Max(FMath::CeilToInt(rect.Max.Y * scale), 1)));
}
}

FRDGTextureRef AddLiberaRenderTargetSlotPasses(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    const FLiberaRenderTargetSlotPass& Slot, TConstArrayView<FLiberaRenderTargetDraw> Draws, FRDGTextureRef Kept, FIntRect& OutRect)
{
    if (!Inputs.SceneTextures || (Draws.IsEmpty() && !Kept))
    {
        return nullptr;
    }
    const FRDGTextureRef kLbSceneDepth = Inputs.SceneTextures->GetParameters()->SceneDepthTexture;
    const FIntRect viewRect = UE::FXRenderingUtils::GetRawViewRectUnsafe(View);
    if (!kLbSceneDepth || kLbSceneDepth->Desc.NumSamples > 1 || viewRect.Width() <= 0 || viewRect.Height() <= 0)
    {
        return nullptr;
    }
    const float scale = FMath::Clamp(Slot.Scale, 0.0625f, 1.0f);
    const FIntPoint sceneExtent = kLbSceneDepth->Desc.Extent;
    const FIntRect rect = Scaled(viewRect, scale);
    FIntPoint extent(FMath::Max(FMath::CeilToInt(sceneExtent.X * scale), 1), FMath::Max(FMath::CeilToInt(sceneExtent.Y * scale), 1));
    OutRect = rect;
    // #132 In Use: the view's texture from its previous frame, kept while the view still fits into it. The scene textures
    // are no measure: any other, larger view makes them grow, and this view would lose what it has drawn.
    if (Kept && (Kept->Desc.Extent.X < rect.Max.X || Kept->Desc.Extent.Y < rect.Max.Y || Kept->Desc.Format != Slot.Format))
    {
        Kept = nullptr;
    }
    if (Kept)
    {
        extent = Kept->Desc.Extent; // the depth of the meshes goes with it
    }
    RDG_EVENT_SCOPE(Graph, "Libera.RenderTarget %s", *Slot.Slot.ToString());

    // Instances for this view: uploaded CPU arrays, or the GPU renderer's Render Graph for this camera. Meshes: a
    // primitive's batches drawn with their materials (#132).
    struct FDraw
    {
        FRDGBufferRef Instances = nullptr, Custom = nullptr;
        uint32 Count = 0, CustomStride = liberafx::gpu::kLbSpriteChannelsRowCount, Capacity = 0;
        FVector Origin = FVector::ZeroVector;
        const FLiberaRenderTargetSprites* Sprites = nullptr;
        const FLiberaRenderTargetMeshes* Meshes = nullptr;
        int8 Blend = -1;
    };
    TArray<FDraw> draws;
    auto hasMeshes = false;
    auto gpuDraws = 0;
    for (const auto& item : Draws) gpuDraws += !item.Meshes && item.Sprites && item.Sprites->Gpu ? 1 : 0;
    auto stages = FLiberaGpuStages{};
    auto* shared = GLiberaGpuStaged && gpuDraws > 1 ? &stages : nullptr; // #336
    for (const auto& item : Draws)
    {
        auto draw = FDraw{};
        draw.Blend = item.Blend;
        if (item.Meshes)
        {
            if (!item.Meshes->Proxy || (!item.Meshes->bStaticMeshes && item.Meshes->Batches.IsEmpty())) continue;
            draw.Meshes = item.Meshes;
            hasMeshes = true;
            draws.Add(draw);
            continue;
        }
        const auto* sprites = item.Sprites;
        if (!sprites || !Resolve(sprites->Material.Program, nullptr)) continue; // the program's texture is not there yet
        draw.Sprites = sprites;
        if (sprites->Gpu)
        {
            auto gpu = FLiberaRenderTargetGpuInstances{};
            if (!sprites->Gpu(Graph, View, gpu, shared) || !gpu.Instances || !gpu.Custom || gpu.Count == 0) continue;
            draw.Instances = gpu.Instances;
            draw.Custom = gpu.Custom;
            draw.Count = gpu.Count;
            draw.CustomStride = gpu.CustomStride;
            draw.Capacity = gpu.Capacity;
            draw.Origin = gpu.Origin;
        }
        else
        {
            const auto count = uint32(sprites->Instances.Num() / 4);
            if (count == 0 || sprites->Custom.Num() < int32(count * sprites->CustomStride)) continue;
            draw.Instances = CreateStructuredBuffer(Graph, TEXT("Libera.RenderTarget.Instances"), sizeof(FVector4f),
                sprites->Instances.Num(), sprites->Instances.GetData(), sprites->Instances.Num() * sizeof(FVector4f));
            draw.Custom = CreateStructuredBuffer(Graph, TEXT("Libera.RenderTarget.Custom"), sizeof(FVector4f),
                sprites->Custom.Num(), sprites->Custom.GetData(), sprites->Custom.Num() * sizeof(FVector4f));
            draw.Count = count;
            draw.CustomStride = sprites->CustomStride;
            draw.Origin = sprites->Origin;
        }
        draws.Add(draw);
    }
    stages.Flush(Graph);
    if (draws.IsEmpty())
    {
        // In Use with nothing drawn this frame: the kept content stays (its consumer still reads it).
        return Kept;
    }

    FRDGTextureRef texture = Kept;
    if (!texture)
    {
        texture = Graph.CreateTexture(FRDGTextureDesc::Create2D(extent, Slot.Format, FClearValueBinding(Slot.Clear),
            TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("Libera.RenderTarget.Slot"));
        AddClearRenderTargetPass(Graph, texture, Slot.Clear);
    }
    // Mesh draws test against the slot's depth: the scene depth, point-sampled at the slot's resolution.
    const FRDGTextureRef meshDepth = hasMeshes && Slot.bDepthTest ?
        LiberaRenderTargetMeshes::AddDepthPass(Graph, kLbSceneDepth, extent, rect, scale) : nullptr;
    const auto shaderMap = GetGlobalShaderMap(View.GetFeatureLevel());
    const TShaderMapRef<FLiberaRenderTargetSpriteVS> vertexShader(shaderMap);
    const TShaderMapRef<FLiberaRenderTargetSpritePS> pixelShader(shaderMap);
    const auto viewProjection = FMatrix44f(View.ViewMatrices.GetTranslatedWorldToClip());
    const auto preViewTranslation = View.ViewMatrices.GetPreViewTranslation();
    auto* white = GWhiteTexture->TextureRHI.GetReference();
    auto* black = GBlackTexture->TextureRHI.GetReference();
    for (const auto& draw : draws)
    {
        auto* blend = BlendState(draw.Blend >= 0 ? ELiberaRenderTargetBlend(draw.Blend) : Slot.Blend);
        if (draw.Meshes)
        {
            LiberaRenderTargetMeshes::AddMeshPass(Graph, View, Inputs, texture, meshDepth, rect, blend, *draw.Meshes);
            continue;
        }
        const auto& material = draw.Sprites->Material;
        auto* parameters = Graph.AllocParameters<FLiberaRenderTargetSpriteParameters>();
        parameters->LiberaRenderTargetSpriteInstances = Graph.CreateSRV(draw.Instances);
        parameters->LiberaRenderTargetSpriteCustom = Graph.CreateSRV(draw.Custom);
        parameters->LiberaRenderTargetSpriteSceneDepth = kLbSceneDepth;
        parameters->LiberaRenderTargetSpriteProgram = Resolve(material.Program, nullptr);
        for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
            parameters->LiberaRenderTargetSpriteTexture[slot] = Resolve(material.Textures[slot], white);
        auto* values = Resolve(material.Values, nullptr);
        parameters->LiberaRenderTargetSpriteExtra = Resolve(material.Extra, black);
        parameters->LiberaRenderTargetSpriteValues = values ? values : black;
        parameters->LiberaRenderTargetSpriteLinear = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
        parameters->LiberaRenderTargetSpritePoint = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
        parameters->LiberaRenderTargetSpriteViewProjection = viewProjection;
        const auto origin = FVector3f(draw.Origin + preViewTranslation);
        parameters->LiberaRenderTargetSpriteOrigin = FVector4f(origin.X, origin.Y, origin.Z, 0);
        parameters->LiberaRenderTargetSpriteInfo = FUintVector4(draw.Count, draw.CustomStride, draw.Capacity,
            (Slot.bDepthTest ? 1u : 0u) | (values ? 2u : 0u));
        parameters->LiberaRenderTargetSpriteProgramInfo = FUintVector4(material.Count, static_cast<uint32>(material.Result),
            material.Extra ? material.ExtraCount : 0u, material.Extra ? material.ExtraWidth : 0u);
        // Unreal's device z is reversed: a larger value is nearer, so a fragment is visible when z >= scene z.
        parameters->LiberaRenderTargetSpriteOptions = FVector4f(material.Time, material.Emission, 1.0f, material.Surface);
        // Slot pixel -> scene pixel (÷ scale) -> scene depth uv.
        parameters->LiberaRenderTargetSpriteDepthMap = FVector4f(1.0f / (scale * float(FMath::Max(sceneExtent.X, 1))),
            1.0f / (scale * float(FMath::Max(sceneExtent.Y, 1))), 0.0f, 0.0f);
        parameters->RenderTargets[0] = FRenderTargetBinding(texture, ERenderTargetLoadAction::ELoad);
        const auto vertices = draw.Count;
        Graph.AddPass(RDG_EVENT_NAME("Libera.RenderTarget.Sprites %u", vertices), parameters, ERDGPassFlags::Raster,
            [parameters, vertexShader, pixelShader, rect, blend, vertices](FRHICommandList& commandList)
            {
                FGraphicsPipelineStateInitializer pipeline;
                commandList.ApplyCachedRenderTargets(pipeline);
                pipeline.BlendState = blend;
                pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
                pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
                pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
                pipeline.PrimitiveType = PT_TriangleList;
                SetGraphicsPipelineState(commandList, pipeline, 0);
                commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
                SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), *parameters);
                SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), *parameters);
                commandList.SetStreamSource(0, nullptr, 0);
                commandList.DrawPrimitive(0, vertices * 2, 1);
            });
    }
    return texture;
}

void AddLiberaRenderTargetCopyPass(FRDGBuilder& Graph, const FSceneView& View, FRDGTextureRef SlotTexture, FIntRect SlotRect,
    FRHITexture* Destination, const FLinearColor& Clear)
{
    if (!Destination)
    {
        return;
    }
    const FRDGTextureRef output = Graph.RegisterExternalTexture(CreateRenderTarget(Destination, TEXT("Libera.RenderTarget.Registered")));
    const auto size = output->Desc.Extent;
    if (!SlotTexture || SlotRect.Width() <= 0 || SlotRect.Height() <= 0)
    {
        AddClearRenderTargetPass(Graph, output, Clear);
        return;
    }
    AddDrawTexturePass(Graph, FScreenPassViewInfo(View), FScreenPassTexture(SlotTexture, SlotRect),
        FScreenPassRenderTarget(output, FIntRect(FIntPoint::ZeroValue, size), ERenderTargetLoadAction::ENoAction));
}
