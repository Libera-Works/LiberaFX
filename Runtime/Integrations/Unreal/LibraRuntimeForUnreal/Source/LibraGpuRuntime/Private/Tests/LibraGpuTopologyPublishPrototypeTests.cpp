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

class FLibraTopologyPublishPrototypeCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraTopologyPublishPrototypeCS);
    SHADER_USE_PARAMETER_STRUCT(FLibraTopologyPublishPrototypeCS, FGlobalShader);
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
IMPLEMENT_GLOBAL_SHADER(FLibraTopologyPublishPrototypeCS, "/LibraGpu/Private/LibraGpuTopologyPublishPrototype.usf",
    "LibraTopologyPublishPrototype", SF_Compute);

namespace {
struct PublishResult {
    bool read = false;
    uint32 selector = 0, report = 0;
    TArray<uint32> descriptors;
};

void runPublish(FRHICommandListImmediate& commands, int caseIndex, PublishResult& result)
{
    auto descriptors = TArray<uint32>{2, 9, 0, 0xfffffffeu, 0, 7, 0, 0, 5, 9, 0, 0, 1, 123, 0, 2};
    auto identity = TArray<uint32>{1, 9, 0, 0, 1, 2, 2, 123, 0};
    auto particles = identity; // Synthetic receipt, not actual particle staging.
    auto selector = TArray<uint32>{2};
    auto report = TArray<uint32>{0};
    if (caseIndex == 1) selector[0] = 5;
    if (caseIndex == 2) particles[0] = 2;
    if (caseIndex == 3) particles[7] = 124;
    if (caseIndex == 4) descriptors[8] = 7;
    if (caseIndex == 5) { descriptors[3] = 0xffffffffu; descriptors[4] = 0x7fffffffu; }
    if (caseIndex == 6) { identity[6] = 0xfffffffeu; particles[6] = 0xfffffffeu; selector[0] = 0xfffffffeu; }
    if (caseIndex == 9) { descriptors[0] = 6; selector[0] = 6; }
    FRDGBuilder graph(commands);
    auto make = [&graph](const TCHAR* name, const TArray<uint32>& data) {
        return CreateStructuredBuffer(graph, name, 4, data.Num(), data.GetData(), data.Num() * sizeof(uint32));
    };
    auto descriptorBuffer = make(TEXT("Topology.PublishDescriptors"), descriptors);
    auto identityBuffer = make(TEXT("Topology.PublishIdentity"), identity);
    auto particleBuffer = make(TEXT("Topology.PublishParticleReceipt"), particles);
    auto selectorBuffer = make(TEXT("Topology.PublishSelector"), selector);
    auto reportBuffer = make(TEXT("Topology.PublishReport"), report);
    auto shader = TShaderMapRef<FLibraTopologyPublishPrototypeCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    auto addPass = [&](uint32 groups) {
        auto* p = graph.AllocParameters<FLibraTopologyPublishPrototypeCS::FParameters>();
        p->Descriptors = graph.CreateSRV(descriptorBuffer);
        p->IdentityState = graph.CreateSRV(identityBuffer);
        p->ParticleState = graph.CreateSRV(particleBuffer);
        p->PublishedSelector = graph.CreateUAV(selectorBuffer);
        p->Report = graph.CreateUAV(reportBuffer);
        ClearUnusedGraphResources(shader, p);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LibraTopologyPublishPrototype"),
            shader, p, FIntVector(groups, 1, 1));
    };
    addPass(caseIndex == 7 ? 2 : 1);
    if (caseIndex == 8) addPass(1);
    FRHIGPUBufferReadback selectorReadback(TEXT("Topology.PublishSelectorReadback"));
    FRHIGPUBufferReadback reportReadback(TEXT("Topology.PublishReportReadback"));
    FRHIGPUBufferReadback descriptorReadback(TEXT("Topology.PublishDescriptorsReadback"));
    AddEnqueueCopyPass(graph, &selectorReadback, selectorBuffer, sizeof(uint32));
    AddEnqueueCopyPass(graph, &reportReadback, reportBuffer, sizeof(uint32));
    AddEnqueueCopyPass(graph, &descriptorReadback, descriptorBuffer, 16 * sizeof(uint32));
    graph.Execute();
    commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!selectorReadback.IsReady() || !reportReadback.IsReady() || !descriptorReadback.IsReady()) {
        if (FPlatformTime::Seconds() >= deadline) return;
        FPlatformProcess::SleepNoStats(0.001f);
    }
    auto* selected = selectorReadback.Lock(sizeof(uint32));
    auto* reported = reportReadback.Lock(sizeof(uint32));
    auto* descriptorData = descriptorReadback.Lock(16 * sizeof(uint32));
    if (selected && reported && descriptorData) {
        result.selector = *static_cast<uint32*>(selected);
        result.report = *static_cast<uint32*>(reported);
        result.descriptors.SetNumUninitialized(16);
        FMemory::Memcpy(result.descriptors.GetData(), descriptorData, 16 * sizeof(uint32));
        result.read = true;
    }
    if (selected) selectorReadback.Unlock();
    if (reported) reportReadback.Unlock();
    if (descriptorData) descriptorReadback.Unlock();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuTopologyPublishPrototypeTest,
    "Libra.GPU.Compute.TopologyPublishPrototypeReadback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuTopologyPublishPrototypeTest::RunTest(const FString& parameters)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) {
        AddError(TEXT("A real SM5 GPU is required."));
        return false;
    }
    auto results = TArray<PublishResult>{};
    results.SetNum(10);
    ENQUEUE_RENDER_COMMAND(LibraTopologyPublishPrototypeTest)([&results](FRHICommandListImmediate& commands) {
        for (auto i = 0; i < results.Num(); ++i) runPublish(commands, i, results[i]);
    });
    FlushRenderingCommands();
    for (auto i = 0; i < results.Num(); ++i) {
        const auto& r = results[i];
        if (!TestTrue(TEXT("Publish readback completed"), r.read)) return false;
        const auto expectedSelector = i == 1 ? 5u : i == 9 ? 6u : i == 6 ? 0xfffffffeu :
            (i >= 2 && i <= 5 ? 2u : 5u);
        const auto expectedReport = i == 1 ? 3u : i == 9 ? 2u : i == 6 ? 4u :
            (i >= 2 && i <= 5 ? 2u : 1u);
        TestTrue(TEXT("Publish selector and report"), r.selector == expectedSelector && r.report == expectedReport);
        TestTrue(TEXT("Descriptors unchanged"), r.descriptors[0] == (i == 9 ? 6u : 2u) && r.descriptors[1] == 9 &&
            r.descriptors[3] == (i == 5 ? 0xffffffffu : 0xfffffffeu) &&
            r.descriptors[4] == (i == 5 ? 0x7fffffffu : 0u) &&
            r.descriptors[8] == (i == 4 ? 7u : 5u));
    }
    return true;
}
#endif
