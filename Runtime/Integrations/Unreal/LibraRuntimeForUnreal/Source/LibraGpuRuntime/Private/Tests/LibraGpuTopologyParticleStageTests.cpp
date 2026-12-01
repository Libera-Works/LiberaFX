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

#define LIBRA_STAGE_SHADER(Name) \
class Name final : public FGlobalShader { \
    DECLARE_GLOBAL_SHADER(Name); \
    SHADER_USE_PARAMETER_STRUCT(Name, FGlobalShader); \
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, ) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LibraStageParticle>, ActiveParticles) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, ActiveIds) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, CandidateIds) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Eligible) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, PlannedIds) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, IdentityState) \
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SourceTicket) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LibraStageParticle>, StagedParticles) \
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, ParticleReceipt) \
        SHADER_PARAMETER(uint32, Capacity) \
        SHADER_PARAMETER(uint32, Start) \
        SHADER_PARAMETER(uint32, Count) \
    END_SHADER_PARAMETER_STRUCT() \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& p) \
    { return IsFeatureLevelSupported(p.Platform, ERHIFeatureLevel::SM5); } \
};
LIBRA_STAGE_SHADER(FLibraStageInitCS)
LIBRA_STAGE_SHADER(FLibraStageSealCS)
#undef LIBRA_STAGE_SHADER
class FLibraStageFixtureCS final : public FGlobalShader {
    DECLARE_GLOBAL_SHADER(FLibraStageFixtureCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraStageFixtureCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LibraStageParticle>, StagedParticles)
        SHADER_PARAMETER(uint32, Mode)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& p)
    { return IsFeatureLevelSupported(p.Platform, ERHIFeatureLevel::SM5); }
};
class FLibraStagePublishCS final : public FGlobalShader {
    DECLARE_GLOBAL_SHADER(FLibraStagePublishCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraStagePublishCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Descriptors)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, IdentityState)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ParticleState)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, PublishedSelector)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Report)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& p)
    { return IsFeatureLevelSupported(p.Platform, ERHIFeatureLevel::SM5); }
};
IMPLEMENT_GLOBAL_SHADER(FLibraStageInitCS, "/LibraGpu/Private/LibraGpuTopologyParticleStage.usf", "LibraTopologyParticleInit", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraStageSealCS, "/LibraGpu/Private/LibraGpuTopologyParticleStage.usf", "LibraTopologyParticleSeal", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraStageFixtureCS, "/LibraGpu/Private/LibraGpuTopologyParticleStageFixture.usf", "LibraStageFixture", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLibraStagePublishCS, "/LibraGpu/Private/LibraGpuTopologyPublishPrototype.usf", "LibraTopologyPublishPrototype", SF_Compute);

