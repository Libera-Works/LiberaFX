// Render targets R4 (docs/design/post-process.md §1.4, #132): Model, Ribbon and Metaball renderers and Engine Material
// sprites under a Render Texture target keep their primitives out of the scene's passes; this pass draws their mesh
// batches into the slot texture with a mesh material shader (LiberaRenderTargetMeshes.usf), the slot's blend (or the
// renderer's override) and the hardware depth test against the slot's depth (LiberaRenderTargetDepth.usf).
#include "LiberaGpuRenderTargetMeshes.h"
#include "MaterialDomain.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "MaterialShaderType.h"
#include "MeshMaterialShader.h"
#include "MeshPassProcessor.h"
#include "MeshPassProcessor.inl"
#include "PostProcess/PostProcessInputs.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneProxy.h"
#include "RenderGraphBuilder.h"
#include "RHIStaticStates.h"
#include "SceneInterface.h"
#include "SceneRendererInterface.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"
#include "SimpleMeshDrawCommandPass.h"
#include "StaticMeshBatch.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderTargetMeshes, Log, All);

namespace
{
// Unlit or translucent surface materials on the local vertex factory (static and dynamic meshes, ribbons, metaball
// surfaces) or the instanced static mesh one (models, Engine Material sprites): other materials never compile these
// shaders, and their meshes draw nothing in a slot.
bool CompilesSlotShaders(const FMeshMaterialShaderPermutationParameters& parameters)
{
    static const auto* localFactory = FindVertexFactoryType(TEXT("FLocalVertexFactory"));
    static const auto* instancedFactory = FindVertexFactoryType(TEXT("FInstancedStaticMeshVertexFactory"));
    return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5) &&
        parameters.MaterialParameters.MaterialDomain == MD_Surface &&
        (parameters.VertexFactoryType == localFactory || parameters.VertexFactoryType == instancedFactory) &&
        (parameters.MaterialParameters.ShadingModels.IsUnlit() || IsTranslucentBlendMode(parameters.MaterialParameters.BlendMode));
}
}

class FLiberaRenderTargetMeshVS final : public FMeshMaterialShader
{
public:
    DECLARE_SHADER_TYPE(FLiberaRenderTargetMeshVS, MeshMaterial);
    FLiberaRenderTargetMeshVS() = default;
    FLiberaRenderTargetMeshVS(const ShaderMetaType::CompiledShaderInitializerType& initializer) : FMeshMaterialShader(initializer) {}
    static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& parameters)
    {
        return CompilesSlotShaders(parameters);
    }
};

class FLiberaRenderTargetMeshPS final : public FMeshMaterialShader
{
public:
    DECLARE_SHADER_TYPE(FLiberaRenderTargetMeshPS, MeshMaterial);
    FLiberaRenderTargetMeshPS() = default;
    FLiberaRenderTargetMeshPS(const ShaderMetaType::CompiledShaderInitializerType& initializer) : FMeshMaterialShader(initializer) {}
    static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& parameters)
    {
        return CompilesSlotShaders(parameters);
    }
};

