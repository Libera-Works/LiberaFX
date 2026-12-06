#include "LibraGpuEffectRuntime.h"
#include "liberafx/LbCoordinateBasis.h"
#include "liberafx/LbRenderGraph.h"
#include "LibraGpuDeferredRetirement.h"
#include "LibraGpuRibbonApprovalRegistry.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "Gpu/LibraGpuRibbonPlacement.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "LibraProceduralGpu.h"
#include "LibraFluidOutputTexture.h"
#include "TextureResource.h"
#include "UObject/Package.h"

#include "CommonRenderResources.h"
#include "Async/TaskGraphInterfaces.h"
#include "DynamicRHI.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "FXRenderingUtils.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShader.h"
#include "Misc/EngineVersionComparison.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformProperties.h"
#include "MultiGPU.h"
#include "Misc/EngineVersion.h"
#include "LibraGpuEffectAsset.h"
#include "PipelineStateCache.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "PostProcess/PostProcessInputs.h"
#include "SceneTexturesConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphEvent.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHITextureReference.h"
#include "RHIGPUReadback.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UObject/StrongObjectPtr.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "ShaderCompilerCore.h"
#include "liberafx/gpu/LbFluid2D.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include "liberafx/gpu/LbGpuGenerationEpoch.h"
#include "liberafx/gpu/LbGpuVerificationHost.h"
#include "liberafx/gpu/LbGpuVerificationTopology.h"
#include "liberafx/gpu/LbGpuRibbonWire.h"
#include <array>
#include <atomic>
#include <mutex>

static constexpr int32 LibraGpuFlowMapTextureCount = static_cast<int32>(liberafx::gpu::kGpuMaxFlowResources);

#define LIBRA_GPU_FLOWMAP_PARAMETER(Index) SHADER_PARAMETER_TEXTURE(Texture2D, FlowMapTexture##Index)

class FLibraGpuInterpreterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuInterpreterCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuInterpreterCS, FGlobalShader);
    class FTransactionTrace : SHADER_PERMUTATION_BOOL("LIBRA_GPU_TRANSACTION");
    using FPermutationDomain = TShaderPermutationDomain<FTransactionTrace>;

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_ARRAY(FVector4f, FieldMappings, [256])
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LibraParticle>, Particles)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, CustomData)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, Registers)
        // Keep the 64 texture SRV slots available on shader models with a 64-SRV limit.
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, Instructions)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, LibraGpuExecutionTrace)
        SHADER_PARAMETER(uint32, LibraGpuTracePass)
        SHADER_PARAMETER(uint32, LibraGpuTraceCount)
        // W6-1: the effect's World Field bindings (world_field::pack), read by op 54.
        // A UAV: the interpreter's 64 texture SRVs are the SM5 limit.
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LibraWorldFieldData)
        SHADER_PARAMETER(uint32, LibraWorldFieldWordCount)
        LIBRA_GPU_FLOWMAP_PARAMETER(0)
        LIBRA_GPU_FLOWMAP_PARAMETER(1)
        LIBRA_GPU_FLOWMAP_PARAMETER(2)
        LIBRA_GPU_FLOWMAP_PARAMETER(3)
        LIBRA_GPU_FLOWMAP_PARAMETER(4)
        LIBRA_GPU_FLOWMAP_PARAMETER(5)
        LIBRA_GPU_FLOWMAP_PARAMETER(6)
        LIBRA_GPU_FLOWMAP_PARAMETER(7)
        LIBRA_GPU_FLOWMAP_PARAMETER(8)
        LIBRA_GPU_FLOWMAP_PARAMETER(9)
        LIBRA_GPU_FLOWMAP_PARAMETER(10)
        LIBRA_GPU_FLOWMAP_PARAMETER(11)
        LIBRA_GPU_FLOWMAP_PARAMETER(12)
        LIBRA_GPU_FLOWMAP_PARAMETER(13)
        LIBRA_GPU_FLOWMAP_PARAMETER(14)
        LIBRA_GPU_FLOWMAP_PARAMETER(15)
        LIBRA_GPU_FLOWMAP_PARAMETER(16)
        LIBRA_GPU_FLOWMAP_PARAMETER(17)
        LIBRA_GPU_FLOWMAP_PARAMETER(18)
        LIBRA_GPU_FLOWMAP_PARAMETER(19)
        LIBRA_GPU_FLOWMAP_PARAMETER(20)
        LIBRA_GPU_FLOWMAP_PARAMETER(21)
        LIBRA_GPU_FLOWMAP_PARAMETER(22)
        LIBRA_GPU_FLOWMAP_PARAMETER(23)
        LIBRA_GPU_FLOWMAP_PARAMETER(24)
        LIBRA_GPU_FLOWMAP_PARAMETER(25)
        LIBRA_GPU_FLOWMAP_PARAMETER(26)
        LIBRA_GPU_FLOWMAP_PARAMETER(27)
        LIBRA_GPU_FLOWMAP_PARAMETER(28)
        LIBRA_GPU_FLOWMAP_PARAMETER(29)
        LIBRA_GPU_FLOWMAP_PARAMETER(30)
        LIBRA_GPU_FLOWMAP_PARAMETER(31)
        LIBRA_GPU_FLOWMAP_PARAMETER(32)
        LIBRA_GPU_FLOWMAP_PARAMETER(33)
        LIBRA_GPU_FLOWMAP_PARAMETER(34)
        LIBRA_GPU_FLOWMAP_PARAMETER(35)
        LIBRA_GPU_FLOWMAP_PARAMETER(36)
        LIBRA_GPU_FLOWMAP_PARAMETER(37)
        LIBRA_GPU_FLOWMAP_PARAMETER(38)
        LIBRA_GPU_FLOWMAP_PARAMETER(39)
        LIBRA_GPU_FLOWMAP_PARAMETER(40)
        LIBRA_GPU_FLOWMAP_PARAMETER(41)
        LIBRA_GPU_FLOWMAP_PARAMETER(42)
        LIBRA_GPU_FLOWMAP_PARAMETER(43)
        LIBRA_GPU_FLOWMAP_PARAMETER(44)
        LIBRA_GPU_FLOWMAP_PARAMETER(45)
        LIBRA_GPU_FLOWMAP_PARAMETER(46)
        LIBRA_GPU_FLOWMAP_PARAMETER(47)
        LIBRA_GPU_FLOWMAP_PARAMETER(48)
        LIBRA_GPU_FLOWMAP_PARAMETER(49)
        LIBRA_GPU_FLOWMAP_PARAMETER(50)
        LIBRA_GPU_FLOWMAP_PARAMETER(51)
        LIBRA_GPU_FLOWMAP_PARAMETER(52)
        LIBRA_GPU_FLOWMAP_PARAMETER(53)
        LIBRA_GPU_FLOWMAP_PARAMETER(54)
        LIBRA_GPU_FLOWMAP_PARAMETER(55)
        LIBRA_GPU_FLOWMAP_PARAMETER(56)
        LIBRA_GPU_FLOWMAP_PARAMETER(57)
        LIBRA_GPU_FLOWMAP_PARAMETER(58)
        LIBRA_GPU_FLOWMAP_PARAMETER(59)
        LIBRA_GPU_FLOWMAP_PARAMETER(60)
        LIBRA_GPU_FLOWMAP_PARAMETER(61)
        LIBRA_GPU_FLOWMAP_PARAMETER(62)
        LIBRA_GPU_FLOWMAP_PARAMETER(63)
        SHADER_PARAMETER_SAMPLER(SamplerState, FlowMapSampler)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, Count)
        SHADER_PARAMETER(uint32, SpawnStart)
        SHADER_PARAMETER(uint32, SpawnCount)
        SHADER_PARAMETER(float, DeltaTime)
        SHADER_PARAMETER(float, Time)
        SHADER_PARAMETER(uint32, EmitterSeed)
        SHADER_PARAMETER(uint32, FrameIndex)
        SHADER_PARAMETER(FVector3f, EmitterPosition)
        SHADER_PARAMETER_ARRAY(FVector4f, EmitterRows, [4])
        SHADER_PARAMETER(uint32, RegisterCount)
        SHADER_PARAMETER(uint32, InstructionCount)
        SHADER_PARAMETER(uint32, Stage)
        SHADER_PARAMETER(uint32, DefaultAge)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

#undef LIBRA_GPU_FLOWMAP_PARAMETER

#define LIBRA_GPU_BIND_FLOWMAP_TEXTURE(Index) \
    case Index: parameters.FlowMapTexture##Index = texture; break

static void BindFlowMapTexture(FLibraGpuInterpreterCS::FParameters& parameters, int32 textureIndex, FRHITexture* texture)
{
    switch (textureIndex)
    {
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(0);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(1);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(2);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(3);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(4);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(5);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(6);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(7);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(8);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(9);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(10);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(11);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(12);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(13);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(14);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(15);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(16);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(17);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(18);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(19);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(20);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(21);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(22);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(23);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(24);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(25);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(26);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(27);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(28);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(29);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(30);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(31);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(32);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(33);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(34);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(35);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(36);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(37);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(38);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(39);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(40);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(41);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(42);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(43);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(44);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(45);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(46);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(47);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(48);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(49);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(50);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(51);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(52);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(53);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(54);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(55);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(56);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(57);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(58);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(59);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(60);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(61);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(62);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(63);
        default:
        {
            checkNoEntry();
            break;
        }
    }
}

#undef LIBRA_GPU_BIND_FLOWMAP_TEXTURE

IMPLEMENT_GLOBAL_SHADER(FLibraGpuInterpreterCS, "/LibraGpu/Private/LibraGpuInterpreter.usf", "MainCS", SF_Compute);

class FLibraGpuRecordedReceiptCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRecordedReceiptCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRecordedReceiptCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<ReceiptParticle>, SourceParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<ReceiptParticle>, CandidateParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, SourceIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SourceReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, ExecutionTrace)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, CandidateIds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, ExpectedBirths)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Receipt)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, FrameSelector)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, SpawnStart)
        SHADER_PARAMETER(uint32, SpawnCount)
        SHADER_PARAMETER(uint32, ExpectedPasses)
        SHADER_PARAMETER(uint32, Bootstrap)
        SHADER_PARAMETER(uint32, SourceSelector)
        SHADER_PARAMETER(uint32, Phase)
        SHADER_PARAMETER(FUintVector2, Scope)
        SHADER_PARAMETER(FUintVector2, Nonce)
        SHADER_PARAMETER(FUintVector2, SourceNonce)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRecordedReceiptCS, "/LibraGpu/Private/LibraGpuRecordedReceipt.usf", "MainCS", SF_Compute);

#define LIBRA_FLUID_PARAMETERS \
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LibraFluidRead0) \
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LibraFluidRead1) \
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LibraFluidWrite0) \
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LibraFluidWrite1) \
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, LibraFluidOutput) \
    SHADER_PARAMETER(FVector4f, LibraFluidGrid) \
    SHADER_PARAMETER(FVector4f, LibraFluidDomain) \
    SHADER_PARAMETER(FVector4f, LibraFluidSource) \
    SHADER_PARAMETER(FVector4f, LibraFluidForce) \
    SHADER_PARAMETER(FVector4f, LibraFluidColor) \
    SHADER_PARAMETER(FVector4f, LibraFluidModel) \
    SHADER_PARAMETER(FVector4f, LibraFluidReaction) \
    SHADER_PARAMETER_ARRAY(FVector4f, LibraFluidForceNodes, [25])

#define LIBRA_DECLARE_FLUID_SHADER(ClassName) \
class ClassName final : public FGlobalShader \
{ \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, ) \
        LIBRA_FLUID_PARAMETERS \
    END_SHADER_PARAMETER_STRUCT() \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); } \
};

LIBRA_DECLARE_FLUID_SHADER(FLibraFluidClearCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidAdvectVelocityCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidApplyForcesCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidDivergenceCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidJacobiCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidProjectVelocityCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidAdvectDyeCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidPublishCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidRenderDyeCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidInitializeWaterCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidShallowWaterCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidRenderFieldsCS)
LIBRA_DECLARE_FLUID_SHADER(FLibraFluidRenderColorCS)

#undef LIBRA_DECLARE_FLUID_SHADER
#undef LIBRA_FLUID_PARAMETERS

IMPLEMENT_GLOBAL_SHADER(FLibraFluidClearCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidClear", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidAdvectVelocityCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidAdvectVelocity", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidApplyForcesCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidApplyForces", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidDivergenceCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidDivergence", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidJacobiCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidJacobi", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidProjectVelocityCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidProjectVelocity", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidAdvectDyeCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidAdvectDye", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidPublishCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidPublish", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidRenderDyeCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidRenderDye", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidInitializeWaterCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidInitializeWater", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidShallowWaterCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidShallowWater", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidRenderFieldsCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidRenderFields", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidRenderColorCS, "/LibraGpu/Private/LibraFluid2D.usf", "LibraFluidRenderColor", SF_Compute);

class FLibraFluidPlaneVS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraFluidPlaneVS);
    SHADER_USE_PARAMETER_STRUCT(FLibraFluidPlaneVS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FMatrix44f, ViewProjection)
        SHADER_PARAMETER(FMatrix44f, ModelToWorld)
        SHADER_PARAMETER(FVector3f, PreViewTranslation)
        SHADER_PARAMETER(FVector2f, DomainSize)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, VertexFieldOutput)
        SHADER_PARAMETER_SAMPLER(SamplerState, VertexFluidSampler)
        SHADER_PARAMETER(uint32, VSModel)
        SHADER_PARAMETER(FIntPoint, SurfaceCells)
        SHADER_PARAMETER(FVector2f, VSGrid)
        SHADER_PARAMETER(FVector2f, PhysicalDomain)
        SHADER_PARAMETER(float, VSInitialDepth)
        SHADER_PARAMETER(float, VSHeightScale)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FLibraFluidPlanePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraFluidPlanePS);
    SHADER_USE_PARAMETER_STRUCT(FLibraFluidPlanePS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FluidOutput)
        SHADER_PARAMETER_SAMPLER(SamplerState, FluidSampler)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PixelFieldOutput)
        SHADER_PARAMETER(uint32, PSModel)
        SHADER_PARAMETER(float, PSIgnitionTemperature)
        SHADER_PARAMETER(FVector3f, TranslatedCameraPosition)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FLibraFluidPlaneVS, "/LibraGpu/Private/LibraFluid2DDisplay.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLibraFluidPlanePS, "/LibraGpu/Private/LibraFluid2DDisplay.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FLibraFluidPlanePassParameters, )
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraFluidPlaneVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraFluidPlanePS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

class FLibraGpuBillboardVS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuBillboardVS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuBillboardVS, FGlobalShader);
    class FSelected : SHADER_PERMUTATION_BOOL("LIBRA_GPU_SELECTED");
    using FPermutationDomain = TShaderPermutationDomain<FSelected>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LibraParticle>, ParticleData)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectedReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectedSelector)
        SHADER_PARAMETER(uint32, ExpectedSelector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SpriteData)
        SHADER_PARAMETER(uint32, SpriteEnabled)
        SHADER_PARAMETER(FMatrix44f, ViewProjection)
        SHADER_PARAMETER(FVector3f, PreViewTranslation)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, RenderOutputs)
        SHADER_PARAMETER(uint32, RenderStride)
        SHADER_PARAMETER(FUintVector4, RenderSlots)
        SHADER_PARAMETER(uint32, RenderColorSlot)
        SHADER_PARAMETER(FVector4f, EffectToHost0)
        SHADER_PARAMETER(FVector4f, EffectToHost1)
        SHADER_PARAMETER(FVector4f, EffectToHost2)
        SHADER_PARAMETER(float, UnitsPerMetre)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FLibraGpuBillboardPS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuBillboardPS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuBillboardPS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_TEXTURE(Texture2D, BillboardTexture)
        SHADER_PARAMETER(uint32, TextureFlags)
        SHADER_PARAMETER_TEXTURE(Texture2D, PixelProgram)
        SHADER_PARAMETER_TEXTURE(Texture2D, PixelTexture0)
        SHADER_PARAMETER_TEXTURE(Texture2D, PixelTexture1)
        SHADER_PARAMETER_TEXTURE(Texture2D, PixelTexture2)
        SHADER_PARAMETER_TEXTURE(Texture2D, PixelTexture3)
        SHADER_PARAMETER(uint32, PixelCount)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PixelCustomData)
        SHADER_PARAMETER(uint32, PixelCustomStride)
        SHADER_PARAMETER(uint32, PixelOutput)
        SHADER_PARAMETER(float, PixelTime)
        SHADER_PARAMETER(float, PixelEmission)
        SHADER_PARAMETER_SAMPLER(SamplerState, BillboardSampler)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

// Evaluates a GPU renderer's Render Graph (Render-stage register packet) for one view.
class FLibraGpuRenderGraphCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRenderGraphCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRenderGraphCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LibraParticle>, Particles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, Instructions)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, Registers)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, RenderOutputs)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, RegisterCount)
        SHADER_PARAMETER(uint32, InstructionCount)
        SHADER_PARAMETER(uint32, OutputStride)
        SHADER_PARAMETER(float, Time)
        SHADER_PARAMETER(float, SizeScale)
        SHADER_PARAMETER_ARRAY(FVector4f, RenderRows, [8])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRenderGraphCS, "/LibraGpu/Private/LibraGpuRenderGraph.usf", "MainCS", SF_Compute);

/// Per-view inputs of a GPU renderer's Render Graph. View and Draw are row-major
/// column-vector matrices in effect world space; EffectToHost converts the outputs.
struct FLibraGpuRenderView
{
    const FLibraGpuFlowStep* Step = nullptr;
    FMatrix44f View = FMatrix44f::Identity;
    FMatrix44f Draw = FMatrix44f::Identity;
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    float UnitsPerMetre = 1;
    float SizeScale = 1;
    float Time = 0;
};

/// Host camera (Unreal view) to the Render View matrix in effect space: columns Right, Up, Forward, Position.
static FMatrix44f LibraGpuRenderViewMatrix(const FMatrix& inverseView, const FVector& origin,
    const liberafx::CoordinateBasis* basis)
{
    const auto right = inverseView.GetUnitAxis(EAxis::X);
    const auto up = inverseView.GetUnitAxis(EAxis::Y);
    const auto forward = inverseView.GetUnitAxis(EAxis::Z);
    double camera[16]{right.X, up.X, forward.X, origin.X, right.Y, up.Y, forward.Y, origin.Y,
        right.Z, up.Z, forward.Z, origin.Z, 0, 0, 0, 1};
    if (basis)
    {
        // Same conversion as the CPU Render Graph: host camera with Unreal axes (X forward, Y right, Z up).
        const double host[16]{forward.X, right.X, up.X, origin.X, forward.Y, right.Y, up.Y, origin.Y,
            forward.Z, right.Z, up.Z, origin.Z, 0, 0, 0, 1};
        double converted[16]{};
        if (liberafx::renderViewFromHost(*basis, host, converted) == liberafx::Result::Ok)
            FMemory::Memcpy(camera, converted, sizeof(camera));
    }
    auto matrix = FMatrix44f::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[row][column] = float(camera[row * 4 + column]);
    return matrix;
}

/// Default Sprite Render Graph (GpuRenderKernel.DefaultSprite) for the built-in diagnostic draws.
static const FLibraGpuFlowStep& LibraGpuDiagnosticSpriteStep()
{
    static const FLibraGpuFlowStep step = []
    {
        FLibraGpuFlowStep value;
        value.Kind = TEXT("RenderSprite");
        FBase64::Decode(FString(
        TEXT("TEdQSwEAAABAAAAAJgAAACEAAAACAAAAUAAAADAAAAAYgzueqtF0GbMJJcfr9xzRAAAAAAAAAAAAAAAAAAAAAAEAAAAAAAAA////")
        TEXT("////////////BQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAP///////////////wAA")
        TEXT("AAAAAAAA/////wAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAAAIAAAAAAAAA//////////8AAAAAAAAAAP////8A")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABEAAAADAAAAAAAAAP//////////AAAAAAEAAAD/////AAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAARAAAABAAAAAAAAAD//////////wAAAAACAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAADgAAAAUAAAACAAAAAwAAAAQAAAAGAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA")
        TEXT("AAAGAAAA////////////////BgAAABEAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAhAAAABwAAAAYAAAAF")
        TEXT("AAAA/////wAAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAAAgAAAD///////////////8GAAAA")
        TEXT("EgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEAAAAJAAAACAAAAAUAAAD/////AAAAAAAAAAD/////AAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAACgAAAP///////////////wYAAAATAAAA/////wAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAIQAAAAsAAAAKAAAABQAAAP////8AAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAA4AAAAMAAAABwAAAAkAAAALAAAABQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAA")
        TEXT("DQAAAP///////////////wYAAAANAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAAA4AAAANAAAA////")
        TEXT("//////8AAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAPAAAA////////////////BgAAAA4A")
        TEXT("AAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAARAAAAEAAAAA8AAAD//////////wAAAAAAAAAA/////wAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAABEAAAD///////////////8GAAAADwAAAP////8AAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAABEAAAASAAAAEQAAAP//////////AAAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAOAAAAEwAAAA4AAAAQAAAAEgAAAAUAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAABQA")
        TEXT("AAD///////////////8GAAAADQAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABEAAAAVAAAAFAAAAP//////")
        TEXT("////AAAAAAEAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAFgAAAP///////////////wYAAAAOAAAA")
        TEXT("/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAABcAAAAWAAAA//////////8AAAAAAQAAAP////8AAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAYAAAA////////////////BgAAAA8AAAD/////AAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAARAAAAGQAAABgAAAD//////////wAAAAABAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAADgAAABoAAAAVAAAAFwAAABkAAAAFAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAAbAAAA")
        TEXT("////////////////BAAAAAMAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAHAAAAP//////////////")
        TEXT("/wAAAAAVAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0AAAD///////////////8AAAAAAAAAAP//")
        TEXT("//8AAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUAAAAeAAAAHAAAAB0AAAD/////AAAAAAAAAAD/////AAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAAAAHwAAABsAAAAeAAAA/////wQAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAQAAACAAAAD///////////////8GAAAAAgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("ABIAAAD/////DAAAAP//////////BQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASAAAA/////xMA")
        TEXT("AAD//////////wUAAAADAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEgAAAP////8aAAAA//////////8F")
        TEXT("AAAABgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABIAAAD/////HwAAAP//////////BAAAAAkAAAD/////")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASAAAA/////yAAAAD//////////wYAAAALAAAA/////wAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAA")), value.RenderPacket);
        value.RenderStride = 15;
        value.RenderPositionSlot = 0;
        value.RenderRightSlot = 3;
        value.RenderUpSlot = 6;
        value.RenderSizeSlot = 9;
        value.RenderColorSlot = 11;
        return value;
    }();
    return step;
}

/// Diagnostic view whose camera right/up are the given Unreal axes, in Unreal world space.
static FLibraGpuRenderView LibraGpuDiagnosticView(const FVector3f& right, const FVector3f& up, float sizeScale,
    const FMatrix44f& draw = FMatrix44f::Identity, const FLibraGpuFlowStep* step = nullptr)
{
    FLibraGpuRenderView render;
    render.Step = step && !step->RenderPacket.IsEmpty() ? step : &LibraGpuDiagnosticSpriteStep();
    const auto forward = FVector3f::CrossProduct(right, up);
    for (auto row = 0; row < 3; ++row)
    {
        render.View.M[row][0] = right[row];
        render.View.M[row][1] = up[row];
        render.View.M[row][2] = forward[row];
        render.View.M[row][3] = 0;
    }
    render.Draw = draw;
    render.SizeScale = sizeScale;
    return render;
}

IMPLEMENT_GLOBAL_SHADER(FLibraGpuBillboardVS, "/LibraGpu/Private/LibraGpuBillboard.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLibraGpuBillboardPS, "/LibraGpu/Private/LibraGpuBillboard.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuBillboardPassParameters, )
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuBillboardVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuBillboardPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

struct FLibraGpuParticleConsumerLease;
static auto CanSubmitLibraGpuConsumer(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> bool;
static auto LibraGpuSelectedSelector(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> uint32;
static auto RegisterLibraGpuSelectedConsumer(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer,
    const FGPUFenceRHIRef& completion) -> bool;

static void AddLibraGpuBillboardRasterPass(FRDGBuilder &graph, FLibraGpuBillboardPassParameters *parameters,
                                           FIntRect rect, int32 count, ERHIFeatureLevel::Type featureLevel,
                                           const TCHAR *profileName,
                                           ELibraGpuBillboardBlend blend,
                                           const FLibraGpuRenderView &render,
                                           FRDGBufferRef spriteBuffer = nullptr, uint32 spriteParts = 1,
                                           bool spriteEnabled = false,
                                           TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe> consumer = nullptr)
{
    if (spriteEnabled && spriteParts == 0)
    {
        return;
    }
    if (parameters->PS.PixelCount == 0)
    {
        parameters->PS.PixelProgram = parameters->PS.PixelTexture0 = parameters->PS.PixelTexture1 =
            parameters->PS.PixelTexture2 = parameters->PS.PixelTexture3 = GWhiteTexture->TextureRHI;
        parameters->PS.PixelOutput = 0; parameters->PS.PixelTime = 0; parameters->PS.PixelEmission = 1;
    }
    if (!parameters->PS.PixelCustomData)
    {
        const auto zeroCustom = 0.0f;
        auto empty = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyCustom"), 4, 1, &zeroCustom, sizeof(zeroCustom));
        parameters->PS.PixelCustomData = graph.CreateSRV(empty);
        parameters->PS.PixelCustomStride = 0;
    }
    if (!spriteBuffer)
    {
        const auto zero = FVector4f(0, 0, 0, 0);
        spriteBuffer = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptySprite"), 16, 1, &zero, sizeof(zero));
    }
    parameters->VS.SpriteData = graph.CreateSRV(spriteBuffer);
    parameters->VS.SpriteEnabled = spriteEnabled ? 1u : 0u;
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    // The Render Graph decides position, axes, size and colour per view; without it nothing is drawn.
    const auto* step = render.Step;
    if (!step || step->RenderPacket.Num() < 64 || step->RenderStride <= 0 || count <= 0 || !parameters->VS.ParticleData)
    {
        return;
    }
    const auto word = [&](int32 offset)
    {
        return uint32(step->RenderPacket[offset]) | uint32(step->RenderPacket[offset + 1]) << 8 |
            uint32(step->RenderPacket[offset + 2]) << 16 | uint32(step->RenderPacket[offset + 3]) << 24;
    };
    const auto registerCount = word(16);
    const auto instructionCount = word(12);
    if (registerCount == 0 || uint64(count) * registerCount * 16ull > 1024ull * 1024 * 1024)
    {
        return;
    }
    {
        RDG_EVENT_SCOPE(graph, "LibraGpu.RenderGraph");
        auto program = CreateStructuredBuffer(graph, TEXT("LibraGpu.RenderGraphProgram"), 16,
            step->RenderPacket.Num() / 16, step->RenderPacket.GetData(), step->RenderPacket.Num());
        auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * registerCount),
            TEXT("LibraGpu.RenderGraphRegisters"));
        auto outputs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count) * uint32(step->RenderStride)),
            TEXT("LibraGpu.RenderGraphOutputs"));
        AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
        auto evaluate = graph.AllocParameters<FLibraGpuRenderGraphCS::FParameters>();
        evaluate->Particles = parameters->VS.ParticleData;
        evaluate->Instructions = graph.CreateSRV(program);
        evaluate->Registers = graph.CreateUAV(registers);
        evaluate->RenderOutputs = graph.CreateUAV(outputs);
        evaluate->Capacity = uint32(count);
        evaluate->RegisterCount = registerCount;
        evaluate->InstructionCount = instructionCount;
        evaluate->OutputStride = uint32(step->RenderStride);
        evaluate->Time = render.Time;
        evaluate->SizeScale = render.SizeScale;
        for (auto row = 0; row < 4; ++row)
        {
            evaluate->RenderRows[row] = FVector4f(render.View.M[row][0], render.View.M[row][1], render.View.M[row][2], render.View.M[row][3]);
            evaluate->RenderRows[row + 4] = FVector4f(render.Draw.M[row][0], render.Draw.M[row][1], render.Draw.M[row][2], render.Draw.M[row][3]);
        }
        TShaderMapRef<FLibraGpuRenderGraphCS> evaluator(shaderMap);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.RenderGraph", profileName), evaluator, evaluate,
            FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
        parameters->VS.RenderOutputs = graph.CreateSRV(outputs);
    }
    parameters->VS.RenderStride = uint32(step->RenderStride);
    parameters->VS.RenderSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderSizeSlot);
    parameters->VS.RenderColorSlot = uint32(step->RenderColorSlot);
    const auto& host = render.EffectToHost;
    parameters->VS.EffectToHost0 = FVector4f(host.M[0][0], host.M[0][1], host.M[0][2], host.M[0][3]);
    parameters->VS.EffectToHost1 = FVector4f(host.M[1][0], host.M[1][1], host.M[1][2], host.M[1][3]);
    parameters->VS.EffectToHost2 = FVector4f(host.M[2][0], host.M[2][1], host.M[2][2], host.M[2][3]);
    parameters->VS.UnitsPerMetre = render.UnitsPerMetre;
    parameters->VS.ExpectedSelector = LibraGpuSelectedSelector(consumer);
    if (parameters->VS.ExpectedSelector == 0)
    {
        parameters->VS.SelectedReceipt = nullptr;
        parameters->VS.SelectedSelector = nullptr;
    }
    auto permutation = FLibraGpuBillboardVS::FPermutationDomain{};
    permutation.Set<FLibraGpuBillboardVS::FSelected>(parameters->VS.ExpectedSelector != 0);
    TShaderMapRef<FLibraGpuBillboardVS> vertexShader(shaderMap, permutation);
    TShaderMapRef<FLibraGpuBillboardPS> pixelShader(shaderMap);
    const auto completion = parameters->VS.ExpectedSelector != 0 ?
        RHICreateGPUFence(TEXT("LibraGpu.SelectedConsumer")) : FGPUFenceRHIRef{};
    RDG_EVENT_SCOPE(graph, "LibraGpu.Billboards");
    graph.AddPass(
        RDG_EVENT_NAME("%s.Billboards", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, count, blend, spriteParts, consumer, completion](FRHICommandList &commandList)
        {
            // Register only executed passes: a culled RDG pass never writes
            // its fence and must not leave an unwritten retirement dependency.
            if (parameters->VS.ExpectedSelector != 0 && !RegisterLibraGpuSelectedConsumer(consumer, completion))
            {
                return; // Cannot submit a selected consumer without a GPU fence.
            }
            if (consumer && !CanSubmitLibraGpuConsumer(consumer))
            {
                if (completion) commandList.WriteGPUFence(completion);
                return; // Scope closed after acquisition; retain but do not submit.
            }
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = blend == ELibraGpuBillboardBlend::Additive ?
                TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_One, BO_Add, BF_One, BF_One>::GetRHI() :
                TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha,
                    BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), parameters->VS);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), parameters->PS);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, 2 * spriteParts, count);
            if (completion) commandList.WriteGPUFence(completion);
        });
}

struct FLibraFluidSurfaceParameters
{
    uint32 Model = 0;
    FIntPoint Cells = FIntPoint(1, 1);
    FVector2f Grid = FVector2f(128, 128);
    FVector2f Domain = FVector2f(1, 1);
    float InitialDepth = .25f;
    float HeightScale = 1;
    float IgnitionTemperature = .5f;
    FVector3f Camera = FVector3f(0, 0, 200);
    FRDGTextureRef Fields = nullptr;
};

static void AddLibraFluidPlaneRasterPass(FRDGBuilder& graph,
    FLibraFluidPlanePassParameters* parameters, FIntRect rect,
    ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName,
    const FLibraFluidSurfaceParameters* surface = nullptr)
{
    const auto settings = surface ? *surface : FLibraFluidSurfaceParameters{};
    parameters->VS.VertexFieldOutput = settings.Fields ? settings.Fields : parameters->PS.FluidOutput;
    parameters->VS.VertexFluidSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->VS.VSModel = settings.Model; parameters->VS.SurfaceCells = settings.Cells;
    parameters->VS.VSGrid = settings.Grid; parameters->VS.PhysicalDomain = settings.Domain;
    parameters->VS.VSInitialDepth = settings.InitialDepth; parameters->VS.VSHeightScale = settings.HeightScale;
    parameters->PS.PixelFieldOutput = settings.Fields ? settings.Fields : parameters->PS.FluidOutput;
    parameters->PS.PSModel = settings.Model; parameters->PS.PSIgnitionTemperature = settings.IgnitionTemperature;
    parameters->PS.TranslatedCameraPosition = settings.Camera;
    const auto triangles = static_cast<uint32>(settings.Cells.X * settings.Cells.Y * 2);
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<FLibraFluidPlaneVS> vertexShader(shaderMap);
    TShaderMapRef<FLibraFluidPlanePS> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.FluidPlane", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, triangles](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            // RenderDye is premultiplied; preserve its already-multiplied RGB.
            pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
                BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), parameters->VS);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), parameters->PS);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, triangles, 1);
        });
}

#include "LibraGpuOrderedRibbon.inc"
#include "LibraGpuRibbonMaterial.inc"
// Unconnected prototype: physical capture does not follow texture streaming.
// Never compile it into playback-only builds or install it in cooked Begin.
#if WITH_DEV_AUTOMATION_TESTS
#include "LibraGpuRibbonMaterialBindings.inc"
#endif
#include "LibraGpuRibbonPreviewShaders.inc"
#include "LibraGpuTopology.inc"
#include "LibraGpuFieldReadback.inc"