namespace {
struct StageResult {
    bool read = false;
    TArray<uint32> receipt, selector, report, active, staged;
};

template<typename Shader>
void addStage(FRDGBuilder& graph, FRDGBufferRef particles, FRDGBufferRef oldIds,
    FRDGBufferRef ids, FRDGBufferRef flags, FRDGBufferRef planned, FRDGBufferRef identity,
    FRDGBufferRef ticket, FRDGBufferRef staged, FRDGBufferRef receipt)
{
    auto shader = TShaderMapRef<Shader>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* p = graph.AllocParameters<typename Shader::FParameters>();
    p->ActiveParticles = graph.CreateSRV(particles);
    p->ActiveIds = graph.CreateSRV(oldIds);
    p->CandidateIds = graph.CreateSRV(ids);
    p->Eligible = graph.CreateSRV(flags);
    p->PlannedIds = graph.CreateSRV(planned);
    p->IdentityState = graph.CreateSRV(identity);
    p->SourceTicket = graph.CreateSRV(ticket);
    p->StagedParticles = graph.CreateUAV(staged);
    p->ParticleReceipt = graph.CreateUAV(receipt);
    p->Capacity = 4; p->Start = 3; p->Count = 3;
    ClearUnusedGraphResources(shader, p);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraParticleStage"), shader, p, FIntVector(1, 1, 1));
}

void runStage(FRHICommandListImmediate& commands, int caseIndex, StageResult& result)
{
    auto activeWords = TArray<uint32>{}; activeWords.Init(0, 80);
    activeWords[20 + 17] = 1;
    auto old = TArray<uint32>{20, 0, 7, 0, 22, 0, 23, 0};
    auto ids = TArray<uint32>{0, 1, 7, 0, 22, 0, 0xffffffffu, 0};
    auto flags = TArray<uint32>{1, 1, 0};
    auto planned = TArray<uint32>{0xffffffffu, 0, 0, 1, 0, 0};
    auto identity = TArray<uint32>{1, 9, 0, 0, 1, 2, 2, 123, 0};
    auto ticket = TArray<uint32>{2, 9, 0, 0xfffffffeu, 0, 123, 0};
    auto stagedWords = TArray<uint32>{}; stagedWords.Init(0, 80);
    auto receiptWords = TArray<uint32>{0, 0, 0, 0, 0, 0, 0, 0, 0};
    auto descriptors = TArray<uint32>{2, 9, 0, 0xfffffffeu, 0, 7, 0, 0, 5, 9, 0, 0, 1, 123, 0, 2};
    auto selectorWords = TArray<uint32>{2};
    auto reportWords = TArray<uint32>{0};
    if (caseIndex == 3) ids[0] = 1;
    if (caseIndex == 4) ticket[5] = 124;
    FRDGBuilder graph(commands);
    auto make = [&graph](const TCHAR* name, uint32 stride, uint32 count, const TArray<uint32>& data) {
        return CreateStructuredBuffer(graph, name, stride, count, data.GetData(), data.Num() * sizeof(uint32));
    };
    auto particles = make(TEXT("Stage.Active"), 80, 4, activeWords);
    auto oldBuffer = make(TEXT("Stage.OldIds"), 8, 4, old);
    auto idBuffer = make(TEXT("Stage.CandidateIds"), 8, 4, ids);
    auto flagBuffer = make(TEXT("Stage.Eligible"), 4, 3, flags);
    auto planBuffer = make(TEXT("Stage.Planned"), 8, 3, planned);
    auto identityBuffer = make(TEXT("Stage.Identity"), 4, 9, identity);
    auto ticketBuffer = make(TEXT("Stage.Ticket"), 4, 7, ticket);
    auto staged = make(TEXT("Stage.Particles"), 80, 4, stagedWords);
    auto receipt = make(TEXT("Stage.Receipt"), 4, 9, receiptWords);
    auto descriptorBuffer = make(TEXT("Stage.Descriptors"), 4, 16, descriptors);
    auto selector = make(TEXT("Stage.Selector"), 4, 1, selectorWords);
    auto report = make(TEXT("Stage.Report"), 4, 1, reportWords);
    addStage<FLibraStageInitCS>(graph, particles, oldBuffer, idBuffer, flagBuffer, planBuffer,
        identityBuffer, ticketBuffer, staged, receipt);
    auto fixtureShader = TShaderMapRef<FLibraStageFixtureCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* f = graph.AllocParameters<FLibraStageFixtureCS::FParameters>();
    f->StagedParticles = graph.CreateUAV(staged);
    f->Mode = caseIndex == 1 ? 1u : caseIndex == 2 ? 2u : caseIndex == 5 ? 3u : caseIndex == 6 ? 4u : 0u;
    ClearUnusedGraphResources(fixtureShader, f);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraSyntheticSpawn"), fixtureShader, f, FIntVector(1, 1, 1));
    addStage<FLibraStageSealCS>(graph, particles, oldBuffer, idBuffer, flagBuffer, planBuffer,
        identityBuffer, ticketBuffer, staged, receipt);
    if (caseIndex == 7)
        addStage<FLibraStageSealCS>(graph, particles, oldBuffer, idBuffer, flagBuffer, planBuffer,
            identityBuffer, ticketBuffer, staged, receipt);
    auto publishShader = TShaderMapRef<FLibraStagePublishCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto* p = graph.AllocParameters<FLibraStagePublishCS::FParameters>();
    p->Descriptors = graph.CreateSRV(descriptorBuffer);
    p->IdentityState = graph.CreateSRV(identityBuffer);
    p->ParticleState = graph.CreateSRV(receipt);
    p->PublishedSelector = graph.CreateUAV(selector);
    p->Report = graph.CreateUAV(report);
    ClearUnusedGraphResources(publishShader, p);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraStagePublish"), publishShader, p, FIntVector(1, 1, 1));
    FRHIGPUBufferReadback receiptRead(TEXT("Stage.ReceiptRead"));
    FRHIGPUBufferReadback selectorRead(TEXT("Stage.SelectorRead"));
    FRHIGPUBufferReadback reportRead(TEXT("Stage.ReportRead"));
    FRHIGPUBufferReadback activeRead(TEXT("Stage.ActiveRead"));
    FRHIGPUBufferReadback stagedRead(TEXT("Stage.ParticlesRead"));
    AddEnqueueCopyPass(graph, &receiptRead, receipt, 9 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &selectorRead, selector, sizeof(uint32));
    AddEnqueueCopyPass(graph, &reportRead, report, sizeof(uint32));
    AddEnqueueCopyPass(graph, &activeRead, particles, 80 * sizeof(uint32));
    AddEnqueueCopyPass(graph, &stagedRead, staged, 80 * sizeof(uint32));
    graph.Execute();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!receiptRead.IsReady() || !selectorRead.IsReady() || !reportRead.IsReady() ||
        !activeRead.IsReady() || !stagedRead.IsReady()) {
        if (FPlatformTime::Seconds() >= deadline) return;
        FPlatformProcess::SleepNoStats(0.001f);
    }
    auto copy = [](FRHIGPUBufferReadback& readback, TArray<uint32>& out, uint32 count) {
        auto* data = readback.Lock(count * sizeof(uint32));
        if (!data) return false;
        out.SetNumUninitialized(count);
        FMemory::Memcpy(out.GetData(), data, count * sizeof(uint32));
        readback.Unlock();
        return true;
    };
    result.read = copy(receiptRead, result.receipt, 9) && copy(selectorRead, result.selector, 1) &&
        copy(reportRead, result.report, 1) && copy(activeRead, result.active, 80) &&
        copy(stagedRead, result.staged, 80);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraTopologyParticleStageTest,
    "Libra.GPU.Compute.TopologyParticleStageReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraTopologyParticleStageTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) {
        AddError(TEXT("A real SM5 GPU is required."));
        return false;
    }
    auto results = TArray<StageResult>{}; results.SetNum(8);
    ENQUEUE_RENDER_COMMAND(LibraParticleStageTest)([&results](FRHICommandListImmediate& commands) {
        for (auto i = 0; i < results.Num(); ++i) runStage(commands, i, results[i]);
    });
    FlushRenderingCommands();
    for (auto i = 0; i < results.Num(); ++i) {
        const auto& r = results[i];
        if (!TestTrue(TEXT("Stage readback completed"), r.read)) return false;
        TestTrue(TEXT("Receipt and selector"),
            i == 0 ? r.receipt[0] == 1 && r.receipt[6] == 2 && r.receipt[7] == 123 &&
                r.selector[0] == 5 && r.report[0] == 1 :
                (r.receipt[0] & 2) != 0 && r.selector[0] == 2 && r.report[0] == 2);
        for (auto slot = 0; slot < 4; ++slot)
            for (auto word = 0; word < 20; ++word)
                TestEqual(TEXT("Active particle snapshot unchanged"), r.active[slot * 20 + word],
                    slot == 1 && word == 17 ? 1u : 0u);
    }
    const auto& ok = results[0];
    TestTrue(TEXT("Fixture produced two births"), ok.staged[17] == 1 && ok.staged[3 * 20 + 17] == 1 &&
        ok.staged[20 + 17] == 1 && ok.staged[2 * 20 + 17] == 0);
    return true;
}
#endif
