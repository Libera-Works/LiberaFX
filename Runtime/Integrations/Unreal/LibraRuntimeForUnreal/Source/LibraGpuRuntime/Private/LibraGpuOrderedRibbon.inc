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
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, CommittedLinks)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, CommittedTopology)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, CommittedTrailMeta)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CommittedTrailSamples)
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
        SHADER_PARAMETER(FVector3f, RibbonViewOrigin)
        SHADER_PARAMETER(FVector3f, RibbonViewDirection)
        SHADER_PARAMETER(uint32, RibbonViewPerspective)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuOrderedRibbonCS, "/LibraGpu/Private/LibraGpuOrderedRibbon.usf", "MainCS", SF_Compute);

// Cooked Chain: topology has a renderer-independent receipt/state, and geometry
// consumes its immutable links via SRVs. Preview keeps its frozen shader set.
class FLibraGpuRibbonTopologyCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonTopologyCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonTopologyCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_RIBBON_STAGE"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonTopologyCS, "/LibraGpu/Private/LibraGpuOrderedRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuRibbonGeometryCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonGeometryCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonGeometryCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_RIBBON_STAGE"), 2);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonGeometryCS, "/LibraGpu/Private/LibraGpuOrderedRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuSharedSpriteVS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuSharedSpriteVS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuSharedSpriteVS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<SharedParticle>, Particles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, BirthIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TopologyState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, MeshState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleReceipt)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleSelector)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Guard)
        SHADER_PARAMETER(FUintVector4, ExpectedScopeNonce)
        SHADER_PARAMETER(uint32, ExpectedSelector)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, Planes)
        SHADER_PARAMETER(uint32, Profile)
        SHADER_PARAMETER(uint32, TrailPoints)
        SHADER_PARAMETER(FMatrix44f, LocalToWorld)
        SHADER_PARAMETER(FMatrix44f, ViewProjection)
        SHADER_PARAMETER(FVector3f, PreViewTranslation)
        SHADER_PARAMETER(FVector3f, CameraRight)
        SHADER_PARAMETER(FVector3f, CameraUp)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
class FLibraGpuSharedSpritePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraGpuSharedSpritePS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuSharedSpritePS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(float, PreExposure)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuSharedSpriteVS, "/LibraGpu/Private/LibraGpuSharedSprite.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLibraGpuSharedSpritePS, "/LibraGpu/Private/LibraGpuSharedSprite.usf", "MainPS", SF_Pixel);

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

class FLibraGpuTrailTopologyCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuTrailTopologyCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuTrailTopologyCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_TRAIL_STAGE"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTrailTopologyCS, "/LibraGpu/Private/LibraGpuTrailRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuTrailGeometryCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuTrailGeometryCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuTrailGeometryCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_TRAIL_STAGE"), 2);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTrailGeometryCS, "/LibraGpu/Private/LibraGpuTrailRibbon.usf", "MainCS", SF_Compute);

// Per-view scratch geometry reads the committed topology/history only. It
// never dispatches stage 0/1 or writes back into the physical source cohort.
class FLibraGpuRibbonViewGeometryCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonViewGeometryCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonViewGeometryCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_RIBBON_STAGE"), 2);
        environment.SetDefine(TEXT("LIBRA_RIBBON_VIEW_GEOMETRY"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonViewGeometryCS, "/LibraGpu/Private/LibraGpuOrderedRibbon.usf", "MainCS", SF_Compute);

class FLibraGpuTrailViewGeometryCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuTrailViewGeometryCS);
    using FParameters = FLibraGpuOrderedRibbonCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuTrailViewGeometryCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_TRAIL_STAGE"), 2);
        environment.SetDefine(TEXT("LIBRA_RIBBON_VIEW_GEOMETRY"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuTrailViewGeometryCS, "/LibraGpu/Private/LibraGpuTrailRibbon.usf", "MainCS", SF_Compute);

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

class FLibraGpuSharedTopologyGuardCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuSharedTopologyGuardCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuSharedTopologyGuardCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonGuardCS::FParameters, Common)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<SharedParticle>, SharedParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, SharedBirthIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SharedTopology)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_SHARED_TOPOLOGY_GUARD"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuSharedTopologyGuardCS, "/LibraGpu/Private/LibraGpuRibbonGuard.usf", "MainCS", SF_Compute);

class FLibraGpuRibbonViewGuardCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonViewGuardCS);
    using FParameters = FLibraGpuRibbonGuardCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonViewGuardCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_RIBBON_PRESENTATION_GUARD"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonViewGuardCS, "/LibraGpu/Private/LibraGpuRibbonGuard.usf", "MainCS", SF_Compute);

class FLibraGpuSharedViewGuardCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuSharedViewGuardCS);
    using FParameters = FLibraGpuSharedTopologyGuardCS::FParameters;
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuSharedViewGuardCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("LIBRA_SHARED_TOPOLOGY_GUARD"), 1);
        environment.SetDefine(TEXT("LIBRA_RIBBON_PRESENTATION_GUARD"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuSharedViewGuardCS, "/LibraGpu/Private/LibraGpuRibbonGuard.usf", "MainCS", SF_Compute);

class FLibraGpuRibbonViewBoundsCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLibraGpuRibbonViewBoundsCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraGpuRibbonViewBoundsCS, FGlobalShader);
    class FFinalize : SHADER_PERMUTATION_BOOL("LIBRA_RIBBON_BOUNDS_FINALIZE");
    using FPermutationDomain = TShaderPermutationDomain<FFinalize>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RibbonVertices)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, MeshState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, InputGuard)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<SharedParticle>, SharedParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, GroupBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, PartialBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, WorldBounds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Guard)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, DrawArgs)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, SharedSprite)
        SHADER_PARAMETER(uint32, MaxVertices)
        SHADER_PARAMETER(uint32, GroupCount)
        SHADER_PARAMETER(FVector3f, CameraRight)
        SHADER_PARAMETER(FVector3f, CameraUp)
        SHADER_PARAMETER(FMatrix44f, LocalToWorld)
        SHADER_PARAMETER(FMatrix44f, ViewProjection)
        SHADER_PARAMETER(FVector3f, PreViewTranslation)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLibraGpuRibbonViewBoundsCS, "/LibraGpu/Private/LibraGpuRibbonViewBounds.usf", "MainCS", SF_Compute);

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
        SHADER_PARAMETER(FMatrix44f,LocalToWorld)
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