namespace
{
uint32 ComponentPacketWord(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
        uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}

struct FLibraGpuFrame
{
    uint32 SpawnStart = 0;
    uint32 SpawnCount = 0;
    uint32 Seed = 0;
    uint32 Frame = 0;
    float Delta = 0;
    float Time = 0;
    FVector3f Position = FVector3f::ZeroVector;
    FMatrix44f EmitterTransform = FMatrix44f::Identity;
    TSharedPtr<const TArray<uint32>, ESPMode::ThreadSafe> WorldFields;
};

static bool IsFiniteAffineDrawTransform(const FMatrix44f& matrix)
{
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column)
            if (!FMath::IsFinite(matrix.M[row][column])) return false;
    return FMath::Abs(matrix.M[3][0]) <= 1e-5f && FMath::Abs(matrix.M[3][1]) <= 1e-5f &&
        FMath::Abs(matrix.M[3][2]) <= 1e-5f && FMath::Abs(matrix.M[3][3] - 1) <= 1e-5f;
}

static FMatrix44f RelativeToEmitter(const FMatrix44f& authored, const FVector3f& emitterPosition)
{
    auto result = authored;
    for (auto row = 0; row < 3; ++row)
        result.M[row][3] -= result.M[row][0] * emitterPosition.X +
            result.M[row][1] * emitterPosition.Y + result.M[row][2] * emitterPosition.Z;
    return result;
}

static bool TransformGpuBounds(const FBox& source, const FMatrix44f& matrix, FBox& result)
{
    if (!source.IsValid || !IsFiniteAffineDrawTransform(matrix)) return false;
    result = FBox(ForceInit);
    for (auto corner = 0; corner < 8; ++corner)
    {
        auto point = FVector3f(
            (corner & 1) == 0 ? source.Min.X : source.Max.X,
            (corner & 2) == 0 ? source.Min.Y : source.Max.Y,
            (corner & 4) == 0 ? source.Min.Z : source.Max.Z);
        auto transformed = FVector3f(
            matrix.M[0][0] * point.X + matrix.M[0][1] * point.Y + matrix.M[0][2] * point.Z + matrix.M[0][3],
            matrix.M[1][0] * point.X + matrix.M[1][1] * point.Y + matrix.M[1][2] * point.Z + matrix.M[1][3],
            matrix.M[2][0] * point.X + matrix.M[2][1] * point.Y + matrix.M[2][2] * point.Z + matrix.M[2][3]);
        if (!FMath::IsFinite(transformed.X) || !FMath::IsFinite(transformed.Y) ||
            !FMath::IsFinite(transformed.Z)) return false;
        result += FVector(transformed);
    }
    return result.IsValid != 0;
}

struct FLibraGpuRenderTexture
{
    bool bBuiltinWhite = false;
    FTextureReferenceRHIRef Reference;
    // Consumers retain their producer through queued rendering work. Producers
    // never retain consumers, so this cannot form a scope ownership cycle.
    TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe> GeneratedOwner;
    bool bGenerated = false;
    bool bGeneratedFields = false;
    bool bGeneratedStraight = false;

    FRHITexture* GetTexture() const;
};
}

struct FLibraGpuFluid2DConfiguration
{
    liberafx::gpu::Fluid2DSettings Settings;
    float SizeScale = 100;
    FMatrix44f LocalToWorld = FMatrix44f::Identity;
    bool bVisible = true;
    bool bAutomaticPlane = true;
    bool bRequiresInvertibleMapping = false;
};

template<typename Shader>
static void AddLibraFluidComputePass(FRDGBuilder& graph,
    const TShaderMapRef<Shader>& shader, const liberafx::gpu::Fluid2DDispatch& dispatch,
    const liberafx::gpu::Fluid2DUniforms& uniforms,
    const TArray<FRDGBufferRef>& fields, FRDGTextureRef output,
    uint32 width, uint32 height, const TCHAR* eventName)
{
    auto parameters = graph.AllocParameters<typename Shader::FParameters>();
    if (dispatch.read0 != liberafx::gpu::Fluid2DField::None)
        parameters->LibraFluidRead0 = graph.CreateSRV(fields[static_cast<int32>(dispatch.read0)]);
    if (dispatch.read1 != liberafx::gpu::Fluid2DField::None)
        parameters->LibraFluidRead1 = graph.CreateSRV(fields[static_cast<int32>(dispatch.read1)]);
    if (dispatch.write0 != liberafx::gpu::Fluid2DField::None)
        parameters->LibraFluidWrite0 = graph.CreateUAV(fields[static_cast<int32>(dispatch.write0)]);
    if (dispatch.write1 != liberafx::gpu::Fluid2DField::None)
        parameters->LibraFluidWrite1 = graph.CreateUAV(fields[static_cast<int32>(dispatch.write1)]);
    if (dispatch.pass == liberafx::gpu::Fluid2DPass::RenderDye ||
        dispatch.pass == liberafx::gpu::Fluid2DPass::RenderFields ||
        dispatch.pass == liberafx::gpu::Fluid2DPass::RenderColor)
    {
        parameters->LibraFluidOutput = graph.CreateUAV(output);
    }
    parameters->LibraFluidGrid = FVector4f(uniforms.grid[0], uniforms.grid[1], uniforms.grid[2], uniforms.grid[3]);
    parameters->LibraFluidDomain = FVector4f(uniforms.domain[0], uniforms.domain[1], uniforms.domain[2], uniforms.domain[3]);
    parameters->LibraFluidSource = FVector4f(uniforms.source[0], uniforms.source[1], uniforms.source[2], uniforms.source[3]);
    parameters->LibraFluidForce = FVector4f(uniforms.force[0], uniforms.force[1], uniforms.force[2], uniforms.force[3]);
    parameters->LibraFluidColor = FVector4f(uniforms.color[0], uniforms.color[1], uniforms.color[2], uniforms.color[3]);
    parameters->LibraFluidModel = FVector4f(uniforms.model[0], uniforms.model[1], uniforms.model[2], uniforms.model[3]);
    parameters->LibraFluidReaction = FVector4f(uniforms.reaction[0], uniforms.reaction[1], uniforms.reaction[2], uniforms.reaction[3]);
    for (auto index = 0; index < 25; ++index)
    {
        const auto& value = uniforms.forceNodes[index];
        parameters->LibraFluidForceNodes[index] = FVector4f(value[0], value[1], value[2], value[3]);
    }
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s", eventName), shader, parameters,
        FIntVector(FMath::DivideAndRoundUp(width, 8u), FMath::DivideAndRoundUp(height, 8u), 1));
}

