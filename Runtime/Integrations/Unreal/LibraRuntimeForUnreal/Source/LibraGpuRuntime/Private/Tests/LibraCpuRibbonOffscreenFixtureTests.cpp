#if WITH_DEV_AUTOMATION_TESTS
#include "CommonRenderResources.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "ShaderParameterStruct.h"
#include "liberafx/LbRuntimeResult.h"
#include "liberafx/internal/LbCpuRibbonOffscreenFixture.h"
#include <array>
#include <atomic>
#include <limits>

class FLibraCpuRibbonFixtureVS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraCpuRibbonFixtureVS);
    SHADER_USE_PARAMETER_STRUCT(FLibraCpuRibbonFixtureVS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Positions)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Indices)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

class FLibraCpuRibbonFixturePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLibraCpuRibbonFixturePS);
    SHADER_USE_PARAMETER_STRUCT(FLibraCpuRibbonFixturePS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

IMPLEMENT_GLOBAL_SHADER(FLibraCpuRibbonFixtureVS, "/LibraGpu/Private/LibraCpuRibbonOffscreenFixture.usf",
    "LibraCpuRibbonFixtureVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLibraCpuRibbonFixturePS, "/LibraGpu/Private/LibraCpuRibbonOffscreenFixture.usf",
    "LibraCpuRibbonFixturePS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FLibraCpuRibbonFixturePass, )
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraCpuRibbonFixtureVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraCpuRibbonFixturePS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

namespace {
struct FixtureFrame final
{
    std::uint64_t host = 0;
    std::uint64_t ticket = 0;
    TArray<FVector4f> positions;
    TArray<uint32> indices;
    TRefCountPtr<FRDGPooledBuffer> gpuPositions, gpuIndices;
    TRefCountPtr<IPooledRenderTarget> target;
    TUniquePtr<FRHIGPUTextureReadback> readback;
    FGPUFenceRHIRef fence;
    std::atomic<int> stage{0}; // 0 queued, 1 submitted, 2 white pixels, 3 empty, -1 unknown
    std::atomic<bool> polling{false};
    std::atomic<bool> passExecuted{false};
    std::atomic<bool> rejected{false};
};

struct FixtureCohort final
{
    std::array<std::uint64_t, 2> hosts{};
    std::array<FixtureFrame, 4> frames{};
    TArray<uint8> fixtureBytes;
    bool quarantined = false; // Game-thread latch; a later callback cannot clear it.
    bool stopRequested = false;
    bool force = false;
    bool restartAttempted = false;
    bool visible = true;
    double deadline = 0;
};

using Cohort = TSharedPtr<FixtureCohort, ESPMode::ThreadSafe>;
auto& retained()
{
    // Unknown GPU completion is intentionally retained until process teardown.
    static auto* values = new TArray<Cohort>();
    return *values;
}

auto fitFixture(const std::array<liberafx::RenderVertex, 1024>& vertices, uint32 vertexCount,
    const std::array<uint32, 3072>& indices, uint32 indexCount, TArray<FVector4f>& output) -> bool
{
    auto points = TArray<FVector3f>{};
    points.Reserve(vertexCount);
    for (auto index = 0u; index < vertexCount; ++index)
    {
        const auto& position = vertices[index].position;
        if (!FMath::IsFinite(position[0]) || !FMath::IsFinite(position[1]) || !FMath::IsFinite(position[2]))
        {
            return false;
        }
        points.Add(FVector3f(position[0], position[1], position[2]));
    }
    auto area = FVector3f::ZeroVector;
    for (auto index = 0u; index < indexCount; index += 3)
    {
        if (indices[index] >= vertexCount || indices[index + 1] >= vertexCount || indices[index + 2] >= vertexCount)
        {
            return false;
        }
        const auto normal = FVector3f::CrossProduct(points[indices[index + 1]] - points[indices[index]],
            points[indices[index + 2]] - points[indices[index]]);
        area += FVector3f(FMath::Abs(normal.X), FMath::Abs(normal.Y), FMath::Abs(normal.Z));
    }
    if (!FMath::IsFinite(area.X) || !FMath::IsFinite(area.Y) || !FMath::IsFinite(area.Z) ||
        FMath::Max3(area.X, area.Y, area.Z) < 1e-10f)
    {
        return false;
    }
    const auto xDominant = area.X >= area.Y && area.X >= area.Z;
    const auto yDominant = !xDominant && area.Y >= area.Z;
    const auto axis0 = xDominant ? 1 : 0;
    const auto axis1 = xDominant || yDominant ? 2 : 1;
    auto min0 = (std::numeric_limits<float>::max)();
    auto min1 = min0;
    auto max0 = -min0;
    auto max1 = max0;
    for (const auto& point : points)
    {
        min0 = FMath::Min(min0, point[axis0]);
        min1 = FMath::Min(min1, point[axis1]);
        max0 = FMath::Max(max0, point[axis0]);
        max1 = FMath::Max(max1, point[axis1]);
    }
    const auto width = max0 - min0;
    const auto height = max1 - min1;
    if (!FMath::IsFinite(width) || !FMath::IsFinite(height) || width < 1e-6f || height < 1e-6f)
    {
        return false;
    }
    output.Reserve(vertexCount);
    for (const auto& point : points)
    {
        const auto x = point[axis0] * (1.6f / width) - (min0 + max0) * (0.8f / width);
        const auto y = point[axis1] * (1.6f / height) - (min1 + max1) * (0.8f / height);
        if (!FMath::IsFinite(x) || !FMath::IsFinite(y))
        {
            return false;
        }
        output.Add(FVector4f(x, y, 0, 1));
    }
    return true;
}

void recordFixture(FRHICommandListImmediate& commands, const Cohort& cohort, std::size_t frameIndex)
{
    auto& frame = cohort->frames[frameIndex];
    try
    {
        frame.fence = RHICreateGPUFence(TEXT("LibraCpuRibbon.FixtureDraw"));
        if (!frame.fence)
        {
            frame.stage.store(-1, std::memory_order_release);
            return;
        }
        auto graph = FRDGBuilder(commands);
        const auto positions = CreateStructuredBuffer(graph, TEXT("LibraCpuRibbon.Positions"),
            sizeof(FVector4f), frame.positions.Num(), frame.positions.GetData(),
            frame.positions.Num() * sizeof(FVector4f));
        const auto indices = CreateStructuredBuffer(graph, TEXT("LibraCpuRibbon.Indices"),
            sizeof(uint32), frame.indices.Num(), frame.indices.GetData(),
            frame.indices.Num() * sizeof(uint32));
        const auto target = graph.CreateTexture(
            FRDGTextureDesc::Create2D(FIntPoint(64, 64), PF_R8G8B8A8, FClearValueBinding::Black,
                TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LibraCpuRibbon.FixtureTarget"));
        AddClearRenderTargetPass(graph, target);
        auto* pass = graph.AllocParameters<FLibraCpuRibbonFixturePass>();
        pass->VS.Positions = graph.CreateSRV(positions);
        pass->VS.Indices = graph.CreateSRV(indices);
        pass->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
        auto vertexShader = TShaderMapRef<FLibraCpuRibbonFixtureVS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        auto pixelShader = TShaderMapRef<FLibraCpuRibbonFixturePS>(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        graph.AddPass(RDG_EVENT_NAME("LibraCpuRibbon.FixtureDraw"), pass, ERDGPassFlags::Raster,
            [pass, vertexShader, pixelShader, cohort, frameIndex](FRHICommandList& commandList)
            {
                auto& frame = cohort->frames[frameIndex];
                const auto begin = liberafx::topology::cpuRibbonFixtureBegin(frame.host, frame.ticket);
                if (begin != 0)
                {
                    // This pass did not draw, but its graph still has uploads,
                    // clear and readback. Fence them before abandoning its ticket.
                    commandList.WriteGPUFence(frame.fence);
                    if (begin != static_cast<std::int32_t>(liberafx::Result::NotReady))
                    {
                        // Busy or an invalid ticket is not proof of a closed
                        // generation. Keep the entire cohort quarantined.
                        frame.stage.store(-1, std::memory_order_release);
                        return;
                    }
                    frame.rejected.store(true, std::memory_order_release);
                    frame.passExecuted.store(true, std::memory_order_release);
                    return;
                }
                FGraphicsPipelineStateInitializer pipeline;
                commandList.ApplyCachedRenderTargets(pipeline);
                pipeline.BlendState = TStaticBlendState<>::GetRHI();
                pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
                pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
                pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
                pipeline.PrimitiveType = PT_TriangleList;
                SetGraphicsPipelineState(commandList, pipeline, 0);
                commandList.SetViewport(0, 0, 0, 64, 64, 1);
                SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), pass->VS);
                SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), pass->PS);
                commandList.SetStreamSource(0, nullptr, 0);
                commandList.DrawPrimitive(0, frame.indices.Num() / 3, 1);
                commandList.WriteGPUFence(frame.fence);
                if (liberafx::topology::cpuRibbonFixtureRecorded(frame.host, frame.ticket) != 0)
                {
                    frame.stage.store(-1, std::memory_order_release);
                    return;
                }
                frame.passExecuted.store(true, std::memory_order_release);
            });
        frame.readback = MakeUnique<FRHIGPUTextureReadback>(TEXT("LibraCpuRibbon.FixtureReadback"));
        AddEnqueueCopyPass(graph, frame.readback.Get(), target);
        // Pin physical resources BEFORE graph execution. QueueExtraction alone
        // would not protect a partially executed graph if execution fails.
        frame.gpuPositions = graph.ConvertToExternalBuffer(positions);
        frame.gpuIndices = graph.ConvertToExternalBuffer(indices);
        frame.target = graph.ConvertToExternalTexture(target);
        if (!frame.gpuPositions || !frame.gpuIndices || !frame.target)
        {
            frame.stage.store(-1, std::memory_order_release);
            return;
        }
        graph.Execute();
        if (!frame.passExecuted.load(std::memory_order_acquire))
        {
            frame.stage.store(-1, std::memory_order_release);
            return;
        }
        frame.stage.store(1, std::memory_order_release);
    }
    catch (...)
    {
        frame.stage.store(-1, std::memory_order_release);
    }
}

auto prepareReplacement(const Cohort& cohort) -> bool
{
    auto vertices = std::array<liberafx::RenderVertex, 1024>{};
    auto indices = std::array<uint32, 3072>{};
    auto vertexCount = uint32{};
    auto indexCount = uint32{};
    const auto result = liberafx::topology::cpuRibbonFixtureRestart(cohort->hosts[0],
        cohort->fixtureBytes.GetData(), cohort->fixtureBytes.Num(), vertices.data(), vertices.size(),
        indices.data(), indices.size(), &vertexCount, &indexCount, &cohort->hosts[1]);
    if (result != 0 || !cohort->hosts[1] || cohort->hosts[1] == cohort->hosts[0] ||
        vertexCount < 4 || vertexCount > vertices.size() ||
        indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0 ||
        !fitFixture(vertices, vertexCount, indices, indexCount, cohort->frames[2].positions) ||
        liberafx::topology::cpuRibbonFixtureAcquireFrame(cohort->hosts[1], 1, &cohort->frames[2].ticket) != 0)
    {
        return false;
    }
    auto staleTicket = std::uint64_t{};
    if (liberafx::topology::cpuRibbonFixtureAcquireFrame(cohort->hosts[0], 2, &staleTicket) !=
        static_cast<std::int32_t>(liberafx::Result::NotReady))
    {
        return false;
    }
    cohort->frames[2].indices.Append(indices.data(), indexCount);
    cohort->frames[2].host = cohort->hosts[1];
    auto frameSerial = std::uint64_t{};
    const auto advanced = liberafx::topology::cpuRibbonFixtureAdvanceCopy(cohort->hosts[1],
        1.0 / 60.0, 1.0 / 60.0, vertices.data(), vertices.size(), indices.data(), indices.size(),
        &vertexCount, &indexCount, &frameSerial);
    if (advanced != 0 || frameSerial != 2 || vertexCount < 4 || vertexCount > vertices.size() ||
        indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0 ||
        !fitFixture(vertices, vertexCount, indices, indexCount, cohort->frames[3].positions) ||
        liberafx::topology::cpuRibbonFixtureAcquireFrame(cohort->hosts[1], frameSerial, &cohort->frames[3].ticket) != 0)
    {
        return false;
    }
    cohort->frames[3].indices.Append(indices.data(), indexCount);
    cohort->frames[3].host = cohort->hosts[1];
    for (auto frameIndex = std::size_t{2}; frameIndex < cohort->frames.size(); ++frameIndex)
    {
        ENQUEUE_RENDER_COMMAND(LibraCpuRibbonReplacementDraw)(
            [cohort, frameIndex](FRHICommandListImmediate& commands) { recordFixture(commands, cohort, frameIndex); });
    }
    return true;
}

class FWaitCpuRibbonFixture final : public IAutomationLatentCommand
{
public:
    FWaitCpuRibbonFixture(FAutomationTestBase* test, Cohort cohort) : test_(test), cohort_(MoveTemp(cohort)) {}
    bool Update() override
    {
        if (cohort_->quarantined)
        {
            return false; // Keep the isolated automation process alive.
        }
        if (FPlatformTime::Seconds() > cohort_->deadline)
        {
            test_->AddError(TEXT("CPU Ribbon GPU completion is unknown; cohort remains quarantined."));
            cohort_->quarantined = true;
            return false;
        }
        const auto activeFrames = cohort_->restartAttempted ? cohort_->frames.size() : std::size_t{2};
        auto allSubmitted = true;
        for (auto frameIndex = std::size_t{}; frameIndex < activeFrames; ++frameIndex)
        {
            const auto& frame = cohort_->frames[frameIndex];
            const auto stage = frame.stage.load(std::memory_order_acquire);
            if (stage < 0 || stage == 4)
            {
                test_->AddError(TEXT("CPU Ribbon frame submission is unknown; cohort remains quarantined."));
                cohort_->quarantined = true;
                return false;
            }
            allSubmitted &= stage != 0;
        }
        if (!allSubmitted)
        {
            return false;
        }
        if (!cohort_->restartAttempted)
        {
            cohort_->restartAttempted = true;
            auto prepared = false;
            try
            {
                prepared = prepareReplacement(cohort_);
            }
            catch (...)
            {
                prepared = false;
            }
            if (!prepared)
            {
                test_->AddError(TEXT("CPU Ribbon reset failed; both generations remain quarantined."));
                cohort_->quarantined = true;
            }
            return false;
        }
        if (!cohort_->stopRequested)
        {
            const auto terminal = cohort_->force
                ? liberafx::topology::cpuRibbonFixtureForce(cohort_->hosts[1])
                : liberafx::topology::cpuRibbonFixtureStop(cohort_->hosts[1]);
            if (terminal !=
                static_cast<std::int32_t>(liberafx::Result::Busy))
            {
                test_->AddError(TEXT("CPU Ribbon stop did not wait for both GPU frames."));
                cohort_->quarantined = true;
                return false;
            }
            cohort_->stopRequested = true;
        }
        auto allComplete = true;
        for (auto frameIndex = std::size_t{}; frameIndex < cohort_->frames.size(); ++frameIndex)
        {
            auto& frame = cohort_->frames[frameIndex];
            const auto stage = frame.stage.load(std::memory_order_acquire);
            if ((stage == 2 || stage == 3) && frame.ticket)
            {
                if (liberafx::topology::cpuRibbonFixtureComplete(frame.host, frame.ticket) != 0)
                {
                    test_->AddError(TEXT("CPU Ribbon GPU completion acknowledgement failed; cohort remains quarantined."));
                    cohort_->quarantined = true;
                    return false;
                }
                frame.ticket = 0;
                cohort_->visible &= stage == 2;
            }
            if (frame.ticket && stage == 1 && !frame.polling.exchange(true, std::memory_order_acq_rel))
            {
                const auto cohort = cohort_;
                ENQUEUE_RENDER_COMMAND(LibraCpuRibbonFixturePoll)(
                    [cohort, frameIndex](FRHICommandListImmediate&)
                    {
                        auto& frame = cohort->frames[frameIndex];
                        if (frame.fence && frame.fence->Poll() && frame.readback->IsReady())
                        {
                            auto pitch = int32{};
                            const auto* pixels = static_cast<const uint8*>(frame.readback->Lock(pitch));
                            auto visible = false;
                            if (pixels)
                            {
                                for (auto y = 0; y < 64 && !visible; ++y)
                                {
                                    for (auto x = 0; x < 64; ++x)
                                    {
                                        const auto* pixel = pixels + (y * pitch + x) * 4;
                                        if (pixel[0] > 32 || pixel[1] > 32 || pixel[2] > 32)
                                        {
                                            visible = true;
                                            break;
                                        }
                                    }
                                }
                                frame.readback->Unlock();
                            }
                            frame.stage.store(frame.rejected.load(std::memory_order_acquire) ? 4 :
                                visible ? 2 : 3, std::memory_order_release);
                        }
                        frame.polling.store(false, std::memory_order_release);
                    });
            }
            allComplete &= frame.ticket == 0;
        }
        if (allComplete)
        {
            for (auto& host : cohort_->hosts)
            {
                if (liberafx::topology::cpuRibbonFixtureRelease(host) != 0)
                {
                    test_->AddError(TEXT("CPU Ribbon Host release failed; cohort remains quarantined."));
                    cohort_->quarantined = true;
                    return false;
                }
                host = 0;
            }
            retained().Remove(cohort_);
            if (!cohort_->visible)
            {
                test_->AddError(TEXT("A CPU Ribbon frame produced no visible pixels."));
            }
            return true;
        }
        return false;
    }
private:
    FAutomationTestBase* test_;
    Cohort cohort_;
};

struct BoundedPlayback final
{
    Cohort cohort;
    std::uint64_t current = 0, retired = 0;
    int32 produced = 0, limit = 32;
    std::uint64_t backpressure = 0;
    double time = 0, lastProgress = 0;
    bool resetting = false, resetDone = false, stopping = false, force = false, quarantined = false;
};
using Bounded = TSharedPtr<BoundedPlayback, ESPMode::ThreadSafe>;

auto hasFrames(const Bounded& owner, std::uint64_t host) -> bool
{
    for (auto index = std::size_t{}; index < 2; ++index)
    {
        const auto& frame = owner->cohort->frames[index];
        if (frame.ticket && frame.host == host)
        {
            return true;
        }
    }
    return false;
}

void enqueueBoundedFrame(const Bounded& owner, std::size_t index)
{
    const auto cohort = owner->cohort;
    ENQUEUE_RENDER_COMMAND(LibraCpuRibbonBoundedDraw)(
        [cohort, index](FRHICommandListImmediate& commands) { recordFixture(commands, cohort, index); });
}

auto prepareBoundedPacket(const Bounded& owner, std::size_t index,
    const std::array<liberafx::RenderVertex, 1024>& vertices, uint32 vertexCount,
    const std::array<uint32, 3072>& indices, uint32 indexCount) -> bool
{
    auto& frame = owner->cohort->frames[index];
    if (vertexCount < 4 || vertexCount > vertices.size() || indexCount < 6 ||
        indexCount > indices.size() || indexCount % 3 != 0 ||
        !fitFixture(vertices, vertexCount, indices, indexCount, frame.positions))
    {
        return false;
    }
    frame.indices.Append(indices.data(), indexCount);
    enqueueBoundedFrame(owner, index);
    return true;
}

class FWaitCpuRibbonBounded final : public IAutomationLatentCommand
{
public:
    FWaitCpuRibbonBounded(FAutomationTestBase* test, Bounded owner) : test_(test), owner_(MoveTemp(owner)) {}
    bool Update() override
    {
        if (owner_->quarantined)
        {
            return false;
        }
        try
        {
            return updateImpl();
        }
        catch (...)
        {
            return fail(TEXT("Exception in bounded CPU Ribbon playback."));
        }
    }
private:
    bool fail(const TCHAR* message)
    {
        liberafx::topology::cpuRibbonFixtureClose(owner_->current);
        if (owner_->retired)
        {
            liberafx::topology::cpuRibbonFixtureClose(owner_->retired);
        }
        owner_->quarantined = true;
        test_->AddError(message);
        return false; // Never voluntarily exit with unknown GPU work.
    }

    bool updateImpl()
    {
        const auto cohort = owner_->cohort;
        for (auto index = std::size_t{}; index < 2; ++index)
        {
            auto& frame = cohort->frames[index];
            if (!frame.ticket)
            {
                continue;
            }
            const auto stage = frame.stage.load(std::memory_order_acquire);
            if (stage < 0)
            {
                return fail(TEXT("Bounded CPU Ribbon submission is unknown."));
            }
            if (stage == 3)
            {
                return fail(TEXT("Bounded CPU Ribbon frame readback was empty."));
            }
            if (stage == 1 && !frame.polling.exchange(true, std::memory_order_acq_rel))
            {
                ENQUEUE_RENDER_COMMAND(LibraCpuRibbonBoundedPoll)(
                    [cohort, index](FRHICommandListImmediate&)
                    {
                        auto& frame = cohort->frames[index];
                        if (frame.fence && frame.fence->Poll() && frame.readback->IsReady())
                        {
                            auto outcome = 4;
                            if (!frame.rejected.load(std::memory_order_acquire))
                            {
                                auto pitch = int32{};
                                const auto* pixels = static_cast<const uint8*>(frame.readback->Lock(pitch));
                                auto visible = false;
                                if (pixels)
                                {
                                    for (auto y = 0; y < 64 && !visible; ++y)
                                    {
                                        for (auto x = 0; x < 64; ++x)
                                        {
                                            const auto* pixel = pixels + (y * pitch + x) * 4;
                                            if (pixel[0] > 32 || pixel[1] > 32 || pixel[2] > 32)
                                            {
                                                visible = true;
                                                break;
                                            }
                                        }
                                    }
                                    frame.readback->Unlock();
                                }
                                outcome = visible ? 2 : 3;
                            }
                            frame.stage.store(outcome, std::memory_order_release);
                        }
                        frame.polling.store(false, std::memory_order_release);
                    });
            }
            if ((stage == 2 || stage == 4) && !frame.polling.load(std::memory_order_acquire))
            {
                const auto result = stage == 4
                    ? liberafx::topology::cpuRibbonFixtureAbandon(frame.host, frame.ticket)
                    : liberafx::topology::cpuRibbonFixtureComplete(frame.host, frame.ticket);
                if (result != 0)
                {
                    return fail(TEXT("Bounded CPU Ribbon frame retirement failed."));
                }
                frame.ticket = 0;
                frame.host = 0;
                frame.gpuPositions.SafeRelease();
                frame.gpuIndices.SafeRelease();
                frame.target.SafeRelease();
                frame.readback.Reset();
                frame.fence.SafeRelease();
                frame.positions.Reset();
                frame.indices.Reset();
                frame.passExecuted.store(false, std::memory_order_release);
                frame.rejected.store(false, std::memory_order_release);
                frame.stage.store(0, std::memory_order_release);
                owner_->lastProgress = FPlatformTime::Seconds();
            }
        }
        if (owner_->retired && !hasFrames(owner_, owner_->retired))
        {
            if (liberafx::topology::cpuRibbonFixtureRelease(owner_->retired) != 0)
            {
                return fail(TEXT("Old CPU Ribbon generation release failed."));
            }
            owner_->retired = 0;
        }
        if (FPlatformTime::Seconds() - owner_->lastProgress > 30)
        {
            return fail(TEXT("Bounded CPU Ribbon GPU progress is unknown."));
        }
        if (owner_->stopping)
        {
            if (!hasFrames(owner_, owner_->current) && !owner_->retired)
            {
                if (liberafx::topology::cpuRibbonFixtureRelease(owner_->current) != 0)
                {
                    return fail(TEXT("Final CPU Ribbon generation release failed."));
                }
                owner_->current = 0;
                retained().Remove(cohort);
                test_->AddInfo(FString::Printf(TEXT("Bounded CPU Ribbon backpressure ticks: %llu"),
                    static_cast<unsigned long long>(owner_->backpressure)));
                return true;
            }
            return false;
        }
        if (!owner_->resetDone && !owner_->resetting && owner_->produced >= owner_->limit / 2)
        {
            const auto status = liberafx::topology::cpuRibbonFixtureStop(owner_->current);
            if (status != 0 && status != static_cast<std::int32_t>(liberafx::Result::Busy))
            {
                return fail(TEXT("Cannot close old bounded CPU Ribbon generation."));
            }
            owner_->resetting = true;
        }
        auto freeIndex = std::size_t{2};
        for (auto index = std::size_t{}; index < 2; ++index)
        {
            if (!cohort->frames[index].ticket)
            {
                freeIndex = index;
                break;
            }
        }
        if (owner_->resetting && freeIndex < 2)
        {
            auto vertices = std::array<liberafx::RenderVertex, 1024>{};
            auto indices = std::array<uint32, 3072>{};
            auto vertexCount = uint32{};
            auto indexCount = uint32{};
            auto replacement = std::uint64_t{};
            const auto status = liberafx::topology::cpuRibbonFixtureRestart(owner_->current,
                cohort->fixtureBytes.GetData(), cohort->fixtureBytes.Num(), vertices.data(), vertices.size(),
                indices.data(), indices.size(), &vertexCount, &indexCount, &replacement);
            if (status != 0 || !replacement || replacement == owner_->current)
            {
                return fail(TEXT("Bounded CPU Ribbon restart failed."));
            }
            owner_->retired = owner_->current;
            owner_->current = replacement;
            owner_->time = 0;
            auto& frame = cohort->frames[freeIndex];
            frame.host = replacement;
            if (liberafx::topology::cpuRibbonFixtureAcquireFrame(replacement, 1, &frame.ticket) != 0 ||
                !prepareBoundedPacket(owner_, freeIndex, vertices, vertexCount, indices, indexCount))
            {
                return fail(TEXT("Replacement CPU Ribbon frame preparation failed."));
            }
            ++owner_->produced;
            owner_->resetting = false;
            owner_->resetDone = true;
            owner_->lastProgress = FPlatformTime::Seconds();
        }
        else if (!owner_->resetting && owner_->produced >= owner_->limit)
        {
            const auto status = owner_->force ? liberafx::topology::cpuRibbonFixtureForce(owner_->current)
                : liberafx::topology::cpuRibbonFixtureStop(owner_->current);
            if (status != 0 && status != static_cast<std::int32_t>(liberafx::Result::Busy))
            {
                return fail(TEXT("Cannot terminate bounded CPU Ribbon playback."));
            }
            owner_->stopping = true;
        }
        else if (!owner_->resetting && freeIndex < 2)
        {
            auto& frame = cohort->frames[freeIndex];
            const auto reserved = liberafx::topology::cpuRibbonFixtureReserveNext(owner_->current, &frame.ticket);
            if (reserved == static_cast<std::int32_t>(liberafx::Result::Busy) ||
                reserved == static_cast<std::int32_t>(liberafx::Result::InsufficientWork))
            {
                ++owner_->backpressure;
                return false;
            }
            if (reserved != 0)
            {
                return fail(TEXT("Cannot reserve bounded CPU Ribbon frame."));
            }
            frame.host = owner_->current;
            auto vertices = std::array<liberafx::RenderVertex, 1024>{};
            auto indices = std::array<uint32, 3072>{};
            auto vertexCount = uint32{};
            auto indexCount = uint32{};
            auto serial = std::uint64_t{};
            const auto next = owner_->time + 1.0 / 60.0;
            const auto status = liberafx::topology::cpuRibbonFixtureAdvanceReserved(owner_->current,
                frame.ticket, next, 1.0 / 60.0, vertices.data(), vertices.size(), indices.data(), indices.size(),
                &vertexCount, &indexCount, &serial);
            if (status == static_cast<std::int32_t>(liberafx::Result::Busy) &&
                liberafx::topology::cpuRibbonFixtureAbandon(owner_->current, frame.ticket) == 0)
            {
                frame.ticket = frame.host = 0;
                ++owner_->backpressure;
                return false;
            }
            if (status != 0 || !serial || !prepareBoundedPacket(owner_, freeIndex, vertices, vertexCount, indices, indexCount))
            {
                return fail(TEXT("Bounded CPU Ribbon playback advance failed."));
            }
            owner_->time = next;
            ++owner_->produced;
            owner_->lastProgress = FPlatformTime::Seconds();
        }
        else if (freeIndex == 2)
        {
            ++owner_->backpressure;
        }
        return false;
    }
    FAutomationTestBase* test_;
    Bounded owner_;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonOffscreenFixtureTest,
    "Libra.Private.CpuRibbon.OffscreenFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonOffscreenFixtureTest::RunTest(const FString& parameters)
{
    FString path;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFixture="), path))
    {
        AddInfo(TEXT("Skipped: -LibraCpuRibbonFixture= requires an isolated compiler-produced CPU fixture."));
        return true;
    }
    if (!IsInGameThread() ||
        FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_CPU_RIBBON_ISOLATED")) != TEXT("1") ||
        FPaths::IsRelative(path) || GUsingNullRHI ||
        GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || !retained().IsEmpty())
    {
        AddError(TEXT("An explicitly isolated project, absolute fixture path, real SM5 device and empty quarantine are required."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!FFileHelper::LoadFileToArray(bytes, *path) || bytes.IsEmpty() || bytes.Num() > 128 * 1024 * 1024)
    {
        AddError(TEXT("Cannot load the isolated CPU Ribbon fixture."));
        return false;
    }
    auto vertices = std::array<liberafx::RenderVertex, 1024>{};
    auto indices = std::array<uint32, 3072>{};
    auto vertexCount = uint32{};
    auto indexCount = uint32{};
    auto cohort = MakeShared<FixtureCohort, ESPMode::ThreadSafe>();
    cohort->force = FParse::Param(FCommandLine::Get(), TEXT("LibraCpuRibbonForce"));
    auto invalidBytes = std::array<uint8, 1>{0};
    auto invalidVertexCount = uint32{73};
    auto invalidIndexCount = uint32{81};
    auto invalidHandle = std::uint64_t{99};
    const auto invalid = liberafx::topology::cpuRibbonFixtureCopy(invalidBytes.data(), invalidBytes.size(),
        vertices.data(), vertices.size(), indices.data(), indices.size(),
        &invalidVertexCount, &invalidIndexCount, &invalidHandle);
    if (invalid == 0 || invalidVertexCount != 73 || invalidIndexCount != 81 || invalidHandle != 99)
    {
        AddError(TEXT("Malformed CPU fixture modified its outputs or was accepted."));
        return false;
    }
    const auto result = liberafx::topology::cpuRibbonFixtureCopy(bytes.GetData(), bytes.Num(),
        vertices.data(), vertices.size(), indices.data(), indices.size(), &vertexCount, &indexCount, &cohort->hosts[0]);
    if (result != 0 || !cohort->hosts[0] || vertexCount < 4 || vertexCount > vertices.size() ||
        indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0)
    {
        if (cohort->hosts[0] && liberafx::topology::cpuRibbonFixtureRelease(cohort->hosts[0]) != 0)
        {
            retained().Add(cohort);
        }
        AddError(TEXT("The isolated CPU Ribbon fixture failed."));
        return false;
    }
    if (!fitFixture(vertices, vertexCount, indices, indexCount, cohort->frames[0].positions))
    {
        if (liberafx::topology::cpuRibbonFixtureRelease(cohort->hosts[0]) != 0)
        {
            retained().Add(cohort);
        }
        AddError(TEXT("The isolated CPU Ribbon fixture has invalid geometry."));
        return false;
    }
    cohort->frames[0].indices.Append(indices.data(), indexCount);
    cohort->frames[0].host = cohort->hosts[0];
    if (liberafx::topology::cpuRibbonFixtureAcquireFrame(cohort->hosts[0], 1, &cohort->frames[0].ticket) != 0)
    {
        if (liberafx::topology::cpuRibbonFixtureRelease(cohort->hosts[0]) != 0)
        {
            retained().Add(cohort);
        }
        AddError(TEXT("Cannot reserve the first CPU Ribbon frame."));
        return false;
    }
    // Keep ownership even if a partial playback operation cannot be retried.
    retained().Add(cohort);
    auto frameSerial = std::uint64_t{};
    const auto advanced = liberafx::topology::cpuRibbonFixtureAdvanceCopy(cohort->hosts[0],
        1.0 / 60.0, 1.0 / 60.0, vertices.data(), vertices.size(), indices.data(), indices.size(),
        &vertexCount, &indexCount, &frameSerial);
    if (advanced != 0 || frameSerial != 2 || vertexCount < 4 || vertexCount > vertices.size() ||
        indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0 ||
        !fitFixture(vertices, vertexCount, indices, indexCount, cohort->frames[1].positions) ||
        liberafx::topology::cpuRibbonFixtureAcquireFrame(cohort->hosts[0], frameSerial, &cohort->frames[1].ticket) != 0)
    {
        AddError(TEXT("Cannot prepare the second private CPU Ribbon playback frame; cohort retained."));
        return false;
    }
    cohort->frames[1].indices.Append(indices.data(), indexCount);
    cohort->frames[1].host = cohort->hosts[0];
    cohort->fixtureBytes = MoveTemp(bytes);
    cohort->deadline = FPlatformTime::Seconds() + 30;
    for (auto frameIndex = std::size_t{}; frameIndex < std::size_t{2}; ++frameIndex)
    {
        ENQUEUE_RENDER_COMMAND(LibraCpuRibbonFixtureDraw)(
            [cohort, frameIndex](FRHICommandListImmediate& commands) { recordFixture(commands, cohort, frameIndex); });
    }
    ADD_LATENT_AUTOMATION_COMMAND(FWaitCpuRibbonFixture(this, cohort));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonBoundedFixtureTest,
    "Libra.Private.CpuRibbon.BoundedPlayback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonBoundedFixtureTest::RunTest(const FString& parameters)
{
    FString path;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFixture="), path))
    {
        AddInfo(TEXT("Skipped: -LibraCpuRibbonFixture= requires an isolated compiler-produced CPU fixture."));
        return true;
    }
    auto limit = int32{32};
    FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFrames="), limit);
    if (!IsInGameThread() ||
        FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_CPU_RIBBON_ISOLATED")) != TEXT("1") ||
        FPaths::IsRelative(path) || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 ||
        !retained().IsEmpty() || limit < 4 || limit > 100000)
    {
        AddError(TEXT("Bounded playback requires an isolated SM5 editor and a frame count between 4 and 100000."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!FFileHelper::LoadFileToArray(bytes, *path) || bytes.IsEmpty() || bytes.Num() > 128 * 1024 * 1024)
    {
        AddError(TEXT("Cannot load the isolated CPU Ribbon fixture."));
        return false;
    }
    auto owner = MakeShared<BoundedPlayback, ESPMode::ThreadSafe>();
    owner->cohort = MakeShared<FixtureCohort, ESPMode::ThreadSafe>();
    owner->limit = limit;
    owner->force = FParse::Param(FCommandLine::Get(), TEXT("LibraCpuRibbonForce"));
    auto vertices = std::array<liberafx::RenderVertex, 1024>{};
    auto indices = std::array<uint32, 3072>{};
    auto vertexCount = uint32{};
    auto indexCount = uint32{};
    const auto status = liberafx::topology::cpuRibbonFixtureCopy(bytes.GetData(), bytes.Num(),
        vertices.data(), vertices.size(), indices.data(), indices.size(), &vertexCount, &indexCount, &owner->current);
    if (status != 0 || !owner->current)
    {
        AddError(TEXT("Cannot create bounded CPU Ribbon playback."));
        return false;
    }
    auto& frame = owner->cohort->frames[0];
    frame.host = owner->current;
    if (liberafx::topology::cpuRibbonFixtureAcquireFrame(owner->current, 1, &frame.ticket) != 0)
    {
        if (liberafx::topology::cpuRibbonFixtureRelease(owner->current) != 0)
        {
            retained().Add(owner->cohort);
        }
        AddError(TEXT("Cannot reserve initial bounded CPU Ribbon frame."));
        return false;
    }
    owner->cohort->fixtureBytes = MoveTemp(bytes);
    retained().Add(owner->cohort);
    if (!prepareBoundedPacket(owner, 0, vertices, vertexCount, indices, indexCount))
    {
        AddError(TEXT("Cannot prepare the initial bounded CPU Ribbon frame; owner retained."));
        return false;
    }
    owner->produced = 1;
    owner->lastProgress = FPlatformTime::Seconds();
    ADD_LATENT_AUTOMATION_COMMAND(FWaitCpuRibbonBounded(this, owner));
    return true;
}
#endif
