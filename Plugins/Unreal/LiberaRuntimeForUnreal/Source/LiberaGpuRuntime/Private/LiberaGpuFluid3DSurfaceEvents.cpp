// Spray of water: the points that the surface of a Fluid 3D throws (#399, docs/design/fluid-spray.md).
#include "LiberaGpuFluid3DSurfaceEvents.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "RenderGraphUtils.h"

IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DSurfaceEventsCS, "/LiberaGpu/Private/LiberaFluid3DSurfaceEvents.usf", "Spray", SF_Compute);

void FLiberaGpuFluid3DSurfaceEvents::AddPasses(FRDGBuilder& graph, const liberafx::gpu::Fluid3DSettings& settings,
    const FMatrix44f& domainToEffect, FRDGBufferRef published, double seconds, const TCHAR* profileName)
{
    using namespace liberafx::gpu;
    if (Sets.IsEmpty() || (seconds <= 0 && !bSprayed)) return;
    auto matrix = std::array<float, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix[column * 4 + row] = domainToEffect.M[row][column];
    const auto blocks = fluid3DEventBlocks(settings);
    const auto groups = FIntVector(FMath::DivideAndRoundUp(blocks[0], 4u), FMath::DivideAndRoundUp(blocks[1], 4u),
        FMath::DivideAndRoundUp(blocks[2], 4u));
    for (const auto& set : Sets)
    {
        auto constants = Fluid3DEventConstants{};
        if (!makeFluid3DEvents(settings, set.Events, matrix, seconds, Seed, SteppedFrames, constants)) continue; // Play checked them
        const auto records = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(kLbGpuParticleRowBytes, fluid3DEventPoints(settings) * kLbGpuParticleRows),
            TEXT("LiberaFluid3D.SurfaceEvents"));
        const auto vector = [](const std::array<float, 4>& v) { return FVector4f(v[0], v[1], v[2], v[3]); };
        auto* parameters = graph.AllocParameters<FLiberaFluid3DSurfaceEventsCS::FParameters>();
        parameters->LiberaFluid3DSurfaceEventsPublished = graph.CreateSRV(published);
        parameters->LiberaFluid3DSurfaceEventsRecords = graph.CreateUAV(records);
        parameters->LiberaFluid3DSurfaceEventsDomainToEffect = domainToEffect.GetTransposed();
        parameters->LiberaFluid3DSurfaceEventsCells = FUintVector4(constants.cells[0], constants.cells[1], constants.cells[2], constants.cells[3]);
        parameters->LiberaFluid3DSurfaceEventsDomain = vector(constants.domain);
        parameters->LiberaFluid3DSurfaceEventsColor = vector(constants.color);
        parameters->LiberaFluid3DSurfaceEventsRule = vector(constants.rule);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaFluid3D.SurfaceEvents"),
            TShaderMapRef<FLiberaFluid3DSurfaceEventsCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), parameters, groups);
        set.Publish->AddSnapshotPasses(graph, records, nullptr, profileName, false);
    }
    bSprayed = seconds > 0;
    if (bSprayed) ++SteppedFrames;
}

void FLiberaGpuFluid3DSurfaceEvents::Stop(FRHICommandListImmediate& commands)
{
    SteppedFrames = 0;
    if (!bSprayed) return;
    bSprayed = false;
    FRDGBuilder graph(commands);
    for (const auto& set : Sets) set.Publish->Forget(graph);
    graph.Execute();
}