struct FLibraGpuPixelMaterial
{
    FTextureReferenceRHIRef PixelProgram, PixelTextures[4];
    uint32 PixelCount = 0, PixelOutput = 0;
    float PixelTime = 0, PixelEmission = 1;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRecordedFenceParameters, )
    RDG_BUFFER_ACCESS(Particles, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(CustomData, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Registers, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(Guard, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(RibbonIndices, ERHIAccess::SRVCompute)
    RDG_BUFFER_ACCESS(RibbonDrawArgs, ERHIAccess::SRVCompute)
END_SHADER_PARAMETER_STRUCT()

// Existing single-generation payload. RDG consumers acquire this owner once,
// then register all payload resources from it. No slot reuse/selector yet.
static void RetireRecordedParticleBuffers(TArray<TRefCountPtr<FRDGPooledBuffer>> buffers,
    TArray<FGPUFenceRHIRef> consumers = {}, liberafx::gpu::VerificationHostFrame::Frame host = {},
    std::shared_ptr<void> physicalBudget = {}, std::shared_ptr<void> materialLifetime = {})
{
    if (physicalBudget || materialLifetime)
    {
        // Continuous private Ribbon path: bounded, asynchronous whole-cohort
        // retirement. No per-generation GPU flush, sleep or render-thread wait.
        LibraGpuPrivate::enqueueRetirement(MoveTemp(buffers),MoveTemp(consumers),
            std::move(host),std::move(physicalBudget),std::move(materialLifetime));
        return;
    }
    auto retire = [buffers = MoveTemp(buffers), consumers = MoveTemp(consumers), host = std::move(host),
        physicalBudget=std::move(physicalBudget)](FRHICommandListImmediate& commands) mutable
    {
        const auto fence = RHICreateGPUFence(TEXT("LibraGpu.LastRecordedConsumer"));
        if (fence)
        {
            commands.WriteGPUFence(fence);
            commands.SubmitCommandsAndFlushGPU();
            commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            const auto deadline = FPlatformTime::Seconds() + 5.0;
            const auto completed = [&]()
            {
                if (!fence->Poll()) return false;
                for (const auto& consumer : consumers)
                {
                    if (!consumer || !consumer->Poll()) return false;
                }
                return true;
            };
            while (!completed() && FPlatformTime::Seconds() < deadline)
            {
                FPlatformProcess::SleepNoStats(0.001f);
            }
            if (completed())
            {
                buffers.Reset(); // GPU completion, not RHI-thread flush alone.
                host.reset(); // Same cohort's immutable portable CPU state.
                physicalBudget.reset(); // Admission returns ONLY after final GPU completion.
                return;
            }
        }
        // No callback into an expired State/module owner. Intentionally retain
        // failed retirements until process teardown, never recycle them.
        static auto* quarantine = new TArray<TArray<TRefCountPtr<FRDGPooledBuffer>>>();
        static auto* quarantinedFences = new TArray<TArray<FGPUFenceRHIRef>>();
        static auto* quarantinedHosts = new TArray<liberafx::gpu::VerificationHostFrame::Frame>();
        static auto* quarantinedBudgets = new TArray<std::shared_ptr<void>>();
        quarantine->Add(MoveTemp(buffers));
        quarantinedFences->Add(MoveTemp(consumers));
        quarantinedHosts->Add(std::move(host));
        quarantinedBudgets->Add(std::move(physicalBudget));
        UE_LOG(LogTemp, Error, TEXT("Libra GPU private retirement fence failed/timed out; buffers quarantined."));
    };
    // Never block from an RDG pass destructor: its parallel command list may
    // still need the current render command to finish before submission.
    // ENQUEUE_RENDER_COMMAND can execute inline when already on RT.
    FFunctionGraphTask::CreateAndDispatchWhenReady(
        [retire = MoveTemp(retire)]() mutable
        {
            retire(FRHICommandListExecutor::GetImmediateCommandList());
        }, TStatId(), nullptr, ENamedThreads::GetRenderThread());
}

// One immutable upload, shared only along an admitted source-generation chain.
// Each physical owner also retains Buffer in its own fence-retirement cohort.
struct FLibraGpuRibbonWidthKeyUpload final
{
    FLibraGpuRibbonWidthKeyUpload(const TArray<float>& values, TRefCountPtr<FRDGPooledBuffer> buffer)
        : Values(values), Buffer(MoveTemp(buffer))
    {
    }
    bool matches(const TArray<float>& values) const
    {
        // Compare packed bytes, not float equality: do not silently reuse a
        // different authored payload. At most 256 floats (1 KiB), no allocation.
        return Values.Num() == values.Num() && (Values.IsEmpty() ||
            FMemory::Memcmp(Values.GetData(), values.GetData(), Values.Num() * sizeof(float)) == 0);
    }
    const TArray<float> Values;
    const TRefCountPtr<FRDGPooledBuffer> Buffer;
};

#include "LibraGpuRibbonIndexedDraw.inc"

struct FLibraGpuParticleResources
{
    explicit FLibraGpuParticleResources(std::shared_ptr<liberafx::gpu::GenerationEpoch> scopeEpoch,
        liberafx::gpu::GenerationTicket sourceTicket = {})
        : ScopeEpoch(MoveTemp(scopeEpoch)), SourceTicket(MoveTemp(sourceTicket))
    {
    }
    void RetirePhysical() const
    {
        // Admission closes before the final CPU lease. Buffer destruction and
        // its GPU fence remain deferred until the last physical owner drops.
        Epoch->close();
    }
    ~FLibraGpuParticleResources()
    {
        RetirePhysical(); // Must NOT revoke the shared scope.
        if (ParticleReceipt || bStrictRetirement)
        {
            auto retired = TArray<TRefCountPtr<FRDGPooledBuffer>>{
                MoveTemp(Particles), MoveTemp(CustomData), MoveTemp(Registers),
                MoveTemp(ExecutionTrace), MoveTemp(IdentityIds), MoveTemp(ExpectedBirths), MoveTemp(ParticleReceipt),
                MoveTemp(FrameSelector)};
            retired.Add(MoveTemp(RibbonLinks)); retired.Add(MoveTemp(RibbonMetrics));
            retired.Add(MoveTemp(RibbonTopologyState));
            retired.Add(MoveTemp(RibbonVertices)); retired.Add(MoveTemp(RibbonState));
            retired.Add(MoveTemp(RibbonGuard));
            retired.Add(MoveTemp(RibbonIndices)); retired.Add(MoveTemp(RibbonDrawArgs));
            retired.Add(MoveTemp(RibbonTrailMeta)); retired.Add(MoveTemp(RibbonTrailSamples));
            if (RibbonWidthKeyUpload)
            {
                // Copy a ref, NOT a move out of the shared immutable upload.
                // No ancestor/descendant may release another cohort's GPU read.
                retired.Add(RibbonWidthKeyUpload->Buffer);
            }
            retired.Append(MoveTemp(RecordedPrograms));
            RetireRecordedParticleBuffers(MoveTemp(retired), MoveTemp(ConsumerFences), std::move(VerificationHost),
                std::move(PhysicalBudget),std::move(MaterialLifetime));
        }
    }
    FLibraGpuParticleResources(const FLibraGpuParticleResources&) = delete;
    auto operator=(const FLibraGpuParticleResources&) -> FLibraGpuParticleResources& = delete;
    TRefCountPtr<FRDGPooledBuffer> Particles;
    TRefCountPtr<FRDGPooledBuffer> CustomData;
    TRefCountPtr<FRDGPooledBuffer> Registers;
    TRefCountPtr<FRDGPooledBuffer> ExecutionTrace;
    TRefCountPtr<FRDGPooledBuffer> IdentityIds, ExpectedBirths, ParticleReceipt, FrameSelector;
    TRefCountPtr<FRDGPooledBuffer> RibbonLinks, RibbonMetrics, RibbonVertices, RibbonState;
    // Chain/Trail topology is independent of renderer layout. Retained in the same
    // physical cohort until every producer/source/consumer fence has completed.
    TRefCountPtr<FRDGPooledBuffer> RibbonTopologyState;
    uint32 RibbonPlanes = 1; // Immutable generation metadata, never read back.
    uint32 RibbonProfile = 0;
    uint32 RibbonTrailPoints = 0;
    FGuid TopologyId, SpriteRendererId; // Immutable private renderer binding.
    TRefCountPtr<FRDGPooledBuffer> RibbonTrailMeta, RibbonTrailSamples;
    std::shared_ptr<const FLibraGpuRibbonWidthKeyUpload> RibbonWidthKeyUpload;
    TRefCountPtr<FRDGPooledBuffer> RibbonGuard;
    // Index data is immutable and shared along the source chain; each owner
    // retains its own ref through ALL its producer/source/consumer fences.
    TRefCountPtr<FRDGPooledBuffer> RibbonIndices, RibbonDrawArgs;
    bool bBuildRibbon = false;
    // Shared immutable input refs, retained even if recording later aborts.
    TArray<TRefCountPtr<FRDGPooledBuffer>> RecordedPrograms;
    liberafx::gpu::VerificationHostFrame::Frame VerificationHost;
    std::shared_ptr<void> PhysicalBudget;
    std::shared_ptr<void> MaterialLifetime;
    uint64 RecordedScope = 0, RecordedNonce = 0;
    uint32 RecordedSourceSelector = 2;
    float RecordedRibbonTime = 0; // Frozen width/wave intent, never a view clock.
    uint32 ExecutionPasses = 0;
    // This token belongs to the logical scope, not this physical payload. A
    // descendant keeps it alive after its source payload/state has retired.
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> Epoch = std::make_shared<liberafx::gpu::GenerationEpoch>();
    // Scope revision used to record this candidate; never a source-owner Epoch.
    const liberafx::gpu::GenerationTicket SourceTicket;
    bool bWriteSealed = false;
    bool bStrictRetirement = false;
    mutable std::mutex ConsumerMutex;
    mutable TArray<FGPUFenceRHIRef> ConsumerFences;
    auto RegisterConsumer(const FGPUFenceRHIRef& fence) const -> bool
    {
        const auto lock = std::lock_guard<std::mutex>(ConsumerMutex);
        ConsumerFences.RemoveAll([](const FGPUFenceRHIRef& completed)
        {
            return completed && completed->Poll();
        });
        if (ConsumerFences.Num() >= 1024)
        {
            UE_LOG(LogTemp, Error, TEXT("Libra GPU selected consumer fence budget exhausted; draw rejected."));
            return false;
        }
        // A missing/unwritten fence deliberately prevents retirement.
        ConsumerFences.Add(fence);
        return bool(fence);
    }
};

// Const physical owner retained until the RDG consumer finishes CPU recording.
// RDG/RHI retention is still required afterwards; shared ownership is NOT a fence.
struct FLibraGpuParticleConsumerLease final
{
    explicit FLibraGpuParticleConsumerLease(TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> owner,
        liberafx::gpu::GenerationTicket selected = {}, uint32 selector = 0)
        : Owner(owner), Ticket(liberafx::gpu::captureGeneration(owner->Epoch)),
          ScopeTicket(owner->SourceTicket.origin ? owner->SourceTicket : liberafx::gpu::captureGeneration(owner->ScopeEpoch)),
          SelectedTicket(MoveTemp(selected)), Selector(selector)
    {
    }
    TSharedRef<const FLibraGpuParticleResources, ESPMode::ThreadSafe> Owner;
    liberafx::gpu::GenerationTicket Ticket;
    liberafx::gpu::GenerationTicket ScopeTicket;
    const liberafx::gpu::GenerationTicket SelectedTicket;
    const uint32 Selector;
    auto IsCurrent() const -> bool
    {
        return Ticket.isCurrent() && ScopeTicket.origin == Owner->ScopeEpoch && ScopeTicket.isCurrent();
    }
    auto IsImmutable() const -> bool
    {
        return Owner->bWriteSealed;
    }
    auto CanSubmit() const -> bool
    {
        if (Selector != 0)
        {
            return IsCurrent() && IsImmutable() && SelectedTicket.isCurrent();
        }
        // GT may already be scheduling N+1 while RT records frame N. A normal
        // mutable draw is NOT an immutable generation lease: revision changes
        // cannot drop it. Terminal stop/physical close still prevents new work.
        return !Owner->bWriteSealed && !Owner->ParticleReceipt && !Owner->SourceTicket.origin &&
            Ticket.origin && Ticket.origin->value() != 0 &&
            ScopeTicket.origin == Owner->ScopeEpoch && ScopeTicket.origin && ScopeTicket.origin->value() != 0;
    }
    // Legacy rendering/readback share one acquisition boundary. Recorded
    // candidates remain private until a real completion/receipt commit exists.
    static auto AcquireLegacy(TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> owner)
        -> TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>
    {
        if (owner->bWriteSealed || owner->ParticleReceipt || owner->SourceTicket.origin)
        {
            return nullptr;
        }
        const auto lease = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(owner);
        if (!lease->CanSubmit()) return nullptr;
        return lease;
    }
    // Recording lease only: immutability is NOT proof of receipt status Ready
    // or GPU completion. Never use this to publish a candidate.
    static auto AcquireImmutable(TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> owner)
        -> TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>
    {
        if (!owner->bWriteSealed || owner->SourceTicket.origin != owner->ScopeEpoch ||
            !owner->SourceTicket.isCurrent() ||
            !liberafx::gpu::captureGeneration(owner->Epoch).isCurrent())
        {
            return nullptr;
        }
        return MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(owner);
    }
};

// Immutable selected cohort. std::atomic shared_ptr operations are the GT/RT
// publication boundary; TSharedPtr's reference counting is not that boundary.
struct FLibraGpuSelectedFrame final
{
    liberafx::gpu::VerificationHostFrame::Frame Host;
    liberafx::gpu::VerificationTopologyFrame::Frame Topology;
    TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> Owner;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> Admission =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    liberafx::gpu::GenerationTicket Scope;
    std::array<uint32, 9> Receipt{};
    std::array<uint32, 9> RequiredReceipt{};
    uint32 Selector = 0, Cursor = 0, Frame = 0, PendingBurst = 0;
    double Elapsed = 0, Remainder = 0;
    FLibraGpuFrame Inputs;
    double InputRate = 0;
    uint32 InputBurst = 0;
    bool bDynamicInputRate = false;
    bool bGpuRibbon = false;
    explicit FLibraGpuSelectedFrame(TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> owner)
        : Owner(owner), Scope(liberafx::gpu::captureGeneration(owner->ScopeEpoch)) {}
};

static auto CanSubmitLibraGpuConsumer(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> bool
{
    return consumer && consumer->CanSubmit();
}

static auto LibraGpuSelectedSelector(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer) -> uint32
{
    return consumer ? consumer->Selector : 0u;
}

static auto RegisterLibraGpuSelectedConsumer(
    const TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>& consumer,
    const FGPUFenceRHIRef& completion) -> bool
{
    return consumer && consumer->Selector != 0 && consumer->Owner->RegisterConsumer(completion);
}

static auto LibraGpuRibbonPhysicalLive() -> std::shared_ptr<std::atomic<uint32>>
{
    static const auto live=std::make_shared<std::atomic<uint32>>(0);
    return live; // Backend-wide: reset/new effect cannot bypass quarantined capacity.
}

// Common wire/policy remains portable; this is the UE scheduling adapter only.
struct FLibraGpuRibbonPlaybackControl final
{
    // GT-only RECORDED frontier, never a GPU acceptance/CPU Host clock.
    double Time=0, Remainder=0;
    uint32 Cursor=0, Frame=0;
    std::atomic<uint32> InFlight{0}, Failure{0};
    std::atomic<bool> MaterialReady{false};
    std::atomic<bool> Visible{true}; // GT snapshot; RT never dereferences owner.
    FSceneInterface* TargetScene = nullptr;
    TWeakObjectPtr<AActor> TargetOwner; // Set/read on GT only, never RT dereferenced.
    FIntVector TargetWorldOrigin = FIntVector::ZeroValue; // World rebase is unsupported.
    FVector3f EmitterPosition = FVector3f::ZeroVector; // GT-owned input snapshot.
    FMatrix44f EmitterRows = FMatrix44f::Identity; // Never a presentation transform.
    bool bHasEmitterInputs = false; // False preserves the standalone actor default.
    std::shared_ptr<std::atomic<uint32>> PhysicalLive=LibraGpuRibbonPhysicalLive();
    std::shared_ptr<liberafx::gpu::GenerationEpoch> Admission=
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    // RT-only descriptor transport. GPU Guard selects visibility.
    TSharedPtr<FLibraGpuParticleResources,ESPMode::ThreadSafe> Source;
    uint32 RecordedFrame=0;
    std::shared_ptr<FLibraGpuRibbonMaterialScope> Material;
    std::shared_ptr<FLibraGpuRibbonPreviewScope> Preview;
    TWeakObjectPtr<UObject> PreviewSource, PreviewProject, PreviewAuthority; // GT only.
    void RefreshVisibilityOnGameThread()
    {
        check(IsInGameThread());
        const auto owner = TargetOwner.Get();
        const auto root = owner ? owner->GetRootComponent() : nullptr;
        Visible.store(IsValid(owner) && !owner->IsHidden() &&
            (!root || (root->IsVisible() && !root->bHiddenInGame)));
    }
};

struct FLibraGpuState : FLibraGpuPixelMaterial
{
    FLibraGpuState() = default;
    FLibraGpuState(const FLibraGpuState&) = delete;
    auto operator=(const FLibraGpuState&) -> FLibraGpuState& = delete;
    // Enabled only by the private automation friend. No public playback toggle.
    std::atomic<bool> PrivateSelection{false};
    std::shared_ptr<const FLibraGpuSelectedFrame> Selected;
    std::atomic<bool> PrivateGpuRibbonPlayback{false};
    std::shared_ptr<FLibraGpuRibbonPlaybackControl> GpuRibbonPlayback;
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> SelectionInputs =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    TMap<FString, FLibraGpuPixelMaterial> RendererMaterials;
    int32 Capacity = 0;
    uint32 RibbonPlanes = 1;
    FGuid SharedTopologyId, SharedSpriteRendererId;
    uint32 RibbonProfile = 0;
    uint32 RibbonTrailPoints = 0;
    float RibbonTrailMinDistance = 0;
    TArray<float> RibbonWidthKeys;
    float RibbonWidthScale = 1;
    uint32 RibbonWidthWaveEnabled = 0;
    FVector4f RibbonWidthWave = FVector4f(0,0,0,0);
    FString ProfileName;
    uint32 MaximumRegisters = 0;
    uint32 CustomFloatStride = 0;
    // Constructed once, never reassigned. GT cancellation must not read the
    // render-thread-selected ParticleResources (future adoption can replace it).
    const std::shared_ptr<liberafx::gpu::GenerationEpoch> ScopeEpoch =
        std::make_shared<liberafx::gpu::GenerationEpoch>();
    TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> ParticleResources =
        MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch);
    TArray<FLibraGpuKernelPacket> Kernels;
    TArray<FLibraGpuFlowStep> Flow;
    TArray<FLibraGpuRenderTexture> Textures;
    // W6-2: Ribbon Draws of this program's particles, built on the GPU after each step.
    TArray<FLibraGpuTopology> Topologies;
    // W6-3: World Field source through GPU readback; null when the program is not one.
    TUniquePtr<FLibraGpuFieldReadback> FieldReadback;
    bool bCanonicalSimulation = false;
    FMatrix44f DrawTransform = FMatrix44f::Identity;
    // Effect world space for Render Graphs. Without a basis (standalone use) effect space is Unreal world space.
    bool bHasRenderBasis = false;
    liberafx::CoordinateBasis RenderBasis{};
    FMatrix44f EffectToHost = FMatrix44f::Identity;
    float UnitsPerMetre = 1;
    FLibraGpuRenderView RenderView(const FSceneView& view, const FLibraGpuFlowStep& step) const
    {
        FLibraGpuRenderView render;
        render.Step = &step;
        render.View = LibraGpuRenderViewMatrix(view.ViewMatrices.GetInvViewMatrix(), view.ViewMatrices.GetViewOrigin(),
            bHasRenderBasis ? &RenderBasis : nullptr);
        render.Draw = EffectToHost.Inverse() * DrawTransform;
        render.EffectToHost = EffectToHost;
        render.UnitsPerMetre = UnitsPerMetre;
        render.SizeScale = step.SizeScale;
        render.Time = view.Family ? float(view.Family->Time.GetWorldTimeSeconds()) : 0.0f;
        return render;
    }
    TMap<FString, TRefCountPtr<FRDGPooledBuffer>> SpriteBuffers;
    FRDGBufferRef SpriteBuffer(FRDGBuilder &graph, const FLibraGpuFlowStep &step)
    {
        if (!step.bSpriteAnimation || step.SpriteValues.IsEmpty())
        {
            return nullptr;
        }
        auto &stored = SpriteBuffers.FindOrAdd(step.Id);
        if (!stored)
        {
            auto data = CreateStructuredBuffer(graph, TEXT("LibraGpu.SpriteTimeline"), 16, step.SpriteValues.Num() / 4,
                                               step.SpriteValues.GetData(), step.SpriteValues.Num() * sizeof(float));
            stored = graph.ConvertToExternalBuffer(data);
        }
        return graph.RegisterExternalBuffer(stored);
    }
    TArray<TRefCountPtr<FRDGPooledBuffer>> Programs;
    bool bFluid2D = false;
    liberafx::gpu::Fluid2DSettings FluidSettings;
    float FluidSizeScale = 100;
    FMatrix44f FluidLocalToWorld = FMatrix44f::Identity;
    bool bFluidVisible = true;
    double FluidDiscardedDelta = 0;
    TArray<TRefCountPtr<FRDGPooledBuffer>> FluidFields;
    TRefCountPtr<IPooledRenderTarget> FluidOutput;
    TRefCountPtr<IPooledRenderTarget> FluidFieldOutput;
    TRefCountPtr<IPooledRenderTarget> FluidColorOutput;
    double FluidSimulationTime = 0;
#if WITH_DEV_AUTOMATION_TESTS
    TArray<uint8> TestInitialParticles;
    uint32 TestTraceFirstOrdinal = 0;
#endif

    void DispatchFluid(FRHICommandListImmediate& commandList, double delta)
    {
        using namespace liberafx::gpu;
        auto frame = Fluid2DFrame{};

        if (!makeFluid2DFrame(FluidSettings, delta, frame)) return;
        FluidDiscardedDelta += frame.discardedDelta;
        FRDGBuilder graph(commandList);
        auto fields = TArray<FRDGBufferRef>{};
        auto output = FRDGTextureRef{};
        auto firstUse = FluidFields.Num() != 7 || !FluidFields.IsValidIndex(0) || !FluidFields[0];
        if (firstUse)
        {
            FluidFields.SetNum(7);
            fields.SetNum(7);
            const auto cellCount = FluidSettings.width * FluidSettings.height;
            for (auto index = 0; index < FluidFields.Num(); ++index)
            {
                fields[index] = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(
                    sizeof(FVector4f), cellCount), *FString::Printf(TEXT("LibraFluid.Field%d"), index));
                AddClearUAVPass(graph, graph.CreateUAV(fields[index]), 0);
                FluidFields[index] = graph.ConvertToExternalBuffer(fields[index]);
            }
            auto textureDescription = FRDGTextureDesc::Create2D(
                FIntPoint(FluidSettings.width, FluidSettings.height), PF_FloatRGBA,
                FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource);
            output = graph.CreateTexture(textureDescription, TEXT("LibraFluid.DyeOutput"));
            AddClearUAVPass(graph, graph.CreateUAV(output), FLinearColor::Transparent);
        }
        else
        {
            fields.SetNum(7);
            for (auto index = 0; index < fields.Num(); ++index)
                fields[index] = graph.RegisterExternalBuffer(FluidFields[index]);
            if (FluidOutput) output = graph.RegisterExternalTexture(FluidOutput.GetReference());
        }
        if (!output)
        {
            auto textureDescription = FRDGTextureDesc::Create2D(
                FIntPoint(FluidSettings.width, FluidSettings.height), PF_FloatRGBA,
                FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource);
            output = graph.CreateTexture(textureDescription, TEXT("LibraFluid.DyeOutput"));
            AddClearUAVPass(graph, graph.CreateUAV(output), FLinearColor::Transparent);
        }
        auto fieldOutput = FluidFieldOutput ? graph.RegisterExternalTexture(FluidFieldOutput.GetReference()) :
            graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(FluidSettings.width, FluidSettings.height),
                PF_A32B32G32R32F, FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource), TEXT("LibraFluid.FieldOutput"));
        auto colorOutput = FluidColorOutput ? graph.RegisterExternalTexture(FluidColorOutput.GetReference()) :
            graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(FluidSettings.width, FluidSettings.height),
                PF_FloatRGBA, FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource), TEXT("LibraFluid.ColorOutput"));
        if (!FluidFieldOutput) AddClearUAVPass(graph, graph.CreateUAV(fieldOutput), FLinearColor::Transparent);
        if (!FluidColorOutput) AddClearUAVPass(graph, graph.CreateUAV(colorOutput), FLinearColor::Transparent);

        auto plan = Fluid2DPlan{};
        if (!makeFluid2DPlan(FluidSettings, plan)) return;
        TShaderMapRef<FLibraFluidClearCS> clearShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidAdvectVelocityCS> advectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidApplyForcesCS> applyForcesShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidDivergenceCS> divergenceShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidJacobiCS> jacobiShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidProjectVelocityCS> projectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidAdvectDyeCS> advectDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidPublishCS> publishShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidRenderDyeCS> renderDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidInitializeWaterCS> initializeWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidShallowWaterCS> shallowWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidRenderFieldsCS> renderFieldsShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        TShaderMapRef<FLibraFluidRenderColorCS> renderColorShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        if (firstUse && (FluidSettings.model == 1 || FluidSettings.model == 2))
        {
            const auto uniforms = makeFluid2DUniforms(FluidSettings, 0);
            const auto initialize = Fluid2DDispatch{Fluid2DPass::InitializeWater, Fluid2DField::None,
                Fluid2DField::None, Fluid2DField::Dye};
            AddLibraFluidComputePass(graph, initializeWaterShader, initialize, uniforms, fields, output,
                FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitializeWater"));
            const auto render = Fluid2DDispatch{Fluid2DPass::RenderDye, Fluid2DField::Dye};
            AddLibraFluidComputePass(graph, renderDyeShader, render, uniforms, fields, output,
                FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialWaterOutput"));
            const auto raw = Fluid2DDispatch{Fluid2DPass::RenderFields, Fluid2DField::Velocity, Fluid2DField::Dye};
            AddLibraFluidComputePass(graph, renderFieldsShader, raw, uniforms, fields, fieldOutput,
                FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialFields"));
            const auto color = Fluid2DDispatch{Fluid2DPass::RenderColor, Fluid2DField::Dye};
            AddLibraFluidComputePass(graph, renderColorShader, color, uniforms, fields, colorOutput,
                FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialColor"));
        }
        for (auto substep = uint32{0}; substep < frame.substeps; ++substep)
        {
            auto uniforms = makeFluid2DUniforms(FluidSettings, frame.stepDelta, FluidSimulationTime);
            FluidSimulationTime += frame.stepDelta;
            for (auto index = uint32{0}; index < plan.count; ++index)
            {
                const auto& dispatch = plan.passes[index];
                switch (dispatch.pass)
                {
                case Fluid2DPass::Clear:
                    AddLibraFluidComputePass(graph, clearShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Clear"));
                    break;
                case Fluid2DPass::AdvectVelocity:
                    AddLibraFluidComputePass(graph, advectVelocityShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.AdvectVelocity"));
                    break;
                case Fluid2DPass::ApplyForces:
                    AddLibraFluidComputePass(graph, applyForcesShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ApplyForces"));
                    break;
                case Fluid2DPass::Divergence:
                    AddLibraFluidComputePass(graph, divergenceShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Divergence"));
                    break;
                case Fluid2DPass::Jacobi:
                    AddLibraFluidComputePass(graph, jacobiShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Jacobi"));
                    break;
                case Fluid2DPass::ProjectVelocity:
                    AddLibraFluidComputePass(graph, projectVelocityShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ProjectVelocity"));
                    break;
                case Fluid2DPass::AdvectDye:
                    AddLibraFluidComputePass(graph, advectDyeShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.AdvectDye"));
                    break;
                case Fluid2DPass::Publish:
                    AddLibraFluidComputePass(graph, publishShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Publish"));
                    break;
                case Fluid2DPass::RenderDye:
                    AddLibraFluidComputePass(graph, renderDyeShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderDye"));
                    break;
                case Fluid2DPass::ShallowWater:
                    AddLibraFluidComputePass(graph, shallowWaterShader, dispatch, uniforms, fields, output,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ShallowWater"));
                    break;
                case Fluid2DPass::InitializeWater:
                    break;
                case Fluid2DPass::RenderFields:
                    AddLibraFluidComputePass(graph, renderFieldsShader, dispatch, uniforms, fields, fieldOutput,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderFields"));
                    break;
                case Fluid2DPass::RenderColor:
                    AddLibraFluidComputePass(graph, renderColorShader, dispatch, uniforms, fields, colorOutput,
                        FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderColor"));
                    break;
                }
            }
        }
        for (auto index = 0; index < FluidFields.Num(); ++index)
            FluidFields[index] = graph.ConvertToExternalBuffer(fields[index]);
        FluidOutput = graph.ConvertToExternalTexture(output);
        FluidFieldOutput = graph.ConvertToExternalTexture(fieldOutput);
        FluidColorOutput = graph.ConvertToExternalTexture(colorOutput);
        graph.SetTextureAccessFinal(output, ERHIAccess::SRVMask);
        graph.SetTextureAccessFinal(fieldOutput, ERHIAccess::SRVMask);
        graph.SetTextureAccessFinal(colorOutput, ERHIAccess::SRVMask);
        graph.Execute();
    }

    void Dispatch(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame)
    {
        if (bFluid2D)
        {
            DispatchFluid(commandList, frame.Delta);
            return;
        }
        DispatchParticles(commandList, frame, ParticleResources);
    }

    // Private command-recording boundary, not a selectable playback mode.
    // Records a ParticleState receipt, NOT active-owner replacement, draw or CPU commit.
    auto RecordInactiveFrame(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame, FString& error,
        TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe> sourceOverride = nullptr,
        liberafx::gpu::VerificationHostFrame::Frame preparedHost = {}, bool gpuRibbon = false,
        std::shared_ptr<void> physicalBudget = {})
        -> TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>
    {
        error.Reset();
        if (!IsInRenderingThread())
        {
            error = TEXT("Inactive particle recording requires the render thread.");
            return nullptr; // Do not read the mutable selected owner on GT.
        }
        const auto source = sourceOverride ? sourceOverride.ToSharedRef() : ParticleResources;
        if (gpuRibbon && ((RibbonPlanes != 1 && RibbonPlanes != 2) || RibbonProfile > 1 ||
            (RibbonTrailPoints && (RibbonTrailPoints < 2 || RibbonTrailPoints > 1024 || Capacity > 1000000 ||
                !FMath::IsFinite(RibbonTrailMinDistance) || RibbonTrailMinDistance < .0001f || RibbonTrailMinDistance > 10000)) ||
            (RibbonProfile && (RibbonWidthKeys.Num() < 8 || RibbonWidthKeys.Num() > 256 || RibbonWidthKeys.Num() % 8)) ||
            Capacity > int32(liberafx::gpu::OrderedRibbonWire::maxCapacity) ||
            (source->ParticleReceipt && (!source->RibbonState || !source->RibbonGuard ||
                source->RibbonPlanes != RibbonPlanes || source->RibbonProfile != RibbonProfile ||
                source->RibbonTrailPoints != RibbonTrailPoints ||
                (RibbonTrailPoints && (!source->RibbonTrailMeta || !source->RibbonTrailSamples))))))
        {
            error = TEXT("GPU Ribbon needs bounded complete previous topology; no live bootstrap.");
            return nullptr;
        }
        if (source->ScopeEpoch != ScopeEpoch ||
            source->TopologyId != SharedTopologyId || source->SpriteRendererId != SharedSpriteRendererId ||
            !liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent() ||
            !liberafx::gpu::captureGeneration(source->Epoch).isCurrent() ||
            (source->bWriteSealed && !source->ParticleReceipt) ||
            (source->SourceTicket.origin && source->SourceTicket.origin != ScopeEpoch) ||
            (source->SourceTicket.origin && !source->SourceTicket.isCurrent()) ||
            bFluid2D || Capacity <= 0 || Capacity > (gpuRibbon ? int32(liberafx::gpu::OrderedRibbonWire::maxCapacity) : 4096) || !source->Particles || !source->CustomData || !source->Registers ||
            Programs.Num() != Kernels.Num() || Programs.IsEmpty() ||
            frame.SpawnStart > uint32(Capacity) || frame.SpawnCount > uint32(Capacity) ||
            (frame.SpawnStart == uint32(Capacity) && frame.SpawnCount != 0) ||
            !FMath::IsFinite(frame.Delta) || frame.Delta < 0 ||
            !FMath::IsFinite(frame.Time) || frame.Time < 0)
        {
            error = TEXT("Inactive particle recording requires initialized storage and valid frame inputs.");
            return nullptr;
        }
        const auto customCount = FMath::Max(uint64(1), uint64(Capacity) * CustomFloatStride);
        const auto registerCount = FMath::Max(uint64(1), uint64(Capacity) * MaximumRegisters);
        constexpr auto maxBytes = 128ull * 1024 * 1024;
        // This is a per-pair buffer bound, not an engine-wide memory budget.
        if (customCount > maxBytes / 4 || registerCount > maxBytes / 16 ||
            uint64(Capacity) * 80 + customCount * 4 + registerCount * 16 +
                (uint64(Capacity) + 1) * 8 + uint64(Capacity) * 12 + 84 +
                (gpuRibbon ? uint64(Capacity) * (16 + 16 * (RibbonPlanes + RibbonProfile) +
                    288 * RibbonPlanes * (RibbonProfile ? 16 : 1) * (RibbonTrailPoints ? RibbonTrailPoints - 1 : 1)) +
                    (RibbonTrailPoints ? uint64(Capacity+1)*16 + uint64(Capacity)*RibbonTrailPoints*32 : 0) +
                    160 + (RibbonPlanes == 2 || RibbonProfile || RibbonTrailPoints ? 48 : 32) +
                    (RibbonProfile ? RibbonWidthKeys.Num() * 4 : 0) +
                    LibraGpuPrivate::ribbonDrawVertexCapacity(Capacity,RibbonPlanes,RibbonProfile,RibbonTrailPoints) * sizeof(uint32) +
                    LibraGpuPrivate::ribbonIndexedArgumentWords * sizeof(uint32) : 0) > maxBytes)
        {
            error = TEXT("Active and inactive particle buffers exceed the 256 MiB per-pair bound.");
            return nullptr;
        }
        const auto sourceLease = FLibraGpuParticleConsumerLease(source);
        const auto pending = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch, sourceLease.ScopeTicket);
        pending->VerificationHost = std::move(preparedHost);
        pending->PhysicalBudget=std::move(physicalBudget);
        pending->MaterialLifetime=source->MaterialLifetime;
        pending->bBuildRibbon = gpuRibbon;
        pending->RibbonPlanes = RibbonPlanes;
        pending->RibbonProfile = RibbonProfile;
        pending->RibbonTrailPoints = RibbonTrailPoints;
        pending->RecordedRibbonTime = frame.Time;
        pending->TopologyId = SharedTopologyId;
        pending->SpriteRendererId = SharedSpriteRendererId;
        pending->RecordedNonce = liberafx::gpu::allocateRecordedNonce();
        pending->RecordedScope = source->ParticleReceipt ? source->RecordedScope : pending->RecordedNonce;
        pending->RecordedSourceSelector = source->ParticleReceipt ?
            (((source->RecordedSourceSelector >> 1u) + 1u) << 1u) | ((source->RecordedSourceSelector & 1u) ^ 1u) : 2u;
        if (pending->RecordedNonce == 0 || (pending->RecordedSourceSelector >> 1u) == 0x7fffffffu)
        {
            error = TEXT("Private receipt scope/generation exhausted.");
            return nullptr;
        }
        if (!sourceLease.IsCurrent() ||
            !DispatchParticles(commandList, frame, pending, &sourceLease.Owner.Get()) ||
            !sourceLease.IsCurrent())
        {
            error = TEXT("Inactive particle recording aborted because its source scope or physical payload was revoked.");
            return nullptr;
        }
        pending->bWriteSealed = true; // Producer recorded, NOT a GPU completion receipt.
        return pending;
    }

    // The optional copy and all real interpreter passes share an RDG graph:
    // RDG tracks copy-destination -> UAV dependencies before spawn/update.
    auto DispatchParticles(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame,
        const TSharedRef<FLibraGpuParticleResources, ESPMode::ThreadSafe> resourceOwner,
        const FLibraGpuParticleResources* copySource = nullptr) -> bool
    {
        const auto preview = GpuRibbonPlayback ? GpuRibbonPlayback->Preview : nullptr;
        if (preview && (!preview->current() || !commandList.GetGPUMask().HasSingleIndex()))
        {
            return false;
        }
        if (resourceOwner->ScopeEpoch != ScopeEpoch ||
            !liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent())
        {
            return false; // Stop/reset revoked this scope, including queued dispatches.
        }
        if (resourceOwner->bWriteSealed || !liberafx::gpu::captureGeneration(resourceOwner->Epoch).isCurrent() ||
            (!copySource && resourceOwner->ExecutionTrace))
        {
            UE_LOG(LogTemp, Error, TEXT("Cannot mutate an evidence-bearing Libra GPU candidate through legacy dispatch."));
            return false;
        }
        if (copySource && resourceOwner->bBuildRibbon && !preview)
        {
            const auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
            if (!shaderMap || (SharedTopologyId.IsValid() &&
                (!SharedSpriteRendererId.IsValid() ||
                    !shaderMap->HasShader(&FLibraGpuSharedTopologyGuardCS::GetStaticType(), 0) ||
                    !shaderMap->HasShader(&FLibraGpuSharedSpriteVS::GetStaticType(), 0) ||
                    !shaderMap->HasShader(&FLibraGpuSharedSpritePS::GetStaticType(), 0))) || (RibbonTrailPoints
                ? (!shaderMap->HasShader(&FLibraGpuTrailTopologyCS::GetStaticType(), 0) ||
                    !shaderMap->HasShader(&FLibraGpuTrailGeometryCS::GetStaticType(), 0))
                : (!shaderMap->HasShader(&FLibraGpuRibbonTopologyCS::GetStaticType(), 0) ||
                    !shaderMap->HasShader(&FLibraGpuRibbonGeometryCS::GetStaticType(), 0))))
            {
                UE_LOG(LogTemp, Error, TEXT("Cooked GPU Ribbon topology/geometry global shaders are unavailable; no legacy or old-frame fallback."));
                return false;
            }
            if (copySource->ParticleReceipt && !copySource->RibbonTopologyState)
            {
                return false; // No old geometry state masquerading as topology.
            }
        }
        if (!copySource)
        {
            // Direct legacy dispatches (including private verification) mutate
            // the scope too. Inactive writes must not revoke their own source.
            if (resourceOwner->PhysicalBudget)
            {
                if (resourceOwner->Particles)
                {
                    return false; // Immutable private bootstrap, never reset in-place.
                }
            }
            else
            {
                ScopeEpoch->invalidate();
            }
        }
        resourceOwner->Epoch->invalidate();
        if (!liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent() ||
            !liberafx::gpu::captureGeneration(resourceOwner->Epoch).isCurrent())
        {
            return false; // Epoch exhaustion is terminal, never reopen admission.
        }
        FRDGBuilder graph(commandList);
        FRDGBufferRef particles;
        FRDGBufferRef registers;
        FRDGBufferRef customData;
        auto executionTrace = FRDGBufferRef{};
        auto identityIds = FRDGBufferRef{};
        auto expectedBirths = FRDGBufferRef{};
        auto receipt = FRDGBufferRef{};
        auto frameSelector = FRDGBufferRef{};
        auto sourceParticles = FRDGBufferRef{};
        auto sourceIds = FRDGBufferRef{};
        auto sourceReceipt = FRDGBufferRef{};
        auto ribbonGuard = FRDGBufferRef{};
        if (copySource)
        {
            check(&resourceOwner.Get() != copySource);
            check(!resourceOwner->Particles && !resourceOwner->CustomData && !resourceOwner->Registers);
            executionTrace = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, uint32(Capacity) + 1),
                TEXT("LibraGpu.ExecutionTrace"));
            AddClearUAVPass(graph, graph.CreateUAV(executionTrace), 0);
            resourceOwner->ExecutionTrace = graph.ConvertToExternalBuffer(executionTrace);
#if WITH_DEV_AUTOMATION_TESTS
            resourceOwner->ExecutionPasses = TestTraceFirstOrdinal;
#endif
            const auto copy = [&](const TRefCountPtr<FRDGPooledBuffer>& source,
                const FRDGBufferDesc& description, const TCHAR* name, uint64 bytes)
            {
                auto target = graph.CreateBuffer(description, name);
                AddCopyBufferPass(graph, target, 0, graph.RegisterExternalBuffer(source), 0, bytes);
                return target;
            };
            const auto customCount = FMath::Max(1u, uint32(Capacity) * CustomFloatStride);
            const auto registerCount = FMath::Max(1u, uint32(Capacity) * MaximumRegisters);
            particles = copy(copySource->Particles, FRDGBufferDesc::CreateStructuredDesc(80, Capacity),
                TEXT("LibraGpu.InactiveParticles"), uint64(Capacity) * 80);
            customData = copy(copySource->CustomData, FRDGBufferDesc::CreateStructuredDesc(4, customCount),
                TEXT("LibraGpu.InactiveCustom"), uint64(customCount) * 4);
            registers = copy(copySource->Registers, FRDGBufferDesc::CreateStructuredDesc(16, registerCount),
                TEXT("LibraGpu.InactiveRegisters"), uint64(registerCount) * 16);
            resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
            resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
            resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
            sourceParticles = graph.RegisterExternalBuffer(copySource->Particles);
            identityIds = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, Capacity), TEXT("LibraGpu.IdentityIds"));
            expectedBirths = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Capacity), TEXT("LibraGpu.ExpectedBirths"));
            receipt = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 9), TEXT("LibraGpu.ParticleReceipt"));
            frameSelector = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LibraGpu.FrameSelector"));
            AddClearUAVPass(graph, graph.CreateUAV(receipt), 0);
            AddClearUAVPass(graph, graph.CreateUAV(frameSelector), 0);
            resourceOwner->IdentityIds = graph.ConvertToExternalBuffer(identityIds);
            resourceOwner->ExpectedBirths = graph.ConvertToExternalBuffer(expectedBirths);
            resourceOwner->ParticleReceipt = graph.ConvertToExternalBuffer(receipt);
            resourceOwner->FrameSelector = graph.ConvertToExternalBuffer(frameSelector);
            if (copySource->ParticleReceipt)
            {
                sourceIds = graph.RegisterExternalBuffer(copySource->IdentityIds);
                sourceReceipt = graph.RegisterExternalBuffer(copySource->ParticleReceipt);
            }
            else
            {
                const auto zeroId = uint64{};
                const auto zeroReceipt = std::array<uint32, 9>{};
                sourceIds = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyIdentity"), 8, 1, &zeroId, 8);
                sourceReceipt = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyReceipt"), 4, 9, zeroReceipt.data(), 36);
            }
        }
        else
        {
            if (!resourceOwner->CustomData)
            {
                customData = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(1u, uint32(Capacity) * CustomFloatStride)), TEXT("LibraGpu.CustomData"));
                AddClearUAVPass(graph, graph.CreateUAV(customData), 0);
                resourceOwner->CustomData = graph.ConvertToExternalBuffer(customData);
            }
            else
            {
                customData = graph.RegisterExternalBuffer(resourceOwner->CustomData);
            }
            if (!resourceOwner->Particles)
            {
#if WITH_DEV_AUTOMATION_TESTS
                if (TestInitialParticles.Num() == Capacity * 80)
                {
                    particles = CreateStructuredBuffer(graph, TEXT("LibraGpu.TestParticles"), 80, Capacity,
                        TestInitialParticles.GetData(), TestInitialParticles.Num());
                }
                else
#endif
                {
                    particles = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(80, Capacity), TEXT("LibraGpu.Particles"));
                    AddClearUAVPass(graph, graph.CreateUAV(particles), 0);
                }
                registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, FMath::Max(1u, uint32(Capacity) * MaximumRegisters)), TEXT("LibraGpu.Registers"));
                resourceOwner->Particles = graph.ConvertToExternalBuffer(particles);
                resourceOwner->Registers = graph.ConvertToExternalBuffer(registers);
            }
            else
            {
                particles = graph.RegisterExternalBuffer(resourceOwner->Particles);
                registers = graph.RegisterExternalBuffer(resourceOwner->Registers);
            }
        }
        const auto recordReceipt = [&](uint32 phase)
        {
            auto parameters = graph.AllocParameters<FLibraGpuRecordedReceiptCS::FParameters>();
            parameters->SourceParticles = graph.CreateSRV(sourceParticles);
            parameters->CandidateParticles = graph.CreateSRV(particles);
            parameters->SourceIds = graph.CreateSRV(sourceIds);
            parameters->SourceReceipt = graph.CreateSRV(sourceReceipt);
            parameters->ExecutionTrace = graph.CreateSRV(executionTrace);
            parameters->CandidateIds = graph.CreateUAV(identityIds);
            parameters->ExpectedBirths = graph.CreateUAV(expectedBirths);
            parameters->Receipt = graph.CreateUAV(receipt);
            parameters->FrameSelector = graph.CreateUAV(frameSelector);
            parameters->Capacity = Capacity;
            parameters->SpawnStart = frame.SpawnStart == uint32(Capacity) ? 0u : frame.SpawnStart;
            parameters->SpawnCount = frame.SpawnCount;
            parameters->ExpectedPasses = phase == 0 ? 1u : resourceOwner->ExecutionPasses;
            parameters->Bootstrap = copySource->ParticleReceipt ? 0u : 1u;
            parameters->SourceSelector = resourceOwner->RecordedSourceSelector;
            parameters->Phase = phase;
            parameters->Scope = FUintVector2(uint32(resourceOwner->RecordedScope), uint32(resourceOwner->RecordedScope >> 32));
            parameters->Nonce = FUintVector2(uint32(resourceOwner->RecordedNonce), uint32(resourceOwner->RecordedNonce >> 32));
            parameters->SourceNonce = FUintVector2(uint32(copySource->RecordedNonce), uint32(copySource->RecordedNonce >> 32));
            if (preview)
            {
                preview->receipt.compute(graph, RDG_EVENT_NAME("LibraGpu.RealReceipt.%u", phase),
                    parameters, FIntVector(1, 1, 1), preview);
            }
            else
            {
                TShaderMapRef<FLibraGpuRecordedReceiptCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.RealReceipt.%u", phase),
                    shader, parameters, FIntVector(1, 1, 1));
            }
        };
        if (copySource)
        {
            recordReceipt(0);
        }
        // Program packets are immutable scope inputs, not per-payload scratch.
        // Binding another payload must not append duplicate program resources.
        if (Programs.IsEmpty())
        {
            Programs.Reserve(Kernels.Num());
            for (const auto& kernel : Kernels)
            {
                auto program = CreateStructuredBuffer(graph, TEXT("LibraGpu.Program"), 16,
                    kernel.Bytes.Num() / 16, kernel.Bytes.GetData(), kernel.Bytes.Num());
                Programs.Add(graph.ConvertToExternalBuffer(program));
            }
        }
        if (copySource || resourceOwner->bStrictRetirement)
        {
            resourceOwner->RecordedPrograms = Programs;
        }
        auto permutation = FLibraGpuInterpreterCS::FPermutationDomain{};
        permutation.Set<FLibraGpuInterpreterCS::FTransactionTrace>(executionTrace != nullptr);
        auto shader = TShaderRef<FLibraGpuInterpreterCS>{};
        if (!preview)
        {
            shader = TShaderMapRef<FLibraGpuInterpreterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel), permutation);
        }
        // W6-1: one upload of the World Field bindings for every kernel this frame (a zero word when none).
        static const uint32 noWorldFields = 0;
        const auto worldFieldWords = frame.WorldFields ? frame.WorldFields->Num() : 0;
        auto worldFields = CreateStructuredBuffer(graph, TEXT("LibraGpu.WorldFields"), 4, FMath::Max(worldFieldWords, 1),
            worldFieldWords ? frame.WorldFields->GetData() : &noWorldFields, worldFieldWords ? worldFieldWords * 4 : 4);
        for (const auto& step : Flow)
        {
            if (step.Kind != TEXT("Spawn") && step.Kind != TEXT("Update")) continue;
            const auto& kernel = Kernels[step.Index];
            auto program = graph.RegisterExternalBuffer(Programs[step.Index]);
            auto dispatch = [&](uint32 start, uint32 count)
            {
                RDG_EVENT_SCOPE(graph, "LibraGpu.Simulate");
                auto parameters = graph.AllocParameters<FLibraGpuInterpreterCS::FParameters>();
                for (auto mapping = 0; mapping < 256; ++mapping) parameters->FieldMappings[mapping] = FVector4f(0, 0, 0, 0);
                parameters->Particles = graph.CreateUAV(particles);
                parameters->CustomData = graph.CreateUAV(customData);
                parameters->Registers = graph.CreateUAV(registers);
                parameters->Instructions = graph.CreateUAV(program);
                parameters->LibraGpuExecutionTrace = executionTrace ? graph.CreateUAV(executionTrace) : nullptr;
                parameters->LibraGpuTracePass = executionTrace ? ++resourceOwner->ExecutionPasses : 0;
                parameters->LibraGpuTraceCount = executionTrace && executionTrace->Desc.BytesPerElement == 8 ? executionTrace->Desc.NumElements : 0;
                parameters->LibraWorldFieldData = graph.CreateUAV(worldFields);
                parameters->LibraWorldFieldWordCount = uint32(worldFieldWords);
                for (auto textureIndex = 0; textureIndex < LibraGpuFlowMapTextureCount; ++textureIndex)
                {
                    auto texture = textureIndex < Textures.Num() ? Textures[textureIndex].GetTexture() : nullptr;
                    if (!texture)
                    {
                        texture = GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
                    }
                    BindFlowMapTexture(*parameters, textureIndex, texture);
                    if (textureIndex < Textures.Num() && Textures[textureIndex].bGeneratedFields)
                    {
                        const auto& producer = Textures[textureIndex].GeneratedOwner;
                        if (producer)
                        {
                            const auto inverse = producer->FluidLocalToWorld.Inverse() * DrawTransform;
                            const auto worldToConsumer = DrawTransform.Inverse();
                            const auto width = producer->FluidSettings.domainWidth * producer->FluidSizeScale;
                            const auto height = producer->FluidSettings.domainHeight * producer->FluidSizeScale;
                            auto& u = parameters->FieldMappings[textureIndex * 4];
                            auto& v = parameters->FieldMappings[textureIndex * 4 + 1];
                            u = FVector4f(inverse.M[0][0], inverse.M[0][1], inverse.M[0][2], inverse.M[0][3]) / width; u.W += .5f;
                            v = FVector4f(inverse.M[1][0], inverse.M[1][1], inverse.M[1][2], inverse.M[1][3]) / height; v.W += .5f;
                            for (auto axis = 0; axis < 2; ++axis)
                            {
                                const auto basis = FVector4f(producer->FluidLocalToWorld.M[0][axis], producer->FluidLocalToWorld.M[1][axis], producer->FluidLocalToWorld.M[2][axis], 0) * producer->FluidSizeScale;
                                // W carries the grid resolution so Field2D Nearest sampling can snap to cell centres.
                                parameters->FieldMappings[textureIndex * 4 + 2 + axis] = FVector4f(
                                    worldToConsumer.M[0][0] * basis.X + worldToConsumer.M[0][1] * basis.Y + worldToConsumer.M[0][2] * basis.Z,
                                    worldToConsumer.M[1][0] * basis.X + worldToConsumer.M[1][1] * basis.Y + worldToConsumer.M[1][2] * basis.Z,
                                    worldToConsumer.M[2][0] * basis.X + worldToConsumer.M[2][1] * basis.Y + worldToConsumer.M[2][2] * basis.Z,
                                    float(axis == 0 ? producer->FluidSettings.width : producer->FluidSettings.height));
                            }
                        }
                    }
                }
                parameters->FlowMapSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
                parameters->Capacity = Capacity;
                parameters->Count = Capacity;
                parameters->SpawnStart = start;
                parameters->SpawnCount = count;
                parameters->DeltaTime = frame.Delta;
                parameters->Time = frame.Time;
                parameters->EmitterSeed = frame.Seed;
                parameters->FrameIndex = frame.Frame;
                parameters->EmitterPosition = frame.Position;
                for (auto row = 0; row < 4; ++row)
                    parameters->EmitterRows[row] = FVector4f(frame.EmitterTransform.M[row][0], frame.EmitterTransform.M[row][1],
                        frame.EmitterTransform.M[row][2], frame.EmitterTransform.M[row][3]);
                parameters->RegisterCount = ComponentPacketWord(kernel.Bytes, 16);
                parameters->InstructionCount = ComponentPacketWord(kernel.Bytes, 12);
                parameters->Stage = kernel.bUpdate ? 1 : 0;
                parameters->DefaultAge = ComponentPacketWord(kernel.Bytes, 48);
                if (preview)
                {
                    (executionTrace ? preview->traced : preview->interpreter).compute(graph,
                        RDG_EVENT_NAME("%s.Interpret.%s", *ProfileName, *kernel.Id), parameters,
                        FIntVector(FMath::DivideAndRoundUp(Capacity, 64), 1, 1), preview);
                }
                else
                {
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Interpret.%s", *ProfileName, *kernel.Id),
                        shader, parameters, FIntVector(FMath::DivideAndRoundUp(Capacity, 64), 1, 1));
                }
            };
            if (step.Kind == TEXT("Spawn"))
            {
                auto first = FMath::Min(frame.SpawnCount, uint32(Capacity) - frame.SpawnStart);
                if (first) dispatch(frame.SpawnStart, first);
                if (frame.SpawnCount > first) dispatch(0, frame.SpawnCount - first);
            }
            else dispatch(0, 0);
        }
        if (copySource)
        {
            recordReceipt(1);
            recordReceipt(2);
            if (resourceOwner->bBuildRibbon)
            {
                auto parameters = graph.AllocParameters<FLibraGpuOrderedRibbonCS::FParameters>();
                parameters->SourceParticles = graph.CreateSRV(sourceParticles);
                parameters->Particles = graph.CreateSRV(particles);
                parameters->SourceIds = graph.CreateSRV(sourceIds);
                parameters->Ids = graph.CreateSRV(identityIds);
                parameters->Births = graph.CreateSRV(expectedBirths);
                parameters->ParticleReceipt = graph.CreateSRV(receipt);
                parameters->ParticleSelector = graph.CreateSRV(frameSelector);
                parameters->PreviousReceipt = graph.CreateSRV(sourceReceipt);
                auto previousLinks = RibbonTrailPoints ? nullptr : copySource->RibbonLinks ? graph.RegisterExternalBuffer(copySource->RibbonLinks) :
                    graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, 1), TEXT("Ribbon.EmptyLinks"));
                auto previousState = copySource->RibbonState ? graph.RegisterExternalBuffer(copySource->RibbonState) :
                    graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 20), TEXT("Ribbon.EmptyState"));
                if (!copySource->RibbonState)
                {
                    if (previousLinks)
                    {
                        AddClearUAVPass(graph, graph.CreateUAV(previousLinks), 0);
                    }
                    AddClearUAVPass(graph, graph.CreateUAV(previousState), 0);
                }
                parameters->PreviousLinks = previousLinks ? graph.CreateSRV(previousLinks) : nullptr;
                parameters->PreviousState = graph.CreateSRV(previousState);
                parameters->CommittedLinks = nullptr;
                parameters->CommittedTopology = nullptr;
                parameters->CommittedTrailMeta = nullptr;
                parameters->CommittedTrailSamples = nullptr;
                auto links = RibbonTrailPoints ? nullptr : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, Capacity), TEXT("Ribbon.Links"));
                auto metrics = RibbonTrailPoints ? nullptr : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, Capacity * (RibbonPlanes + RibbonProfile)), TEXT("Ribbon.Metrics"));
                auto vertices = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, Capacity * 18 * RibbonPlanes * (RibbonProfile ? 16 : 1) *
                    (RibbonTrailPoints ? RibbonTrailPoints - 1 : 1)), TEXT("Ribbon.Vertices"));
                auto ribbonState = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 20), TEXT("Ribbon.State"));
                AddClearUAVPass(graph, graph.CreateUAV(ribbonState), 0);
                parameters->Links = links ? graph.CreateUAV(links) : nullptr;
                parameters->Metrics = metrics ? graph.CreateUAV(metrics) : nullptr;
                parameters->Vertices = graph.CreateUAV(vertices); parameters->State = graph.CreateUAV(ribbonState);
                parameters->Capacity = Capacity; parameters->Start = frame.SpawnStart % uint32(Capacity);
                parameters->Count = frame.SpawnCount; parameters->Bootstrap = copySource->ParticleReceipt ? 0u : 1u;
                parameters->Planes = RibbonPlanes;
                parameters->Profile = RibbonProfile;
                parameters->WidthKeyCount = RibbonProfile ? RibbonWidthKeys.Num() / 8 : 0;
                parameters->WidthScale = RibbonWidthScale;
                parameters->WidthTime = frame.Time; // Captured scope intent; NOT a GPU ACK clock.
                parameters->WidthWaveEnabled = RibbonProfile ? RibbonWidthWaveEnabled : 0;
                parameters->WidthWave = RibbonWidthWave;
                parameters->TrailPoints = RibbonTrailPoints;
                parameters->TrailMinDistance = RibbonTrailMinDistance;
                parameters->PreviousTrailMeta = nullptr;
                parameters->PreviousTrailSamples = nullptr;
                parameters->TrailMeta = nullptr;
                parameters->TrailSamples = nullptr;
                FRDGBufferRef previousTrailMeta = nullptr;
                FRDGBufferRef trailMeta = nullptr, trailSamples = nullptr;
                if (RibbonTrailPoints)
                {
                    previousTrailMeta = copySource->RibbonTrailMeta ? graph.RegisterExternalBuffer(copySource->RibbonTrailMeta) :
                        graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16,Capacity+1),TEXT("Trail.EmptyMeta"));
                    auto previousTrailSamples = copySource->RibbonTrailSamples ? graph.RegisterExternalBuffer(copySource->RibbonTrailSamples) :
                        graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16,Capacity*RibbonTrailPoints*2),TEXT("Trail.EmptySamples"));
                    if (!copySource->RibbonTrailMeta)
                    {
                        AddClearUAVPass(graph,graph.CreateUAV(previousTrailMeta),0);
                        AddClearUAVPass(graph,graph.CreateUAV(previousTrailSamples),0);
                    }
                    trailMeta = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16,Capacity+1),TEXT("Trail.Meta"));
                    trailSamples = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16,Capacity*RibbonTrailPoints*2),TEXT("Trail.Samples"));
                    parameters->PreviousTrailMeta = graph.CreateSRV(previousTrailMeta);
                    parameters->PreviousTrailSamples = graph.CreateSRV(previousTrailSamples);
                    parameters->TrailMeta = graph.CreateUAV(trailMeta);
                    parameters->TrailSamples = graph.CreateUAV(trailSamples);
                }
                // Disabled profile keeps the existing dimensions-only alias;
                // it does not allocate or retain a width-key upload.
                auto widthKeys = RibbonTrailPoints ? previousTrailMeta : previousLinks;
                if (RibbonProfile)
                {
                    const auto& previousKeys = copySource->RibbonWidthKeyUpload;
                    if (copySource->ScopeEpoch == resourceOwner->ScopeEpoch &&
                        previousKeys && previousKeys->Buffer && previousKeys->matches(RibbonWidthKeys))
                    {
                        resourceOwner->RibbonWidthKeyUpload = previousKeys;
                        widthKeys = graph.RegisterExternalBuffer(previousKeys->Buffer);
                    }
                    else
                    {
                        // Bootstrap (or changed packed keys) gets a NEW immutable
                        // upload. Never overwrite a buffer an older frame reads.
                        widthKeys = CreateStructuredBuffer(graph, TEXT("Ribbon.WidthKeys"), 16, RibbonWidthKeys.Num()/4,
                            RibbonWidthKeys.GetData(), RibbonWidthKeys.Num()*sizeof(float));
                        resourceOwner->RibbonWidthKeyUpload = std::make_shared<const FLibraGpuRibbonWidthKeyUpload>(
                            RibbonWidthKeys, graph.ConvertToExternalBuffer(widthKeys));
                    }
                    graph.SetBufferAccessFinal(widthKeys, ERHIAccess::SRVMask);
                }
                parameters->WidthKeys = graph.CreateSRV(widthKeys);
                if (RibbonTrailPoints && preview)
                {
                    preview->trail.compute(graph, RDG_EVENT_NAME("LibraGpu.TrailRibbon"),
                        parameters, FIntVector(1,1,1), preview);
                }
                else if (RibbonTrailPoints)
                {
                    const auto previousTopology = copySource->RibbonTopologyState
                        ? graph.RegisterExternalBuffer(copySource->RibbonTopologyState) : previousState;
                    const auto topology = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 20),
                        TEXT("Trail.TopologyState"));
                    AddClearUAVPass(graph, graph.CreateUAV(topology), 0);
                    auto historyParameters = graph.AllocParameters<FLibraGpuTrailTopologyCS::FParameters>();
                    *historyParameters = *parameters;
                    historyParameters->PreviousState = graph.CreateSRV(previousTopology);
                    historyParameters->State = graph.CreateUAV(topology);
                    historyParameters->Vertices = nullptr;
                    historyParameters->WidthKeys = nullptr;
                    TShaderMapRef<FLibraGpuTrailTopologyCS> historyShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.TrailHistory.Commit"), historyShader,
                        historyParameters, FIntVector(1,1,1));
                    // History is immutable input to every geometry/other
                    // consumer. Never append/prune a sample per renderer.
                    parameters->TrailMeta = nullptr;
                    parameters->TrailSamples = nullptr;
                    parameters->CommittedTopology = graph.CreateSRV(topology);
                    parameters->CommittedTrailMeta = graph.CreateSRV(trailMeta);
                    parameters->CommittedTrailSamples = graph.CreateSRV(trailSamples);
                    TShaderMapRef<FLibraGpuTrailGeometryCS> geometryShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.TrailGeometry.FromHistory"), geometryShader,
                        parameters, FIntVector(1,1,1));
                    resourceOwner->RibbonTopologyState = graph.ConvertToExternalBuffer(topology);
                    graph.SetBufferAccessFinal(topology, ERHIAccess::SRVMask);
                }
                else if (preview)
                {
                    preview->ordered.compute(graph, RDG_EVENT_NAME("LibraGpu.OrderedRibbon"),
                        parameters, FIntVector(1, 1, 1), preview);
                }
                else
                {
                    const auto previousTopology = copySource->RibbonTopologyState
                        ? graph.RegisterExternalBuffer(copySource->RibbonTopologyState) : previousState;
                    const auto topology = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 20),
                        TEXT("Ribbon.TopologyState"));
                    AddClearUAVPass(graph, graph.CreateUAV(topology), 0);
                    auto topologyParameters = graph.AllocParameters<FLibraGpuRibbonTopologyCS::FParameters>();
                    *topologyParameters = *parameters;
                    topologyParameters->PreviousState = graph.CreateSRV(previousTopology);
                    topologyParameters->State = graph.CreateUAV(topology);
                    // Strip renderer-owned resources from the topology pass.
                    topologyParameters->Metrics = nullptr;
                    topologyParameters->Vertices = nullptr;
                    topologyParameters->WidthKeys = nullptr;
                    TShaderMapRef<FLibraGpuRibbonTopologyCS> topologyShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.ChainTopology.Commit"), topologyShader,
                        topologyParameters, FIntVector(1,1,1));
                    parameters->Links = nullptr;
                    parameters->CommittedLinks = graph.CreateSRV(links);
                    parameters->CommittedTopology = graph.CreateSRV(topology);
                    TShaderMapRef<FLibraGpuRibbonGeometryCS> geometryShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.RibbonGeometry.FromTopology"), geometryShader,
                        parameters, FIntVector(1,1,1));
                    // RDG orders the producer UAVs before these read-only SRVs.
                    resourceOwner->RibbonTopologyState = graph.ConvertToExternalBuffer(topology);
                    graph.SetBufferAccessFinal(topology, ERHIAccess::SRVMask);
                }
                // RDG UAV->SRV transitions are part of this dependency graph.
                if (links)
                {
                    resourceOwner->RibbonLinks = graph.ConvertToExternalBuffer(links);
                    resourceOwner->RibbonMetrics = graph.ConvertToExternalBuffer(metrics);
                    graph.SetBufferAccessFinal(links, ERHIAccess::SRVMask);
                    graph.SetBufferAccessFinal(metrics, ERHIAccess::SRVMask);
                }
                if (trailMeta)
                {
                    resourceOwner->RibbonTrailMeta = graph.ConvertToExternalBuffer(trailMeta);
                    resourceOwner->RibbonTrailSamples = graph.ConvertToExternalBuffer(trailSamples);
                    graph.SetBufferAccessFinal(trailMeta, ERHIAccess::SRVMask);
                    graph.SetBufferAccessFinal(trailSamples, ERHIAccess::SRVMask);
                }
                resourceOwner->RibbonVertices = graph.ConvertToExternalBuffer(vertices);
                resourceOwner->RibbonState = graph.ConvertToExternalBuffer(ribbonState);
                graph.SetBufferAccessFinal(vertices, ERHIAccess::SRVMask);
                graph.SetBufferAccessFinal(ribbonState, ERHIAccess::SRVMask);
                auto guardDesc = FRDGBufferDesc::CreateStructuredDesc(4, RibbonPlanes == 2 || RibbonProfile || RibbonTrailPoints ? 12 : 8);
                if (RibbonPlanes == 2 || RibbonProfile || RibbonTrailPoints)
                {
                    guardDesc.Usage |= BUF_DrawIndirect;
                }
                auto guard = graph.CreateBuffer(guardDesc,TEXT("Ribbon.Guard"));
                AddClearUAVPass(graph,graph.CreateUAV(guard),0);
                const auto vertexCapacity = LibraGpuPrivate::ribbonDrawVertexCapacity(
                    Capacity, RibbonPlanes, RibbonProfile, RibbonTrailPoints);
                const auto& previousIndices = copySource->RibbonIndices;
                const auto indices = copySource->ScopeEpoch == resourceOwner->ScopeEpoch &&
                    previousIndices && previousIndices->Desc.NumElements == vertexCapacity &&
                    previousIndices->Desc.BytesPerElement == sizeof(uint32) &&
                    EnumHasAnyFlags(previousIndices->Desc.Usage, EBufferUsageFlags::IndexBuffer) ?
                    graph.RegisterExternalBuffer(previousIndices) :
                    LibraGpuPrivate::createRibbonQuadIndices(graph, vertexCapacity);
                resourceOwner->RibbonIndices = graph.ConvertToExternalBuffer(indices);
                graph.SetBufferAccessFinal(indices, ERHIAccess::VertexOrIndexBuffer);
                auto drawArgsDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32),
                    LibraGpuPrivate::ribbonIndexedArgumentWords);
                drawArgsDesc.Usage |= EBufferUsageFlags::DrawIndirect;
                const auto drawArgs = graph.CreateBuffer(drawArgsDesc, TEXT("Ribbon.IndexedDrawArgs"));
                AddClearUAVPass(graph, graph.CreateUAV(drawArgs), 0);
                auto previousGuard = copySource->RibbonGuard ? graph.RegisterExternalBuffer(copySource->RibbonGuard) :
                    graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,RibbonPlanes == 2 || RibbonProfile || RibbonTrailPoints ? 12 : 8),TEXT("Ribbon.EmptyGuard"));
                if (!copySource->RibbonGuard)
                {
                    AddClearUAVPass(graph,graph.CreateUAV(previousGuard),0);
                }
                auto guardParameters=graph.AllocParameters<FLibraGpuRibbonGuardCS::FParameters>();
                guardParameters->MeshState=graph.CreateSRV(ribbonState);
                guardParameters->ParticleReceipt=graph.CreateSRV(receipt);
                guardParameters->ParticleSelector=graph.CreateSRV(frameSelector);
                guardParameters->PreviousGuard=graph.CreateSRV(previousGuard);
                guardParameters->PreviousMeshState=graph.CreateSRV(previousState);
                guardParameters->PreviousReceipt=graph.CreateSRV(sourceReceipt);
                guardParameters->Guard=graph.CreateUAV(guard);
                guardParameters->DrawArgs=graph.CreateUAV(drawArgs);
                guardParameters->ExpectedScopeNonce=FUintVector4(uint32(resourceOwner->RecordedScope),
                    uint32(resourceOwner->RecordedScope>>32),uint32(resourceOwner->RecordedNonce),
                    uint32(resourceOwner->RecordedNonce>>32));
                guardParameters->Capacity=Capacity;
                guardParameters->Planes=RibbonPlanes;
                guardParameters->Profile=RibbonProfile;
                guardParameters->TrailPoints=RibbonTrailPoints;
                guardParameters->ExpectedSelector=(((resourceOwner->RecordedSourceSelector>>1)+1)<<1) |
                    ((resourceOwner->RecordedSourceSelector&1)^1);
                guardParameters->Bootstrap=copySource->ParticleReceipt?0u:1u;
                if (preview)
                {
                    preview->guard.compute(graph, RDG_EVENT_NAME("LibraGpu.RibbonGuard"),
                        guardParameters, FIntVector(1, 1, 1), preview);
                }
                else if (SharedTopologyId.IsValid())
                {
                    auto sharedParameters = graph.AllocParameters<FLibraGpuSharedTopologyGuardCS::FParameters>();
                    sharedParameters->Common = *guardParameters;
                    sharedParameters->SharedParticles = graph.CreateSRV(particles);
                    sharedParameters->SharedBirthIds = graph.CreateSRV(identityIds);
                    sharedParameters->SharedTopology = graph.CreateSRV(
                        graph.RegisterExternalBuffer(resourceOwner->RibbonTopologyState));
                    TShaderMapRef<FLibraGpuSharedTopologyGuardCS> sharedGuardShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraGpu.SharedTopology.AllConsumersGuard"),
                        sharedGuardShader, sharedParameters, FIntVector(1,1,1));
                }
                else
                {
                    TShaderMapRef<FLibraGpuRibbonGuardCS> guardShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
                    FComputeShaderUtils::AddPass(graph,RDG_EVENT_NAME("LibraGpu.RibbonGuard"),guardShader,
                        guardParameters,FIntVector(1,1,1));
                }
                resourceOwner->RibbonGuard=graph.ConvertToExternalBuffer(guard);
                resourceOwner->RibbonDrawArgs=graph.ConvertToExternalBuffer(drawArgs);
                graph.SetBufferAccessFinal(drawArgs, ERHIAccess::IndirectArgs);
                ribbonGuard=guard;
                graph.SetBufferAccessFinal(guard,ERHIAccess::SRVMask);
            }
            graph.SetBufferAccessFinal(identityIds, ERHIAccess::SRVMask);
            graph.SetBufferAccessFinal(expectedBirths, ERHIAccess::SRVMask);
            graph.SetBufferAccessFinal(receipt, ERHIAccess::SRVMask);
            graph.SetBufferAccessFinal(frameSelector, ERHIAccess::SRVMask);
            graph.SetBufferAccessFinal(executionTrace, ERHIAccess::SRVMask);
        }
        if (!copySource && !preview)
        {
            for (auto& topology : Topologies)
                AddLibraGpuTopologyBuildPasses(graph, topology, particles, Capacity, frame.Time, *ProfileName);
            if (FieldReadback) FieldReadback->AddPasses(commandList, graph, particles, Capacity, *ProfileName);
        }
        if (resourceOwner->PhysicalBudget || resourceOwner->bBuildRibbon)
        {
            const auto completion=RHICreateGPUFence(TEXT("LibraGpu.RibbonProducerAndSourceRead"));
            if (!resourceOwner->RegisterConsumer(completion) ||
                (copySource && !copySource->RegisterConsumer(completion)))
            {
                UE_LOG(LogTemp,Error,TEXT("Private GPU Ribbon producer fence unavailable; recording rejected."));
                return false;
            }
            auto parameters=graph.AllocParameters<FLibraGpuRecordedFenceParameters>();
            parameters->Particles=particles;
            parameters->CustomData=customData;
            parameters->Registers=registers;
            parameters->Guard=ribbonGuard;
            parameters->RibbonIndices = resourceOwner->RibbonIndices ?
                graph.RegisterExternalBuffer(resourceOwner->RibbonIndices) : nullptr;
            parameters->RibbonDrawArgs = resourceOwner->RibbonDrawArgs ?
                graph.RegisterExternalBuffer(resourceOwner->RibbonDrawArgs) : nullptr;
            graph.AddPass(RDG_EVENT_NAME("LibraGpu.RibbonProducerCompletion"),parameters,
                ERDGPassFlags::Compute|ERDGPassFlags::NeverCull,
                [completion](FRHICommandList& commands)
                {
                    // Executed after the tracked writes AND source-copy/mesh
                    // reads, not merely after CPU graph construction.
                    commands.WriteGPUFence(completion);
                });
        }
        graph.Execute();
        return true; // Command recording only, NOT GPU completion.
    }

};

