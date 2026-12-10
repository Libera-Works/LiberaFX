// GPU constraint solver (#108 stage 1): metadata reader and the RDG passes of LiberaGpuConstraint.usf.
#include "LiberaGpuConstraints.h"
#include "LiberaGpuEffectAssetDetail.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuConstraintParameters, )
    // Generated from Runtime/Shared/Shaders/GpuConstraint (gpu-constraint). Every kernel binds the whole set.
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaConstraintParticle>, LiberaGpuConstraintParticles)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuConstraintCustomData)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaGpuConstraintPositions)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintCapacity)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintSpawnTotal)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintCustomStride)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintIdOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPrevOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintRestOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintInvMassOffset)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPattern)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintStrand)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintWidth)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintBend)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintPass)
    SHADER_PARAMETER(float, LiberaGpuConstraintDeltaTime)
    SHADER_PARAMETER(float, LiberaGpuConstraintSubstepTime)
    SHADER_PARAMETER(float, LiberaGpuConstraintCompliance)
    SHADER_PARAMETER(float, LiberaGpuConstraintBendCompliance)
    SHADER_PARAMETER(float, LiberaGpuConstraintDamping)
    SHADER_PARAMETER(float, LiberaGpuConstraintBreakStretch)
    SHADER_PARAMETER(float, LiberaGpuConstraintRelaxation)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintIterations)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintSubsteps)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved0)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved1)
    SHADER_PARAMETER(uint32, LiberaGpuConstraintReserved2)
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_GPU_CONSTRAINT_KERNEL(ClassName, Entry) \
    class ClassName : public FGlobalShader \
    { \
    public: \
        using FParameters = FLiberaGpuConstraintParameters; \
        DECLARE_GLOBAL_SHADER(ClassName); \
        SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaGpuConstraint.usf", Entry, SF_Compute)

LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintBeginCS, "Begin");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintSolveCS, "Solve");
LIBERA_GPU_CONSTRAINT_KERNEL(FLiberaGpuConstraintFinishCS, "Finish");
#undef LIBERA_GPU_CONSTRAINT_KERNEL

bool LiberaReadGpuConstraints(const TSharedPtr<FJsonObject>& metadata, uint32 customFloatStride,
    FLiberaGpuConstraints& output, FString& error)
{
    output = FLiberaGpuConstraints{};
    if (!metadata->HasField(TEXT("constraints"))) return true;
    const TSharedPtr<FJsonObject>* object = nullptr;
    if (!metadata->TryGetObjectField(TEXT("constraints"), object) || !object || !object->IsValid())
    {
        error = TEXT("Invalid GPU constraints metadata.");
        return false;
    }
    static const TCHAR* const fields[] = {TEXT("pattern"), TEXT("strand"), TEXT("width"), TEXT("bend"), TEXT("iterations"),
        TEXT("substeps"), TEXT("compliance"), TEXT("bendCompliance"), TEXT("damping"), TEXT("breakStretch"), TEXT("idOffset"),
        TEXT("prevOffset"), TEXT("restOffset"), TEXT("invMassOffset"), TEXT("scratchFloat4PerParticle")};
    if (!KnownGpuFields(*object, fields, TEXT("constraints"), error)) return false;
    const auto whole = [&](const TCHAR* name, double minimum, double maximum, uint32& value)
    {
        auto number = double{};
        if (!(*object)->TryGetNumberField(name, number) || !FMath::IsFinite(number) || number < minimum || number > maximum ||
            number != FMath::FloorToDouble(number)) return false;
        value = uint32(number);
        return true;
    };
    const auto real = [&](const TCHAR* name, double minimum, double maximum, float& value)
    {
        auto number = double{};
        if (!(*object)->TryGetNumberField(name, number) || !FMath::IsFinite(number) || number < minimum || number > maximum) return false;
        value = float(number);
        return true;
    };
    auto scratch = uint32{};
    auto& c = output;
    const auto stride = double(customFloatStride);
    if (!whole(TEXT("pattern"), 0, 1, c.Pattern) || !whole(TEXT("strand"), 2, 1000000, c.Strand) ||
        !whole(TEXT("width"), 2, 1000000, c.Width) || !(*object)->TryGetBoolField(TEXT("bend"), c.bBend) ||
        !whole(TEXT("iterations"), 1, 32, c.Iterations) || !whole(TEXT("substeps"), 1, 8, c.Substeps) ||
        !real(TEXT("compliance"), 0, MAX_flt, c.Compliance) || !real(TEXT("bendCompliance"), 0, MAX_flt, c.BendCompliance) ||
        !real(TEXT("damping"), 0, 1, c.Damping) || !real(TEXT("breakStretch"), 0, MAX_flt, c.BreakStretch) ||
        (c.BreakStretch != 0 && c.BreakStretch <= 1) ||
        !whole(TEXT("idOffset"), 0, stride - 1, c.IdOffset) || !whole(TEXT("prevOffset"), 0, stride - 3, c.PrevOffset) ||
        !whole(TEXT("restOffset"), 0, stride - 8, c.RestOffset) || !whole(TEXT("invMassOffset"), 0, stride - 1, c.InvMassOffset) ||
        !whole(TEXT("scratchFloat4PerParticle"), 5, 5, scratch))
    {
        output = FLiberaGpuConstraints{};
        error = TEXT("Invalid GPU constraints: Chain/Grid sizes 2-1000000, 1-32 iterations, 1-8 substeps, damping 0-1, "
            "break stretch 0 or above 1, and solver words inside the custom attributes.");
        return false;
    }
    c.bEnabled = true;
    return true;
}

