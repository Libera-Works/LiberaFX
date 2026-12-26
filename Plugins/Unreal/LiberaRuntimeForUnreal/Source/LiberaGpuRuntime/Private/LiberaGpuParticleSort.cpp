// #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the renderer's Render
// Graph, LiberaGpuParticleSort.usf (shader SDK gpu-particle-sort) writes one key per entry of a power-of-two table and
// a bitonic network sorts it; the instance kernels then draw slot Order[rank].y at rank.
#include "LiberaGpuState.h"
#include "LiberaGpuStages.h"

#include "liberafx/engine/Particles/LbParticleSort.h"

class FLiberaGpuParticleSortKeysCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuParticleSortKeysCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleSortKeysCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        // Generated from Core/Shared/Shaders/GpuParticleSort (gpu-particle-sort).
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, LiberaGpuParticleSortParticles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuParticleSortOutputs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, LiberaGpuParticleSortKeys)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuParticleSortPlan)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuParticleSortDigits)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuParticleSortCounts)
        SHADER_PARAMETER(uint32, LiberaGpuParticleSortCapacity)
        SHADER_PARAMETER(uint32, LiberaGpuParticleSortParticleBase) // #278: the system's first particle in its pool
        SHADER_PARAMETER(uint32, LiberaGpuParticleSortParticleLayout) // #394: 0 or the layout word of uploaded CPU particles
        SHADER_PARAMETER(FUintVector4, LiberaGpuParticleSortInfo)
        SHADER_PARAMETER(FUintVector4, LiberaGpuParticleSortPass)
        SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuParticleSortCamera, [2])
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleSortKeysCS, "/LiberaGpu/Private/LiberaGpuParticleSort.usf", "Keys", SF_Compute);

class FLiberaGpuParticleSortStepCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuParticleSortStepCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleSortStepCS, FGlobalShader);
    using FParameters = FLiberaGpuParticleSortKeysCS::FParameters;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleSortStepCS, "/LiberaGpu/Private/LiberaGpuParticleSort.usf", "Step", SF_Compute);