class FLibraFluidOutputResource final : public FTextureResource
{
public:
    FLibraFluidOutputResource(const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state,
        int32 output, FRHITextureReference* reference)
        : Source(state), Output(output)
    {
        SetTextureReference(reference);
    }
    virtual uint32 GetSizeX() const override { return Source->FluidSettings.width; }
    virtual uint32 GetSizeY() const override { return Source->FluidSettings.height; }
    virtual void InitRHI(FRHICommandListBase& commands) override
    {
        const auto& target = Output == 1 ? Source->FluidFieldOutput
            : Output == 2 ? Source->FluidColorOutput : Source->FluidOutput;
        if (target)
        {
            TextureRHI = target->GetRHI();
            SamplerStateRHI = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
            commands.UpdateTextureReference(GetTextureReference(), TextureRHI);
        }
    }
    virtual void ReleaseRHI() override
    {
        RHIClearTextureReference(GetTextureReference());
        FTexture::ReleaseRHI();
    }
private:
    TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe> Source;
    int32 Output;
};

void ULibraFluidOutputTexture::Initialize(
    const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state, int32 output)
{
    Source = state;
    Output = output;
    NeverStream = true;
    SRGB = false;
    Width = state->FluidSettings.width;
    Height = state->FluidSettings.height;
    UTexture::UpdateResource();
}

FTextureResource* ULibraFluidOutputTexture::CreateResource()
{
    return Source ? new FLibraFluidOutputResource(Source, Output, TextureReference.TextureReferenceRHI) : nullptr;
}

void ULibraFluidOutputTexture::Invalidate()
{
    ReleaseResource();
    Source.Reset();
}

UTexture* ULibraGpuEffectRuntime::GetFluidOutputTexture(const FString& outputId)
{
    if (!State || !State->bFluid2D || !bIsPlaying)
    {
        LastError = TEXT("Generated texture producer is not active.");
        return nullptr;
    }
    const auto index = outputId == TEXT("DyeOutput") ? 0 : outputId == TEXT("FieldOutput") ? 1
        : outputId == TEXT("ColorOutput") ? 2 : INDEX_NONE;
    if (index == INDEX_NONE)
    {
        LastError = TEXT("Unsupported generated draw output.");
        return nullptr;
    }
    FluidOutputTextures.SetNum(3);
    if (!FluidOutputTextures[index])
    {
        auto* texture = NewObject<ULibraFluidOutputTexture>(this, NAME_None, RF_Transient);
        texture->Initialize(State, index);
        FluidOutputTextures[index] = texture;
    }
    return FluidOutputTextures[index];
}


bool ULibraGpuEffectRuntime::SetProceduralMaterial(const FLibraProceduralMaterialBinding& binding, const FString& flowId)
{
    if (RejectSelectedMutation()) return false;
    if (!State || !binding.Program || binding.Count == 0 || binding.Count > 32)
    {
        LastError = TEXT("Invalid procedural particle material binding.");
        return false;
    }
    auto state = State;
    TArray<TStrongObjectPtr<UTexture>> retained;
    retained.Emplace(binding.Program);
    for (auto i = 0; i < 4; ++i)
    {
        if (!binding.Textures[i]) return false;
        retained.Emplace(binding.Textures[i]);
    }
    InvalidateParticleScope();
    ENQUEUE_RENDER_COMMAND(LibraGpuMaterialBinding)([state, binding, flowId, retained=MoveTemp(retained)](FRHICommandListImmediate&) {
        if (!liberafx::gpu::captureGeneration(state->ScopeEpoch).isCurrent()) return;
        state->ScopeEpoch->invalidate();
        // Transient textures may still have queued InitRHI work. Resolve their
        // references on this queue after initialization, retaining the UObjects.
        auto& material = flowId.IsEmpty() ? static_cast<FLibraGpuPixelMaterial&>(*state) : state->RendererMaterials.FindOrAdd(flowId);
        material.PixelProgram=retained[0]->TextureReference.TextureReferenceRHI;
        for (auto i = 0; i < 4; ++i) material.PixelTextures[i]=retained[i+1]->TextureReference.TextureReferenceRHI;
        material.PixelCount=binding.Count;material.PixelOutput=binding.OutputRegister;material.PixelTime=binding.Time;material.PixelEmission=binding.Emission;
    });
    return true;
}

FRHITexture* FLibraGpuRenderTexture::GetTexture() const
{
    if (bBuiltinWhite) return GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
    if (bGenerated)
    {
        const auto& producer = GeneratedOwner;
        if (!producer) return nullptr;
        const auto& output = bGeneratedFields ? producer->FluidFieldOutput : bGeneratedStraight ? producer->FluidColorOutput : producer->FluidOutput;
        return output ? output->GetRHI() : nullptr;
    }
    return Reference.GetReference();
}

#if WITH_DEV_AUTOMATION_TESTS
static void AddLibraGpuRibbonScenePass(FRDGBuilder& graph,
    const TSharedRef<FLibraGpuParticleResources,ESPMode::ThreadSafe>& owner,int32 capacity,
    const FMatrix44f& projection,const FVector3f& translation,FRDGTextureRef target,FIntRect rect,
    liberafx::gpu::GenerationTicket admission={}, bool indexed=true);
#endif

#include "LibraGpuRibbonViewGeometry.inc"
#include "LibraGpuRibbonMaterialScene.inc"
#include "LibraGpuRibbonPreviewScene.inc"
#include "LibraGpuRibbonViewRouting.inc"

class FLibraGpuViewExtension final : public FSceneViewExtensionBase
{
public:
    FLibraGpuViewExtension(const FAutoRegister& autoRegister,
        TSharedRef<FLibraGpuState, ESPMode::ThreadSafe> state, FSceneInterface* scene)
        : FSceneViewExtensionBase(autoRegister), State(MoveTemp(state)), Scene(scene) {}

    void SetupViewFamily(FSceneViewFamily& family) override
    {
        check(IsInGameThread());
        const auto control = State->GpuRibbonPlayback;
        if (family.Scene == Scene && control && (control->Material || control->Preview))
        {
            const auto targetOwner = control->TargetOwner.Get();
            auto position = FVector3f::ZeroVector;
            const auto placementSupported = IsValid(targetOwner) &&
                LibraGpuPrivate::captureWorldRibbonEmitterPosition(targetOwner->GetActorTransform(), position,
                    bool(control->Preview));
            if (!IsValid(targetOwner) || !targetOwner->GetWorld() ||
                targetOwner->GetWorld()->Scene != control->TargetScene ||
                targetOwner->GetWorld()->OriginLocation != control->TargetWorldOrigin ||
                (control->Preview && targetOwner->IsHidden()) ||
                !placementSupported ||
                (control->Material && !control->Material->MatchesOnGameThread()) ||
                (control->Preview && (!control->Preview->current() || !control->PreviewSource.IsValid() ||
                    !control->PreviewProject.IsValid() || !control->PreviewAuthority.IsValid())))
            {
                // Component/game pause or user-disabled ticking must not retain
                // a visible unsupported placement/approval. Actor translation
                // is a spawn default, never a rebase of committed history.
                // Independent GT view guard;
                // closes admission without RT UObject access or GPU waiting.
                auto expected = uint32(0);
                control->Failure.compare_exchange_strong(expected, 21);
                control->Admission->close();
                State->ScopeEpoch->close();
            }
            control->RefreshVisibilityOnGameThread();
        }
    }

    void BeginRenderViewFamily(FSceneViewFamily& family) override
    {
        check(IsInGameThread());
        const auto control = State->GpuRibbonPlayback;
        if (family.Scene == Scene && control && (control->Material || control->Preview))
        {
            // ShowFlagOverride may enable MeshEdges AFTER SetupViewFamily.
            // UE calls BeginRender before creating/copying the scene renderer.
            LibraGpuPrivate::prepareRibbonViewFamily(family);
        }
    }

    void SetupView(FSceneViewFamily& family, FSceneView& view) override
    {
        check(IsInGameThread());
        const auto control = State->GpuRibbonPlayback;
        // SetupViewFamily can run before normal game views exist. Classify
        // AFTER UE initializes the individual view's capture/reflection flags;
        // an HDR scene capture legitimately disables family postprocessing.
        if (family.Scene == Scene && control && (control->Material || control->Preview) &&
            LibraGpuPrivate::shouldRejectRibbonViewFlags(view, family.EngineShowFlags))
        {
            control->Failure.store(14);
            control->Admission->close();
            State->ScopeEpoch->close();
        }
    }

    void PrePostProcessPass_RenderThread(FRDGBuilder& graph, const FSceneView& view,
        const FPostProcessingInputs& inputs) override
    {
        if (view.Family && view.Family->Scene == Scene && State->PrivateGpuRibbonPlayback.load() &&
            LibraGpuPrivate::isRibbonTargetView(view))
        {
            const auto control = State->GpuRibbonPlayback;
            if (control && control->Preview && control->Source && control->Failure.load() == 0)
            {
                AddLibraGpuRibbonPreviewScenePass(graph, view, inputs, State);
            }
            else if (control && control->Material && control->Source && control->Failure.load() == 0)
            {
                AddLibraGpuRibbonMaterialScenePass(graph, view, inputs, State);
            }
        }
    }

    void SubscribeToPostProcessingPass(EPostProcessingPass pass, const FSceneView& view,
        FPostProcessingPassDelegateArray& callbacks, bool enabled) override
    {
        const auto control = State->GpuRibbonPlayback;
        if (State->PrivateGpuRibbonPlayback.load() && control && (control->Material || control->Preview))
        {
            return; // Real material lane is pre-postprocess only: no extra
                    // post-tonemap full-scene copy per effect/view.
        }
        if (pass == EPostProcessingPass::Tonemap && view.Family && view.Family->Scene == Scene)
            callbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FLibraGpuViewExtension::Render));
    }

    FScreenPassTexture Render(FRDGBuilder& graph, const FSceneView& view, const FPostProcessMaterialInputs& inputs)
    {
        auto sceneColor = FScreenPassTexture::CopyFromSlice(graph, inputs.GetInput(EPostProcessMaterialInput::SceneColor));
        auto output = inputs.OverrideOutput;
        if (!output.IsValid())
            output = FScreenPassRenderTarget::CreateFromInput(graph, sceneColor, ERenderTargetLoadAction::ENoAction, TEXT("LibraGpu.Billboards"));
        if (sceneColor.Texture != output.Texture)
            AddDrawTexturePass(graph, FScreenPassViewInfo(view), sceneColor, output);
        if (State->PrivateGpuRibbonPlayback.load())
        {
#if WITH_DEV_AUTOMATION_TESTS
            const auto control=State->GpuRibbonPlayback;
            if (control && !control->Material && !control->Preview && control->Source && control->Failure.load()==0)
            {
                AddLibraGpuRibbonScenePass(graph,control->Source.ToSharedRef(),State->Capacity,
                    FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix()),
                    FVector3f(view.ViewMatrices.GetPreViewTranslation()),output.Texture,output.ViewRect,
                    liberafx::gpu::captureGeneration(control->Admission));
            }
#endif
            return output; // No billboard fallback on failed/unsupported GPU policy.
        }
        auto consumer = TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>{};
        if (State->PrivateSelection.load())
        {
            const auto selected = std::atomic_load(&State->Selected);
            if (!selected || !selected->Host || selected->Host->terminal() || selected->Selector == 0 ||
                selected->bGpuRibbon) return output; // No billboard fallback for a GPU Ribbon cohort.
            consumer = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(selected->Owner,
                liberafx::gpu::captureGeneration(selected->Admission), selected->Selector);
            if (!consumer->CanSubmit()) return output;
        }
        else consumer = FLibraGpuParticleConsumerLease::AcquireLegacy(State->ParticleResources);
        if (!consumer) return output;
        const auto resourceOwner = consumer->Owner;
        auto particles = resourceOwner->Particles ? graph.RegisterExternalBuffer(resourceOwner->Particles) : nullptr;
        for (const auto& step : State->Flow)
        {
            if (!particles || step.Kind != TEXT("RenderSprite") || !State->Textures.IsValidIndex(step.Index) ||
                !State->Textures[step.Index].GetTexture()) continue;
            auto parameters = graph.AllocParameters<FLibraGpuBillboardPassParameters>();
            parameters->VS.ParticleData = graph.CreateSRV(particles);
            if (consumer->Selector != 0)
            {
                parameters->VS.SelectedReceipt = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->ParticleReceipt));
                parameters->VS.SelectedSelector = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->FrameSelector));
            }
            parameters->VS.ViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
            parameters->VS.PreViewTranslation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
            parameters->PS.BillboardTexture = State->Textures[step.Index].GetTexture();
            parameters->PS.TextureFlags = State->Textures[step.Index].bGenerated ? (State->Textures[step.Index].bGeneratedStraight ? 0u : State->Textures[step.Index].bGeneratedFields ? 2u : 3u) : 0u;
            const auto* material = State->RendererMaterials.Find(step.Id);
            if (!material) material = &State.Get();
            parameters->PS.PixelProgram = material->PixelProgram ? material->PixelProgram->GetReferencedTexture() : GWhiteTexture->TextureRHI.GetReference();
            parameters->PS.PixelTexture0 = material->PixelTextures[0] ? material->PixelTextures[0]->GetReferencedTexture() : GWhiteTexture->TextureRHI.GetReference();
            parameters->PS.PixelTexture1 = material->PixelTextures[1] ? material->PixelTextures[1]->GetReferencedTexture() : GWhiteTexture->TextureRHI.GetReference();
            parameters->PS.PixelTexture2 = material->PixelTextures[2] ? material->PixelTextures[2]->GetReferencedTexture() : GWhiteTexture->TextureRHI.GetReference();
            parameters->PS.PixelTexture3 = material->PixelTextures[3] ? material->PixelTextures[3]->GetReferencedTexture() : GWhiteTexture->TextureRHI.GetReference();
            parameters->PS.PixelCount = material->PixelCount; parameters->PS.PixelOutput = material->PixelOutput;
            if (resourceOwner->CustomData)
            {
                parameters->PS.PixelCustomData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->CustomData));
                parameters->PS.PixelCustomStride = State->CustomFloatStride;
            }
            parameters->PS.PixelTime = material->PixelTime; parameters->PS.PixelEmission = material->PixelEmission;
            parameters->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            parameters->PS.RenderTargets[0] = FRenderTargetBinding(output.Texture, ERenderTargetLoadAction::ELoad);
            AddLibraGpuBillboardRasterPass(graph, parameters, output.ViewRect, State->Capacity, view.GetFeatureLevel(),
                                           *State->ProfileName, step.BillboardBlend, State->RenderView(view, step),
                                           State->SpriteBuffer(graph, step),
                                           step.bSpriteAnimation ? step.SpritePartCount : 1, step.bSpriteAnimation, consumer);
        }
        if (particles && consumer->Selector == 0)
        {
            // W6-2: Ribbon Draws of these particles, from the points the last step built.
            static const FLibraGpuFlowStep topologyStep{};
            for (const auto& topology : State->Topologies)
                AddLibraGpuTopologyDrawPass(graph, view, topology, State->RenderView(view, topologyStep),
                    output.Texture, output.ViewRect, *State->ProfileName);
        }
        if (State->bFluid2D && State->bFluidVisible && State->FluidOutput)
        {
            auto parameters = graph.AllocParameters<FLibraFluidPlanePassParameters>();
            parameters->VS.ViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
            parameters->VS.ModelToWorld = State->FluidLocalToWorld;
            parameters->VS.PreViewTranslation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
            parameters->VS.DomainSize = FVector2f(State->FluidSettings.domainWidth * State->FluidSizeScale,
                State->FluidSettings.domainHeight * State->FluidSizeScale);
            parameters->PS.FluidOutput = graph.RegisterExternalTexture(State->FluidOutput.GetReference());
            parameters->PS.FluidSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            parameters->PS.RenderTargets[0] = FRenderTargetBinding(output.Texture, ERenderTargetLoadAction::ELoad);
            auto surface = FLibraFluidSurfaceParameters{};
            surface.Model = State->FluidSettings.model;
            if (surface.Model == 2) surface.Cells = FIntPoint(FMath::Min(State->FluidSettings.width - 1, 128u), FMath::Min(State->FluidSettings.height - 1, 128u));
            surface.Grid = FVector2f(State->FluidSettings.width, State->FluidSettings.height);
            surface.Domain = FVector2f(State->FluidSettings.domainWidth, State->FluidSettings.domainHeight);
            surface.InitialDepth = State->FluidSettings.initialWaterDepth; surface.HeightScale = State->FluidSizeScale;
            surface.IgnitionTemperature = State->FluidSettings.ignitionTemperature;
            surface.Camera = FVector3f(view.ViewMatrices.GetViewOrigin() + view.ViewMatrices.GetPreViewTranslation());
            surface.Fields = State->FluidFieldOutput ? graph.RegisterExternalTexture(State->FluidFieldOutput.GetReference()) : nullptr;
            AddLibraFluidPlaneRasterPass(graph, parameters, output.ViewRect,
                view.GetFeatureLevel(), *State->ProfileName, &surface);
        }
        return output;
    }

private:
    TSharedRef<FLibraGpuState, ESPMode::ThreadSafe> State;
    FSceneInterface* Scene;
};

ULibraGpuEffectRuntime::ULibraGpuEffectRuntime() = default;

ULibraGpuEffectRuntime::~ULibraGpuEffectRuntime() = default;

double ULibraGpuEffectRuntime::GetSimulationTime() const
{
    if (State && State->PrivateGpuRibbonPlayback.load() && State->GpuRibbonPlayback)
    {
        return State->GpuRibbonPlayback->Time; // GT recorded intent, NOT GPU ACK.
    }
    if (State && State->PrivateSelection.load())
    {
        const auto selected = std::atomic_load(&State->Selected);
        return selected ? selected->Elapsed : 0;
    }
    return Elapsed;
}

bool ULibraGpuEffectRuntime::RejectSelectedMutation()
{
    if (!State || !State->PrivateSelection.load())
    {
        return false;
    }
    check(IsInGameThread());
    LastError = TEXT("Private selected verification freezes renderer/simulation inputs; reset before changing them.");
    return true;
}

TSharedPtr<ISceneViewExtension, ESPMode::ThreadSafe> ULibraGpuEffectRuntime::GetSceneViewExtension() const
{
    return ViewExtension;
}

