#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "ShaderParameterStruct.h"

// Test-only bindings for the unconnected preparation shader. Playback has no
// topology capability and does not create these resources or shaders.
#define LIBRA_TOPOLOGY_SHADER(ClassName) \
class ClassName final : public FGlobalShader \
{ \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, ) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LibraTopologyParticle>, LibraTopologyParticles) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LibraTopologyEligible) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LibraTopologyPrefix) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LibraTopologyGroups) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, LibraTopologyPlannedIds) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LibraTopologyState) \
        SHADER_PARAMETER(uint32, LibraTopologyCapacity) \
        SHADER_PARAMETER(uint32, LibraTopologyStart) \
        SHADER_PARAMETER(uint32, LibraTopologyCount) \
    END_SHADER_PARAMETER_STRUCT() \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); } \
};

LIBRA_TOPOLOGY_SHADER(FLibraTopologyClearCS)
LIBRA_TOPOLOGY_SHADER(FLibraTopologyScanCS)
LIBRA_TOPOLOGY_SHADER(FLibraTopologyReserveCS)
LIBRA_TOPOLOGY_SHADER(FLibraTopologyPlanCS)
LIBRA_TOPOLOGY_SHADER(FLibraTopologySealCS)
#undef LIBRA_TOPOLOGY_SHADER

IMPLEMENT_GLOBAL_SHADER(FLibraTopologyClearCS, "/LibraGpu/Private/LibraGpuTopologyPrepare.usf", "LibraTopologyClear", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyScanCS, "/LibraGpu/Private/LibraGpuTopologyPrepare.usf", "LibraTopologyScan", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyReserveCS, "/LibraGpu/Private/LibraGpuTopologyPrepare.usf", "LibraTopologyReserve", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyPlanCS, "/LibraGpu/Private/LibraGpuTopologyPrepare.usf", "LibraTopologyPlan", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraTopologySealCS, "/LibraGpu/Private/LibraGpuTopologyPrepare.usf", "LibraTopologySeal", SF_Compute);

// Separate test-only types allow all seven passes to share one RDG submission.
class FLibraTopologyChainCandidateCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraTopologyChainCandidateCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraTopologyChainCandidateCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LibraTopologyParticle>, Particles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Eligible)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, PlannedIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, PrepareState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, ActiveIds)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SourceTicket)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, CandidateIds)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, CandidateState)
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, Start)
        SHADER_PARAMETER(uint32, Count)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    { return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); }
};
class FLibraTopologyChainPublishCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraTopologyChainPublishCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraTopologyChainPublishCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Descriptors)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, IdentityState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleState)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, PublishedSelector)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Report)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    { return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyChainCandidateCS, "/LibraGpu/Private/LibraGpuTopologyCommitCandidate.usf",
    "LibraTopologyCommitCandidate", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyChainPublishCS, "/LibraGpu/Private/LibraGpuTopologyPublishPrototype.usf",
    "LibraTopologyPublishPrototype", SF_Compute);

namespace {
constexpr uint32 capacity = 130;
constexpr uint32 start = 127;
constexpr uint32 groupCount = 3;

struct TestResult {
    bool read = false;
    TArray<uint32> state;
    TArray<uint32> ids;
    TArray<uint32> particles;
};

template<typename Shader>
void addPass(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef eligible,
    FRDGBufferRef prefix, FRDGBufferRef groups, FRDGBufferRef ids, FRDGBufferRef state,
    uint32 count, uint32 dispatchGroups, uint32 requestedCapacity, uint32 requestedStart)
{
    auto shader = TShaderMapRef<Shader>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* parameters = graph.AllocParameters<typename Shader::FParameters>();
    parameters->LibraTopologyParticles = graph.CreateSRV(particles);
    parameters->LibraTopologyEligible = graph.CreateUAV(eligible);
    parameters->LibraTopologyPrefix = graph.CreateUAV(prefix);
    parameters->LibraTopologyGroups = graph.CreateUAV(groups);
    parameters->LibraTopologyPlannedIds = graph.CreateUAV(ids);
    parameters->LibraTopologyState = graph.CreateUAV(state);
    parameters->LibraTopologyCapacity = requestedCapacity;
    parameters->LibraTopologyStart = requestedStart;
    parameters->LibraTopologyCount = count;
    ClearUnusedGraphResources(shader, parameters);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraTopologyPrepare"),
        shader, parameters, FIntVector(dispatchGroups, 1, 1));
}