// #226 the Cells / Buckets counting sort (particle-sort-methods.md §5): Clear, Digits, Offsets, Bases, Scatter.
#define LIBERA_GPU_SORT_KERNEL(Name) \
    class FLiberaGpuParticleSort##Name##CS : public FGlobalShader \
    { \
        DECLARE_GLOBAL_SHADER(FLiberaGpuParticleSort##Name##CS); \
        SHADER_USE_PARAMETER_STRUCT(FLiberaGpuParticleSort##Name##CS, FGlobalShader); \
        using FParameters = FLiberaGpuParticleSortKeysCS::FParameters; \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(FLiberaGpuParticleSort##Name##CS, "/LiberaGpu/Private/LiberaGpuParticleSort.usf", #Name, SF_Compute);
LIBERA_GPU_SORT_KERNEL(Clear)
LIBERA_GPU_SORT_KERNEL(Digits)
LIBERA_GPU_SORT_KERNEL(Offsets)
LIBERA_GPU_SORT_KERNEL(Bases)
LIBERA_GPU_SORT_KERNEL(Scatter)
#undef LIBERA_GPU_SORT_KERNEL

// Every kernel of the sort has these parameters. A system's n-th pass runs with the others' n-th pass.
LIBERA_GPU_STAGE_PASS(FLiberaGpuParticleSortStagePass, FLiberaGpuParticleSortKeysCS::FParameters)

FRDGBufferSRVRef AddLiberaGpuParticleSort(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferRef outputs,
    int32 count, const FLiberaGpuFlowStep& step, const FMatrix44f& view, bool& sorted, const uint32* planOverride,
    uint32 particleBase, FLiberaGpuStages* stages)
{
    auto passIndex = 0;
    const auto dispatch = [&](FRDGEventName&& event, const auto& shader, FLiberaGpuParticleSortKeysCS::FParameters* parameters, FIntVector groups)
    {
        AddLiberaGpuStageDispatch<FLiberaGpuParticleSortStagePass>(graph, stages, ELiberaGpuStage::Sort, passIndex++, MoveTemp(event),
            shader, parameters, groups);
    };
    sorted = step.SortMode > 0 && step.SortMode < 5 && count > 1 && outputs;
    if (!sorted)
    {
        const uint32 dummy[2]{0, 0};
        return graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.NoParticleOrder"), sizeof(dummy), 1, dummy, sizeof(dummy)));
    }
    const auto size = FMath::RoundUpToPowerOfTwo(uint32(count));
    const auto keys = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(8, size), TEXT("LiberaGpu.ParticleOrder"));
    const auto keysView = graph.CreateUAV(keys);
    const auto outputsView = graph.CreateSRV(outputs);
    const auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    // The Render View in effect space: columns Right, Up, Forward, Position (LiberaGpuRenderViewMatrix).
    const auto camera = FVector4f(view.M[0][3], view.M[1][3], view.M[2][3], 0);
    const auto forward = FVector4f(view.M[0][2], view.M[1][2], view.M[2][2], 0);
    const auto info = FUintVector4(uint32(step.RenderStride), uint32(step.RenderPositionSlot), uint32(step.SortMode), size);
    auto fill = [&](FLiberaGpuParticleSortKeysCS::FParameters* parameters, uint32 j, uint32 k)
    {
        parameters->LiberaGpuParticleSortParticles = particles;
        parameters->LiberaGpuParticleSortOutputs = outputsView;
        parameters->LiberaGpuParticleSortKeys = keysView;
        parameters->LiberaGpuParticleSortCapacity = uint32(count);
        parameters->LiberaGpuParticleSortParticleBase = particleBase; // #278
        parameters->LiberaGpuParticleSortParticleLayout = step.ParticleLayout;
        parameters->LiberaGpuParticleSortInfo = info;
        parameters->LiberaGpuParticleSortPass = FUintVector4(j, k, 0, 0);
        parameters->LiberaGpuParticleSortCamera[0] = camera;
        parameters->LiberaGpuParticleSortCamera[1] = forward;
    };
    // #226 Cells / Buckets: Core's plan for this frame (or the test's), then the counting-sort passes.
    uint32 plan[528]{};
    auto approximate = false;
    if (planOverride)
    {
        FMemory::Memcpy(plan, planOverride, sizeof plan);
        approximate = plan[0] != 0;
    }
    else if (step.SortMethod != 0 && step.bSortBox)
    {
        double cameraToWorld[16];
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) cameraToWorld[row * 4 + column] = view.M[row][column];
        const double centre[3]{step.SortBoxCenter.X, step.SortBoxCenter.Y, step.SortBoxCenter.Z};
        const double extent[3]{step.SortBoxExtent.X, step.SortBoxExtent.Y, step.SortBoxExtent.Z};
        auto out = liberafx::GpuParticleSortPlan{};
        const auto settings = liberafx::ParticleSortSettings{static_cast<liberafx::ParticleSortMode>(step.SortMode),
            static_cast<liberafx::ParticleSortMethod>(step.SortMethod), uint32(step.SortResolution)};
        if (liberafx::particleSortPlan(settings, cameraToWorld, centre, extent, out) == liberafx::Result::Ok && out.method != 0)
        {
            plan[0] = out.method;
            plan[1] = out.digits;
            plan[2] = out.cellsPerAxis;
            plan[3] = out.mode;
            FMemory::Memcpy(plan + 4, out.boxMin, 12);
            FMemory::Memcpy(plan + 7, out.invCell, 12);
            FMemory::Memcpy(plan + 10, &out.keyMin, 4);
            FMemory::Memcpy(plan + 11, &out.keyScale, 4);
            FMemory::Memcpy(plan + 16, out.cellRanks, sizeof out.cellRanks);
            approximate = true;
        }
    }
    if (approximate)
    {
        const auto blocks = FMath::DivideAndRoundUp(uint32(count), 256u);
        const auto countWords = (plan[1] + 1) * (blocks + 2);
        const auto planBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.ParticleSortPlan"), 4, 528, plan, sizeof plan);
        const auto digits = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count)), TEXT("LiberaGpu.ParticleSortDigits"));
        const auto counts = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, countWords), TEXT("LiberaGpu.ParticleSortCounts"));
        const auto planView = graph.CreateSRV(planBuffer);
        const auto digitsView = graph.CreateUAV(digits);
        const auto countsView = graph.CreateUAV(counts);
        auto pass = [&](auto shader, const TCHAR* name, uint32 threads)
        {
            auto* parameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
            fill(parameters, blocks, 0);
            parameters->LiberaGpuParticleSortPlan = planView;
            parameters->LiberaGpuParticleSortDigits = digitsView;
            parameters->LiberaGpuParticleSortCounts = countsView;
            dispatch(RDG_EVENT_NAME("%s", name), shader, parameters, FIntVector(FMath::DivideAndRoundUp(FMath::Max(threads, 1u), 64u), 1, 1));
        };
        pass(TShaderMapRef<FLiberaGpuParticleSortClearCS>(shaderMap), TEXT("LiberaGpu.ParticleSort.Clear"), FMath::Max(countWords, size));
        pass(TShaderMapRef<FLiberaGpuParticleSortDigitsCS>(shaderMap), TEXT("LiberaGpu.ParticleSort.Digits"), uint32(count));
        pass(TShaderMapRef<FLiberaGpuParticleSortOffsetsCS>(shaderMap), TEXT("LiberaGpu.ParticleSort.Offsets"), plan[1] + 1);
        {
            auto* parameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
            fill(parameters, blocks, 0);
            parameters->LiberaGpuParticleSortPlan = planView;
            parameters->LiberaGpuParticleSortDigits = digitsView;
            parameters->LiberaGpuParticleSortCounts = countsView;
            dispatch(RDG_EVENT_NAME("LiberaGpu.ParticleSort.Bases"), TShaderMapRef<FLiberaGpuParticleSortBasesCS>(shaderMap), parameters,
                FIntVector(1, 1, 1));
        }
        pass(TShaderMapRef<FLiberaGpuParticleSortScatterCS>(shaderMap), TEXT("LiberaGpu.ParticleSort.Scatter"), uint32(count));
        return graph.CreateSRV(keys);
    }
    const auto groups = FIntVector(FMath::DivideAndRoundUp(size, 64u), 1, 1);
    auto* keysParameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
    fill(keysParameters, 0, 0);
    dispatch(RDG_EVENT_NAME("LiberaGpu.ParticleSort.Keys"), TShaderMapRef<FLiberaGpuParticleSortKeysCS>(shaderMap), keysParameters, groups);
    // log2(N)(log2(N)+1)/2 compare-exchange passes of the bitonic network.
    for (auto k = 2u; k <= size; k <<= 1)
        for (auto j = k >> 1; j > 0; j >>= 1)
        {
            auto* parameters = graph.AllocParameters<FLiberaGpuParticleSortKeysCS::FParameters>();
            fill(parameters, j, k);
            dispatch(RDG_EVENT_NAME("LiberaGpu.ParticleSort.Step"), TShaderMapRef<FLiberaGpuParticleSortStepCS>(shaderMap), parameters, groups);
        }
    return graph.CreateSRV(keys);
}