bool ULibraGpuEffectRuntime::SetEffect(ULibraGpuEffectAsset* newEffect)
{
    FString error;
    if (newEffect && !newEffect->ValidateProgram(error))
    {
        LastError = MoveTemp(error);
        return false;
    }
    Stop();
    FluidConfiguration.Reset();
    Effect = newEffect;
    GeneratedTextureSources.Reset();
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::SetFluid2D(const liberafx::gpu::Fluid2DSettings& settings,
    float sizeScale, const FMatrix44f& localToWorld, bool visible, bool automaticPlane)
{
    check(IsInGameThread());
    if (!liberafx::gpu::validFluid2DSettings(settings) || !FMath::IsFinite(sizeScale) ||
        sizeScale <= 0 || sizeScale > 10000 || !IsFiniteAffineDrawTransform(localToWorld))
    {
        LastError = TEXT("Invalid 2D fluid settings, sizeScale, or affine presentation transform.");
        return false;
    }
    Stop();
    Effect = nullptr;
    FluidConfiguration = MakeShared<FLibraGpuFluid2DConfiguration, ESPMode::ThreadSafe>();
    FluidConfiguration->Settings = settings;
    FluidConfiguration->SizeScale = sizeScale;
    FluidConfiguration->LocalToWorld = localToWorld;
    FluidConfiguration->bVisible = visible;
    FluidConfiguration->bAutomaticPlane = automaticPlane;
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::SetFluidPresentation(const FMatrix44f& localToWorld, bool visible)
{
    check(IsInGameThread());
    if (!FluidConfiguration || !IsFiniteAffineDrawTransform(localToWorld) ||
        (FluidConfiguration->bRequiresInvertibleMapping && FMath::Abs(localToWorld.Determinant()) < 1.e-8f))
    {
        LastError = TEXT("Fluid presentation requires a configured fluid and finite affine transform.");
        return false;
    }
    FluidConfiguration->LocalToWorld = localToWorld;
    FluidConfiguration->bVisible = visible;
    if (State)
    {
        auto state = State;
        auto nextTransform = localToWorld;
        ENQUEUE_RENDER_COMMAND(LibraGpuFluidPresentation)(
            [state, nextTransform, visible = visible && FluidConfiguration->bAutomaticPlane](FRHICommandListImmediate&)
            {
                state->FluidLocalToWorld = nextTransform;
                state->bFluidVisible = visible;
            });
    }
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::IsFluid2D() const
{
    return FluidConfiguration.IsValid();
}

bool ULibraGpuEffectRuntime::BindGeneratedTexture(const FString& resourceId,
    ULibraGpuEffectRuntime* producer, const FString& outputId)
{
    if (RejectSelectedMutation()) return false;
    check(IsInGameThread());
    const auto* binding = Effect ? Effect->GetTextures().FindByPredicate(
        [&](const auto& texture) { return texture.Id == resourceId && texture.IsGenerated(); }) : nullptr;
    if (!binding || !producer || !producer->State || !producer->State->bFluid2D ||
        outputId != binding->GeneratedOutputId)
    {
        LastError = TEXT("Generated GPU texture binding is invalid or its producer is inactive.");
        return false;
    }
    if (binding->bGeneratedPlaneCoordinates)
    {
        if (!producer->FluidConfiguration || FMath::Abs(producer->FluidConfiguration->LocalToWorld.Determinant()) < 1.e-8f)
        {
            LastError = TEXT("Generated field coordinates require an invertible producer transform.");
            return false;
        }
        producer->FluidConfiguration->bRequiresInvertibleMapping = true;
    }
    GeneratedTextureSources.Add(resourceId, producer->State);
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::ConfigureEmitter(float emitterSpawnRate, int32 seed, bool canonicalSimulation)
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

bool ULibraGpuEffectRuntime::SetDynamicSpawnRate(double rate)
{
    if ((!State || !State->PrivateGpuRibbonPlayback.load()) && RejectSelectedMutation()) return false;
    if (!FMath::IsFinite(rate) || rate < 0 || rate > 1000000)
    {
        LastError = TEXT("GPU spawn rate must be finite and between 0 and 1000000.");
        return false;
    }
    InvalidateParticleScope();
    DynamicSpawnRate = rate;
    return true;
}

void ULibraGpuEffectRuntime::SetWorldFieldData(const uint32* words, int32 count)
{
    check(IsInGameThread());
    if (!words || count <= 0) { WorldFieldData.Reset(); return; }
    // A fresh array per frame: the render thread keeps reading the previous one until its tick runs.
    WorldFieldData = MakeShared<const TArray<uint32>, ESPMode::ThreadSafe>(words, count);
}

bool ULibraGpuEffectRuntime::SetEmitterTransform(const FMatrix44f& matrix)
{
    if ((!State || !State->PrivateGpuRibbonPlayback.load()) && RejectSelectedMutation()) return false;
    check(IsInGameThread());
    if (!IsFiniteAffineDrawTransform(matrix)) { LastError = TEXT("Emitter Matrix must be finite and affine."); return false; }
    InvalidateParticleScope();
    EmitterTransform = matrix;
    if (State && State->PrivateGpuRibbonPlayback.load() && State->GpuRibbonPlayback)
    {
        State->GpuRibbonPlayback->EmitterRows = matrix;
    }
    return true;
}

void ULibraGpuEffectRuntime::QueueBurst(uint32 count)
{
    check(IsInGameThread());
    if (!State) return;
    const auto remaining = uint64(State->Capacity) > uint64(PendingBurst) ? uint64(State->Capacity) - uint64(PendingBurst) : 0ull;
    const auto admitted = static_cast<uint32>(FMath::Min<uint64>(remaining, count));
    if (admitted != 0) InvalidateParticleScope();
    PendingBurst += admitted;
}

void ULibraGpuEffectRuntime::ClearPendingBursts()
{
    if (PendingBurst != 0) InvalidateParticleScope();
    PendingBurst = 0;
}

void ULibraGpuEffectRuntime::InvalidateParticleScope()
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

bool ULibraGpuEffectRuntime::SetRenderBasis(const liberafx::CoordinateBasis& basis)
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
    if (State)
    {
        auto state = State;
        ENQUEUE_RENDER_COMMAND(LibraGpuSetRenderBasis)([state, basis, effectToHost](FRHICommandListImmediate&)
        {
            state->bHasRenderBasis = true;
            state->RenderBasis = basis;
            state->EffectToHost = effectToHost;
            state->UnitsPerMetre = float(basis.unitsPerMetre);
        });
    }
    return true;
}

bool ULibraGpuEffectRuntime::SetDrawTransform(const FMatrix44f& drawTransform, bool connected)
{
    if ((!State || !State->PrivateGpuRibbonPlayback.load() || !State->bCanonicalSimulation) && RejectSelectedMutation()) return false;
    check(IsInGameThread());
    TRACE_CPUPROFILER_EVENT_SCOPE(LibraGpu_SetDrawTransform);
    if (connected && !IsFiniteAffineDrawTransform(drawTransform))
    {
        LastError = TEXT("GPU draw Matrix must be finite and affine so its bounds remain conservative.");
        return false;
    }
    auto nextAuthoredTransform = connected ? drawTransform : FMatrix44f::Identity;
    auto nextDrawTransform = nextAuthoredTransform;
    if (connected)
    {
        auto owner = Owner.Get();
        if (!owner || owner->GetActorLocation().ContainsNaN())
        {
            LastError = TEXT("GPU draw Matrix requires a finite emitter anchor.");
            return false;
        }
        auto anchor = bCanonicalSimulation ? FVector3f::ZeroVector : FVector3f(owner->GetActorLocation());
        if (!FMath::IsFinite(anchor.X) || !FMath::IsFinite(anchor.Y) || !FMath::IsFinite(anchor.Z))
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
    const auto hasMappedFields = Effect && Effect->GetTextures().ContainsByPredicate(
        [](const auto& texture) { return texture.bGeneratedPlaneCoordinates; });
    if (hasMappedFields && FMath::Abs(nextDrawTransform.Determinant()) < 1.e-8f)
    {
        LastError = TEXT("Generated field sampling requires an invertible consumer Matrix.");
        return false;
    }
    InvalidateParticleScope();
    AuthoredDrawTransform = nextAuthoredTransform;
    DrawTransform = nextDrawTransform;
    bHasDrawTransform = connected;
    if (State)
    {
        auto state = State;
        auto nextTransform = DrawTransform;
        ENQUEUE_RENDER_COMMAND(LibraGpuSetDrawTransform)([state, nextTransform](FRHICommandListImmediate&)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(LibraGpu_ApplyDrawTransform);
            if (!liberafx::gpu::captureGeneration(state->ScopeEpoch).isCurrent()) return;
            if (!state->PrivateGpuRibbonPlayback.load())
            {
                state->ScopeEpoch->invalidate();
            }
            state->DrawTransform = nextTransform;
        });
    }
    LastError.Reset();
    return true;
}

void ULibraGpuEffectRuntime::LoadSoftEffect()
{
    ++LoadGeneration;
    if (LoadHandle) LoadHandle->CancelHandle();
    LoadHandle.Reset();
    if (SoftEffect.IsNull()) return;
    auto generation = LoadGeneration;
    auto weak = TWeakObjectPtr<ULibraGpuEffectRuntime>(this);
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

bool ULibraGpuEffectRuntime::ResetEffect()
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
    if (GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        LastError = TEXT("GPU particle and fluid execution require Shader Model 5.");
        return false;
    }
    auto state = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    state->ProfileName = GetPathName();
    if (FluidConfiguration)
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
        state->FluidLocalToWorld = FluidConfiguration->LocalToWorld;
        state->bFluidVisible = FluidConfiguration->bVisible && FluidConfiguration->bAutomaticPlane;
        // Allocate and publish before borrowed engine textures are initialized.
        // A zero-duration dispatch establishes water's initial state without injection.
        ENQUEUE_RENDER_COMMAND(LibraGpuInitializeFluid)([state](FRHICommandListImmediate& commands)
        {
            state->DispatchFluid(commands, 0);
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
        state->Kernels = Effect->GetKernels();
        state->Flow = Effect->GetFlow();
        state->DrawTransform = DrawTransform;
        if (bHasRenderBasis)
        {
            state->bHasRenderBasis = true;
            state->RenderBasis = RenderBasis;
            state->EffectToHost = RenderEffectToHost;
            state->UnitsPerMetre = float(RenderBasis.unitsPerMetre);
        }
        for (const auto& texture : Effect->GetTextures())
        {
            FLibraGpuRenderTexture binding;
            binding.bBuiltinWhite = texture.bBuiltinWhite;
            binding.bGenerated = texture.IsGenerated();
            binding.bGeneratedFields = texture.GeneratedOutputId == TEXT("FieldOutput");
            binding.bGeneratedStraight = texture.GeneratedOutputId == TEXT("ColorOutput");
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
            // Generated outputs initialize on the render queue before consumer dispatch.
            // Inspect only external textures here; reading a producer's RHI state on
            // the game thread would race its queued zero-duration initialization.
            if (texture.bFlowMap && !binding.bGenerated && !binding.GetTexture())
            {
                LastError = TEXT("FlowMap texture has no initialized GPU resource.");
                return false;
            }
            state->Textures.Add(MoveTemp(binding));
        }
        for (const auto& kernel : state->Kernels)
            state->MaximumRegisters = FMath::Max(state->MaximumRegisters, ComponentPacketWord(kernel.Bytes, 16));
        for (const auto& draw : Effect->GetTopologyDraws())
        {
            auto& topology = state->Topologies.AddDefaulted_GetRef();
            topology.Draw = draw;
            if (draw.Texture) topology.Texture = draw.Texture->TextureReference.TextureReferenceRHI;
        }
        if (Effect->GetFieldSource().IsSource())
        {
            state->FieldReadback = MakeUnique<FLibraGpuFieldReadback>();
            state->FieldReadback->Source = Effect->GetFieldSource();
        }
    }
    if (State)
    {
        const auto previous = std::atomic_load(&State->Selected);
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
    State = MoveTemp(state);
    ViewExtension.Reset();
    if (owner->GetWorld()->Scene)
        ViewExtension = FSceneViewExtensions::NewExtension<FLibraGpuViewExtension>(State.ToSharedRef(), owner->GetWorld()->Scene);
    SpawnCursor = FrameIndex = 0;
    Elapsed = SpawnRemainder = 0;
    PendingBurst = 0;
    LastError.Reset();
    return true;
}

bool ULibraGpuEffectRuntime::Play()
{
    if (State && State->PrivateGpuRibbonPlayback.load() && State->GpuRibbonPlayback &&
        (State->GpuRibbonPlayback->Material || State->GpuRibbonPlayback->Preview))
    {
        auto error = FString{};
        if (GetPrivateRibbonFailure(error))
        {
            LastError = error;
            bIsPlaying = false;
            return false;
        }
    }
    if (!State && !ResetEffect()) return false;
    bIsPlaying = true;
    return true;
}

void ULibraGpuEffectRuntime::Pause()
{
    if (State && State->PrivateGpuRibbonPlayback.load() && State->GpuRibbonPlayback &&
        (State->GpuRibbonPlayback->Material || State->GpuRibbonPlayback->Preview))
    {
        check(IsInGameThread());
        bIsPlaying = false; // Preserve immutable display/scope; Tick still validates it.
        return;
    }
    InvalidateParticleScope();
    bIsPlaying = false;
}

bool ULibraGpuEffectRuntime::GetPreviewBounds(FBox& outBounds) const
{
    if (State && State->PrivateGpuRibbonPlayback.load())
    {
        // Actual World bounds are reduced from committed particles/derived
        // vertices on GPU for each view. An Actor-shifted local CPU box would
        // move old World history and cannot represent a moving Trail.
        return false;
    }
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
    else outBounds = LocalPreviewBounds.ShiftBy(Owner->GetActorLocation());
    return !outBounds.Min.ContainsNaN() && !outBounds.Max.ContainsNaN();
}

void ULibraGpuEffectRuntime::Stop()
{
    if (State)
    {
        if (State->PrivateSelection.load()) check(IsInGameThread());
        const auto ribbon = State->GpuRibbonPlayback;
        if (ribbon)
        {
            ribbon->Admission->close(); // Revoke the whole Sprite/Ribbon batch.
        }
        if (ribbon && ribbon->Material)
        {
            RevokePrivateRibbonApprovalEpoch(ribbon->Material->Approval.Epoch);
        }
        if (ribbon && ribbon->Preview)
        {
            RevokePrivateRibbonApprovalEpoch(ribbon->Preview->epoch);
        }
        const auto selected = std::atomic_load(&State->Selected);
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
        ENQUEUE_RENDER_COMMAND(LibraGpuStopFluid)([state](FRHICommandListImmediate&)
        {
            state->bFluidVisible = false;
            state->FluidOutput.SafeRelease();
            state->FluidFieldOutput.SafeRelease();
            state->FluidColorOutput.SafeRelease();
            state->FluidFields.Reset();
        });
    }
    State.Reset();
    SpawnCursor = FrameIndex = 0;
    Elapsed = SpawnRemainder = 0;
    PendingBurst = 0;
    DrawTransform = FMatrix44f::Identity;
    AuthoredDrawTransform = FMatrix44f::Identity;
    bHasDrawTransform = false;
}

void ULibraGpuEffectRuntime::Initialize(AActor* owner)
{
    Stop();
    Owner = owner;
    if (!owner)
    {
        LastError = TEXT("GPU runtime owner is unavailable.");
    }
}

void ULibraGpuEffectRuntime::Tick(float deltaTime, float emissionDelta)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(LibraGpu_SubmitFrame);
    if (State && State->PrivateGpuRibbonPlayback.load())
    {
        if (bIsPlaying)
        {
            TickGpuRibbonPlayback(deltaTime,emissionDelta);
        }
        return;
    }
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
    if (State->bFluid2D)
    {
        Elapsed += deltaTime;
        auto state = State;
        auto frame = FLibraGpuFrame{};
        frame.Delta = deltaTime;
        ENQUEUE_RENDER_COMMAND(LibraGpuFluidTick)([state, frame](FRHICommandListImmediate& commandList)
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
    auto position = bCanonicalSimulation ? FVector3f::ZeroVector : FVector3f(owner->GetActorLocation());
    if (!FMath::IsFinite(position.X) || !FMath::IsFinite(position.Y) || !FMath::IsFinite(position.Z))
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
    FLibraGpuFrame frame;
    frame.SpawnStart = SpawnCursor;
    frame.SpawnCount = count;
    frame.Seed = uint32(EmitterSeed);
    frame.Frame = FrameIndex++;
    frame.Delta = deltaTime;
    frame.Time = float(FMath::Min(Elapsed, double(MAX_flt)));
    frame.Position = position;
    frame.EmitterTransform = EmitterTransform;
    frame.WorldFields = WorldFieldData;
    SpawnCursor = (SpawnCursor + count) % uint32(State->Capacity);
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LibraGpuTick)([state, frame](FRHICommandListImmediate& commandList)
    {
        state->Dispatch(commandList, frame);
    });
}

void ULibraGpuEffectRuntime::BeginDestroy()
{
    ++LoadGeneration;
    if (LoadHandle) LoadHandle->CancelHandle();
    LoadHandle.Reset();
    Stop();
    Super::BeginDestroy();
}

#if !UE_BUILD_SHIPPING
static bool WaitForLibraGpuReadback(FRHICommandListImmediate& commandList, FRHIGPUMemoryReadback& readback)
{
    if (RHIGetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        readback.Wait(commandList, readback.GetLastCopyGPUMask());
        return true;
    }
    // The D3D12 fence can exist before its command list has been submitted.
    commandList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!readback.IsReady())
    {
        if (FPlatformTime::Seconds() >= deadline)
        {
            return false;
        }
        FPlatformProcess::SleepNoStats(0.001f);
    }
    return true;
}

#include "LibraGpuSelectedVerification.inc"
#endif

#include "LibraGpuRibbonPresentation.inc"

#if !UE_BUILD_SHIPPING
bool ULibraGpuEffectRuntime::ReadParticlesForTest(int32 count, TArray<uint8>& bytes, FString& report)
{
    bytes.Reset();
    if (!State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || State->PrivateSelection.load())
    {
        report = TEXT("No playing SM5 GPU instance with a legacy particle buffer.");
        return false;
    }
    auto state = State;
    count = FMath::Clamp(count, 1, int32(state->Capacity));
    bytes.SetNumZeroed(count * 80);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuTestParticleReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLibraGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit() || !consumer->Owner->Particles) return;
        FRHIGPUBufferReadback readback(TEXT("LibraGpu.TestParticles"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(consumer->Owner->Particles), bytes.Num());
        graph.Execute();
        if (!WaitForLibraGpuReadback(commandList, readback) || !consumer->IsCurrent()) return;
        if (const auto* data = readback.Lock(bytes.Num()))
        {
            FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied) { bytes.Reset(); report = TEXT("GPU particle readback was not available."); }
    return copied;
}

#endif

const FLibraGpuFieldSource* ULibraGpuEffectRuntime::GetFieldSource() const
{
    return State && State->FieldReadback ? &State->FieldReadback->Source : nullptr;
}

void ULibraGpuEffectRuntime::SetFieldReduceEnabled(bool enabled)
{
    if (State && State->FieldReadback) State->FieldReadback->bEnabled.store(enabled);
}

bool ULibraGpuEffectRuntime::ConsumeFieldPoints(TArray<double>& points, TArray<uint64>& ids, int32& latencySteps)
{
    return State && State->FieldReadback && State->FieldReadback->Consume(points, ids, latencySteps);
}

#if !UE_BUILD_SHIPPING
int32 ULibraGpuEffectRuntime::GetTopologyCount() const
{
    return State ? State->Topologies.Num() : 0;
}

bool ULibraGpuEffectRuntime::ReadTopologyForTest(int32 index, int32 pointCount, TArray<uint32>& counters,
    TArray<FVector4f>& points, FString& report)
{
    counters.Reset();
    points.Reset();
    if (!State || GUsingNullRHI || !State->Topologies.IsValidIndex(index))
    {
        report = TEXT("No playing GPU instance with that topology.");
        return false;
    }
    auto state = State;
    counters.SetNumZeroed(8);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuTestTopologyReadback)([state, index, pointCount, &counters, &points, &copied](FRHICommandListImmediate& commandList)
    {
        const auto& topology = state->Topologies[index];
        if (!topology.Counters || !topology.Points) return;
        const auto floats = FMath::Clamp(pointCount, 0, int32(topology.Points->Desc.NumElements / 3)) * 3;
        FRHIGPUBufferReadback counterReadback(TEXT("LibraGpu.TestTopologyCounters"));
        FRHIGPUBufferReadback pointReadback(TEXT("LibraGpu.TestTopologyPoints"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &counterReadback, graph.RegisterExternalBuffer(topology.Counters), 32);
        if (floats) AddEnqueueCopyPass(graph, &pointReadback, graph.RegisterExternalBuffer(topology.Points), floats * 16);
        graph.Execute();
        if (!WaitForLibraGpuReadback(commandList, counterReadback) || (floats && !WaitForLibraGpuReadback(commandList, pointReadback))) return;
        if (const auto* data = counterReadback.Lock(32)) FMemory::Memcpy(counters.GetData(), data, 32);
        counterReadback.Unlock();
        if (floats)
        {
            points.SetNumZeroed(floats);
            if (const auto* data = pointReadback.Lock(floats * 16)) FMemory::Memcpy(points.GetData(), data, floats * 16);
            pointReadback.Unlock();
        }
        copied = true;
    });
    FlushRenderingCommands();
    if (!copied) report = TEXT("GPU topology readback was not available.");
    return copied;
}

bool ULibraGpuEffectRuntime::VerifyGpuSmoke(FString& report)
{
    if (!State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No playing SM5 GPU instance.");
        return false;
    }
    auto state = State;
    auto sampleCount = FMath::Min(state->Capacity, 32);
    TArray<uint8> bytes;
    bytes.SetNumZeroed(sampleCount * 80);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuDevelopmentReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        auto consumer = TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>{};
        if (state->PrivateSelection.load())
        {
            const auto selected = std::atomic_load(&state->Selected);
            if (!selected || selected->Selector == 0) return;
#if WITH_DEV_AUTOMATION_TESTS
            copied = ReadLibraGpuSelectedDiagnostic(commandList, selected, bytes);
#endif
            return;
        }
        else consumer = FLibraGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit()) return;
        const auto resourceOwner = consumer->Owner;
        if (!resourceOwner->Particles) return;
        FRHIGPUBufferReadback readback(TEXT("LibraGpu.DevelopmentSmoke"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->Particles), bytes.Num());
        graph.Execute();
        if (!WaitForLibraGpuReadback(commandList, readback))
        {
            return;
        }
        if (!consumer->IsCurrent()) return;
        auto data = readback.Lock(bytes.Num());
        if (data)
        {
            FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied)
    {
        report = TEXT("GPU readback was not available.");
        return false;
    }
    auto alive = 0;
    auto firstCustom2 = 0.0f;
    for (auto i = 0; i < sampleCount; ++i)
    {
        uint32 live = 0;
        FMemory::Memcpy(&live, bytes.GetData() + i * 80 + 68, sizeof(live));
        if (live == 0) continue;
        ++alive;
        if (alive == 1) FMemory::Memcpy(&firstCustom2, bytes.GetData() + i * 80 + 76, sizeof(firstCustom2));
        for (auto offset = 0; offset < 64; offset += 4)
        {
            uint32 bits = 0;
            FMemory::Memcpy(&bits, bytes.GetData() + i * 80 + offset, sizeof(bits));
            if ((bits & 0x7f800000u) == 0x7f800000u)
            {
                report = TEXT("GPU readback contained a nonfinite live particle.");
                return false;
            }
        }
    }
    report = FString::Printf(TEXT("GpuRegisterInterpreter capacity=%d sampled=%d alive=%d nativeTextures=%d custom2=%.3f pixelCount=%u"),
        state->Capacity, sampleCount, alive, state->Textures.Num(), firstCustom2, state->PixelCount);
    return alive > 0;
}

bool ULibraGpuEffectRuntime::VerifyGeneratedTextureFramebuffer(FString& report)
{
    if (!State || State->bFluid2D || GUsingNullRHI) return false;
    auto state = State;
    int32 colored = 0;
    bool resolved = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuGeneratedFramebuffer)([state, &colored, &resolved](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLibraGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer) return;
        const auto resourceOwner = consumer->Owner;
        if (!resourceOwner->Particles || state->Textures.Num() != 1 || !state->Textures[0].bGenerated) return;
        auto owner = state->Textures[0].GeneratedOwner;
        if (!owner || owner->bFluidVisible || !state->Textures[0].GetTexture()) return;
        resolved = true;
        FRHIGPUTextureReadback readback(TEXT("LibraGpu.GeneratedFramebuffer"));
        FRDGBuilder graph(commandList);
        auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(128, 128),
            PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
            TEXT("LibraGpu.GeneratedFramebuffer"));
        AddClearRenderTargetPass(graph, target);
        auto draw = graph.AllocParameters<FLibraGpuBillboardPassParameters>();
        draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->Particles));
        draw->VS.ViewProjection = FMatrix44f(FPlane4f(.008f, 0, 0, 0), FPlane4f(0, .008f, 0, 0),
            FPlane4f(0, 0, 0, 0), FPlane4f(0, 0, .5f, 1));
        draw->VS.PreViewTranslation = FVector3f::ZeroVector;
        draw->PS.BillboardTexture = state->Textures[0].GetTexture();
        draw->PS.TextureFlags = 3;
        draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
        draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
        AddLibraGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 128, 128), state->Capacity, GMaxRHIFeatureLevel,
                                       TEXT("LibraGpu.GeneratedConsumer"), state->Flow.Last().BillboardBlend,
                                       LibraGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), state->Flow.Last().SizeScale,
                                           FMatrix44f::Identity, &state->Flow.Last()),
                                       state->SpriteBuffer(graph, state->Flow.Last()),
                                       state->Flow.Last().bSpriteAnimation ? state->Flow.Last().SpritePartCount : 1,
                                       state->Flow.Last().bSpriteAnimation, consumer);
        AddEnqueueCopyPass(graph, &readback, target);
        graph.Execute();
        if (!WaitForLibraGpuReadback(commandList, readback)) return;
        if (!consumer->IsCurrent()) return;
        int32 pitch = 0;
        if (auto pixels = static_cast<const uint8*>(readback.Lock(pitch)))
            for (auto y = 0; y < 128; ++y)
                for (auto x = 0; x < 128; ++x)
                {
                    const auto* pixel = pixels + (y * pitch + x) * 4;
                    if (pixel[0] > 2 && pixel[0] > pixel[1] * 1.4f && pixel[1] > pixel[2]) ++colored;
                }
        readback.Unlock();
    });
    FlushRenderingCommands();
    report = FString::Printf(TEXT("Generated DyeOutput GPU texture: native binding=%d, source plane hidden, consumer colored pixels=%d"), resolved, colored);
    return resolved && colored > 0;
}

bool ULibraGpuEffectRuntime::VerifyFluid2DReadback(TArray<FLinearColor>& pixels, FString& report)
{
    pixels.Reset();
    if (!State || !State->bFluid2D || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active 2D fluid instance on a real SM5 GPU.");
        return false;
    }
    auto state = State;
    auto width = static_cast<int32>(state->FluidSettings.width);
    auto height = static_cast<int32>(state->FluidSettings.height);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuFluidReadback)(
        [state, width, height, &pixels, &copied](FRHICommandListImmediate& commandList)
        {
            if (!state->FluidOutput) return;
            FRHIGPUTextureReadback readback(TEXT("LibraGpu.Fluid2DOutput"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback,
                graph.RegisterExternalTexture(state->FluidOutput.GetReference()));
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback)) return;
            auto rowPitch = int32{};
            const auto* data = static_cast<const uint8*>(readback.Lock(rowPitch));
            if (!data) return;
            pixels.Reserve(width * height);
            for (auto y = 0; y < height; ++y)
            {
                auto row = reinterpret_cast<const FFloat16*>(data + y * rowPitch * 4 * sizeof(FFloat16));
                for (auto x = 0; x < width; ++x)
                {
                    const auto* rgba = row + x * 4;
                    pixels.Emplace(rgba[0].GetFloat(), rgba[1].GetFloat(),
                        rgba[2].GetFloat(), rgba[3].GetFloat());
                }
            }
            readback.Unlock();
            copied = true;
        });
    FlushRenderingCommands();
    if (!copied || pixels.Num() != width * height)
    {
        pixels.Reset();
        report = TEXT("The fluid output texture readback was unavailable.");
        return false;
    }
    auto nonzero = 0;
    for (const auto& pixel : pixels)
    {
        if (!FMath::IsFinite(pixel.R) || !FMath::IsFinite(pixel.G) ||
            !FMath::IsFinite(pixel.B) || !FMath::IsFinite(pixel.A))
        {
            pixels.Reset();
            report = TEXT("Fluid output contained a nonfinite RGBA16F texel.");
            return false;
        }
        if (pixel.R > 0.0001f || pixel.G > 0.0001f || pixel.B > 0.0001f || pixel.A > 0.0001f)
            ++nonzero;
    }
    report = FString::Printf(TEXT("Fluid2D RGBA16F readback: %dx%d, nonzero=%d"),
        width, height, nonzero);
    return true;
}

bool ULibraGpuEffectRuntime::VerifyFluid2DSettings(uint32 width, uint32 height, uint32 pressureIterations)
{
    if (!State || !State->bFluid2D) return false;
    auto matches = false;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LibraGpuFluidSettingsProof)(
        [state, width, height, pressureIterations, &matches](FRHICommandListImmediate&)
        {
            matches = state->FluidSettings.width == width &&
                state->FluidSettings.height == height &&
                state->FluidSettings.pressureIterations == pressureIterations;
        });
    FlushRenderingCommands();
    return matches;
}

bool ULibraGpuEffectRuntime::VerifyFluid2DPresentation(const FMatrix44f& localToWorld, bool visible)
{
    if (!State || !State->bFluid2D) return false;
    auto matches = false;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LibraGpuFluidPresentationProof)(
        [state, localToWorld, visible, &matches](FRHICommandListImmediate&)
        {
            matches = state->bFluidVisible == visible;
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    matches &= FMath::IsNearlyEqual(
                        state->FluidLocalToWorld.M[row][column], localToWorld.M[row][column]);
        });
    FlushRenderingCommands();
    return matches;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
void TestWord(TArray<uint8>& bytes, int32 offset, uint32 value)
{
    for (auto i = 0; i < 4; ++i) bytes[offset + i] = uint8(value >> (i * 8));
}

FLibraGpuKernelPacket TestPacket(bool update, float movement)
{
    FLibraGpuKernelPacket packet;
    packet.bUpdate = update;
    packet.Bytes.SetNumZeroed(update ? 320 : 64);
    FMemory::Memcpy(packet.Bytes.GetData(), "LGPK", 4);
    TestWord(packet.Bytes, 4, 1);
    TestWord(packet.Bytes, 8, 64);
    TestWord(packet.Bytes, 12, update ? 4 : 0);
    TestWord(packet.Bytes, 16, update ? 3 : 0);
    TestWord(packet.Bytes, 20, update ? 1 : 0);
    TestWord(packet.Bytes, 24, 80);
    TestWord(packet.Bytes, 28, 48);
    TestWord(packet.Bytes, 48, update ? 1 : 0);
    if (!update) return packet;
    for (auto n = 0; n < 4; ++n)
    {
        auto base = 64 + n * 64;
        TestWord(packet.Bytes, base + 8, MAX_uint32);
        TestWord(packet.Bytes, base + 12, MAX_uint32);
        TestWord(packet.Bytes, base + 16, MAX_uint32);
        TestWord(packet.Bytes, base + 28, MAX_uint32);
        TestWord(packet.Bytes, base + 20, 5);
    }
    TestWord(packet.Bytes, 64, 1);
    TestWord(packet.Bytes, 128, 0);
    TestWord(packet.Bytes, 132, 1);
    uint32 bits;
    FMemory::Memcpy(&bits, &movement, sizeof(bits));
    TestWord(packet.Bytes, 160, bits);
    TestWord(packet.Bytes, 192, 3);
    TestWord(packet.Bytes, 196, 2);
    TestWord(packet.Bytes, 200, 0);
    TestWord(packet.Bytes, 204, 1);
    TestWord(packet.Bytes, 256, 18);
    TestWord(packet.Bytes, 260, MAX_uint32);
    TestWord(packet.Bytes, 264, 2);
    return packet;
}

FLibraGpuKernelPacket FlowMapTestPacket()
{
    FLibraGpuKernelPacket packet;
    packet.Id = TEXT("wind");
    packet.bUpdate = true;
    packet.Bytes.SetNumZeroed(256);
    FMemory::Memcpy(packet.Bytes.GetData(), "LGPK", 4);
    TestWord(packet.Bytes, 4, 1);
    TestWord(packet.Bytes, 8, 64);
    TestWord(packet.Bytes, 12, 3);
    TestWord(packet.Bytes, 16, 2);
    TestWord(packet.Bytes, 20, 1);
    TestWord(packet.Bytes, 24, 80);
    TestWord(packet.Bytes, 28, 48);
    TestWord(packet.Bytes, 48, 1);

    auto missing = MAX_uint32;
    TestWord(packet.Bytes, 64, 1);
    TestWord(packet.Bytes, 68, 0);
    TestWord(packet.Bytes, 72, missing);
    TestWord(packet.Bytes, 76, missing);
    TestWord(packet.Bytes, 80, missing);
    TestWord(packet.Bytes, 84, 5);
    TestWord(packet.Bytes, 88, 0);
    TestWord(packet.Bytes, 92, missing);

    TestWord(packet.Bytes, 128, 41);
    TestWord(packet.Bytes, 132, 1);
    TestWord(packet.Bytes, 136, 0);
    TestWord(packet.Bytes, 140, missing);
    TestWord(packet.Bytes, 144, missing);
    TestWord(packet.Bytes, 148, 5);
    TestWord(packet.Bytes, 152, 0);
    TestWord(packet.Bytes, 156, 1);
    for (auto index = 0; index < 4; ++index)
    {
        float value = index < 2 ? -1.0f : 2.0f;
        uint32 bits = 0;
        FMemory::Memcpy(&bits, &value, sizeof(bits));
        TestWord(packet.Bytes, 160 + index * 4, bits);
    }

    TestWord(packet.Bytes, 192, 18);
    TestWord(packet.Bytes, 196, missing);
    TestWord(packet.Bytes, 200, 1);
    TestWord(packet.Bytes, 204, missing);
    TestWord(packet.Bytes, 208, missing);
    TestWord(packet.Bytes, 212, 5);
    TestWord(packet.Bytes, 216, 1);
    TestWord(packet.Bytes, 220, missing);
    return packet;
}