IMPLEMENT_MATERIAL_SHADER_TYPE(, FLiberaRenderTargetMeshVS, TEXT("/LiberaGpu/Private/LiberaRenderTargetMeshes.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FLiberaRenderTargetMeshPS, TEXT("/LiberaGpu/Private/LiberaRenderTargetMeshes.usf"), TEXT("MainPS"), SF_Pixel);

class FLiberaRenderTargetDepthVS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaRenderTargetDepthVS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaRenderTargetDepthVS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FLiberaRenderTargetDepthPS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaRenderTargetDepthPS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaRenderTargetDepthPS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LiberaRenderTargetDepthScene)
        SHADER_PARAMETER(FVector4f, LiberaRenderTargetDepthMap)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FLiberaRenderTargetDepthVS, "/LiberaGpu/Private/LiberaRenderTargetDepth.usf", "DepthVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLiberaRenderTargetDepthPS, "/LiberaGpu/Private/LiberaRenderTargetDepth.usf", "DepthPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaRenderTargetMeshPassParameters, )
    SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
    SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
    // Materials that read scene textures (depth fades, for example) get the view's.
    SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
    // Instance culling buffers (AddSimpleMeshPass fills them; the scene's comes from Scene above).
    SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace
{
class FMeshProcessor final : public FMeshPassProcessor
{
public:
    FMeshProcessor(const FSceneView& view, FMeshPassDrawListContext* context, FRHIBlendState* blend, bool depthTest)
        : FMeshPassProcessor(EMeshPass::Num, nullptr, view.GetFeatureLevel(), &view, context)
    {
        RenderState.SetBlendState(blend);
        if (depthTest)
        {
            // Unreal's device z is reversed: "near or equal" keeps fragments in front of the scene.
            RenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI());
            RenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthRead_StencilNop);
        }
        else
        {
            RenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
            RenderState.SetDepthStencilAccess(FExclusiveDepthStencil::DepthNop_StencilNop);
        }
    }

    virtual void AddMeshBatch(const FMeshBatch& RESTRICT mesh, uint64 elementMask, const FPrimitiveSceneProxy* RESTRICT proxy,
        int32 staticMeshId = -1) override final
    {
        const auto* materialProxy = mesh.MaterialRenderProxy;
        const auto* material = materialProxy ? materialProxy->GetMaterialNoFallback(FeatureLevel) : nullptr;
        auto types = FMaterialShaderTypes{};
        types.AddShaderType<FLiberaRenderTargetMeshVS>();
        types.AddShaderType<FLiberaRenderTargetMeshPS>();
        auto shaders = FMaterialShaders{};
        TMeshProcessorShaders<FLiberaRenderTargetMeshVS, FLiberaRenderTargetMeshPS> passShaders;
        if (!material || !material->TryGetShaders(types, mesh.VertexFactory->GetType(), shaders) ||
            !shaders.TryGetVertexShader(passShaders.VertexShader) || !shaders.TryGetPixelShader(passShaders.PixelShader))
        {
            if (Skipped.IsEmpty())
                Skipped = FString::Printf(TEXT("material '%s' (%s, shader map %s), vertex factory %s"),
                    material ? *material->GetFriendlyName() : TEXT("none"),
                    material && material->GetShadingModels().IsUnlit() ? TEXT("unlit") :
                        material && IsTranslucentBlendMode(*material) ? TEXT("translucent") : TEXT("lit opaque"),
                    material && material->GetRenderingThreadShaderMap() ? TEXT("ready") : TEXT("not ready"),
                    mesh.VertexFactory ? mesh.VertexFactory->GetType()->GetName() : TEXT("none"));
            return;
        }
        const auto overrides = ComputeMeshOverrideSettings(mesh);
        auto elementData = FMeshMaterialShaderElementData{};
        elementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, proxy, mesh, staticMeshId, false);
        BuildMeshDrawCommands(mesh, elementMask, proxy, *materialProxy, *material, RenderState, passShaders,
            ComputeMeshFillMode(*material, overrides), ComputeMeshCullMode(*material, overrides),
            CalculateMeshStaticSortKey(passShaders.VertexShader, passShaders.PixelShader), EMeshPassFeatures::Default, elementData);
    }

    FString Skipped;

private:
    FMeshPassProcessorRenderState RenderState;
};

void LogSkipped(const FPrimitiveSceneProxy* proxy, const FString& reason)
{
    static TSet<const void*> logged;
    if (logged.Num() > 4096) logged.Reset();
    if (logged.Contains(proxy)) return;
    logged.Add(proxy);
    UE_LOG(LogLiberaRenderTargetMeshes, Log, TEXT("A renderer under a Render Texture target has a material without slot shaders "
        "(only Unlit or translucent surface materials draw into render target slots, and only once compiled); those meshes "
        "draw nothing into the slot: %s."), *reason);
}
}

