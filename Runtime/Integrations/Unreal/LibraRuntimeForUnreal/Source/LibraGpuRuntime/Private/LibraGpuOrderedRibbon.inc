// Included before resource/state declarations. Private GPU-only producer.
class FLibraGpuOrderedRibbonCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuOrderedRibbonCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuOrderedRibbonCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<RibbonParticle>, SourceParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<RibbonParticle>, Particles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, SourceIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, Ids)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Births)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleSelector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PreviousReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, PreviousLinks)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PreviousState)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, Links)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Metrics)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Vertices)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, State)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, Start)
        SHADER_PARAMETER(uint32, Count)
        SHADER_PARAMETER(uint32, Bootstrap)
        SHADER_PARAMETER(uint32, Planes)
        SHADER_PARAMETER(uint32, Profile)
        SHADER_PARAMETER(uint32, WidthKeyCount)
        SHADER_PARAMETER(uint32, WidthWaveEnabled)
        SHADER_PARAMETER(float, WidthScale)
        SHADER_PARAMETER(float, WidthTime)
        SHADER_PARAMETER(FVector4f, WidthWave)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, WidthKeys)
        SHADER_PARAMETER(uint32, TrailPoints)
        SHADER_PARAMETER(float, TrailMinDistance)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, PreviousTrailMeta)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PreviousTrailSamples)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, TrailMeta)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, TrailSamples)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuOrderedRibbonCS, "/LibraGpu/Private/LibraGpuOrderedRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuTrailRibbonCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuTrailRibbonCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuTrailRibbonCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTrailRibbonCS, "/LibraGpu/Private/LibraGpuTrailRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuRibbonGuardCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonGuardCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonGuardCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, MeshState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleSelector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PreviousGuard)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PreviousMeshState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PreviousReceipt)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Guard)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, DrawArgs)
        SHADER_PARAMETER(FUintVector4, ExpectedScopeNonce)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, ExpectedSelector)
        SHADER_PARAMETER(uint32, Bootstrap)
        SHADER_PARAMETER(uint32, Planes)
        SHADER_PARAMETER(uint32, Profile)
        SHADER_PARAMETER(uint32, TrailPoints)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonGuardCS, "/LibraGpu/Private/LibraGpuRibbonGuard.usf", "MainCS", SF_Compute);

class FLibraGpuRibbonVS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonVS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonVS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>,RibbonVertices)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,MeshState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,ParticleReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,ParticleSelector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,Guard)
        SHADER_PARAMETER(FUintVector4,ExpectedScopeNonce)
        SHADER_PARAMETER(uint32,ExpectedSelector)
        SHADER_PARAMETER(uint32,Capacity)
        SHADER_PARAMETER(uint32,Planes)
        SHADER_PARAMETER(uint32,Profile)
        SHADER_PARAMETER(uint32,TrailPoints)
        SHADER_PARAMETER(FMatrix44f,ViewProjection)
        SHADER_PARAMETER(FVector3f,PreViewTranslation)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform,ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonVS,"/LibraGpu/Private/LibraGpuRibbonDraw.usf","MainVS",SF_Vertex);
class FLibraGpuRibbonPS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonPS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonPS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform,ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonPS,"/LibraGpu/Private/LibraGpuRibbonDraw.usf","MainPS",SF_Pixel);
BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRibbonRasterParameters,)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonVS::FParameters,VS)
    RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
    RDG_BUFFER_ACCESS(IndexBuffer, ERHIAccess::VertexOrIndexBuffer)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()