FString FlowMapTestBundle(const FString& texturePath)
{
    auto packet = FlowMapTestPacket();
    return FString::Printf(
        TEXT("{\"version\":1,\"purpose\":\"SourceExport\",\"runtimeExecuted\":false,")
        TEXT("\"canonicalJson\":\"{\\\"version\\\":1}\",\"usf\":\"source only\",\"metadata\":{\"version\":1,")
        TEXT("\"capacity\":1,\"particleStride\":80,\"uniformBufferBytes\":48,")
        TEXT("\"contentHash\":\"2430f1a2ad2982d0067885488a4c89e21ad1d7c83b115ba8f1b20acc88dfaea8\",")
        TEXT("\"sourceHash\":\"cc8bac8c92ab27cddfc0cbf92f17d23b43f2cae747744de80f25fe546a24ff5e\",")
        TEXT("\"purpose\":\"SourceExport\",\"runtimeExecuted\":false,\"format\":\"Usf\",")
        TEXT("\"resources\":[{\"id\":\"wind\",\"kind\":\"FlowMap2D\",\"register\":0,")
        TEXT("\"flowMap\":{\"axisU\":\"Y\",\"axisV\":\"X\",\"worldMinimumU\":-1,\"worldMaximumU\":1,")
        TEXT("\"worldMinimumV\":-1,\"worldMaximumV\":1}}],")
        TEXT("\"flow\":[{\"kind\":\"Update\",\"kernelId\":\"wind\"}]},")
        TEXT("\"kernels\":[{\"id\":\"wind\",\"stage\":\"Update\",\"packet\":\"%s\"}],")
        TEXT("\"textures\":[{\"id\":\"wind\",\"objectPath\":\"%s\"}]}"),
        *FBase64::Encode(packet.Bytes), *texturePath);
}

struct FTestParticle
{
    FVector4f PositionAge = FVector4f(0, 0, 0, 0);
    FVector4f VelocityLifetime = FVector4f(0, 0, 0, 0);
    FVector4f Color = FVector4f(0, 0, 0, 0);
    FVector4f SizeRotation = FVector4f(0, 0, 0, 0);
    FUintVector4 SeedAlive = FUintVector4(0, 0, 0, 0);
};
static_assert(sizeof(FTestParticle) == 80);

TSharedRef<FLibraGpuState, ESPMode::ThreadSafe> TestState(float movement)
{
    auto state = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    state->Capacity = 1;
    state->MaximumRegisters = 3;
    state->Kernels.Add(TestPacket(false, 0));
    state->Kernels.Add(TestPacket(true, movement));
    FLibraGpuFlowStep spawn;
    spawn.Kind = TEXT("Spawn");
    spawn.Index = 0;
    FLibraGpuFlowStep update;
    update.Kind = TEXT("Update");
    update.Index = 1;
    state->Flow = {spawn, update};
    return state;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuScopeLifetimeTest,
    "Libra.GPU.Scope.PhysicalRetirementDoesNotRevokeDescendants",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuScopeLifetimeTest::RunTest(const FString& parameters)
{
    // CPU admission/ownership only. No RHI buffers, receipts, shader execution,
    // or synthetic GPU Ready state is created by this test.
    auto state = TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>(
        MakeShared<FLibraGpuState, ESPMode::ThreadSafe>());
    const auto scope = state->ScopeEpoch;
    auto root = TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    auto rootLease = FLibraGpuParticleConsumerLease::AcquireLegacy(root.ToSharedRef());
    if (!TestTrue(TEXT("Live legacy scope admits an initial lease"), rootLease.IsValid())) return false;
    auto child = TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(
        MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(scope, rootLease->ScopeTicket));
    auto childLease = TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(
        MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(child.ToSharedRef()));
    const auto descendant = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(scope, childLease->ScopeTicket);
    const auto descendantLease = FLibraGpuParticleConsumerLease(descendant);
    const auto rootWeak = TWeakPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(root);
    const auto childWeak = TWeakPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(child);
    TestTrue(TEXT("Descendant inherits the scope origin, not its ancestor physical epoch"),
        descendantLease.ScopeTicket.origin == scope && descendantLease.ScopeTicket.origin != root->Epoch &&
        descendantLease.ScopeTicket.origin != child->Epoch);
    TestFalse(TEXT("Candidate provenance cannot enter legacy draw/readback before commit"),
        FLibraGpuParticleConsumerLease::AcquireLegacy(child.ToSharedRef()).IsValid());

    root->RetirePhysical();
    TestFalse(TEXT("Retiring a physical owner revokes its own lease"), rootLease->IsCurrent());
    TestTrue(TEXT("Root physical close preserves child and descendant admission"),
        childLease->IsCurrent() && descendantLease.IsCurrent());
    rootLease.Reset();
    root.Reset();
    state.Reset();
    TestFalse(TEXT("Descendants do not retain their physical root or State"), rootWeak.IsValid());
    TestTrue(TEXT("Root destruction does not close the logical scope"), descendantLease.IsCurrent());

    child->Epoch->invalidate();
    TestFalse(TEXT("Local physical mutation revokes that owner's old lease"), childLease->IsCurrent());
    TestTrue(TEXT("Intermediate physical mutation does not revoke descendants"), descendantLease.IsCurrent());
    childLease.Reset();
    child.Reset();
    TestFalse(TEXT("Intermediate physical owner can retire independently"), childWeak.IsValid());
    TestTrue(TEXT("Descendant remains current after all ancestors retire"), descendantLease.IsCurrent());

    scope->invalidate();
    TestFalse(TEXT("Normal scope mutation revokes inherited leases"), descendantLease.IsCurrent());
    const auto fresh = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(scope);
    const auto freshLease = FLibraGpuParticleConsumerLease::AcquireLegacy(fresh);
    TestTrue(TEXT("Nonterminal scope mutation admits a fresh legacy revision"),
        freshLease && freshLease->IsCurrent());
    scope->invalidate(); // GT is ahead of the RT's normal mutable frame.
    TestTrue(TEXT("GT admission revocation does not drop an already-recorded normal RT draw"),
        freshLease && !freshLease->IsCurrent() && freshLease->CanSubmit());
    const auto foreign = std::make_shared<liberafx::gpu::GenerationEpoch>();
    foreign->invalidate();
    foreign->invalidate(); // Same numeric revision as scope, different origin.
    TestEqual(TEXT("Foreign-origin fixture uses the same numeric scope revision"), foreign->value(), scope->value());
    const auto mismatched = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(
        scope, liberafx::gpu::captureGeneration(foreign));
    TestFalse(TEXT("Equal numeric revisions from another scope are not interchangeable"),
        FLibraGpuParticleConsumerLease(mismatched).IsCurrent());
    scope->close();
    TestTrue(TEXT("Terminal scope close suppresses even an already-recorded normal draw"),
        freshLease && !freshLease->CanSubmit());
    TestTrue(TEXT("Scope close revokes leases but does not close a physical epoch"),
        freshLease && !freshLease->IsCurrent() && liberafx::gpu::captureGeneration(fresh->Epoch).isCurrent());
    TestFalse(TEXT("Closed scope refuses new draw/readback acquisition"),
        FLibraGpuParticleConsumerLease::AcquireLegacy(fresh).IsValid());
    scope->invalidate();
    TestEqual(TEXT("Closed scope cannot be reopened by normal mutation"), scope->value(), std::uint64_t{0});

    // Actual GT Stop must close the stable scope handle, not whichever physical
    // owner the render thread might have selected after initialization.
    auto runtime = TStrongObjectPtr<ULibraGpuEffectRuntime>(NewObject<ULibraGpuEffectRuntime>());
    runtime->State = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    runtime->State->Capacity = 8;
    const auto expectScopeRevoked = [&](const TCHAR* label, auto mutate)
    {
        const auto ticket = liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch);
        mutate();
        TestFalse(label, ticket.isCurrent());
    };
    expectScopeRevoked(TEXT("Emitter configuration revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Emitter configuration accepted"), runtime->ConfigureEmitter(10, 7));
    });
    expectScopeRevoked(TEXT("Dynamic rate revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Dynamic rate accepted"), runtime->SetDynamicSpawnRate(5));
    });
    expectScopeRevoked(TEXT("Emitter Matrix revokes pending scope work"), [&]()
    {
        TestTrue(TEXT("Emitter Matrix accepted"), runtime->SetEmitterTransform(FMatrix44f::Identity));
    });
    expectScopeRevoked(TEXT("Queued burst revokes pending scope work"), [&]() { runtime->QueueBurst(1); });
    expectScopeRevoked(TEXT("Clearing a burst revokes pending scope work"), [&]() { runtime->ClearPendingBursts(); });
    expectScopeRevoked(TEXT("Pause revokes pending scope work"), [&]() { runtime->Pause(); });
    expectScopeRevoked(TEXT("A failed reset still aborts pending scope work"), [&]()
    {
        TestFalse(TEXT("Reset without a live owner is rejected"), runtime->ResetEffect());
    });
    TestTrue(TEXT("Rejected reset preserves the old scope for subsequent legacy playback"),
        liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch).isCurrent());
    const auto stoppedPhysical = runtime->State->ParticleResources;
    const auto stoppedLease = FLibraGpuParticleConsumerLease::AcquireLegacy(stoppedPhysical);
    const auto stoppedChild = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(
        runtime->State->ScopeEpoch, liberafx::gpu::captureGeneration(runtime->State->ScopeEpoch));
    const auto stoppedChildLease = FLibraGpuParticleConsumerLease(stoppedChild);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the runtime state on GT"), runtime->HasRuntimeState());
    TestTrue(TEXT("Stop revokes both selected and descendant admission"),
        stoppedLease && !stoppedLease->IsCurrent() && !stoppedChildLease.IsCurrent());
    TestTrue(TEXT("Stop does not retire or rewrite a retained physical payload"),
        liberafx::gpu::captureGeneration(stoppedPhysical->Epoch).isCurrent());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuInterpreterShaderCompileTest,
    "Libra.GPU.Compute.InterpreterShaderCompilation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuInterpreterShaderCompileTest::RunTest(const FString& parameters)
{
    TShaderMapRef<FLibraGpuInterpreterCS> shader(
        GetGlobalShaderMap(GMaxRHIFeatureLevel), FLibraGpuInterpreterCS::FPermutationDomain{});
    TestTrue(TEXT("GPU interpreter shader is compiled for the current feature level"), shader.IsValid());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuInterpreterReadbackTest,
    "Libra.GPU.Compute.SpawnUpdateReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuInterpreterReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    auto first = TestState(1);
    auto edited = TestState(3);
    FTestParticle result[3]{};
    ENQUEUE_RENDER_COMMAND(LibraGpuReadbackTest)([first, edited, &result](FRHICommandListImmediate& commandList)
    {
        auto read = [&commandList](const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state, FTestParticle& output)
        {
            FRHIGPUBufferReadback readback(TEXT("LibraGpu.TestReadback"));
            FRDGBuilder graph(commandList);
            const auto resourceOwner = state->ParticleResources;
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->Particles), sizeof(FTestParticle));
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback))
            {
                return;
            }
            if (const auto* data = readback.Lock(sizeof(FTestParticle)))
            {
                FMemory::Memcpy(&output, data, sizeof(FTestParticle));
                readback.Unlock();
            }
        };
        FLibraGpuFrame frame;
        frame.SpawnCount = 1;
        frame.Delta = 0.5f;
        first->Dispatch(commandList, frame);
        read(first, result[0]);
        edited->Dispatch(commandList, frame);
        read(edited, result[1]);
        first->Dispatch(commandList, frame);
        read(first, result[2]);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Spawn and update produced a live particle"), result[0].SeedAlive.Y == 1);
    TestTrue(TEXT("GPU position changed"), FMath::IsNearlyEqual(result[0].PositionAge.X, 1.0f));
    TestTrue(TEXT("GPU age advanced"), FMath::IsNearlyEqual(result[0].PositionAge.W, 0.5f));
    TestTrue(TEXT("GPU color initialized"), FMath::IsNearlyEqual(result[0].Color.X, 1.0f));
    TestTrue(TEXT("Different IR produced different GPU position"), FMath::IsNearlyEqual(result[1].PositionAge.X, 3.0f));
    TestTrue(TEXT("Lifetime killed the particle"), result[2].SeedAlive.Y == 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuInactiveRecordingTest,
    "Libra.GPU.Compute.InactiveRecording",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuInactiveRecordingTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for inactive recording."));
        return false;
    }
    const auto state = TestState(1);
    state->Capacity = 3; // Active lane, new birth, and untouched dead lane.
    auto rejected = false;
    auto independent = false;
    auto unchanged = false;
    auto preserved = false;
    auto simulated = false;
    auto witnessed = false;
    auto invalidOrder = false;
    auto leased = false;
    auto identitySealed = false;
    auto legacyIdentityRejected = false;
    auto physicalIndependent = false;
    auto legacyMutationRevoked = false;
    auto selectorFinalized = false;
    auto selectorRejected = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuInactiveRecording)(
        [state, &rejected, &independent, &unchanged, &preserved, &simulated, &witnessed, &invalidOrder, &leased, &identitySealed,
            &legacyIdentityRejected, &physicalIndependent, &legacyMutationRevoked, &selectorFinalized, &selectorRejected](FRHICommandListImmediate& commandList)
    {
        auto error = FString{};
        auto frame = FLibraGpuFrame{};
        frame.Delta = 0.125f;
        frame.SpawnCount = 1;
        const auto source = state->ParticleResources;
        rejected = !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        auto emptyFrame = frame;
        emptyFrame.SpawnCount = 0;
        state->Dispatch(commandList, emptyFrame); // Real empty initialized scope.
        const auto firstIdentity = state->RecordInactiveFrame(commandList, frame, error);
        const auto secondIdentity = firstIdentity ?
            state->RecordInactiveFrame(commandList, emptyFrame, error, firstIdentity) : nullptr;
        const auto descendantLease = secondIdentity ?
            FLibraGpuParticleConsumerLease::AcquireImmutable(secondIdentity.ToSharedRef()) : nullptr;
        if (firstIdentity && descendantLease && descendantLease->IsCurrent())
        {
            firstIdentity->RetirePhysical(); // Physical source retirement only.
            physicalIndependent = descendantLease->IsCurrent();
        }
        state->Dispatch(commandList, frame);
        legacyMutationRevoked = descendantLease && !descendantLease->IsCurrent();
        {
            FRDGBuilder graph(commandList);
            // Unused custom placeholder and register lanes carry nonzero bits.
            AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(source->CustomData)), 0x12345678u);
            AddClearUAVPass(graph, graph.CreateUAV(graph.RegisterExternalBuffer(source->Registers)), 0x9abcdef0u);
            graph.Execute();
        }
        const auto read = [&](const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 bytes, TArray<uint8>& output)
        {
            FRHIGPUBufferReadback readback(TEXT("LibraGpu.InactiveReadback"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(buffer), bytes);
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback))
            {
                return false;
            }
            const auto* data = readback.Lock(bytes);
            if (!data)
            {
                return false;
            }
            output.SetNumUninitialized(bytes);
            FMemory::Memcpy(output.GetData(), data, bytes);
            readback.Unlock();
            return true;
        };
        auto before = TArray<uint8>{};
        if (firstIdentity && secondIdentity)
        {
            auto first = TArray<uint8>{}, second = TArray<uint8>{}, ids = TArray<uint8>{}, nextIds = TArray<uint8>{};
            auto firstSelector = TArray<uint8>{}, secondSelector = TArray<uint8>{};
            if (read(firstIdentity->ParticleReceipt, 36, first) && read(secondIdentity->ParticleReceipt, 36, second) &&
                read(firstIdentity->IdentityIds, 3 * 8, ids) && read(secondIdentity->IdentityIds, 3 * 8, nextIds) &&
                read(firstIdentity->FrameSelector, 4, firstSelector) && read(secondIdentity->FrameSelector, 4, secondSelector))
            {
                auto a = std::array<uint32, 9>{}, b = std::array<uint32, 9>{};
                FMemory::Memcpy(a.data(), first.GetData(), 36);
                FMemory::Memcpy(b.data(), second.GetData(), 36);
                auto birthId = uint64{};
                FMemory::Memcpy(&birthId, ids.GetData(), 8);
                identitySealed = a[0] == 1 && b[0] == 1 && a[3] == 1 && a[4] == 0 && a[5] == 1 &&
                    a[6] == 2 && b[6] == 5 && b[3] == 1 && b[4] == 0 && b[5] == 0 && a[1] == b[1] && a[2] == b[2] &&
                    (a[7] != b[7] || a[8] != b[8]) && birthId == 1 && ids == nextIds;
                auto selectedA = uint32{}, selectedB = uint32{};
                FMemory::Memcpy(&selectedA, firstSelector.GetData(), 4);
                FMemory::Memcpy(&selectedB, secondSelector.GetData(), 4);
                selectorFinalized = identitySealed && selectedA == 5 && selectedB == 6 &&
                    a[1] == uint32(firstIdentity->RecordedScope) && a[2] == uint32(firstIdentity->RecordedScope >> 32) &&
                    a[7] == uint32(firstIdentity->RecordedNonce) && a[8] == uint32(firstIdentity->RecordedNonce >> 32) &&
                    b[1] == uint32(secondIdentity->RecordedScope) && b[2] == uint32(secondIdentity->RecordedScope >> 32) &&
                    b[7] == uint32(secondIdentity->RecordedNonce) && b[8] == uint32(secondIdentity->RecordedNonce >> 32);
            }
        }
        auto custom = TArray<uint8>{};
        auto registers = TArray<uint8>{};
        if (!read(source->Particles, 3 * 80, before) || !read(source->CustomData, 4, custom) ||
            !read(source->Registers, 3 * 3 * 16, registers))
        {
            return;
        }
        frame.SpawnStart = 1;
        const auto programCount = state->Programs.Num();
        auto pending = state->RecordInactiveFrame(commandList, frame, error);
        if (!pending || !error.IsEmpty())
        {
            return;
        }
        independent = pending->Particles.GetReference() != source->Particles.GetReference() &&
            pending->CustomData.GetReference() != source->CustomData.GetReference() &&
            pending->Registers.GetReference() != source->Registers.GetReference() &&
            &state->ParticleResources.Get() == &source.Get() &&
            state->Programs.Num() == programCount;
        auto after = TArray<uint8>{};
        auto pendingParticles = TArray<uint8>{};
        auto pendingCustom = TArray<uint8>{};
        auto pendingRegisters = TArray<uint8>{};
        auto afterCustom = TArray<uint8>{};
        auto afterRegisters = TArray<uint8>{};
        if (!read(source->Particles, 3 * 80, after) ||
            !read(source->CustomData, 4, afterCustom) || !read(source->Registers, 3 * 3 * 16, afterRegisters) ||
            !read(pending->Particles, 3 * 80, pendingParticles) || !read(pending->CustomData, 4, pendingCustom) ||
            !read(pending->Registers, 3 * 3 * 16, pendingRegisters))
        {
            return;
        }
        unchanged = before == after && custom == afterCustom && registers == afterRegisters;
        preserved = custom == pendingCustom &&
            FMemory::Memcmp(registers.GetData() + 6 * 16, pendingRegisters.GetData() + 6 * 16, 3 * 16) == 0;
        auto previous = FTestParticle{};
        auto updated = FTestParticle{};
        auto born = FTestParticle{};
        FMemory::Memcpy(&previous, before.GetData(), 80);
        FMemory::Memcpy(&updated, pendingParticles.GetData(), 80);
        FMemory::Memcpy(&born, pendingParticles.GetData() + 80, 80);
        simulated = updated.PositionAge.W > previous.PositionAge.W && born.SeedAlive.Y == 1;
        auto trace = TArray<uint8>{};
        auto rejectedReceipt = TArray<uint8>{};
        if (read(pending->ParticleReceipt, 36, rejectedReceipt))
        {
            auto status = uint32{};
            FMemory::Memcpy(&status, rejectedReceipt.GetData(), 4);
            legacyIdentityRejected = (status & 2u) != 0;
            auto rejectedSelector = TArray<uint8>{};
            if (read(pending->FrameSelector, 4, rejectedSelector))
            {
                auto selected = uint32{};
                FMemory::Memcpy(&selected, rejectedSelector.GetData(), 4);
                selectorRejected = legacyIdentityRejected && selected == 0;
            }
        }
        if (read(pending->ExecutionTrace, 4 * 8, trace))
        {
            auto words = std::array<uint32, 8>{};
            FMemory::Memcpy(words.data(), trace.GetData(), sizeof(words));
            witnessed = pending->ExecutionPasses == 2 && words[0] == 2 && words[2] == 2 && words[4] == 2 &&
                words[1] == 0 && words[3] == 1 && words[5] == 0 && words[6] == 0 && words[7] == 0 &&
                !source->ExecutionTrace;
        }
        frame.SpawnCount = uint32(state->Capacity) + 1;
        rejected = rejected && !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        frame.SpawnCount = 1;
        state->TestTraceFirstOrdinal = 1; // Skip ordinal one on the REAL interpreter path.
        const auto invalid = state->RecordInactiveFrame(commandList, frame, error);
        state->TestTraceFirstOrdinal = 0;
        if (invalid && read(invalid->ExecutionTrace, 4 * 8, trace) && read(source->Particles, 3 * 80, after))
        {
            auto failure = uint32{};
            FMemory::Memcpy(&failure, trace.GetData() + 3 * 8, 4);
            invalidOrder = failure != 0 && before == after;
        }
        const auto consumer = FLibraGpuParticleConsumerLease::AcquireImmutable(pending.ToSharedRef());
        if (consumer && consumer->IsImmutable() && consumer->IsCurrent())
        {
            const auto weak = TWeakPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(pending);
            pending.Reset(); // The consumer, not the producer, now owns this payload.
            state->ScopeEpoch->invalidate();
            auto retained = TArray<uint8>{};
            leased = weak.IsValid() && !consumer->IsCurrent() &&
                read(consumer->Owner->Particles, 3 * 80, retained) && retained == pendingParticles;
            state->ScopeEpoch->close();
            leased = leased && !consumer->IsCurrent() &&
                !state->RecordInactiveFrame(commandList, frame, error) && !error.IsEmpty();
        }
        // All waits above are test readbacks, not production stage receipts.
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Uninitialized and invalid frames reject with a reason"), rejected);
    TestTrue(TEXT("Inactive payloads are independent and never selected"), independent);
    TestTrue(TEXT("Active particle/custom/register bytes are unchanged"), unchanged);
    TestTrue(TEXT("Custom and untouched register data survive the copy"), preserved);
    TestTrue(TEXT("Real interpreter spawn AND update execute on inactive data"), simulated);
    TestTrue(TEXT("Every real kernel lane completed in order and only the admitted birth was marked"), witnessed);
    TestTrue(TEXT("Real ready receipts finalize their candidate-local selectors"), selectorFinalized);
    TestTrue(TEXT("A failed receipt cannot finalize its candidate selector"), selectorRejected);
    TestTrue(TEXT("Missing first ordinal sets sticky GPU failure without changing the source"), invalidOrder);
    TestTrue(TEXT("Const consumer retains its payload after producer release and source revocation"), leased);
    TestTrue(TEXT("Real prepare/spawn/update/seal chain binds stable birth IDs to scope/generation/nonce"), identitySealed);
    TestTrue(TEXT("Untracked legacy live particles never acquire invented birth identities"), legacyIdentityRejected);
    TestTrue(TEXT("Actual recorded descendant survives its parent's physical retirement"), physicalIndependent);
    TestTrue(TEXT("Actual legacy dispatch revokes recorded descendant admission"), legacyMutationRevoked);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuBillboardReadbackTest,
    "Libra.GPU.Render.BillboardFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuBillboardReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for framebuffer proof."));
        return false;
    }
    auto state = TestState(0);
    int32 litPixels[3]{}, leftPixels = 0, rightPixels = 0;
    auto translated = FMatrix44f::Identity;
    translated.M[0][3] = 0.75f;
    ENQUEUE_RENDER_COMMAND(LibraGpuFramebufferTest)([state, &litPixels, &leftPixels, &rightPixels, translated](FRHICommandListImmediate& commandList)
    {
        auto render = [&commandList](const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& renderState,
            int32& lit, int32* left, int32* right, const FMatrix44f& drawTransform)
        {
            FRHIGPUTextureReadback readback(TEXT("LibraGpu.FramebufferProof"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(32, 32),
                PF_R8G8B8A8, FClearValueBinding::Black,
                TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LibraGpu.TestFramebuffer"));
            AddClearRenderTargetPass(graph, target);
            auto draw = graph.AllocParameters<FLibraGpuBillboardPassParameters>();
            const auto resourceOwner = renderState->ParticleResources;
            draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->Particles));
            draw->VS.ViewProjection = FMatrix44f::Identity;
            draw->VS.PreViewTranslation = FVector3f::ZeroVector;
            draw->PS.BillboardTexture = GWhiteTexture->TextureRHI;
            draw->PS.TextureFlags = 0;
            draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
            draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
            AddLibraGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 32, 32), 1,
                GMaxRHIFeatureLevel, TEXT("LibraGpu.TestBillboards"),
                ELibraGpuBillboardBlend::Alpha, LibraGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), 1, drawTransform));
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback))
            {
                return;
            }
            int32 pitch = 0;
            auto pixels = static_cast<const uint8*>(readback.Lock(pitch));
            if (pixels)
            {
                for (auto y = 0; y < 32; ++y)
                    for (auto x = 0; x < 32; ++x)
                    {
                        auto pixel = pixels + (y * pitch + x) * 4;
                        if (pixel[0] > 16 || pixel[1] > 16 || pixel[2] > 16)
                        {
                            ++lit;
                            if (left && x < 16) ++*left;
                            if (right && x >= 16) ++*right;
                        }
                    }
            }
            readback.Unlock();
        };
        FLibraGpuFrame frame;
        frame.SpawnCount = 1;
        frame.Delta = 0.5f;
        state->Dispatch(commandList, frame);
        render(state, litPixels[0], nullptr, nullptr, FMatrix44f::Identity);
        auto anchoredState = TestState(0);
        auto anchoredFrame = frame;
        anchoredFrame.Position = FVector3f(10, 0, 0);
        anchoredState->Dispatch(commandList, anchoredFrame);
        render(anchoredState, litPixels[1], &leftPixels, &rightPixels,
            RelativeToEmitter(translated, anchoredFrame.Position));
        state->Dispatch(commandList, frame);
        render(state, litPixels[2], nullptr, nullptr, FMatrix44f::Identity);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("GPU billboard vertex/pixel pipeline produced framebuffer pixels"), litPixels[0] > 512);
    TestTrue(TEXT("Connected draw Matrix rebases world-space particles and transforms the draw"), litPixels[1] > 512);
    TestTrue(TEXT("Translated draw Matrix moves billboard pixels to the expected side"), rightPixels > leftPixels);
    TestEqual(TEXT("Dead particles produce no framebuffer pixels"), litPixels[2], 0);
    auto sourceBounds = FBox(FVector(-1), FVector(1));
    auto rotatedScaled = FMatrix44f::Identity;
    rotatedScaled.M[0][0] = 0;
    rotatedScaled.M[0][1] = -1;
    rotatedScaled.M[1][0] = 2;
    rotatedScaled.M[1][1] = 0;
    rotatedScaled.M[0][3] = 0.75f;
    auto transformedBounds = FBox(ForceInit);
    TestTrue(TEXT("Affine draw Matrix produces conservative transformed bounds"),
        TransformGpuBounds(sourceBounds, rotatedScaled, transformedBounds));
    TestTrue(TEXT("Transformed bounds include authored translation and rotation/scale"),
        FMath::IsNearlyEqual(transformedBounds.Min.X, -0.25, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Max.X, 1.75, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Min.Y, -2.0, 1e-5) &&
        FMath::IsNearlyEqual(transformedBounds.Max.Y, 2.0, 1e-5));
    AddInfo(FString::Printf(TEXT("GPU framebuffer proof: identity=%d translated=%d dead=%d pixels"), litPixels[0], litPixels[1], litPixels[2]));
    return true;
}

namespace
{
FString LibraGpuFixturePath(const FString& name)
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LibraRuntimeForUnreal"));
    return plugin ? FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LibraGpuRuntime/Private/Tests/Fixtures"), name) : FString();
}

TSharedPtr<FJsonObject> LibraGpuReadReference(const FString& name)
{
    FString text;
    TSharedPtr<FJsonObject> result;
    if (FFileHelper::LoadFileToString(text, *LibraGpuFixturePath(name)))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), result);
    return result;
}

ULibraGpuEffectAsset* LibraGpuReadFixture(const FString& name, FString& error)
{
    FString text;
    if (!FFileHelper::LoadFileToString(text, *LibraGpuFixturePath(name + TEXT(".lfxgpu"))))
    {
        error = TEXT("Missing generated canonical UE GPU fixture.");
        return nullptr;
    }
    auto asset = NewObject<ULibraGpuEffectAsset>();
    return asset->ImportBundle(text, error) ? asset : nullptr;
}

FVector4f LibraGpuReferenceVector(const TSharedPtr<FJsonObject>& object, const FString& field,
    FVector4f fallback = FVector4f(0, 0, 0, 0))
{
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!object->TryGetArrayField(field, values)) return fallback;
    auto result = fallback;
    for (auto i = 0; i < FMath::Min(values->Num(), 4); ++i) result[i] = float((*values)[i]->AsNumber());
    return result;
}

FTestParticle LibraGpuReferenceInput(const TSharedPtr<FJsonObject>& reference)
{
    FTestParticle result;
    result.PositionAge = LibraGpuReferenceVector(reference, TEXT("inputPosition"));
    result.VelocityLifetime = LibraGpuReferenceVector(reference, TEXT("inputVelocity"));
    result.VelocityLifetime.W = 1000;
    result.Color = LibraGpuReferenceVector(reference, TEXT("inputColor"), FVector4f(1, 1, 1, 1));
    result.SizeRotation = FVector4f(1, 1, 0, 0);
    double seed = 0;
    reference->TryGetNumberField(TEXT("seed"), seed);
    result.SeedAlive = FUintVector4(uint32(seed), 1, 0, 0);
    return result;
}

bool LibraGpuEvaluateReferences(ULibraGpuEffectAsset* asset, const FString& kernelId,
    const TArray<FTestParticle>& inputs, TArray<FTestParticle>& outputs)
{
    auto kernel = asset->GetKernels().FindByPredicate([&kernelId](const FLibraGpuKernelPacket& packet) { return packet.Id == kernelId; });
    if (!kernel || inputs.IsEmpty()) return false;
    auto state = MakeShared<FLibraGpuState, ESPMode::ThreadSafe>();
    state->Capacity = inputs.Num();
    state->Kernels.Add(*kernel);
    state->MaximumRegisters = ComponentPacketWord(kernel->Bytes, 16);
    for (const auto& texture : asset->GetTextures())
    {
        FLibraGpuRenderTexture binding;
        binding.bBuiltinWhite = texture.bBuiltinWhite;
        if (texture.Texture)
        {
            binding.Reference = texture.Texture->TextureReference.TextureReferenceRHI;
        }
        state->Textures.Add(MoveTemp(binding));
    }
    FLibraGpuFlowStep step;
    step.Kind = kernel->bUpdate ? TEXT("Update") : TEXT("Spawn");
    step.Index = 0;
    state->Flow.Add(step);
    state->TestInitialParticles.SetNumUninitialized(inputs.Num() * sizeof(FTestParticle));
    FMemory::Memcpy(state->TestInitialParticles.GetData(), inputs.GetData(), state->TestInitialParticles.Num());
    outputs.SetNum(inputs.Num());
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuReferenceReadback)([state, &outputs, &copied](FRHICommandListImmediate& commandList)
    {
        FLibraGpuFrame frame;
        state->Dispatch(commandList, frame);
        FRHIGPUBufferReadback readback(TEXT("LibraGpu.CanonicalReference"));
        FRDGBuilder graph(commandList);
        auto bytes = outputs.Num() * sizeof(FTestParticle);
        const auto resourceOwner = state->ParticleResources;
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->Particles), bytes);
        graph.Execute();
        if (!WaitForLibraGpuReadback(commandList, readback))
        {
            return;
        }
        auto data = readback.Lock(bytes);
        if (data)
        {
            FMemory::Memcpy(outputs.GetData(), data, bytes);
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    return copied;
}

bool LibraGpuReferenceClose(FAutomationTestBase& test, const FString& label, const FVector4f& actual,
    const FVector4f& expected, int32 components, float absolute, float relative = 0)
{
    auto passed = true;
    for (auto i = 0; i < components; ++i)
        passed &= test.TestTrue(FString::Printf(TEXT("%s lane%d actual=%.9g expected=%.9g"), *label, i, actual[i], expected[i]),
            FMath::IsFinite(actual[i]) && FMath::Abs(actual[i] - expected[i]) <= absolute + relative * FMath::Abs(expected[i]));
    return passed;
}
}

