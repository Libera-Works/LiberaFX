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

class FLibraTopologyCandidateCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraTopologyCandidateCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraTopologyCandidateCS, FGlobalShader);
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
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyCandidateCS, "/LibraGpu/Private/LibraGpuTopologyCommitCandidate.usf",
    "LibraTopologyCommitCandidate", SF_Compute);

namespace {
struct CandidateResult {
    bool read = false;
    TArray<uint32> state, candidate, active, particles;
};

void runCandidate(FRHICommandListImmediate& commands, int caseIndex, CandidateResult& result)
{
    auto particleWords = TArray<uint32>{};
    particleWords.Init(0, 4 * 20);
    particleWords[20 + 17] = 1;
    auto flags = TArray<uint32>{1, 1, 0};
    auto ids = TArray<uint32>{0xffffffffu, 0, 0, 1, 0, 0};
    auto prep = TArray<uint32>{1, 9, 0, 0xfffffffeu, 0, 0, 1, 2};
    auto old = TArray<uint32>{20, 0, 7, 0, 22, 0, 23, 0};
    auto initialCandidate = TArray<uint32>{99, 0, 99, 0, 99, 0, 99, 0};
    auto initialState = TArray<uint32>{0, 0, 0, 0, 0, 0, 0, 0, 0};
    auto count = 3u;
    if (caseIndex == 1) ids[2] = 1; // malformed plan
    if (caseIndex == 2) prep[0] = 8; // unsealed
    if (caseIndex == 3) { prep[3] = 0xffffffffu; prep[4] = 0x7fffffffu; }
    if (caseIndex == 4) old[2] = 0; // live slot without identity
    if (caseIndex == 9) particleWords[3 * 20 + 17] = 1; // changed liveness
    if (caseIndex == 10) old[3] = 1; // live ID exceeds last
    if (caseIndex == 11) flags[0] = 2;
    if (caseIndex == 12) ids[4] = 1; // live slot has a planned ID
    if (caseIndex == 13) prep[7] = 1;
    if (caseIndex == 14) prep[5] = 1;
    if (caseIndex == 15) prep[1] = 0;
    if (caseIndex == 18) initialState[0] = 1; // stale candidate Ready
    if (caseIndex == 19) {
        count = 1;
        flags = {1, 0, 0};
        ids = {0xffffffffu, 0x7fffffffu, 0, 0, 0, 0};
        prep = {1, 9, 0, 0xfffffffeu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 1};
    }
    if (caseIndex == 20) {
        count = 0;
        prep = {1, 9, 0, 0xffffffffu, 0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0};
    }
    auto ticketWords = TArray<uint32>{2, prep[1], prep[2], prep[3], prep[4], 123, 0};
    if (caseIndex == 7) ticketWords[3] = 10;
    if (caseIndex == 8) ticketWords[5] = 0;
    if (caseIndex == 16) ticketWords[1] = 10;
    if (caseIndex == 17) ticketWords[0] = 0;
    if (caseIndex == 21) ticketWords[0] = 0xfffffffeu; // terminal generation rejected
    FRDGBuilder graph(commands);
    auto make = [&graph](const TCHAR* name, uint32 stride, uint32 count, const TArray<uint32>& data) {
        return CreateStructuredBuffer(graph, name, stride, count, data.GetData(), data.Num() * sizeof(uint32));
    };
    auto particles = make(TEXT("Topology.CandidateParticles"), 80, 4, particleWords);
    auto eligible = make(TEXT("Topology.CandidateEligible"), 4, 3, flags);
    auto planned = make(TEXT("Topology.CandidatePlanned"), 8, 3, ids);
    auto prepare = make(TEXT("Topology.CandidatePrepare"), 4, 8, prep);
    auto active = make(TEXT("Topology.CandidateActive"), 8, 4, old);
    auto candidate = make(TEXT("Topology.CandidateIds"), 8, 4, initialCandidate);
    auto state = make(TEXT("Topology.CandidateState"), 4, 9, initialState);
    auto ticket = make(TEXT("Topology.CandidateTicket"), 4, 7, ticketWords);
    auto shader = TShaderMapRef<FLibraTopologyCandidateCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto addPass = [&](uint32 groups) {
        auto* p = graph.AllocParameters<FLibraTopologyCandidateCS::FParameters>();
        p->Particles = graph.CreateSRV(particles);
        p->Eligible = graph.CreateSRV(eligible);
        p->PlannedIds = graph.CreateSRV(planned);
        p->PrepareState = graph.CreateSRV(prepare);
        p->ActiveIds = graph.CreateSRV(active);
        p->SourceTicket = graph.CreateSRV(ticket);
        p->CandidateIds = graph.CreateUAV(candidate);
        p->CandidateState = graph.CreateUAV(state);
        p->Capacity = 4;
        p->Start = 3;
        p->Count = count;
        ClearUnusedGraphResources(shader, p);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraTopologyCandidate"),
            shader, p, FIntVector(groups, 1, 1));
    };
    addPass(caseIndex == 5 ? 2 : 1);
    if (caseIndex == 6) addPass(1);
    FRHIGPUBufferReadback stateReadback(TEXT("Topology.CandidateStateReadback"));
    FRHIGPUBufferReadback candidateReadback(TEXT("Topology.CandidateIdsReadback"));
    FRHIGPUBufferReadback activeReadback(TEXT("Topology.CandidateActiveReadback"));
    FRHIGPUBufferReadback particleReadback(TEXT("Topology.CandidateParticleReadback"));
    AddEnqueueCopyPass(graph, &stateReadback, state, 9 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &candidateReadback, candidate, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &activeReadback, active, 8 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &particleReadback, particles, 80 * sizeof(uint32));
    graph.Execute();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!stateReadback.IsReady() || !candidateReadback.IsReady() ||
        !activeReadback.IsReady() || !particleReadback.IsReady()) {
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
    result.read = copy(stateReadback, result.state, 9) &&
        copy(candidateReadback, result.candidate, 8) &&
        copy(activeReadback, result.active, 8) &&
        copy(particleReadback, result.particles, 80);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuTopologyCandidateTest,
    "Libra.GPU.Compute.TopologyCommitCandidateReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuTopologyCandidateTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) {
        AddError(TEXT("A real SM5 GPU is required."));
        return false;
    }
    auto results = TArray<CandidateResult>{};
    results.SetNum(22);
    ENQUEUE_RENDER_COMMAND(LibraTopologyCandidateTest)([&results](FRHICommandListImmediate& commands) {
        for (auto i = 0; i < results.Num(); ++i) runCandidate(commands, i, results[i]);
    });
    FlushRenderingCommands();
    for (auto i = 0; i < results.Num(); ++i) {
        const auto& r = results[i];
        if (!TestTrue(TEXT("Candidate GPU readback completed"), r.read)) return false;
        const auto success = i == 0 || i == 19 || i == 20;
        TestTrue(TEXT("Candidate status"), success ? r.state[0] == 1 : (r.state[0] & 2) != 0);
        for (auto slot = 0; slot < 4; ++slot) {
            for (auto word = 0; word < 20; ++word)
                TestEqual(TEXT("Particle remains unchanged"), r.particles[slot * 20 + word],
                    (slot == 1 || (i == 9 && slot == 3)) && word == 17 ? 1u : 0u);
            const auto expected = slot == 0 ? 20u : slot == 1 ? (i == 4 ? 0u : 7u) : slot == 2 ? 22u : 23u;
            TestTrue(TEXT("Active IDs remain unchanged"), r.active[slot * 2] == expected &&
                r.active[slot * 2 + 1] == (i == 10 && slot == 1 ? 1u : 0u));
            if (!success && i != 5 && i != 6)
                TestTrue(TEXT("Rejected input leaves candidate untouched"),
                    r.candidate[slot * 2] == 99 && r.candidate[slot * 2 + 1] == 0);
        }
    }
    const auto& r = results[0];
    TestTrue(TEXT("Candidate metadata"), r.state[1] == 9 && r.state[2] == 0 &&
        r.state[3] == 0 && r.state[4] == 1 && r.state[5] == 2 &&
        r.state[6] == 2 && r.state[7] == 123 && r.state[8] == 0);
    TestTrue(TEXT("Circular IDs, carry and preserved slots"),
        r.candidate[6] == 0xffffffffu && r.candidate[7] == 0 &&
        r.candidate[0] == 0 && r.candidate[1] == 1 &&
        r.candidate[2] == 7 && r.candidate[4] == 22);
    const auto& boundary = results[19];
    TestTrue(TEXT("Final signed 64-bit birth ID accepted"),
        boundary.state[0] == 1 && boundary.state[3] == 0xffffffffu &&
        boundary.state[4] == 0x7fffffffu && boundary.state[5] == 1 &&
        boundary.candidate[6] == 0xffffffffu && boundary.candidate[7] == 0x7fffffffu);
    const auto& empty = results[20];
    TestTrue(TEXT("Empty range preserves counter and every active ID"),
        empty.state[0] == 1 && empty.state[3] == 0xffffffffu &&
        empty.state[4] == 0x7fffffffu && empty.state[5] == 0 &&
        empty.candidate == empty.active);
    return true;
}
#endif