void runCase(FRHICommandListImmediate& commands, uint32 scope, uint32 lastLo, uint32 lastHi,
    uint32 count, uint32 scanGroups, bool plan, TestResult& result,
    uint32 clearGroups = 1, uint32 reserveGroups = 1, uint32 planGroups = MAX_uint32,
    uint32 sealGroups = 1, uint32 initialStatus = 0,
    uint32 requestedCapacity = capacity, uint32 requestedStart = start, uint32 duplicatePlanGroups = 0)
{
    auto particleWords = TArray<uint32>{};
    particleWords.Init(0, capacity * 20);
    for (auto slot : {128u, 0u, 64u}) particleWords[slot * 20 + 17] = 1;
    auto zeros = TArray<uint32>{};
    zeros.Init(0, capacity);
    auto initialGroups = TArray<uint32>{};
    initialGroups.Init(0, groupCount);
    auto initialIds = TArray<uint32>{};
    initialIds.SetNumUninitialized(capacity * 2);
    for (auto i = 0u; i < capacity; ++i) {
        initialIds[i * 2] = 77;
        initialIds[i * 2 + 1] = 88;
    }
    auto initialState = TArray<uint32>{initialStatus, scope, 0, lastLo, lastHi, 123, 456, 0};
    FRDGBuilder graph(commands);
    auto particles = CreateStructuredBuffer(graph, TEXT("Topology.TestParticles"), 80, capacity,
        particleWords.GetData(), particleWords.Num() * sizeof(uint32));
    auto eligible = CreateStructuredBuffer(graph, TEXT("Topology.TestEligible"), 4, capacity,
        zeros.GetData(), zeros.Num() * sizeof(uint32));
    auto prefix = CreateStructuredBuffer(graph, TEXT("Topology.TestPrefix"), 4, capacity,
        zeros.GetData(), zeros.Num() * sizeof(uint32));
    auto groups = CreateStructuredBuffer(graph, TEXT("Topology.TestGroups"), 4, groupCount,
        initialGroups.GetData(), initialGroups.Num() * sizeof(uint32));
    auto ids = CreateStructuredBuffer(graph, TEXT("Topology.TestIds"), 8, capacity,
        initialIds.GetData(), initialIds.Num() * sizeof(uint32));
    auto state = CreateStructuredBuffer(graph, TEXT("Topology.TestState"), 4, 8,
        initialState.GetData(), initialState.Num() * sizeof(uint32));
    if (clearGroups)
        addPass<FLibraTopologyClearCS>(graph, particles, eligible, prefix, groups, ids, state, count, clearGroups, requestedCapacity, requestedStart);
    if (scanGroups)
        addPass<FLibraTopologyScanCS>(graph, particles, eligible, prefix, groups, ids, state, count, scanGroups, requestedCapacity, requestedStart);
    if (reserveGroups)
        addPass<FLibraTopologyReserveCS>(graph, particles, eligible, prefix, groups, ids, state, count, reserveGroups, requestedCapacity, requestedStart);
    const auto actualPlanGroups = planGroups == MAX_uint32 ? scanGroups : planGroups;
    if (plan && actualPlanGroups)
        addPass<FLibraTopologyPlanCS>(graph, particles, eligible, prefix, groups, ids, state, count, actualPlanGroups, requestedCapacity, requestedStart);
    if (duplicatePlanGroups)
        addPass<FLibraTopologyPlanCS>(graph, particles, eligible, prefix, groups, ids, state, count, duplicatePlanGroups, requestedCapacity, requestedStart);
    if (sealGroups)
        addPass<FLibraTopologySealCS>(graph, particles, eligible, prefix, groups, ids, state, count, sealGroups, requestedCapacity, requestedStart);
    FRHIGPUBufferReadback stateReadback(TEXT("Topology.TestStateReadback"));
    FRHIGPUBufferReadback idsReadback(TEXT("Topology.TestIdsReadback"));
    FRHIGPUBufferReadback particlesReadback(TEXT("Topology.TestParticlesReadback"));
    AddEnqueueCopyPass(graph, &stateReadback, state, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &idsReadback, ids, capacity * 2 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &particlesReadback, particles, capacity * 20 * sizeof(uint32));
    graph.Execute();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!stateReadback.IsReady() || !idsReadback.IsReady() || !particlesReadback.IsReady()) {
        if (FPlatformTime::Seconds() >= deadline) return;
        FPlatformProcess::SleepNoStats(0.001f);
    }
    auto* stateData = stateReadback.Lock(8 * sizeof(uint32));
    auto* idData = idsReadback.Lock(capacity * 2 * sizeof(uint32));
    auto* particleData = particlesReadback.Lock(capacity * 20 * sizeof(uint32));
    if (stateData && idData && particleData) {
        result.state.SetNumUninitialized(8);
        result.ids.SetNumUninitialized(capacity * 2);
        result.particles.SetNumUninitialized(capacity * 20);
        FMemory::Memcpy(result.state.GetData(), stateData, 8 * sizeof(uint32));
        FMemory::Memcpy(result.ids.GetData(), idData, capacity * 2 * sizeof(uint32));
        FMemory::Memcpy(result.particles.GetData(), particleData, capacity * 20 * sizeof(uint32));
        result.read = true;
    }
    if (stateData) stateReadback.Unlock();
    if (idData) idsReadback.Unlock();
    if (particleData) particlesReadback.Unlock();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuTopologyPrepareTest,
    "Libra.GPU.Compute.TopologyPrepareReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuTopologyPrepareTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) {
        AddError(TEXT("A real SM5 GPU is required."));
        return false;
    }
    auto results = TArray<TestResult>{};
    results.SetNum(23);
    ENQUEUE_RENDER_COMMAND(LibraTopologyPreparationTest)([&results](FRHICommandListImmediate& commands) {
        runCase(commands, 9, 0xfffffffeu, 0, 130, 3, true, results[0]);
        runCase(commands, 9, 0xffffffffu, 0x7fffffffu, 130, 3, true, results[1]);
        runCase(commands, 9, 0, 0, 130, 1, false, results[2]);
        runCase(commands, 0, 0, 0, 130, 3, false, results[3]);
        runCase(commands, 9, 0xfffffffeu, 0x7fffffffu, 1, 1, true, results[4]);
        runCase(commands, 10, 5, 0, 0, 0, false, results[5]);
        runCase(commands, 9, 17, 0, 130, 3, true, results[6], 1, 1, 1);
        runCase(commands, 9, 17, 0, 130, 3, false, results[7]);
        runCase(commands, 9, 17, 0, 130, 4, true, results[8], 1, 1, 3);
        runCase(commands, 9, 17, 0, 130, 3, true, results[9], 1, 1, 4);
        runCase(commands, 9, 17, 0, 130, 3, true, results[10], 2);
        runCase(commands, 9, 17, 0, 130, 3, true, results[11], 1, 2);
        runCase(commands, 9, 17, 0, 130, 3, true, results[12], 1, 1, 3, 2);
        runCase(commands, 9, 17, 0, 130, 3, true, results[13], 1, 1, 3, 1, 1);
        runCase(commands, 9, 17, 0, 130, 3, true, results[14], 0);
        runCase(commands, 9, 17, 0, 131, 3, true, results[15]);
        runCase(commands, 9, 17, 0, 130, 3, true, results[16], 1, 1, 3, 1, 0, 0);
        runCase(commands, 9, 17, 0, 130, 3, true, results[17], 1, 1, 3, 1, 0, 131);
        runCase(commands, 9, 17, 0, 130, 3, true, results[18], 1, 1, 3, 1, 0, 130, 130);
        runCase(commands, 9, 17, 0, 130, 3, false, results[19], 1, 1, 3, 0);
        runCase(commands, 9, 17, 0, 130, 3, true, results[20], 1, 1, 3, 0);
        runCase(commands, 9, 17, 0, 130, 3, true, results[21], 1, 1, 3, 1, 0, capacity, start, 3);
        runCase(commands, 9, 17, 0, 130, 3, true, results[22], 1, 1, 1, 1, 0, capacity, start, 3);
    });
    FlushRenderingCommands(); // Test-only wait; not the production scheduling policy.
    for (const auto& result : results)
        if (!TestTrue(TEXT("Preparation GPU readback completed"), result.read)) return false;
    const auto& normal = results[0];
    TestTrue(TEXT("Scope prepared 127 births without committing the counter"),
        normal.state[0] == 1 && normal.state[7] == 127 && normal.state[3] == 0xfffffffeu && normal.state[4] == 0);
    auto ordinal = uint64{0xfffffffeu};
    for (auto j = 0u; j < capacity; ++j) {
        const auto slot = (start + j) % capacity;
        const auto live = slot == 128 || slot == 0 || slot == 64;
        if (!live) ++ordinal;
        const auto expected = live ? uint64{0} : ordinal;
        TestTrue(TEXT("Circular order and prefix across groups"),
            normal.ids[j * 2] == uint32(expected) && normal.ids[j * 2 + 1] == uint32(expected >> 32));
    }
    TestTrue(TEXT("Proposed counter matches planned IDs"),
        normal.state[5] == uint32(ordinal) && normal.state[6] == uint32(ordinal >> 32));
    TestTrue(TEXT("Overflow fails before proposal or ID publication"),
        (results[1].state[0] & 2) != 0 && results[1].state[5] == 123 && results[1].state[6] == 456 &&
        results[1].ids[0] == 77 && results[1].ids[1] == 88);
    for (auto j = 0u; j < capacity; ++j)
        TestTrue(TEXT("Overflow leaves every planned ID untouched"),
            results[1].ids[j * 2] == 77 && results[1].ids[j * 2 + 1] == 88);
    TestTrue(TEXT("Missing scan group fails"), (results[2].state[0] & 2) != 0);
    TestTrue(TEXT("Zero scope fails"), (results[3].state[0] & 2) != 0);
    TestTrue(TEXT("Final signed 64-bit ID is valid"),
        results[4].state[0] == 1 && results[4].ids[0] == 0xffffffffu && results[4].ids[1] == 0x7fffffffu);
    TestTrue(TEXT("Empty range leaves committed counter unchanged"),
        results[5].state[0] == 1 && results[5].state[7] == 0 &&
        results[5].state[3] == 5 && results[5].state[5] == 5);
    TestTrue(TEXT("Reserve and Plan without Seal do not publish Ready"),
        results[19].state[0] == 8 && results[20].state[0] == 8);
    for (auto caseIndex : {21, 22}) {
        const auto& duplicate = results[caseIndex];
        TestTrue(TEXT("Duplicate Plan fails closed without changing counters"),
            duplicate.state[0] != 1 && (duplicate.state[0] & 2) != 0 &&
            duplicate.state[3] == 17 && duplicate.state[4] == 0 &&
            duplicate.state[5] == 144 && duplicate.state[6] == 0 && duplicate.state[7] == 127);
    }
    auto expectedDuplicate = uint64{17};
    for (auto j = 0u; j < capacity; ++j) {
        const auto slot = (start + j) % capacity;
        const auto live = slot == 128 || slot == 0 || slot == 64;
        if (!live) ++expectedDuplicate;
        const auto expected = live ? uint64{0} : expectedDuplicate;
        TestTrue(TEXT("Duplicate full Plan does not rewrite first IDs"),
            results[21].ids[j * 2] == uint32(expected) &&
            results[21].ids[j * 2 + 1] == uint32(expected >> 32));
    }
    for (auto caseIndex = 0; caseIndex < results.Num(); ++caseIndex) {
        const auto& result = results[caseIndex];
        if (caseIndex >= 6 && caseIndex <= 18)
            TestTrue(TEXT("Invalid dispatch or state fails closed"),
                result.state[0] != 1 && (result.state[0] & 2) != 0 &&
                result.state[3] == 17 && result.state[4] == 0);
        if (caseIndex >= 13 && caseIndex <= 18)
            TestTrue(TEXT("Pre-reserve failure leaves proposal unchanged"),
                result.state[5] == 123 && result.state[6] == 456);
        for (auto slot = 0u; slot < capacity; ++slot)
            for (auto word = 0u; word < 20; ++word) {
                const auto expected = word == 17 && (slot == 128 || slot == 0 || slot == 64) ? 1u : 0u;
                TestEqual(TEXT("Failure leaves every particle word unchanged"),
                    result.particles[slot * 20 + word], expected);
            }
    }
    return true;
}