#include "LibraGpuRibbonPresentationTests.inc"
#include "LibraGpuRibbonViewGeometryTests.inc"
#include "LibraGpuRibbonIndexedDrawTests.inc"
#include "LibraGpuRibbonMaterialBindingTests.inc"
#include "LibraGpuRibbonPreviewTests.inc"
#include "LibraGpuRibbonViewRoutingTests.inc"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuDefaultEmitterRendererTest,
    "Libra.GPU.Render.AuthoredDefaultEmitterBuiltinWhite",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuDefaultEmitterRendererTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for authored starter rendering proof."));
        return false;
    }
    FString error;
    auto asset = LibraGpuReadFixture(TEXT("white-emitter"), error);
    if (!asset) { AddError(error); return false; }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LibraGpuStarterRenderWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    auto actor = world->SpawnActor<AActor>();
    if (!actor) { world->DestroyWorld(false); return false; }
    auto runtime = NewObject<ULibraGpuEffectRuntime>(actor);
    runtime->Initialize(actor);
    TestTrue(TEXT("Actual GPU runtime accepts the canonical default starter"), runtime->SetEffect(asset));
    TestTrue(TEXT("Actual GPU runtime starts playback"), runtime->Play());
    runtime->Tick(0.2f);
    auto state = runtime->State;
    if (!state)
    {
        AddError(runtime->LastError);
        runtime->Stop();
        world->DestroyWorld(false);
        return false;
    }
    auto copied = false;
    FTestParticle first;
    auto readParticle = [&copied, &first, &state]()
    {
        copied = false;
        ENQUEUE_RENDER_COMMAND(LibraGpuStarterParticle)([&copied, &first, state](FRHICommandListImmediate& commandList)
        {
            const auto resourceOwner = state->ParticleResources;
            if (!resourceOwner->Particles) return;
            FRHIGPUBufferReadback readback(TEXT("LibraGpu.StarterParticle"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->Particles), sizeof(first));
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback))
            {
                return;
            }
            if (auto data = readback.Lock(sizeof(first)))
            {
                FMemory::Memcpy(&first, data, sizeof(first));
                copied = true;
            }
            readback.Unlock();
        });
        FlushRenderingCommands();
    };
    readParticle();
    TestTrue(TEXT("Actual starter Spawn+Update dispatched to GPU"), copied);
    TestEqual(TEXT("Canonical Size stays 0.1; visibility is not a synthetic large particle"), first.SizeRotation.X, 0.1f);
    TestTrue(TEXT("Canonical gravity/position/age execute on GPU"),
        FMath::IsNearlyEqual(first.VelocityLifetime.Y, 1.038f, 0.0001f) &&
        FMath::IsNearlyEqual(first.PositionAge.Y, 0.2076f, 0.0001f) &&
        FMath::IsNearlyEqual(first.PositionAge.W, 0.2f, 0.0001f) && first.SeedAlive.Y == 1);
    int32 litPixels[3]{};
    int32 centerGreen[2]{};
    ENQUEUE_RENDER_COMMAND(LibraGpuStarterFramebuffer)([state, &litPixels, &centerGreen](FRHICommandListImmediate& commandList)
    {
        auto render = [&commandList, state](int32& lit, int32* green, ELibraGpuBillboardBlend blend, float sizeScale)
        {
            FRHIGPUTextureReadback readback(TEXT("LibraGpu.AuthoredStarterFramebuffer"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(128, 128),
                PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
                TEXT("LibraGpu.StarterFramebuffer"));
            AddClearRenderTargetPass(graph, target);
            auto draw = graph.AllocParameters<FLibraGpuBillboardPassParameters>();
            const auto resourceOwner = state->ParticleResources;
            draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(resourceOwner->Particles));
            // Perspective at 200 UE units, 90-degree FOV, Y-forward/Z-up: not an identity/huge-quad test.
            draw->VS.ViewProjection = FMatrix44f(
                FPlane4f(1, 0, 0, 0), FPlane4f(0, 0, 0, 1),
                FPlane4f(0, 1, 0, 0), FPlane4f(0, 0, 100, 200));
            draw->VS.PreViewTranslation = FVector3f::ZeroVector;
            draw->PS.BillboardTexture = state->Textures[0].GetTexture();
            draw->PS.TextureFlags = 0;
            draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
            draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
            AddLibraGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 128, 128), state->Capacity,
                GMaxRHIFeatureLevel, TEXT("LibraGpu.TestStarter"), blend,
                LibraGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 0, 1), sizeScale));
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback))
            {
                return;
            }
            int32 pitch = 0;
            if (auto pixels = static_cast<const uint8*>(readback.Lock(pitch)))
            {
                for (auto y = 0; y < 128; ++y)
                    for (auto x = 0; x < 128; ++x)
                    {
                        auto pixel = pixels + (y * pitch + x) * 4;
                        if (pixel[0] > 16 || pixel[1] > 16 || pixel[2] > 16) ++lit;
                    }
                if (green) *green = pixels[(64 * pitch + 64) * 4 + 1];
            }
            readback.Unlock();
        };
        render(litPixels[0], nullptr, state->Flow.Last().BillboardBlend, state->Flow.Last().SizeScale);
        render(litPixels[1], nullptr, state->Flow.Last().BillboardBlend, 1);
        render(litPixels[2], &centerGreen[0], ELibraGpuBillboardBlend::Alpha, 100);
        render(litPixels[2], &centerGreen[1], ELibraGpuBillboardBlend::Additive, 100);
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Explicit white/default Size0.1 renders visible pixels at a realistic camera distance"), litPixels[0] >= 16);
    TestTrue(TEXT("Explicit renderer sizeScale fixes the centimeter subpixel starter"), litPixels[0] > litPixels[1]);
    TestTrue(TEXT("Additive and alpha material presets actually produce different framebuffer colors"),
        centerGreen[1] > centerGreen[0] + 30);
    runtime->Pause();
    auto paused = first;
    runtime->Tick(0.25f);
    readParticle();
    TestTrue(TEXT("Pause preserves actual GPU particle bytes"), copied && FMemory::Memcmp(&first, &paused, sizeof(first)) == 0);
    TestTrue(TEXT("Resume retains the same GPU state"), runtime->Play());
    runtime->Tick(0.1f);
    readParticle();
    TestTrue(TEXT("Resume advances real GPU age"), copied && first.PositionAge.W > paused.PositionAge.W);
    auto previousState = TWeakPtr<FLibraGpuState, ESPMode::ThreadSafe>(state);
    auto previousResources = TWeakPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    auto consumerResources = TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>(state->ParticleResources);
    FString editedBundle;
    if (FFileHelper::LoadFileToString(editedBundle, *LibraGpuFixturePath(TEXT("white-emitter.lfxgpu"))))
    {
        editedBundle = editedBundle.Replace(TEXT("builtin:unlit-additive"), TEXT("builtin:unlit-alpha"));
        auto alphaAsset = ULibraGpuEffectAsset::CreateInMemory(actor, editedBundle, error);
        TestTrue(TEXT("Accepted material edit can replace the GPU runtime effect"), alphaAsset && runtime->SetEffect(alphaAsset));
        TestTrue(TEXT("Material edit starts a fresh renderer snapshot"), runtime->Play() && runtime->State != state);
        TestEqual(TEXT("Effect replacement closes the old scope independently of retained physical resources"),
            consumerResources->ScopeEpoch->value(), std::uint64_t{0});
        TestTrue(TEXT("Effect replacement allocates a different scope token"),
            runtime->State && runtime->State->ScopeEpoch != consumerResources->ScopeEpoch);
        TestTrue(TEXT("Replacement owns a separate particle payload"),
            runtime->State && &runtime->State->ParticleResources.Get() != consumerResources.Get());
        if (runtime->State)
            TestEqual(TEXT("Replacement actually selects alpha instead of additive"),
                runtime->State->Flow.Last().BillboardBlend, ELibraGpuBillboardBlend::Alpha);
    }
    else AddError(TEXT("Missing starter fixture for material replacement test."));
    state.Reset();
    FlushRenderingCommands();
    TestFalse(TEXT("Replacing the effect releases the previous render state"), previousState.IsValid());
    TestTrue(TEXT("An acquired consumer retains its payload without retaining the old effect state"),
        previousResources.IsValid() && consumerResources->Particles && consumerResources->CustomData);
    consumerResources.Reset();
    TestFalse(TEXT("Payload owner releases after its last CPU consumer"), previousResources.IsValid());
    FBox bounds;
    TestFalse(TEXT("No invented dynamic particle bounds"), runtime->GetPreviewBounds(bounds));
    runtime->LocalPreviewBounds = FBox(FVector(-100), FVector(100));
    TestTrue(TEXT("Explicit conservative framing bounds are available"), runtime->GetPreviewBounds(bounds));
    const auto resetScope = runtime->State->ScopeEpoch;
    TestTrue(TEXT("Explicit reset of the current effect is accepted"), runtime->ResetEffect());
    TestEqual(TEXT("Explicit reset closes the old scope"), resetScope->value(), std::uint64_t{0});
    TestTrue(TEXT("Explicit reset installs a new scope identity"),
        runtime->State && runtime->State->ScopeEpoch != resetScope);
    TestTrue(TEXT("Private static-white selection can begin on the fresh real adapter"), runtime->BeginSelectedVerification());
    const auto selectedState = runtime->State;
    const auto bootstrap = std::atomic_load(&selectedState->Selected);
    runtime->QueueBurst(1);
    runtime->RejectNextSelectedForVerification = true; // Abort AFTER real GPU completion, not a synthetic Ready receipt.
    runtime->Tick(0.125f, 0);
    TestTrue(TEXT("Completed GPU proposal abort preserves the selected CPU frame and pending burst"),
        std::atomic_load(&selectedState->Selected) == bootstrap && runtime->GetSimulationTime() == 0 &&
        runtime->PendingBurst == 1 && runtime->FrameIndex == 0);
    runtime->Tick(0.125f, 0);
    const auto committed = std::atomic_load(&selectedState->Selected);
    TestTrue(TEXT("GT commit publishes receipt/selector/clock/cursor/burst together"),
        committed && committed != bootstrap && committed->Selector == 5 && committed->Frame == 1 &&
        committed->Cursor == 1 && committed->Elapsed == 0.125 && runtime->GetSimulationTime() == 0.125 &&
        runtime->PendingBurst == 0 && runtime->FrameIndex == 1 && runtime->SpawnCursor == 1);
    TestTrue(TEXT("Selected real Host/VM shares the GPU cohort and immutable source lineage"),
        committed && bootstrap && committed->Host && bootstrap->Host &&
        committed->Host->isPreparedFrom(bootstrap->Host) &&
        committed->Host->stamp().generation == bootstrap->Host->stamp().generation &&
        committed->Host->stamp().revision == bootstrap->Host->stamp().revision + 1 &&
        committed->Host->clock().effectTime == 0.125 && bootstrap->Host->clock().effectTime == 0 &&
        committed->Owner->VerificationHost == committed->Host && committed->Host->pendingEvents() == 0);
    if (committed && committed->Selector != 0)
    {
        FString selectedReport;
        TestTrue(TEXT("Actual diagnostic readback acquires the selected cohort"), runtime->VerifyGpuSmoke(selectedReport));
        const auto lease = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(
            committed->Owner, liberafx::gpu::captureGeneration(committed->Admission), committed->Selector);
        auto recordedConsumer = false;
        ENQUEUE_RENDER_COMMAND(LibraGpuSelectedRasterConsumer)(
            [selectedState, committed, lease, &recordedConsumer](FRHICommandListImmediate& commands)
            {
                FRDGBuilder graph(commands);
                auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(4, 4), PF_R8G8B8A8,
                    FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
                    TEXT("LibraGpu.SelectedConsumerTarget"));
                AddClearRenderTargetPass(graph, target);
                auto draw = graph.AllocParameters<FLibraGpuBillboardPassParameters>();
                draw->VS.ParticleData = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->Particles));
                draw->VS.SelectedReceipt = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->ParticleReceipt));
                draw->VS.SelectedSelector = graph.CreateSRV(graph.RegisterExternalBuffer(committed->Owner->FrameSelector));
                draw->VS.ViewProjection = FMatrix44f::Identity;
                draw->VS.PreViewTranslation = FVector3f::ZeroVector;
                draw->PS.PixelCount = 0; draw->PS.TextureFlags = 0;
                draw->PS.BillboardTexture = GWhiteTexture->TextureRHI;
                draw->PS.BillboardSampler = TStaticSamplerState<SF_Point>::GetRHI();
                draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
                AddLibraGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 4, 4), selectedState->Capacity,
                    GMaxRHIFeatureLevel, TEXT("LibraGpu.SelectedConsumer"), ELibraGpuBillboardBlend::Alpha,
                    LibraGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), 1), nullptr, 1, false, lease);
                TRefCountPtr<IPooledRenderTarget> retainedTarget;
                graph.QueueTextureExtraction(target, &retainedTarget);
                graph.Execute();
                commands.SubmitCommandsAndFlushGPU();
                commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                const auto lock = std::lock_guard<std::mutex>(committed->Owner->ConsumerMutex);
                recordedConsumer = !committed->Owner->ConsumerFences.IsEmpty();
            });
        FlushRenderingCommands(); // Recording assertion only; not a pixel/GPU completion claim.
        TestTrue(TEXT("Actual selected raster records a tracked final-consumer GPU fence"), recordedConsumer);
        runtime->Tick(0.125f, 0);
        const auto second = std::atomic_load(&selectedState->Selected);
        TestTrue(TEXT("Next real generation revokes old admission without cancelling descendants"),
            second && second->Selector == 6 && second->Frame == 2 && second->Elapsed == 0.25 &&
            second->Host && second->Host->isCurrent() && second->Host->isPreparedFrom(committed->Host) &&
            second->Host->clock().effectTime == 0.25 && committed->Host->clock().effectTime == 0.125 &&
            !lease->CanSubmit() && committed->Scope.isCurrent() && committed->Owner->Particles);
        runtime->Pause();
        runtime->Tick(0.25f, 0);
        TestTrue(TEXT("Private pause cancels proposals, not the committed frame"),
            second && std::atomic_load(&selectedState->Selected) == second && second->Scope.isCurrent() &&
            runtime->GetSimulationTime() == 0.25);
        TestTrue(TEXT("Private resume retains the selected scope"), runtime->Play());
        TestFalse(TEXT("Unsupported material/input mutation is visible, not partially applied"),
            runtime->SetDrawTransform(FMatrix44f::Identity, false));
        runtime->QueueBurst(1);
        runtime->RejectNextSelectedForVerification = true;
        runtime->TickSelectedVerification(0, 0, true);
        TestTrue(TEXT("Aborted REAL root force/GPU candidate preserves source and queued burst"),
            std::atomic_load(&selectedState->Selected) == second && runtime->PendingBurst == 1 &&
            second->Host->emissionOpen() && second->Host->pendingEvents() == 0);
        runtime->TickSelectedVerification(0, 0, true);
        const auto terminal = std::atomic_load(&selectedState->Selected);
        TestTrue(TEXT("Terminal cohort owns actual Host force event and zero-birth GPU receipt"),
            terminal && terminal != second && terminal->Host->terminal() && !terminal->Host->emissionOpen() &&
            terminal->Host->pendingEvents() == 1 && terminal->Receipt[5] == 0 &&
            terminal->Elapsed == second->Elapsed && runtime->PendingBurst == 0);
        auto cursor = liberafx::gpu::VerificationEventCursor{};
        auto event = liberafx::SpawnableHostEvent{};
        TestTrue(TEXT("Current selected adapter claims owned REAL Host event; second claim is Busy"),
            ClaimLibraSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::Ok &&
            event.kind == liberafx::SpawnableHostEventKind::ForceTerminated && event.instanceId == 0 &&
            event.time == terminal->Elapsed && cursor.sequence == 1 &&
            ClaimLibraSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::Busy);
        auto wrongCursor = cursor;
        ++wrongCursor.sequence;
        TestTrue(TEXT("Future ACK rejected; real current ACK and duplicate consume no GPU proof"),
            AcknowledgeLibraSelectedHost(selectedState.ToSharedRef(), wrongCursor) == liberafx::Result::NotReady &&
            AcknowledgeLibraSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::Ok &&
            AcknowledgeLibraSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::Ok &&
            terminal->Host->pendingEvents() == 0 &&
            ClaimLibraSelectedHost(selectedState.ToSharedRef(), cursor, event) == liberafx::Result::NotReady);
        runtime->Tick(0.125f, 0);
        TestTrue(TEXT("Terminal cohort cannot resume VM/GPU stepping after ACK"),
            std::atomic_load(&selectedState->Selected) == terminal);
        TestFalse(TEXT("Terminal diagnostic does not fabricate empty particles"), runtime->VerifyGpuSmoke(selectedReport));
        TestTrue(TEXT("Reset returns private selection to a fresh legacy scope"), runtime->ResetEffect());
        TestTrue(TEXT("Reset invalidates even duplicate old real-event ACK"),
            AcknowledgeLibraSelectedHost(selectedState.ToSharedRef(), cursor) == liberafx::Result::NotReady);
        TestTrue(TEXT("Reset revokes the old selected scope while retained leases pin its buffers"),
            !committed->Scope.isCurrent() && committed->Owner->Particles &&
            !committed->Host->isCurrent() &&
            !runtime->State->PrivateSelection.load());
        TestTrue(TEXT("Fresh root-only fixture can begin after terminal reset"), runtime->BeginSelectedVerification());
        const auto stopState = runtime->State;
        runtime->TickSelectedVerification(0, 0, true);
        TestTrue(TEXT("A real in-flight event is invalidated on explicit stop"),
            ClaimLibraSelectedHost(stopState.ToSharedRef(), cursor, event) == liberafx::Result::Ok);
        runtime->Stop();
        TestTrue(TEXT("Stop rejects stale in-flight ACK without claiming GPU completion"),
            AcknowledgeLibraSelectedHost(stopState.ToSharedRef(), cursor) == liberafx::Result::NotReady);
        TestTrue(TEXT("Restore fresh ordinary scope for existing teardown check"), runtime->ResetEffect());
        if (runtime->Play() && runtime->BeginSelectedVerification(true))
        {
            const auto eventState = runtime->State;
            const auto eventRoot = std::atomic_load(&eventState->Selected);
            runtime->QueueBurst(1);
            runtime->RejectNextSelectedForVerification = true;
            runtime->TickSelectedVerification(0.0078125f, 0, false, true);
            TestTrue(TEXT("Aborted actual normal event/GPU proposal preserves the source and input"),
                std::atomic_load(&eventState->Selected) == eventRoot &&
                eventRoot->Host->pendingEvents() == 0 && runtime->PendingBurst == 1);
            runtime->TickSelectedVerification(0.0078125f, 0, false, true);
            const auto spawned = std::atomic_load(&eventState->Selected);
            TestTrue(TEXT("Normal actual Spawn owns the same GPU lifecycle topology cohort"),
                spawned && spawned != eventRoot && spawned->Topology &&
                spawned->Topology->receipt() == spawned->Receipt && !spawned->Host->terminal() &&
                spawned->Host->pendingEvents() == 1 && spawned->Inputs.SpawnCount == 1 &&
                spawned->InputBurst == 1 && spawned->Inputs.Seed == uint32(runtime->EmitterSeed) &&
                spawned->bDynamicInputRate == (runtime->DynamicSpawnRate >= 0));
            auto eventCursor = liberafx::gpu::VerificationEventCursor{};
            auto progressEvent = liberafx::SpawnableHostEvent{};
            TestTrue(TEXT("Claim actual progressing Spawn"), ClaimLibraSelectedHost(eventState.ToSharedRef(),
                eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Spawn);
            runtime->Tick(0.25f, 0);
            TestTrue(TEXT("Normal pending event blocks another VM/GPU frame"),
                std::atomic_load(&eventState->Selected) == spawned);
            TestTrue(TEXT("ACK actual Spawn"), AcknowledgeLibraSelectedHost(eventState.ToSharedRef(), eventCursor) ==
                liberafx::Result::Ok);
            auto ribbon = liberafx::gpu::VerificationTopologyFrame::RibbonCopy{};
            TestTrue(TEXT("Actual GPU topology reaches core Ribbon CPU copy, not a draw ACK"),
                CopyLibraSelectedRibbon(eventState.ToSharedRef(), ribbon) == liberafx::Result::Ok &&
                ribbon.vertices.empty() && ribbon.indices.empty()); // Single-node topology.
            runtime->Tick(0.25f, 0);
            TestTrue(TEXT("Actual expiry emits ordered Destroy then cleanup Stop"),
                ClaimLibraSelectedHost(eventState.ToSharedRef(), eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Destroy &&
                AcknowledgeLibraSelectedHost(eventState.ToSharedRef(), eventCursor) == liberafx::Result::Ok &&
                ClaimLibraSelectedHost(eventState.ToSharedRef(), eventCursor, progressEvent) == liberafx::Result::Ok &&
                progressEvent.kind == liberafx::SpawnableHostEventKind::Stop);
            TestTrue(TEXT("Reset while actual normal batch is in flight"), runtime->ResetEffect());
            TestTrue(TEXT("Reset permanently invalidates old normal cursor"),
                AcknowledgeLibraSelectedHost(eventState.ToSharedRef(), eventCursor) == liberafx::Result::NotReady);
            if (runtime->Play() && runtime->BeginSelectedVerification(true))
            {
                const auto normalStopState = runtime->State;
                runtime->TickSelectedVerification(0, 0, false, true);
                TestTrue(TEXT("Fresh normal Spawn can be claimed before stop"),
                    ClaimLibraSelectedHost(normalStopState.ToSharedRef(), eventCursor, progressEvent) ==
                        liberafx::Result::Ok);
                runtime->Stop();
                TestTrue(TEXT("Stop invalidates a normal in-flight cursor"),
                    AcknowledgeLibraSelectedHost(normalStopState.ToSharedRef(), eventCursor) ==
                        liberafx::Result::NotReady);
                TestTrue(TEXT("Restore ordinary playback after normal-event stop"), runtime->Play());
            }
            else
            {
                AddError(TEXT("Normal-progress stop scenario could not start."));
            }
        }
        else
        {
            AddError(TEXT("Bounded real lifecycle verification could not start."));
        }
    }
    auto finalState = TWeakPtr<FLibraGpuState, ESPMode::ThreadSafe>(runtime->State);
    TestTrue(TEXT("A live renderer exists before Stop"), finalState.IsValid());
    runtime->Tick(0.1f);
    runtime->Stop();
    TestFalse(TEXT("Stop detaches the render state on the game thread"), runtime->HasRuntimeState());
    FlushRenderingCommands();
    TestFalse(TEXT("Stopped render state is released after queued rendering drains"), finalState.IsValid());
    world->DestroyWorld(false);
    FlushRenderingCommands();
    AddInfo(FString::Printf(TEXT("Canonical starter GPU render: size0.1 scale100=%d pixels, legacy scale1=%d; pause/resume verified"),
        litPixels[0], litPixels[1]));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuExtendedMathTest,
    "Libra.GPU.Compute.ExtendedMathCanonicalReferences",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuExtendedMathTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) { AddError(TEXT("Real SM5 GPU required.")); return false; }
    FString error;
    auto asset = LibraGpuReadFixture(TEXT("math"), error);
    auto reference = LibraGpuReadReference(TEXT("math.reference.json"));
    if (!asset || !reference) { AddError(FString::Printf(TEXT("Canonical math fixture unavailable: %s"), *error)); return false; }
    auto absolute = float(reference->GetNumberField(TEXT("absoluteTolerance")));
    auto relative = float(reference->GetNumberField(TEXT("relativeTolerance")));
    TMap<FString, TArray<TSharedPtr<FJsonObject>>> groups;
    for (const auto& value : reference->GetArrayField(TEXT("cases")))
    {
        auto item = value->AsObject();
        groups.FindOrAdd(item->GetStringField(TEXT("kernelId"))).Add(item);
    }
    auto compared = 0;
    for (const auto& group : groups)
    {
        TArray<FTestParticle> inputs, outputs;
        for (const auto& item : group.Value) inputs.Add(LibraGpuReferenceInput(item));
        if (!LibraGpuEvaluateReferences(asset, group.Key, inputs, outputs))
        {
            AddError(FString::Printf(TEXT("GPU reference dispatch failed: %s"), *group.Key));
            return false;
        }
        for (auto i = 0; i < outputs.Num(); ++i)
        {
            auto target = group.Value[i]->GetStringField(TEXT("outputAttribute"));
            FVector4f actual(0, 0, 0, 0);
            auto components = 4;
            if (target == TEXT("Color")) actual = outputs[i].Color;
            else if (target == TEXT("Position")) { actual = outputs[i].PositionAge; components = 3; }
            else if (target == TEXT("Rotation")) { actual.X = outputs[i].SizeRotation.Z; components = 1; }
            else { AddError(TEXT("Unknown canonical math output attribute.")); return false; }
            LibraGpuReferenceClose(*this, group.Key, actual, LibraGpuReferenceVector(group.Value[i], TEXT("expected")),
                components, absolute, relative);
            TestEqual(TEXT("Math output remains alive"), outputs[i].SeedAlive.Y, 1u);
            ++compared;
        }
    }
    AddInfo(FString::Printf(TEXT("Canonical GPU math proof: %d cases across %d kernels"), compared, groups.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuNoiseReferenceTest,
    "Libra.GPU.Compute.NoiseCanonicalReferencesAndCurlDivergence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuNoiseReferenceTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) { AddError(TEXT("Real SM5 GPU required.")); return false; }
    FString error;
    auto asset = LibraGpuReadFixture(TEXT("noise"), error);
    auto reference = LibraGpuReadReference(TEXT("noise.reference.json"));
    if (!asset || !reference) { AddError(FString::Printf(TEXT("Canonical noise fixture unavailable: %s"), *error)); return false; }
    const auto& cases = reference->GetArrayField(TEXT("cases"));
    TArray<FTestParticle> inputs, outputs;
    for (const auto& value : cases) inputs.Add(LibraGpuReferenceInput(value->AsObject()));
    if (!LibraGpuEvaluateReferences(asset, TEXT("noise"), inputs, outputs)) { AddError(TEXT("GPU noise dispatch failed.")); return false; }
    auto tolerance = float(reference->GetNumberField(TEXT("floatTolerance")));
    TMap<FString, FVector3f> curl;
    for (auto i = 0; i < cases.Num(); ++i)
    {
        auto item = cases[i]->AsObject();
        auto label = item->GetStringField(TEXT("label"));
        LibraGpuReferenceClose(*this, label + TEXT(".curl"), outputs[i].PositionAge,
            LibraGpuReferenceVector(item, TEXT("expectedPosition")), 3, tolerance);
        LibraGpuReferenceClose(*this, label + TEXT(".velocity"), outputs[i].VelocityLifetime,
            LibraGpuReferenceVector(item, TEXT("expectedVelocity")), 3, tolerance);
        LibraGpuReferenceClose(*this, label + TEXT(".color"), outputs[i].Color,
            LibraGpuReferenceVector(item, TEXT("expectedColor")), 4, tolerance);
        LibraGpuReferenceClose(*this, label + TEXT(".size"), outputs[i].SizeRotation,
            LibraGpuReferenceVector(item, TEXT("expectedSize")), 2, tolerance);
        TestEqual(TEXT("Noise retains live finite particle"), outputs[i].SeedAlive.Y, 1u);
        curl.Add(label, FVector3f(outputs[i].PositionAge.X, outputs[i].PositionAge.Y, outputs[i].PositionAge.Z));
    }
    auto h = float(reference->GetNumberField(TEXT("finiteDifferenceEpsilon")));
    auto divergence = ((curl[TEXT("divergence_plus_x")].X - curl[TEXT("divergence_minus_x")].X) +
        (curl[TEXT("divergence_plus_y")].Y - curl[TEXT("divergence_minus_y")].Y) +
        (curl[TEXT("divergence_plus_z")].Z - curl[TEXT("divergence_minus_z")].Z)) / (2 * h);
    TestTrue(TEXT("Analytic GPU curl field has near-zero central divergence"),
        FMath::IsFinite(divergence) && FMath::Abs(divergence) <= reference->GetNumberField(TEXT("divergenceTolerance")));
    TestTrue(TEXT("Noise seed variation is observable"), !curl[TEXT("positive")].Equals(curl[TEXT("seed_one")], tolerance));

    auto guards = LibraGpuReadFixture(TEXT("noiseguards"), error);
    if (!guards) { AddError(error); return false; }
    TArray<FTestParticle> guardInput = {LibraGpuReferenceInput(cases[0]->AsObject())};
    TArray<FTestParticle> guardOutput;
    if (!LibraGpuEvaluateReferences(guards, TEXT("noiseGuards"), guardInput, guardOutput)) return false;
    LibraGpuReferenceClose(*this, TEXT("Computed invalid noise parameters return zero position"), guardOutput[0].PositionAge,
        FVector4f(0, 0, 0, 0), 3, tolerance);
    LibraGpuReferenceClose(*this, TEXT("Computed invalid noise parameters return zero velocity"), guardOutput[0].VelocityLifetime,
        FVector4f(0, 0, 0, 0), 3, tolerance);
    TestEqual(TEXT("Guarded noise result stays alive"), guardOutput[0].SeedAlive.Y, 1u);
    AddInfo(FString::Printf(TEXT("Canonical GPU noise proof: %d cases, curl divergence=%.9g"), cases.Num(), divergence));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFlowMapReadbackTest,
    "Libra.GPU.Compute.FlowMapTextureSampling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFlowMapReadbackTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for FlowMap sampling verification."));
        return false;
    }

    auto texture = UTexture2D::CreateTransient(2, 2, PF_B8G8R8A8);
    if (!TestNotNull(TEXT("Transient FlowMap texture is created"), texture))
    {
        return false;
    }
    texture->SRGB = false;
    texture->Filter = TF_Bilinear;
    auto textureName = FString::Printf(TEXT("LibraGpuFlowMap_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!texture->Rename(*textureName, GetTransientPackage(), REN_DontCreateRedirectors))
    {
        AddError(TEXT("Transient FlowMap texture could not be named for native asset binding."));
        return false;
    }
    if (!texture->GetPlatformData() || texture->GetPlatformData()->Mips.IsEmpty())
    {
        AddError(TEXT("Transient FlowMap texture has no writable mip."));
        return false;
    }
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto pixels = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    if (!pixels)
    {
        mip.BulkData.Unlock();
        AddError(TEXT("Transient FlowMap texture mip could not be locked."));
        return false;
    }
    pixels[0] = FColor::Black;
    pixels[1] = FColor(255, 128, 0, 255);
    pixels[2] = FColor::Black;
    pixels[3] = FColor::Black;
    mip.BulkData.Unlock();
    texture->UpdateResource();
    FlushRenderingCommands();

    FString error;
    auto asset = NewObject<ULibraGpuEffectAsset>();
    if (!asset->ImportBundle(FlowMapTestBundle(texture->GetPathName()), error) ||
        !asset->ValidateProgram(error))
    {
        AddError(FString::Printf(TEXT("FlowMap GPU asset failed validation: %s"), *error));
        return false;
    }
    FTestParticle input;
    input.PositionAge = FVector4f(-0.5f, 0.5f, 0, 0);
    input.VelocityLifetime.W = 1000;
    input.SeedAlive = FUintVector4(1, 1, 0, 0);
    TArray<FTestParticle> outputs;
    if (!LibraGpuEvaluateReferences(asset, TEXT("wind"), {input}, outputs))
    {
        AddError(TEXT("FlowMap GPU kernel dispatch or readback failed."));
        return false;
    }
    TestTrue(TEXT("FlowMap red channel maps to selected U axis"),
        FMath::IsNearlyEqual(outputs[0].VelocityLifetime.Y, 1.0f, 0.02f));
    TestTrue(TEXT("FlowMap green channel is decoded from unsigned to signed values"),
        FMath::IsNearlyZero(outputs[0].VelocityLifetime.X, 0.02f));
    TestTrue(TEXT("FlowMap leaves the unused world axis at zero"),
        FMath::IsNearlyZero(outputs[0].VelocityLifetime.Z, 0.02f));
    TestEqual(TEXT("FlowMap writes a finite live particle"), outputs[0].SeedAlive.Y, 1u);
    AddInfo(TEXT("FlowMap world-axis projection, texture sampling and signed RG decoding executed on the GPU."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuSharedSupportTest,
    "Libra.GPU.Assets.CanonicalSharedShaderSupport",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuSharedSupportTest::RunTest(const FString& parameters)
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LibraRuntimeForUnreal"));
    if (!plugin) return false;
    TArray<uint8> actual, canonical;
    auto loaded = FFileHelper::LoadFileToArray(actual, *FPaths::Combine(plugin->GetBaseDir(), TEXT("Shaders/Private/LibraGpuSupport.ush"))) &&
        FFileHelper::LoadFileToArray(canonical, *LibraGpuFixturePath(TEXT("LibraGpuSupport.hlsl")));
    TestTrue(TEXT("Shared helper fixtures exist"), loaded);
    TestTrue(TEXT("UE helper is byte-identical to the canonical Core export"), loaded && actual == canonical);
    return true;
}

static bool ReadFluid2DField(const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state,
    int32 fieldIndex, TArray<FVector4f>& values)
{
    FlushRenderingCommands();
    if (!state || !state->FluidFields.IsValidIndex(fieldIndex) || !state->FluidFields[fieldIndex])
        return false;
    const auto byteCount = int32(state->FluidSettings.width * state->FluidSettings.height * sizeof(FVector4f));
    auto copied = false;
    values.SetNumUninitialized(byteCount / sizeof(FVector4f));
    ENQUEUE_RENDER_COMMAND(LibraGpuFluidFieldReadback)(
        [state, fieldIndex, byteCount, &values, &copied](FRHICommandListImmediate& commandList)
        {
            FRHIGPUBufferReadback readback(TEXT("LibraGpu.Fluid2DField"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback,
                graph.RegisterExternalBuffer(state->FluidFields[fieldIndex]), byteCount);
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback)) return;
            if (const auto* data = readback.Lock(byteCount))
            {
                FMemory::Memcpy(values.GetData(), data, byteCount);
                readback.Unlock();
                copied = true;
            }
        });
    FlushRenderingCommands();
    return copied;
}

static bool RenderFluidPlaneProof(const TSharedPtr<FLibraGpuState, ESPMode::ThreadSafe>& state,
    int32& nonblackPixels, TArray<FLinearColor>* capturedPixels = nullptr)
{
    nonblackPixels = 0;
    if (capturedPixels) capturedPixels->Reset();
    if (!state || !state->bFluid2D) return false;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LibraGpuFluidPlaneReadback)(
        [state, &nonblackPixels, &copied, capturedPixels](FRHICommandListImmediate& commandList)
        {
            FRHIGPUTextureReadback readback(TEXT("LibraGpu.Fluid2DPlane"));
            FRDGBuilder graph(commandList);
            auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(32, 32),
                PF_FloatRGBA, FClearValueBinding::Transparent,
                TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LibraGpu.FluidPlaneTarget"));
            AddClearRenderTargetPass(graph, target);
            if (state->bFluidVisible && state->FluidOutput)
            {
                auto draw = graph.AllocParameters<FLibraFluidPlanePassParameters>();
                draw->VS.ViewProjection = FMatrix44f::Identity;
                draw->VS.ViewProjection.M[0][0] = 0.01f;
                draw->VS.ViewProjection.M[1][1] = 0.01f;
                draw->VS.ModelToWorld = state->FluidLocalToWorld;
                draw->VS.PreViewTranslation = FVector3f::ZeroVector;
                draw->VS.DomainSize = FVector2f(state->FluidSettings.domainWidth * state->FluidSizeScale,
                    state->FluidSettings.domainHeight * state->FluidSizeScale);
                draw->PS.FluidOutput = graph.RegisterExternalTexture(state->FluidOutput.GetReference());
                draw->PS.FluidSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
                draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
                AddLibraFluidPlaneRasterPass(graph, draw, FIntRect(0, 0, 32, 32),
                    GMaxRHIFeatureLevel, TEXT("LibraGpu.FluidPlaneProof"));
            }
            AddEnqueueCopyPass(graph, &readback, target);
            graph.Execute();
            if (!WaitForLibraGpuReadback(commandList, readback)) return;
            auto rowPitch = int32{};
            const auto* data = static_cast<const uint8*>(readback.Lock(rowPitch));
            if (!data) return;
            for (auto y = 0; y < 32; ++y)
            {
                auto row = reinterpret_cast<const FFloat16*>(data + y * rowPitch * 4 * sizeof(FFloat16));
                for (auto x = 0; x < 32; ++x)
                {
                    const auto* rgba = row + x * 4;
                    if (rgba[0].GetFloat() > 0.01f || rgba[1].GetFloat() > 0.01f ||
                        rgba[2].GetFloat() > 0.01f)
                        ++nonblackPixels;
                    if (capturedPixels)
                        capturedPixels->Emplace(rgba[0].GetFloat(), rgba[1].GetFloat(),
                            rgba[2].GetFloat(), rgba[3].GetFloat());
                }
            }
            readback.Unlock();
            copied = true;
        });
    FlushRenderingCommands();
    return copied;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFluid2DExecutionTest,
    "Libra.GPU.Fluid2D.ExecutionAndPlaneFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFluid2DExecutionTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for 2D fluid execution and framebuffer proof."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LibraGpuFluid2DWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated fluid test world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto runtime = NewObject<ULibraGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    runtime->Initialize(actor);

    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.pressureIterations = 39;
    settings.sourceRadius = 0.18f;
    settings.sourceY = 0.18f;
    settings.sourceVelocityY = 50;
    settings.densityDissipation = 10;
    settings.colorR = 1;
    settings.colorG = 0.25f;
    settings.colorB = 0.1f;
    TestTrue(TEXT("Portable 24x40 odd-iteration fluid settings are valid"),
        liberafx::gpu::validFluid2DSettings(settings));
    TestTrue(TEXT("Fluid runtime accepts only its validated settings and built-in display"),
        runtime->SetFluid2D(settings, 100, FMatrix44f::Identity, true));
    TestTrue(TEXT("Fluid runtime starts"), runtime->Play());
    runtime->Tick(0);
    auto pixels = TArray<FLinearColor>{};
    auto readbackReport = FString{};
    if (!TestTrue(TEXT("Zero-delta RGBA16F output can be read back"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport)))
    {
        AddInfo(readbackReport);
        world->DestroyWorld(false);
        return false;
    }
    TestTrue(TEXT("Zero delta produces an entirely blank output"),
        pixels.Num() == 24 * 40 && pixels.ContainsByPredicate(
            [](const auto& pixel) { return pixel.R != 0 || pixel.G != 0 || pixel.B != 0 || pixel.A != 0; }) == false);

    runtime->Tick(settings.maximumStep);
    if (!TestTrue(TEXT("Source produces actual density output texels"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport)))
    {
        AddInfo(readbackReport);
        world->DestroyWorld(false);
        return false;
    }
    auto injectedAlpha = 0.0f;
    for (const auto& pixel : pixels) injectedAlpha += pixel.A;
    TestTrue(TEXT("Density injection writes finite translucent RGBA16F output"), injectedAlpha > 0.01f);
    auto hasCorrectPremultipliedColor = false;
    for (const auto& pixel : pixels)
    {
        if (pixel.A <= 0.01f) continue;
        hasCorrectPremultipliedColor |= pixel.R <= pixel.A + 0.001f &&
            pixel.G <= pixel.A + 0.001f && pixel.B <= pixel.A + 0.001f &&
            pixel.R > pixel.G * 2 && pixel.G > pixel.B * 1.5f;
    }
    TestTrue(TEXT("Fluid color is preserved as premultiplied translucent RGBA"),
        hasCorrectPremultipliedColor);
    AddInfo(readbackReport);
    auto oddState = runtime->State;
    TestEqual(TEXT("One independent render-thread fluid state exists"), runtime->HasRuntimeState(), true);
    auto litPlanePixels = 0;
    auto initialPlanePixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Production fluid plane vertex/pixel pipeline executes"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &initialPlanePixels));
    TestTrue(TEXT("Fluid plane produces actual nonblack translucent pixels"), litPlanePixels > 0);
    double planeAlpha = 0;
    double planeCentroidX = 0;
    double planeCentroidY = 0;
    for (auto index = 0; index < initialPlanePixels.Num(); ++index)
    {
        const auto alpha = initialPlanePixels[index].A;
        if (alpha <= 0.001f) continue;
        const auto x = index % 32;
        const auto y = index / 32;
        planeAlpha += alpha;
        planeCentroidX += x * alpha;
        planeCentroidY += y * alpha;
    }
    TestTrue(TEXT("Logical source Y maps to the lower local-XY screen half"),
        planeAlpha > 0 && planeCentroidY / planeAlpha > 16.0);
    auto planeColorIsPremultiplied = false;
    for (const auto& pixel : initialPlanePixels)
        if (pixel.A > 0.01f)
            planeColorIsPremultiplied |= pixel.R <= pixel.A + 0.001f &&
                pixel.G <= pixel.A + 0.001f && pixel.B <= pixel.A + 0.001f &&
                pixel.R > pixel.G * 2 && pixel.G > pixel.B * 1.5f;
    TestTrue(TEXT("Production plane preserves color and premultiplied alpha"),
        planeColorIsPremultiplied);

    auto translated = FMatrix44f::Identity;
    translated.M[0][3] = 0.75f;
    TestTrue(TEXT("Fluid presentation accepts a translated affine world transform"),
        runtime->SetFluidPresentation(translated, true));
    FlushRenderingCommands();
    auto translatedPixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Translated fluid plane still rasterizes"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &translatedPixels));
    double translatedWeight = 0;
    double translatedCentroidX = 0;
    for (auto index = 0; index < translatedPixels.Num(); ++index)
    {
        const auto alpha = translatedPixels[index].A;
        if (alpha <= 0.001f) continue;
        translatedWeight += alpha;
        translatedCentroidX += (index % 32) * alpha;
    }
    AddInfo(FString::Printf(TEXT("Fluid raster centroid X: original=%.3f translated=%.3f; alpha=%.3f"),
        planeCentroidX / FMath::Max(planeAlpha, 1e-9),
        translatedCentroidX / FMath::Max(translatedWeight, 1e-9), translatedWeight));
    TestTrue(TEXT("Fluid local-to-world transform moves the rendered plane pixels"),
        translatedWeight > 0 &&
        FMath::Abs(translatedCentroidX / translatedWeight - planeCentroidX / planeAlpha) > 0.25);
    TestTrue(TEXT("Fluid visibility can be disabled without destroying simulation state"),
        runtime->SetFluidPresentation(translated, false));
    FlushRenderingCommands();
    TestTrue(TEXT("Hidden fluid plane leaves only its transparent framebuffer clear"),
        RenderFluidPlaneProof(oddState, litPlanePixels));
    TestEqual(TEXT("Hidden fluid emits no colored plane pixels"), litPlanePixels, 0);
    TestTrue(TEXT("Fluid presentation visibility can be restored"),
        runtime->SetFluidPresentation(FMatrix44f::Identity, true));
    FlushRenderingCommands();

    ENQUEUE_RENDER_COMMAND(LibraGpuFluidDisableSourceForTest)(
        [oddState](FRHICommandListImmediate&) { oddState->FluidSettings.sourceEnabled = false; });
    for (auto step = 0; step < 10; ++step) runtime->Tick(settings.maximumStep);
    runtime->Tick(0.2f);
    TestTrue(TEXT("Source-disabled simulation returns a finite output"),
        runtime->VerifyFluid2DReadback(pixels, readbackReport));
    auto fadedAlpha = 0.0f;
    for (const auto& pixel : pixels) fadedAlpha += pixel.A;
    TestTrue(TEXT("Source disable prevents reinjection while density dissipates"),
        fadedAlpha < injectedAlpha);
    auto fadedPlanePixels = TArray<FLinearColor>{};
    TestTrue(TEXT("Faded fluid plane remains renderable with source disabled"),
        RenderFluidPlaneProof(oddState, litPlanePixels, &fadedPlanePixels));
    auto fadedWeight = 0.0;
    auto fadedCentroidY = 0.0;
    for (auto index = 0; index < fadedPlanePixels.Num(); ++index)
    {
        const auto alpha = fadedPlanePixels[index].A;
        if (alpha <= 0.001f) continue;
        fadedWeight += alpha;
        fadedCentroidY += (index / 32) * alpha;
    }
    AddInfo(FString::Printf(TEXT("Fluid raster centroid Y: injected=%.3f faded=%.3f; alpha sums %.3f/%.3f"),
        planeCentroidY / FMath::Max(planeAlpha, 1e-9), fadedCentroidY / FMath::Max(fadedWeight, 1e-9),
        planeAlpha, fadedWeight));
    TestTrue(TEXT("Positive logical Y velocity advects the displayed plume upward"),
        fadedWeight > 0 && fadedCentroidY / fadedWeight < planeCentroidY / planeAlpha);
    TestTrue(TEXT("Excess long-frame delta is discarded and counted"),
        oddState->FluidDiscardedDelta > 0.1);
    for (auto fieldIndex = 0; fieldIndex < 7; ++fieldIndex)
    {
        auto values = TArray<FVector4f>{};
        if (!TestTrue(FString::Printf(TEXT("Fluid field %d actual GPU readback"), fieldIndex),
            ReadFluid2DField(oddState, fieldIndex, values)))
            continue;
        TestEqual(FString::Printf(TEXT("Fluid field %d retains exact non-square grid count"), fieldIndex),
            values.Num(), 24 * 40);
        TestFalse(FString::Printf(TEXT("Fluid field %d has no nonfinite values"), fieldIndex),
            values.ContainsByPredicate([](const auto& value) {
                return !FMath::IsFinite(value.X) || !FMath::IsFinite(value.Y) ||
                    !FMath::IsFinite(value.Z) || !FMath::IsFinite(value.W);
            }));
        if (fieldIndex == static_cast<int32>(liberafx::gpu::Fluid2DField::Velocity))
        {
            auto boundaryFinite = true;
            for (auto y = 0; y < 40; ++y)
                for (auto x = 0; x < 24; ++x)
                {
                    const auto& velocity = values[y * 24 + x];
                    if ((x == 0 || x == 23) && FMath::Abs(velocity.X) > 0.001f) boundaryFinite = false;
                    if ((y == 0 || y == 39) && FMath::Abs(velocity.Y) > 0.001f) boundaryFinite = false;
                }
            TestTrue(TEXT("Velocity boundary condition clamps outward normal components"), boundaryFinite);
        }
        if (fieldIndex == static_cast<int32>(liberafx::gpu::Fluid2DField::PressureScratch))
            TestTrue(TEXT("Odd Jacobi count publishes the final pressure from PressureScratch"),
                values.ContainsByPredicate([](const auto& value) { return FMath::Abs(value.X) > 1e-7f; }));
    }

    auto evenSettings = settings;
    evenSettings.pressureIterations = 40;
    evenSettings.sourceEnabled = true;
    evenSettings.sourceDensity = 0;
    evenSettings.sourceVelocityX = 0;
    evenSettings.sourceVelocityY = 2;
    evenSettings.buoyancy = 0;
    auto secondActor = world->SpawnActor<AActor>();
    auto second = NewObject<ULibraGpuEffectRuntime>(secondActor, NAME_None, RF_Transient);
    second->Initialize(secondActor);
    TestTrue(TEXT("Even pressure runtime accepts its own settings"),
        second->SetFluid2D(evenSettings, 100, FMatrix44f::Identity, false));
    TestTrue(TEXT("Second fluid effect starts independently"), second->Play());
    second->Tick(settings.maximumStep);
    auto evenState = second->State;
    TestFalse(TEXT("Two effects own distinct pressure and dye buffers"), oddState == evenState);
    auto evenPressure = TArray<FVector4f>{};
    TestTrue(TEXT("Even Jacobi count leaves pressure in Pressure"),
        ReadFluid2DField(evenState, static_cast<int32>(liberafx::gpu::Fluid2DField::Pressure), evenPressure));
    TestEqual(TEXT("Even-pressure readback uses the non-square grid"), evenPressure.Num(), 24 * 40);
    TestTrue(TEXT("Velocity-only source produces a finite nonzero even-iteration pressure field"),
        !evenPressure.IsEmpty() && evenPressure.ContainsByPredicate([](const auto& value) {
            return FMath::IsFinite(value.X) && FMath::Abs(value.X) > 1e-7f;
        }));

    runtime->Stop();
    FlushRenderingCommands();
    TestFalse(TEXT("Stop detaches active fluid state"), runtime->HasRuntimeState());
    TestFalse(TEXT("Stop hides/releases the fluid output resource"), oddState->bFluidVisible || oddState->FluidOutput);
    TestTrue(TEXT("Stop clears the production fluid plane framebuffer"),
        RenderFluidPlaneProof(oddState, litPlanePixels));
    TestEqual(TEXT("No unrelated primitives can keep a stopped fluid plane visible"), litPlanePixels, 0);
    TestTrue(TEXT("Stopped fluid can reset from its saved validated configuration"), runtime->Play());
    runtime->Tick(0);
    TestTrue(TEXT("Reset output starts blank"), runtime->VerifyFluid2DReadback(pixels, readbackReport));
    TestTrue(TEXT("Reset clears every dye texel"), pixels.ContainsByPredicate(
        [](const auto& pixel) { return pixel.R != 0 || pixel.G != 0 || pixel.B != 0 || pixel.A != 0; }) == false);
    runtime->Stop();
    second->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    AddInfo(TEXT("Fluid2D tested with 24x40 RGBA16F, odd/even Jacobi pressure buffers, source disable, capped delta, live field readback and native plane raster."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFluid2DVorticityTest,
    "Libra.GPU.Fluid2D.VorticityConfinement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFluid2DVorticityTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Vorticity verification requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LibraFluidVorticityWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated vorticity world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto baseline = NewObject<ULibraGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    auto confined = NewObject<ULibraGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    baseline->Initialize(actor);
    confined->Initialize(actor);
    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.domainWidth = 2;
    settings.pressureIterations = 39;
    settings.sourceRadius = 0.18f;
    TestTrue(TEXT("Zero-strength baseline accepted"), baseline->SetFluid2D(settings, 1, FMatrix44f::Identity, false));
    settings.vorticity = 12.5f;
    TestTrue(TEXT("Confinement settings accepted"), confined->SetFluid2D(settings, 1, FMatrix44f::Identity, false));
    TestTrue(TEXT("Baseline starts"), baseline->Play());
    TestTrue(TEXT("Confined fluid starts"), confined->Play());
    for (auto step = 0; step < 30; ++step)
    {
        baseline->Tick(1.0f / 60);
        confined->Tick(1.0f / 60);
    }
    auto original = TArray<FVector4f>{};
    auto actual = TArray<FVector4f>{};
    const auto read = ReadFluid2DField(baseline->State, 0, original) && ReadFluid2DField(confined->State, 0, actual);
    if (TestTrue(TEXT("Both velocity fields remain GPU-resident until diagnostic readback"), read) &&
        TestEqual(TEXT("Non-square field counts match"), actual.Num(), original.Num()))
    {
        auto maximumDifference = 0.0f;
        for (auto index = 0; index < actual.Num(); ++index)
        {
            const auto& value = actual[index];
            TestTrue(TEXT("Confined velocities are finite"), FMath::IsFinite(value.X) && FMath::IsFinite(value.Y));
            maximumDifference = FMath::Max(maximumDifference,
                FMath::Max(FMath::Abs(value.X - original[index].X), FMath::Abs(value.Y - original[index].Y)));
            const auto x = index % settings.width;
            const auto y = index / settings.width;
            if (x == 0 || x == settings.width - 1) TestTrue(TEXT("Closed X boundary"), FMath::Abs(value.X) < 1e-6f);
            if (y == 0 || y == settings.height - 1) TestTrue(TEXT("Closed Y boundary"), FMath::Abs(value.Y) < 1e-6f);
        }
        TestTrue(TEXT("Confinement changes the projected velocity relative to the disabled control"), maximumDifference > 1e-6f);
        AddInfo(FString::Printf(TEXT("Vorticity 24x40 after 30 substeps: maximum velocity difference=%g"), maximumDifference));
    }
    baseline->Stop();
    confined->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFluid2DModelsTest,
    "Libra.GPU.Fluid2D.ModelsAndSceneFramebuffer",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFluid2DModelsTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Real SM5 GPU required for fluid model acceptance."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LibraFluidModelsWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Model scene world"), world))
    {
        return false;
    }
    if (GEngine)
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    }
    auto* actor = world->SpawnActor<AActor>();
    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* capture = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(256, 256, PF_B8G8R8A8, false);
    target->UpdateResourceImmediate(true);
    capture->TextureTarget = target;
    capture->bCaptureEveryFrame = false;
    capture->bCaptureOnMovement = false;
    capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
    capture->ProjectionType = ECameraProjectionMode::Orthographic;
    capture->ShowFlags.SetAtmosphere(false);
    capture->ShowFlags.SetFog(false);
    capture->ShowFlags.SetPostProcessing(true);
    capture->ShowFlags.SetLighting(false);
    captureActor->SetActorLocationAndRotation(FVector(0, 0, 1000), FRotator(-90, 0, 0));
    auto* runtime = NewObject<ULibraGpuEffectRuntime>(actor, NAME_None, RF_Transient);
    runtime->Initialize(actor);
    const auto sum = [](const TArray<FVector4f>& values, int32 lane)
    {
        auto result = 0.0;
        for (const auto& value : values)
        {
            result += value[lane];
        }
        return result;
    };
    const auto capturePixels = [&]()
    {
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        capture->CaptureScene();
        FlushRenderingCommands();
        auto pixels = TArray<FColor>{};
        target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
        return pixels;
    };
    for (auto scenario = 0; scenario < 6; ++scenario)
    {
        auto settings = liberafx::gpu::Fluid2DSettings{};
        settings.width = 24;
        settings.height = 40;
        settings.pressureIterations = 128;
        settings.maximumSubsteps = 32;
        settings.model = scenario < 2 ? 1 : scenario < 4 ? 2 : 3;
        settings.sourceEnabled = scenario != 0 && scenario != 2;
        settings.domainWidth = settings.domainHeight = settings.model == 2 ? 10 : 1;
        settings.initialWaterDepth = settings.model == 2 ? .25f : .35f;
        settings.sourceX = .5f;
        settings.sourceY = settings.model == 2 ? .5f : settings.model == 1 ? .75f : .12f;
        settings.sourceRadius = settings.model == 2 ? 1 : .12f;
        settings.sourceDensity = settings.model == 2 ? .2f : settings.model == 1 ? 2 : 10;
        settings.sourceVelocityX = settings.sourceVelocityY = settings.buoyancy = 0;
        settings.velocityDissipation = settings.densityDissipation = settings.coolingRate = 0;
        settings.sourceTemperature = scenario == 5 ? 0 : 2;
        settings.colorR = .1f;
        settings.colorG = .4f;
        settings.colorB = 1;
        capture->OrthoWidth = settings.model == 2 ? 1600 : 160;
        if (!TestTrue(TEXT("Model settings accepted"), runtime->SetFluid2D(settings, 100, FMatrix44f::Identity, true)) ||
            !TestTrue(TEXT("Model plays"), runtime->Play()))
        {
            break;
        }
        auto initial = TArray<FVector4f>{};
        TestTrue(TEXT("Initialized model storage"), ReadFluid2DField(runtime->State, 2, initial));
        const auto lane = settings.model == 2 ? 0 : 3;
        const auto initialMass = sum(initial, lane);
        for (auto frame = 0; frame < 120; ++frame)
        {
            runtime->Tick(1.0f / 60);
        }
        for (auto field = 0; field < 7; ++field)
        {
            auto values = TArray<FVector4f>{};
            TestTrue(TEXT("GPU field readback"), ReadFluid2DField(runtime->State, field, values));
            for (const auto& value : values)
            {
                if (!FMath::IsFinite(value.X) || !FMath::IsFinite(value.Y) || !FMath::IsFinite(value.Z) || !FMath::IsFinite(value.W))
                {
                    AddError(TEXT("Nonfinite model field."));
                    break;
                }
            }
        }
        auto dye = TArray<FVector4f>{};
        auto velocity = TArray<FVector4f>{};
        ReadFluid2DField(runtime->State, 2, dye);
        ReadFluid2DField(runtime->State, 0, velocity);
        if (settings.model == 1 || settings.model == 2)
        {
            const auto mass = sum(dye, lane);
            TestTrue(TEXT("Closed-domain water mass/source accounting"), settings.sourceEnabled
                ? mass > initialMass + .01 : FMath::Abs(mass - initialMass) < FMath::Max(.0001, initialMass * .0001));
            if (settings.model == 2)
            {
                TestEqual(TEXT("Depth numerical guard remains inactive"), sum(dye, 3), 0.0);
            }
            if (!settings.sourceEnabled)
            {
                auto maximum = 0.0f;
                for (const auto& value : velocity)
                {
                    maximum = FMath::Max(maximum, FMath::Max(FMath::Abs(value.X), FMath::Abs(value.Y)));
                }
                TestTrue(TEXT("Water remains at hydrostatic rest"), maximum < (settings.model == 2 ? .000001f : .15f));
            }
        }
        if (settings.model == 3)
        {
            TestTrue(TEXT("Fuel is present"), sum(dye, 0) > 0);
            TestTrue(TEXT("Temperature gates fuel combustion"), scenario == 5
                ? sum(dye, 2) == 0 && sum(dye, 3) == 0 : sum(dye, 1) > 0 && sum(dye, 2) > 0 && sum(dye, 3) > 0);
        }
        auto* color = runtime->GetFluidOutputTexture(TEXT("ColorOutput"));
        auto* fields = runtime->GetFluidOutputTexture(TEXT("FieldOutput"));
        FlushRenderingCommands();
        TestNotNull(TEXT("Borrowed straight color engine texture"), color);
        TestNotNull(TEXT("Borrowed float field engine texture"), fields);
        if (color && fields)
        {
            TestEqual(TEXT("Borrowed color aliases producer RHI allocation"), color->GetResource()->TextureRHI.GetReference(), runtime->State->FluidColorOutput->GetRHI());
            TestEqual(TEXT("Borrowed fields alias producer RHI allocation"), fields->GetResource()->TextureRHI.GetReference(), runtime->State->FluidFieldOutput->GetRHI());
        }
        const auto pixels = capturePixels();
        auto bright = 0;
        for (const auto& pixel : pixels)
        {
            if (pixel.R > 35 || pixel.G > 35 || pixel.B > 35)
            {
                ++bright;
            }
        }
        if (scenario != 5)
        {
            TestTrue(TEXT("Actual scene view extension renders dedicated fluid surface"), bright > 10);
        }
        else
        {
            TestEqual(TEXT("Cold unreacted fuel is invisible"), bright, 0);
        }
        AddInfo(FString::Printf(TEXT("Model %d scenario %d actual scene colored pixels=%d"), settings.model, scenario, bright));
        runtime->Stop();
        const auto stopped = capturePixels();
        TestFalse(TEXT("Stop removes scene renderer"), stopped.ContainsByPredicate([](const auto& pixel)
        {
            return pixel.R > 35 || pixel.G > 35 || pixel.B > 35;
        }));
    }
    runtime->Stop();
    world->DestroyWorld(false);
    if (GEngine)
    {
        GEngine->DestroyWorldContext(world);
    }
    return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuFluid2DFieldConsumersTest,
    "Libra.GPU.Fluid2D.GeneratedFieldConsumers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuFluid2DFieldConsumersTest::RunTest(const FString& parameters)
{
    auto fixtureDirectory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraFluidFixtures="), fixtureDirectory) || fixtureDirectory.IsEmpty())
    {
        // Opt-in like Libra.Runtime.Spawnable.Fluid2DCompilerFixtures: needs compiler-produced fixtures.
        AddInfo(TEXT("Fluid2D field consumers require -LibraFluidFixtures=<compiler fixture directory>."));
        return true;
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("Fluid2D field consumers require a real GPU RHI."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LibraFluidFieldsWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Field world"), world))
    {
        return false;
    }
    auto* actor = world->SpawnActor<AActor>();
    auto* producer = NewObject<ULibraGpuEffectRuntime>(actor);
    auto* consumer = NewObject<ULibraGpuEffectRuntime>(actor);
    producer->Initialize(actor);
    consumer->Initialize(actor);
    auto settings = liberafx::gpu::Fluid2DSettings{};
    settings.width = 24;
    settings.height = 40;
    settings.pressureIterations = 39;
    const auto sample = [&](const TArray<FVector4f>& values, float u, float v)
    {
        const auto x = FMath::Clamp(u * settings.width - .5f, 0.0f, float(settings.width - 1));
        const auto y = FMath::Clamp(v * settings.height - .5f, 0.0f, float(settings.height - 1));
        const auto x0 = FMath::FloorToInt(x), y0 = FMath::FloorToInt(y);
        const auto x1 = FMath::Min(x0 + 1, int32(settings.width - 1));
        const auto y1 = FMath::Min(y0 + 1, int32(settings.height - 1));
        return FMath::Lerp(FMath::Lerp(values[y0 * settings.width + x0], values[y0 * settings.width + x1], x - x0),
            FMath::Lerp(values[y1 * settings.width + x0], values[y1 * settings.width + x1], x - x0), y - y0);
    };
    for (const auto* mode : {TEXT("generated-fields"), TEXT("generated-mask")})
    {
        auto json = FString{};
        auto root = TSharedPtr<FJsonObject>{};
        if (!TestTrue(TEXT("Compiler field fixture loads"), FFileHelper::LoadFileToString(json,
            *FPaths::Combine(fixtureDirectory, FString(mode) + TEXT(".json")))) ||
            !TestTrue(TEXT("Compiler field fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root)))
        {
            break;
        }
        const auto delivery = root->GetArrayField(TEXT("programs"))[0]->AsObject()->GetObjectField(TEXT("unreal"));
        auto bundle = FString{};
        FJsonSerializer::Serialize(delivery.ToSharedRef(), TJsonWriterFactory<>::Create(&bundle));
        auto error = FString{};
        auto* asset = ULibraGpuEffectAsset::CreateInMemory(actor, bundle, error);
        if (!TestNotNull(*error, asset))
        {
            break;
        }
        const auto mask = FString(mode) == TEXT("generated-mask");
        TestTrue(TEXT("Producer settings"), producer->SetFluid2D(settings, 100, FMatrix44f::Identity, false));
        TestTrue(TEXT("Producer plays"), producer->Play());
        FlushRenderingCommands();
        TestTrue(TEXT("Consumer program"), consumer->SetEffect(asset));
        TestTrue(TEXT("Field binding"), consumer->BindGeneratedTexture(TEXT("generatedField"), producer, TEXT("FieldOutput")));
        consumer->SpawnPerSecond = 1;
        TestTrue(TEXT("Consumer plays"), consumer->Play());
        const auto started = FPlatformTime::Seconds();
        for (auto frame = 0; frame < 120; ++frame)
        {
            producer->Tick(1.0f / 60);
            consumer->Tick(1.0f / 60);
        }
        // Keep the single slot stable while inspecting transformed sampling.
        consumer->SpawnPerSecond = 0;
        for (auto transformed = 0; transformed < 2; ++transformed)
        {
            const auto matrix = transformed == 0 ? FMatrix44f::Identity : FMatrix44f(FTransform(
                FQuat(FVector::UpVector, PI / 6), FVector(5, -2, 0), FVector(1.2, .8, 1)).ToMatrixWithScale().GetTransposed());
            TestTrue(TEXT("Producer presentation"), producer->SetFluidPresentation(matrix, false));
            producer->Tick(1.0f / 60);
            consumer->Tick(1.0f / 60);
            auto velocity = TArray<FVector4f>{};
            auto dye = TArray<FVector4f>{};
            TestTrue(TEXT("Velocity diagnostic"), ReadFluid2DField(producer->State, 0, velocity));
            TestTrue(TEXT("Density diagnostic"), ReadFluid2DField(producer->State, 2, dye));
            auto bytes = TArray<uint8>{};
            bytes.SetNumZeroed(80);
            auto copied = false;
            const auto state = consumer->State;
            ENQUEUE_RENDER_COMMAND(LibraGpuFieldConsumerReadback)([state, &bytes, &copied](FRHICommandListImmediate& commands)
            {
                if (!state || !state->ParticleResources->Particles)
                {
                    return;
                }
                FRHIGPUBufferReadback readback(TEXT("LibraGpu.FieldConsumer"));
                FRDGBuilder graph(commands);
                const auto resourceOwner = state->ParticleResources;
                AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(resourceOwner->Particles), bytes.Num());
                graph.Execute();
                if (WaitForLibraGpuReadback(commands, readback))
                {
                    if (const auto* data = readback.Lock(bytes.Num()))
                    {
                        FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
                        copied = true;
                        readback.Unlock();
                    }
                }
            });
            FlushRenderingCommands();
            if (!TestTrue(TEXT("Consumer particle readback"), copied) || velocity.Num() == 0 || dye.Num() == 0)
            {
                break;
            }
            auto position = FVector4f{}, actual = FVector4f{};
            uint32 alive = 0;
            FMemory::Memcpy(&position, bytes.GetData(), 16);
            FMemory::Memcpy(&actual, bytes.GetData() + 16, 16);
            FMemory::Memcpy(&alive, bytes.GetData() + 68, 4);
            const auto local = matrix.GetTransposed().Inverse().TransformPosition(FVector3f(position.X, position.Y, position.Z));
            const auto u = local.X / 100 + .5f, v = local.Y / 100 + .5f;
            if (mask)
            {
                TestEqual(TEXT("Same-frame density Alive mask"), alive != 0, sample(dye, u, v).W > .01f);
            }
            else
            {
                TestTrue(TEXT("Velocity particle is alive"), alive != 0);
                const auto field = sample(velocity, u, v);
                const auto expected = matrix.GetTransposed().TransformVector(FVector3f(field.X * 100, field.Y * 100, 0));
                const auto difference = (FVector3f(actual.X, actual.Y, actual.Z) - FVector3f(expected)).Size();
                TestTrue(TEXT("Same-frame transformed velocity matches CPU bilinear oracle"), difference < .02f);
                AddInfo(FString::Printf(TEXT("Raw velocity transformed=%d error=%g"), transformed, difference));
            }
        }
        AddInfo(FString::Printf(TEXT("%s 24x40, 120 frames plus diagnostic reads: %.3f ms; fluid allocation=%llu bytes"),
            mode, (FPlatformTime::Seconds() - started) * 1000, uint64(settings.width) * settings.height * 144));
        consumer->Stop();
        producer->Stop();
        FlushRenderingCommands();
    }
    consumer->Stop();
    producer->Stop();
    FlushRenderingCommands();
    world->DestroyWorld(false);
    return !HasAnyErrors();
}

#include "Tests/LibraGpuParticleSpriteTests.inl"

#endif