uint32 LiberaGpuConstraintSpawnTotal(uint32 previousTotal, uint32 spawnStart, uint32 spawnCount, uint32 capacity)
{
    if (capacity == 0) return previousTotal;
    auto total = previousTotal + spawnCount;
    const auto cursor = (spawnStart % capacity + spawnCount) % capacity;
    if (total % capacity != cursor) total += (cursor + capacity - total % capacity) % capacity;
    return total;
}

FRDGBufferRef CreateLiberaGpuConstraintScratch(FRDGBuilder& graph, uint32 capacity)
{
    return graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), FMath::Max(5u * capacity, 5u)),
        TEXT("LiberaGpu.ConstraintPositions"));
}

static FLiberaGpuConstraintParameters* ConstraintParameters(FRDGBuilder& graph, const FLiberaGpuConstraints& c, FRDGBufferRef particles,
    FRDGBufferRef customData, FRDGBufferRef scratch, uint32 capacity, uint32 customStride, uint32 spawnTotal, float deltaTime, uint32 pass)
{
    auto parameters = graph.AllocParameters<FLiberaGpuConstraintParameters>();
    parameters->LiberaGpuConstraintParticles = graph.CreateUAV(particles);
    parameters->LiberaGpuConstraintCustomData = graph.CreateUAV(customData);
    parameters->LiberaGpuConstraintPositions = graph.CreateUAV(scratch);
    parameters->LiberaGpuConstraintCapacity = capacity;
    parameters->LiberaGpuConstraintSpawnTotal = spawnTotal;
    parameters->LiberaGpuConstraintCustomStride = customStride;
    parameters->LiberaGpuConstraintIdOffset = c.IdOffset;
    parameters->LiberaGpuConstraintPrevOffset = c.PrevOffset;
    parameters->LiberaGpuConstraintRestOffset = c.RestOffset;
    parameters->LiberaGpuConstraintInvMassOffset = c.InvMassOffset;
    parameters->LiberaGpuConstraintPattern = c.Pattern;
    parameters->LiberaGpuConstraintStrand = c.Strand;
    parameters->LiberaGpuConstraintWidth = c.Width;
    parameters->LiberaGpuConstraintBend = c.bBend ? 1u : 0u;
    parameters->LiberaGpuConstraintPass = pass;
    parameters->LiberaGpuConstraintDeltaTime = deltaTime;
    parameters->LiberaGpuConstraintSubstepTime = c.Substeps ? deltaTime / float(c.Substeps) : deltaTime;
    parameters->LiberaGpuConstraintCompliance = c.Compliance;
    parameters->LiberaGpuConstraintBendCompliance = c.BendCompliance;
    parameters->LiberaGpuConstraintDamping = c.Damping;
    parameters->LiberaGpuConstraintBreakStretch = c.BreakStretch;
    parameters->LiberaGpuConstraintRelaxation = 1.5f; // GpuConstraints.Relaxation
    parameters->LiberaGpuConstraintIterations = c.Iterations;
    parameters->LiberaGpuConstraintSubsteps = c.Substeps;
    parameters->LiberaGpuConstraintReserved0 = 0;
    parameters->LiberaGpuConstraintReserved1 = 0;
    parameters->LiberaGpuConstraintReserved2 = 0;
    return parameters;
}

void AddLiberaGpuConstraintBeginPass(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints, FRDGBufferRef particles,
    FRDGBufferRef customData, FRDGBufferRef scratch, uint32 capacity, uint32 customStride, uint32 spawnTotal, const TCHAR* profileName)
{
    if (!constraints.bEnabled || capacity == 0 || customStride == 0) return;
    TShaderMapRef<FLiberaGpuConstraintBeginCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintBegin", profileName), shader,
        ConstraintParameters(graph, constraints, particles, customData, scratch, capacity, customStride, spawnTotal, 0, 0),
        FIntVector(int32(FMath::DivideAndRoundUp(capacity, 64u)), 1, 1));
}

void AddLiberaGpuConstraintSolvePasses(FRDGBuilder& graph, const FLiberaGpuConstraints& constraints, FRDGBufferRef particles,
    FRDGBufferRef customData, FRDGBufferRef scratch, uint32 capacity, uint32 customStride, uint32 spawnTotal, float deltaTime,
    const TCHAR* profileName)
{
    const auto passes = constraints.Passes();
    if (passes == 0 || capacity == 0 || customStride == 0) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Constraints");
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(capacity, 64u)), 1, 1);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    TShaderMapRef<FLiberaGpuConstraintSolveCS> solve(shaderMap);
    for (auto pass = 0u; pass < passes; ++pass)
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintSolve.%u", profileName, pass), solve,
            ConstraintParameters(graph, constraints, particles, customData, scratch, capacity, customStride, spawnTotal, deltaTime, pass),
            groups);
    TShaderMapRef<FLiberaGpuConstraintFinishCS> finish(shaderMap);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.ConstraintFinish", profileName), finish,
        ConstraintParameters(graph, constraints, particles, customData, scratch, capacity, customStride, spawnTotal, deltaTime, passes),
        groups);
}