namespace {
struct ChainResult {
    bool read = false;
    TArray<uint32> prep, candidateState, candidateIds, active, particles, selector, report;
};

void runChain(FRHICommandListImmediate& commands, bool overflow, ChainResult& result)
{
    auto particleWords = TArray<uint32>{};
    particleWords.Init(0, 80);
    particleWords[20 + 17] = 1;
    auto zeroWords = TArray<uint32>{0, 0, 0};
    auto groupWords = TArray<uint32>{0};
    auto planWords = TArray<uint32>{0, 0, 0, 0, 0, 0};
    const auto lastLo = overflow ? 0xffffffffu : 0xfffffffeu;
    const auto lastHi = overflow ? 0x7fffffffu : 0u;
    auto prepWords = TArray<uint32>{0, 9, 0, lastLo, lastHi, 0, 0, 0};
    auto activeWords = TArray<uint32>{20, 0, 7, 0, 22, 0, 23, 0};
    auto candidateWords = TArray<uint32>{99, 0, 99, 0, 99, 0, 99, 0};
    auto candidateStateWords = TArray<uint32>{0, 0, 0, 0, 0, 0, 0, 0, 0};
    auto ticketWords = TArray<uint32>{2, 9, 0, lastLo, lastHi, 123, 0};
    auto descriptorWords = TArray<uint32>{2, 9, 0, 0xfffffffeu, 0, 7, 0, 0,
        5, 9, 0, 0, 1, 123, 0, 2};
    // Not real particle staging: this only exercises the publication gate.
    auto particleReceipt = TArray<uint32>{1, 9, 0, 0, 1, 2, 2, 123, 0};
    auto selectorWords = TArray<uint32>{2};
    auto reportWords = TArray<uint32>{0};
    FRDGBuilder graph(commands);
    auto make = [&graph](const TCHAR* name, uint32 stride, uint32 count, const TArray<uint32>& data) {
        return CreateStructuredBuffer(graph, name, stride, count, data.GetData(), data.Num() * sizeof(uint32));
    };
    auto particles = make(TEXT("Topology.ChainParticles"), 80, 4, particleWords);
    auto eligible = make(TEXT("Topology.ChainEligible"), 4, 3, zeroWords);
    auto prefix = make(TEXT("Topology.ChainPrefix"), 4, 3, zeroWords);
    auto groups = make(TEXT("Topology.ChainGroups"), 4, 1, groupWords);
    auto plans = make(TEXT("Topology.ChainPlans"), 8, 3, planWords);
    auto prep = make(TEXT("Topology.ChainPrepare"), 4, 8, prepWords);
    auto active = make(TEXT("Topology.ChainActive"), 8, 4, activeWords);
    auto candidate = make(TEXT("Topology.ChainCandidate"), 8, 4, candidateWords);
    auto candidateState = make(TEXT("Topology.ChainCandidateState"), 4, 9, candidateStateWords);
    auto ticket = make(TEXT("Topology.ChainTicket"), 4, 7, ticketWords);
    auto descriptors = make(TEXT("Topology.ChainDescriptors"), 4, 16, descriptorWords);
    auto receipt = make(TEXT("Topology.ChainSyntheticReceipt"), 4, 9, particleReceipt);
    auto selector = make(TEXT("Topology.ChainSelector"), 4, 1, selectorWords);
    auto report = make(TEXT("Topology.ChainReport"), 4, 1, reportWords);

    addPass<FLibraTopologyClearCS>(graph, particles, eligible, prefix, groups, plans, prep, 3, 1, 4, 3);
    addPass<FLibraTopologyScanCS>(graph, particles, eligible, prefix, groups, plans, prep, 3, 1, 4, 3);
    addPass<FLibraTopologyReserveCS>(graph, particles, eligible, prefix, groups, plans, prep, 3, 1, 4, 3);
    addPass<FLibraTopologyPlanCS>(graph, particles, eligible, prefix, groups, plans, prep, 3, 1, 4, 3);
    addPass<FLibraTopologySealCS>(graph, particles, eligible, prefix, groups, plans, prep, 3, 1, 4, 3);
    auto candidateShader = TShaderMapRef<FLibraTopologyChainCandidateCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* c = graph.AllocParameters<FLibraTopologyChainCandidateCS::FParameters>();
    c->Particles = graph.CreateSRV(particles);
    c->Eligible = graph.CreateSRV(eligible);
    c->PlannedIds = graph.CreateSRV(plans);
    c->PrepareState = graph.CreateSRV(prep);
    c->ActiveIds = graph.CreateSRV(active);
    c->SourceTicket = graph.CreateSRV(ticket);
    c->CandidateIds = graph.CreateUAV(candidate);
    c->CandidateState = graph.CreateUAV(candidateState);
    c->Capacity = 4;
    c->Start = 3;
    c->Count = 3;
    ClearUnusedGraphResources(candidateShader, c);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraTopologyChainCandidate"),
        candidateShader, c, FIntVector(1, 1, 1));
    auto publishShader = TShaderMapRef<FLibraTopologyChainPublishCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* p = graph.AllocParameters<FLibraTopologyChainPublishCS::FParameters>();
    p->Descriptors = graph.CreateSRV(descriptors);
    p->IdentityState = graph.CreateSRV(candidateState);
    p->ParticleState = graph.CreateSRV(receipt);
    p->PublishedSelector = graph.CreateUAV(selector);
    p->Report = graph.CreateUAV(report);
    ClearUnusedGraphResources(publishShader, p);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraTopologyChainPublish"),
        publishShader, p, FIntVector(1, 1, 1));

    FRHIGPUBufferReadback prepReadback(TEXT("Topology.ChainPrepReadback"));
    FRHIGPUBufferReadback stateReadback(TEXT("Topology.ChainStateReadback"));
    FRHIGPUBufferReadback idsReadback(TEXT("Topology.ChainIdsReadback"));
    FRHIGPUBufferReadback activeReadback(TEXT("Topology.ChainActiveReadback"));
    FRHIGPUBufferReadback particlesReadback(TEXT("Topology.ChainParticlesReadback"));
    FRHIGPUBufferReadback selectorReadback(TEXT("Topology.ChainSelectorReadback"));
    FRHIGPUBufferReadback reportReadback(TEXT("Topology.ChainReportReadback"));
    AddEnqueueCopyPass(graph, &prepReadback, prep, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &stateReadback, candidateState, 9 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &idsReadback, candidate, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &activeReadback, active, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &particlesReadback, particles, 80 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &selectorReadback, selector, sizeof(uint32));
    AddEnqueueCopyPass(graph, &reportReadback, report, sizeof(uint32));
    // RDG dependencies above supply test-local transitions; production queue
    // ordering, cross-queue fences and draw synchronization remain unverified.
    graph.Execute();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!prepReadback.IsReady() || !stateReadback.IsReady() || !idsReadback.IsReady() ||
        !activeReadback.IsReady() || !particlesReadback.IsReady() || !selectorReadback.IsReady() ||
        !reportReadback.IsReady()) {
        if (FPlatformTime::Seconds() >= deadline) return;
        FPlatformProcess::SleepNoStats(0.001f);
    }
    auto copy = [](FRHIGPUBufferReadback& readback, TArray<uint32>& output, uint32 count) {
        auto* data = readback.Lock(count * sizeof(uint32));
        if (!data) return false;
        output.SetNumUninitialized(count);
        FMemory::Memcpy(output.GetData(), data, count * sizeof(uint32));
        readback.Unlock();
        return true;
    };
    result.read = copy(prepReadback, result.prep, 8) &&
        copy(stateReadback, result.candidateState, 9) &&
        copy(idsReadback, result.candidateIds, 8) && copy(activeReadback, result.active, 8) &&
        copy(particlesReadback, result.particles, 80) && copy(selectorReadback, result.selector, 1) &&
        copy(reportReadback, result.report, 1);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuTopologyChainTest,
    "Libra.GPU.Compute.TopologyPrepareCandidatePublishReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuTopologyChainTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) {
        AddError(TEXT("A real SM5 GPU is required."));
        return false;
    }
    auto results = TArray<ChainResult>{};
    results.SetNum(2);
    ENQUEUE_RENDER_COMMAND(LibraTopologyChainTest)([&results](FRHICommandListImmediate& commands) {
        runChain(commands, false, results[0]);
        runChain(commands, true, results[1]);
    });
    FlushRenderingCommands();
    for (auto i = 0; i < results.Num(); ++i) {
        const auto& r = results[i];
        if (!TestTrue(TEXT("Chain GPU readback completed"), r.read)) return false;
        for (auto slot = 0; slot < 4; ++slot) {
            const auto expected = slot == 0 ? 20u : slot == 1 ? 7u : slot == 2 ? 22u : 23u;
            TestTrue(TEXT("Chain preserves active IDs"), r.active[slot * 2] == expected && r.active[slot * 2 + 1] == 0);
            for (auto word = 0; word < 20; ++word)
                TestEqual(TEXT("Chain preserves source particles"), r.particles[slot * 20 + word],
                    slot == 1 && word == 17 ? 1u : 0u);
            if (i == 1)
                TestTrue(TEXT("Overflow leaves candidate untouched"),
                    r.candidateIds[slot * 2] == 99 && r.candidateIds[slot * 2 + 1] == 0);
        }
    }
    const auto& ok = results[0];
    TestTrue(TEXT("Prepare-to-candidate-to-publish metadata"),
        ok.prep[0] == 1 && ok.candidateState[0] == 1 && ok.candidateState[3] == 0 &&
        ok.candidateState[4] == 1 && ok.candidateState[5] == 2 && ok.candidateState[6] == 2 &&
        ok.candidateState[7] == 123 && ok.selector[0] == 5 && ok.report[0] == 1);
    TestTrue(TEXT("Chain candidate IDs"),
        ok.candidateIds[6] == 0xffffffffu && ok.candidateIds[7] == 0 &&
        ok.candidateIds[0] == 0 && ok.candidateIds[1] == 1 &&
        ok.candidateIds[2] == 7 && ok.candidateIds[4] == 22);
    const auto& failed = results[1];
    TestTrue(TEXT("Overflow chain cannot publish"),
        (failed.prep[0] & 2) != 0 && (failed.candidateState[0] & 2) != 0 &&
        failed.selector[0] == 2 && failed.report[0] == 2);
    return true;
}
#endif