FRDGTextureRef LiberaRenderTargetMeshes::AddDepthPass(FRDGBuilder& Graph, FRDGTextureRef SceneDepth, FIntPoint Extent, FIntRect Rect,
    float Scale)
{
    if (SceneDepth->Desc.Extent == Extent) return SceneDepth;
    const auto depth = Graph.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_DepthStencil, FClearValueBinding::DepthFar,
        TexCreate_DepthStencilTargetable | TexCreate_ShaderResource), TEXT("Libera.RenderTarget.Depth"));
    auto* parameters = Graph.AllocParameters<FLiberaRenderTargetDepthPS::FParameters>();
    parameters->LiberaRenderTargetDepthScene = SceneDepth;
    const auto inverse = 1.0f / FMath::Clamp(Scale, 0.0625f, 1.0f);
    parameters->LiberaRenderTargetDepthMap = FVector4f(inverse, inverse, float(SceneDepth->Desc.Extent.X - 1),
        float(SceneDepth->Desc.Extent.Y - 1));
    parameters->RenderTargets.DepthStencil = FDepthStencilBinding(depth, ERenderTargetLoadAction::EClear,
        ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthWrite_StencilNop);
    const auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const TShaderMapRef<FLiberaRenderTargetDepthVS> vertexShader(shaderMap);
    const TShaderMapRef<FLiberaRenderTargetDepthPS> pixelShader(shaderMap);
    Graph.AddPass(RDG_EVENT_NAME("Libera.RenderTarget.Depth"), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, Rect](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = TStaticBlendState<>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<true, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(Rect.Min.X, Rect.Min.Y, 0, Rect.Max.X, Rect.Max.Y, 1);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), *parameters);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, 1, 1);
        });
    return depth;
}

void LiberaRenderTargetMeshes::AddMeshPass(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    FRDGTextureRef Target, FRDGTextureRef Depth, FIntRect Rect, FRHIBlendState* Blend, const FLiberaRenderTargetMeshes& Meshes)
{
    const auto* scene = View.Family && View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
    if (!scene || !Meshes.Proxy || !View.bIsViewInfo) return;
    // Static primitives draw their LOD 0 batches (instances come from the GPU Scene); dynamic ones their gathered batches.
    auto batches = TArray<const FMeshBatch*, TInlineAllocator<8>>{};
    if (Meshes.bStaticMeshes)
    {
        if (const auto* info = Meshes.Proxy->GetPrimitiveSceneInfo())
            for (const auto& mesh : info->StaticMeshes)
                if (mesh.LODIndex == 0 && mesh.bUseForMaterial) batches.Add(&mesh);
    }
    batches.Append(Meshes.Batches);
    if (batches.IsEmpty()) return;
    auto* parameters = Graph.AllocParameters<FLiberaRenderTargetMeshPassParameters>();
    parameters->View = View.ViewUniformBuffer;
    parameters->Scene = GetSceneUniformBufferRef(Graph, View);
    parameters->SceneTextures = Inputs.SceneTextures;
    parameters->RenderTargets[0] = FRenderTargetBinding(Target, ERenderTargetLoadAction::ELoad);
    if (Depth)
        parameters->RenderTargets.DepthStencil = FDepthStencilBinding(Depth, ERenderTargetLoadAction::ELoad,
            ERenderTargetLoadAction::ENoAction, FExclusiveDepthStencil::DepthRead_StencilNop);
    const auto* proxy = Meshes.Proxy;
    const auto depthTest = Depth != nullptr;
    AddSimpleMeshPass(Graph, parameters, scene, View, nullptr, RDG_EVENT_NAME("Libera.RenderTarget.Meshes %d", batches.Num()), Rect,
        [&View, &batches, proxy, Blend, depthTest](FDynamicPassMeshDrawListContext* context)
        {
            FMeshProcessor processor(View, context, Blend, depthTest);
            for (const auto* mesh : batches)
            {
                if (!mesh->MaterialRenderProxy) continue;
                mesh->MaterialRenderProxy->UpdateUniformExpressionCacheIfNeeded(View.GetFeatureLevel());
                processor.AddMeshBatch(*mesh, ~0ull, proxy);
            }
            if (!processor.Skipped.IsEmpty()) LogSkipped(proxy, processor.Skipped);
        });
}
