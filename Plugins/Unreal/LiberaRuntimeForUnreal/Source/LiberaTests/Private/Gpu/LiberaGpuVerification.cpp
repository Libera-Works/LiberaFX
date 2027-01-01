// Reads of a playing ULiberaGpuEffectRuntime's GPU state (see the header).
#include "LiberaGpuVerification.h"
#include "RHIGPUReadback.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuCopies.h"
#include "LiberaGpuPointSetPublish.h"
#include "LiberaGpuState.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

using liberafx::gpu::kLbGpuFullParticleBytes;

bool FLiberaGpuVerification::SetSceneDepth(ULiberaGpuEffectRuntime& runtime, const TArray<float>& depth, int32 width, int32 height,
    const FMatrix& worldToView, float p00, float p11)
{
    if (!runtime.State || GUsingNullRHI || width <= 0 || height <= 0 || depth.Num() != width * height || !(p00 * p11 > 0)) return false;
    auto state = runtime.State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestSceneDepth)([state, depth, width, height, worldToView, p00, p11](FRHICommandListImmediate& commands)
    {
        const auto description = FRHITextureCreateDesc::Create2D(TEXT("LiberaGpu.TestSceneDepth"), width, height, PF_R32_FLOAT)
            .SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask);
        auto texture = commands.CreateTexture(description);
        commands.UpdateTexture2D(texture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, width, height), width * sizeof(float),
            reinterpret_cast<const uint8*>(depth.GetData()));
        state->SceneDepth.Texture = CreateRenderTarget(texture, TEXT("LiberaGpu.TestSceneDepth"));
        state->SceneDepth.WorldToView = worldToView;
        state->SceneDepth.P00 = p00;
        state->SceneDepth.P11 = p11;
    });
    FlushRenderingCommands();
    return true;
}

bool FLiberaGpuVerification::ReadParticles(ULiberaGpuEffectRuntime& runtime, int32 count, TArray<uint8>& bytes, FString& report)
{
    bytes.Reset();
    if (!runtime.State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No playing SM5 GPU instance.");
        return false;
    }
    auto state = runtime.State;
    count = FMath::Clamp(count, 1, int32(state->Capacity));
    bytes.SetNumZeroed(count * kLbGpuFullParticleBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestParticleReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit() || !consumer->Owner->ParticleBuffer()) return;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.TestParticles"));
        const auto samples = bytes.Num() / int32(kLbGpuFullParticleBytes);
        const auto size = uint32(samples) * state->ParticleBytes();
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, consumer->Owner->ParticleBuffer(),
            consumer->Owner->ParticleBase(), uint32(state->Capacity), state->ParticleLayout), size); // #278: its pool slot
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback) || !consumer->IsCurrent()) return;
        if (const auto* data = readback.Lock(size))
        {
            liberafx::gpu::fullGpuParticles(bytes.GetData(), data, samples, state->ParticleLayout); // the tests see every row
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied) { bytes.Reset(); report = TEXT("GPU particle readback was not available."); }
    return copied;
}

bool FLiberaGpuVerification::ReadPoolSlot(ULiberaGpuEffectRuntime& runtime, FIntVector& place)
{
    place = FIntVector(-1, -1, -1);
    if (!runtime.State) return false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestPoolSlot)([state = runtime.State, &place](FRHICommandListImmediate&)
    {
        if (const auto& slot = state->ParticleResources->PoolSlot)
            place = FIntVector(int32(slot->Place.pool), int32(slot->Place.chunk), int32(slot->Place.slot));
    });
    FlushRenderingCommands();
    return true;
}

void FLiberaGpuVerification::ReadStepCounts(ULiberaGpuEffectRuntime& runtime, uint32& given, uint32& recorded)
{
    FlushRenderingCommands();
    given = runtime.Births.frame();
    recorded = runtime.State ? runtime.State->StepsRecorded.load() : 0u;
}

void FLiberaGpuVerification::LoseReadbacks(int32 count)
{
    LiberaGpuCopies::LoseNext(count);
}

double FLiberaGpuVerification::ReadFluidTime(ULiberaGpuEffectRuntime& runtime)
{
    if (!runtime.State || (!runtime.State->Volume && !runtime.FluidConfiguration)) return -1;
    FlushRenderingCommands();
    return runtime.State->Volume ? runtime.State->Volume->Work.time : runtime.State->FluidWork.time;
}

bool FLiberaGpuVerification::ReadFluidFieldState(ULiberaGpuEffectRuntime& runtime, int32& grids, int32& deliveries, float& speed)
{
    if (!runtime.State || !runtime.State->FluidField) return false;
    FlushRenderingCommands();
    const auto& field = *runtime.State->FluidField;
    grids = field.GridsMade.load();
    deliveries = int32(field.Source->counts().deliveries);
    speed = field.Source->fastest();
    return true;
}

TOptional<int32> FLiberaGpuVerification::Deliveries(const ULiberaGpuEffectRuntime& runtime, liberafx::gpu::GpuSourceKind kind)
{
    auto found = TOptional<int32>{};
    if (runtime.State)
        for (const auto& source : runtime.State->Sources)
            if (source->kind() == kind) found = found.Get(0) + int32(source->counts().deliveries);
    return found;
}

liberafx::gpu::Readback::Counts FLiberaGpuVerification::PointSetCounts(const ULiberaGpuEffectRuntime& runtime, int32 index)
{
    return runtime.State->PointSetPublishes[index]->Source->counts();
}

bool FLiberaGpuVerification::ReadSpawnState(ULiberaGpuEffectRuntime& runtime, TArray<uint32>& words, FString& report)
{
    words.Reset();
    if (!runtime.State || GUsingNullRHI || runtime.State->EventSpawnPerEvent == 0)
    {
        report = TEXT("No playing GPU instance with an event spawn.");
        return false;
    }
    auto state = runtime.State;
    words.SetNumZeroed(16);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestSpawnStateReadback)([state, &words, &copied](FRHICommandListImmediate& commandList)
    {
        const auto spawnState = state->ParticleResources->SpawnState;
        if (!spawnState) return;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.TestSpawnState"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(spawnState), words.Num() * 4);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback)) return;
        if (const auto* data = readback.Lock(words.Num() * 4))
        {
            FMemory::Memcpy(words.GetData(), data, words.Num() * 4);
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied) { words.Reset(); report = TEXT("SpawnState readback was not available."); }
    return copied;
}

int32 FLiberaGpuVerification::TopologyCount(ULiberaGpuEffectRuntime& runtime)
{
    return runtime.State ? runtime.State->Topologies.Num() : 0;
}

bool FLiberaGpuVerification::ReadTopology(ULiberaGpuEffectRuntime& runtime, int32 index, int32 pointCount, TArray<uint32>& counters,
    TArray<FVector4f>& points, FString& report)
{
    counters.Reset();
    points.Reset();
    if (!runtime.State || GUsingNullRHI || !runtime.State->Topologies.IsValidIndex(index))
    {
        report = TEXT("No playing GPU instance with that topology.");
        return false;
    }
    auto state = runtime.State;
    counters.SetNumZeroed(8);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestTopologyReadback)([state, index, pointCount, &counters, &points, &copied](FRHICommandListImmediate& commandList)
    {
        const auto& topology = state->Topologies[index];
        if (!topology.Counters || !topology.Points) return;
        const auto floats = FMath::Clamp(pointCount, 0, int32(topology.PointCapacity())) * 3;
        FRHIGPUBufferReadback counterReadback(TEXT("LiberaGpu.TestTopologyCounters"));
        FRHIGPUBufferReadback pointReadback(TEXT("LiberaGpu.TestTopologyPoints"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &counterReadback, graph.RegisterExternalBuffer(topology.Counters), 32);
        if (floats) AddEnqueueCopyPass(graph, &pointReadback, graph.RegisterExternalBuffer(topology.Points), floats * 16);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, counterReadback) || (floats && !WaitForLiberaGpuReadback(commandList, pointReadback))) return;
        if (const auto* data = counterReadback.Lock(32)) FMemory::Memcpy(counters.GetData(), data, 32);
        counterReadback.Unlock();
        if (floats)
        {
            points.SetNumZeroed(floats);
            if (const auto* data = pointReadback.Lock(floats * 16)) FMemory::Memcpy(points.GetData(), data, floats * 16);
            pointReadback.Unlock();
        }
        copied = true;
    });
    FlushRenderingCommands();
    if (!copied) report = TEXT("GPU topology readback was not available.");
    return copied;
}

bool FLiberaGpuVerification::VerifyGpuSmoke(ULiberaGpuEffectRuntime& runtime, FString& report)
{
    if (!runtime.State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No playing SM5 GPU instance.");
        return false;
    }
    auto state = runtime.State;
    auto sampleCount = FMath::Min(state->Capacity, 32);
    TArray<uint8> bytes;
    bytes.SetNumZeroed(sampleCount * kLbGpuFullParticleBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuDevelopmentReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit()) return;
        const auto resourceOwner = consumer->Owner;
        if (!resourceOwner->ParticleBuffer()) return;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.DevelopmentSmoke"));
        const auto samples = bytes.Num() / int32(kLbGpuFullParticleBytes);
        const auto size = uint32(samples) * state->ParticleBytes();
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, resourceOwner->ParticleBuffer(),
            resourceOwner->ParticleBase(), uint32(state->Capacity), state->ParticleLayout), size); // #278: its pool slot
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback))
        {
            return;
        }
        if (!consumer->IsCurrent()) return;
        auto data = readback.Lock(size);
        if (data)
        {
            liberafx::gpu::fullGpuParticles(bytes.GetData(), data, samples, state->ParticleLayout);
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied)
    {
        report = TEXT("GPU readback was not available.");
        return false;
    }
    auto alive = 0;
    for (auto i = 0; i < sampleCount; ++i)
    {
        const auto p = liberafx::gpu::readGpuParticle(bytes.GetData(), i);
        if (!p.alive) continue;
        ++alive;
        for (const auto value : {p.position[0], p.position[1], p.position[2], p.age, p.lifetime, p.size[0], p.size[1], p.velocity[0], p.velocity[1],
            p.velocity[2], p.rotation, p.color[0], p.color[1], p.color[2], p.color[3]})
        {
            if (!FMath::IsFinite(value))
            {
                report = TEXT("GPU readback contained a nonfinite live particle.");
                return false;
            }
        }
    }
    report = FString::Printf(TEXT("GpuRegisterInterpreter capacity=%d sampled=%d alive=%d nativeTextures=%d pixelCount=%u"),
        state->Capacity, sampleCount, alive, state->Textures.Num(), state->PixelCount);
    return alive > 0;
}

bool FLiberaGpuVerification::ReadFluid3D(ULiberaGpuEffectRuntime& runtime, TArray<FVector4f>& published, FIntVector& grid, FString& report)
{
    published.Reset();
    if (!runtime.State || !runtime.State->Volume || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active Fluid 3D instance on a real SM5 GPU.");
        return false;
    }
    auto state = runtime.State;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluid3DTestReadback)([state, &published, &grid, &copied](FRHICommandListImmediate& commandList)
    {
        if (!state->Volume || !state->Volume->HasPublished()) return;
        const auto& settings = state->Volume->Settings;
        grid = FIntVector(int32(settings.width), int32(settings.height), int32(settings.depth));
        const auto count = int32(liberafx::gpu::fluid3DCellCount(settings)) * 2;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.Fluid3DTestPublished"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, graph.RegisterExternalBuffer(state->Volume->Published()), count * sizeof(FVector4f));
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback)) return;
        if (const auto* data = readback.Lock(count * sizeof(FVector4f)))
        {
            published.SetNumUninitialized(count);
            FMemory::Memcpy(published.GetData(), data, count * sizeof(FVector4f));
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied)
    {
        report = TEXT("The Fluid 3D Published buffer readback was unavailable.");
        return false;
    }
    for (const auto& value : published)
        if (!FMath::IsFinite(value.X) || !FMath::IsFinite(value.Y) || !FMath::IsFinite(value.Z) || !FMath::IsFinite(value.W))
        {
            report = TEXT("The Fluid 3D Published buffer holds a nonfinite value.");
            return false;
        }
    report = FString::Printf(TEXT("Fluid3D Published readback: %dx%dx%d"), grid.X, grid.Y, grid.Z);
    return true;
}

bool FLiberaGpuVerification::ReadFluid2D(ULiberaGpuEffectRuntime& runtime, TArray<FVector4f>& velocity, TArray<FVector4f>& dye, FIntPoint& grid, FString& report)
{
    velocity.Reset();
    dye.Reset();
    if (!runtime.State || !runtime.State->bFluid2D || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active Fluid 2D instance on a real SM5 GPU.");
        return false;
    }
    auto state = runtime.State;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluid2DTestReadback)([state, &velocity, &dye, &grid, &copied](FRHICommandListImmediate& commandList)
    {
        using liberafx::gpu::Fluid2DField;
        if (state->FluidFields.Num() != 7 || !state->FluidFields[int32(Fluid2DField::Velocity)] || !state->FluidFields[int32(Fluid2DField::Dye)])
            return;
        grid = FIntPoint(int32(state->FluidSettings.width), int32(state->FluidSettings.height));
        const auto count = grid.X * grid.Y;
        FRHIGPUBufferReadback velocityReadback(TEXT("LiberaGpu.Fluid2DTestVelocity"));
        FRHIGPUBufferReadback dyeReadback(TEXT("LiberaGpu.Fluid2DTestDye"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &velocityReadback, graph.RegisterExternalBuffer(state->FluidFields[int32(Fluid2DField::Velocity)]),
            count * sizeof(FVector4f));
        AddEnqueueCopyPass(graph, &dyeReadback, graph.RegisterExternalBuffer(state->FluidFields[int32(Fluid2DField::Dye)]),
            count * sizeof(FVector4f));
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, velocityReadback) || !WaitForLiberaGpuReadback(commandList, dyeReadback)) return;
        const auto copy = [count](FRHIGPUBufferReadback& readback, TArray<FVector4f>& target)
        {
            if (const auto* data = readback.Lock(count * sizeof(FVector4f)))
            {
                target.SetNumUninitialized(count);
                FMemory::Memcpy(target.GetData(), data, count * sizeof(FVector4f));
            }
            readback.Unlock();
        };
        copy(velocityReadback, velocity);
        copy(dyeReadback, dye);
        copied = velocity.Num() == count && dye.Num() == count;
    });
    FlushRenderingCommands();
    if (!copied)
    {
        report = TEXT("The Fluid 2D cell buffer readback was unavailable.");
        return false;
    }
    report = FString::Printf(TEXT("Fluid2D readback: %dx%d, words %u, placement"), grid.X, grid.Y, runtime.State->FluidLastUniforms.worldFieldWordCount);
    for (const auto& row : runtime.State->FluidLastUniforms.placement)
        report += FString::Printf(TEXT(" (%g %g %g %g)"), row[0], row[1], row[2], row[3]);
    report += FString::Printf(TEXT(" grid.z %g simulated %.3f"), runtime.State->FluidLastUniforms.grid[2], runtime.State->FluidWork.time);
    return true;
}

bool FLiberaGpuVerification::ReadPointSetPublish(ULiberaGpuEffectRuntime& runtime, int32 index, TArray<uint32>& region, TArray<uint8>& particles,
    TArray<FVector4f>& points, TArray<uint32>& segments, TArray<uint32>& counters, FString& report)
{
    region.Reset();
    particles.Reset();
    points.Reset();
    segments.Reset();
    counters.Reset();
    if (!runtime.State || GUsingNullRHI || !runtime.State->PointSetPublishes.IsValidIndex(index))
    {
        report = TEXT("No playing GPU instance with that Point Set publish.");
        return false;
    }
    auto state = runtime.State;
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestPointSetReadback)([state, index, &region, &particles, &points, &segments, &counters,
        &copied, &report](FRHICommandListImmediate& commandList)
    {
        const auto& publish = state->PointSetPublishes[index];
        const auto topologyIndex = publish->FromTopology() ? int32(publish->Desc->topology) : INDEX_NONE;
        const auto* topology = state->Topologies.IsValidIndex(topologyIndex) ? &state->Topologies[topologyIndex] : nullptr;
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        const auto source = !consumer ? TRefCountPtr<FRDGPooledBuffer>{}
            : publish->OfEvents() ? consumer->Owner->Events : consumer->Owner->Particles;
        if (!source || (topologyIndex >= 0 && (!topology || !topology->bBuilt)))
        {
            report = TEXT("The source has no particles or no built topology yet.");
            return;
        }
        FRHIGPUBufferReadback regionReadback(TEXT("LiberaGpu.TestPointSetRegion"));
        FRHIGPUBufferReadback sourceReadback(TEXT("LiberaGpu.TestPointSetSource"));
        FRHIGPUBufferReadback segmentReadback(TEXT("LiberaGpu.TestPointSetSegments"));
        FRHIGPUBufferReadback counterReadback(TEXT("LiberaGpu.TestPointSetCounters"));
        const auto regionBytes = publish->Desc->regionWords * 4u;
        // The copies of events have every row; the test gets every particle so.
        const auto layout = publish->OfEvents() ? liberafx::gpu::kLbGpuFullParticleLayout : state->ParticleLayout;
        const auto sourceBytes = publish->Desc->slots * (topologyIndex < 0 ? liberafx::gpu::gpuParticleBytes(layout) : 48u);
        const auto segmentBytes = topologyIndex < 0 ? 0u : publish->Desc->slots * 4u;
        {
            FRDGBuilder graph(commandList);
            auto particleBuffer = graph.RegisterExternalBuffer(source);
            publish->AddSnapshotPasses(graph, particleBuffer, state->ParticleLayout, topology, *state->ProfileName, false);
            AddEnqueueCopyPass(graph, &regionReadback, publish->RegisterRegion(graph), regionBytes);
            if (topologyIndex < 0)
            {
                AddEnqueueCopyPass(graph, &sourceReadback, particleBuffer, sourceBytes);
            }
            else
            {
                AddEnqueueCopyPass(graph, &sourceReadback, graph.RegisterExternalBuffer(topology->Points), sourceBytes);
                AddEnqueueCopyPass(graph, &segmentReadback, graph.RegisterExternalBuffer(topology->Segments), segmentBytes);
                AddEnqueueCopyPass(graph, &counterReadback, graph.RegisterExternalBuffer(topology->Counters), 32);
            }
            graph.Execute();
        }
        if (!WaitForLiberaGpuReadback(commandList, regionReadback) || !WaitForLiberaGpuReadback(commandList, sourceReadback) ||
            (topologyIndex >= 0 && (!WaitForLiberaGpuReadback(commandList, segmentReadback) ||
                !WaitForLiberaGpuReadback(commandList, counterReadback))))
        {
            report = TEXT("GPU Point Set readback timed out.");
            return;
        }
        const auto copy = [](FRHIGPUBufferReadback& readback, uint32 bytes, void* out)
        {
            if (const auto* data = readback.Lock(bytes)) FMemory::Memcpy(out, data, bytes);
            readback.Unlock();
        };
        region.SetNumZeroed(int32(publish->Desc->regionWords));
        copy(regionReadback, regionBytes, region.GetData());
        if (topologyIndex < 0)
        {
            auto stored = TArray<uint8>{};
            stored.SetNumZeroed(int32(sourceBytes));
            copy(sourceReadback, sourceBytes, stored.GetData());
            particles.SetNumZeroed(int32(publish->Desc->slots * liberafx::gpu::kLbGpuFullParticleBytes));
            liberafx::gpu::fullGpuParticles(particles.GetData(), stored.GetData(), publish->Desc->slots, layout);
        }
        else
        {
            points.SetNumZeroed(int32(publish->Desc->slots * 3u));
            copy(sourceReadback, sourceBytes, points.GetData());
            segments.SetNumZeroed(int32(publish->Desc->slots));
            copy(segmentReadback, segmentBytes, segments.GetData());
            counters.SetNumZeroed(8);
            copy(counterReadback, 32, counters.GetData());
        }
        copied = true;
    });
    FlushRenderingCommands();
    return copied;
}

bool FLiberaGpuVerification::ReadRenderBlend(ULiberaGpuEffectRuntime& runtime, int32 count, TArray<uint8>& previous, TArray<uint8>& drawn,
    bool& blended, FString& report)
{
    blended = false;
    if (!runtime.State || count <= 0 || count > runtime.State->Capacity)
    {
        report = TEXT("No GPU particles to read.");
        return false;
    }
    previous.SetNumZeroed(count * liberafx::gpu::kLbGpuFullParticleBytes);
    drawn.SetNumZeroed(count * liberafx::gpu::kLbGpuFullParticleBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuRenderBlendReadback)(
        [state = runtime.State, &previous, &drawn, &blended, &copied](FRHICommandListImmediate& commandList)
        {
            const auto& resources = state->ParticleResources;
            blended = resources->bBlended;
            if (!resources->PreviousParticles || !resources->DrawnParticles()) return;
            const auto read = [&](const TRefCountPtr<FRDGPooledBuffer>& buffer, uint32 base, TArray<uint8>& bytes)
            {
                const auto size = uint32(bytes.Num() / liberafx::gpu::kLbGpuFullParticleBytes) * state->ParticleBytes();
                FRHIGPUBufferReadback readback(TEXT("LiberaGpu.RenderBlendTest"));
                FRDGBuilder graph(commandList);
                AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, buffer, base, uint32(state->Capacity), state->ParticleLayout), size);
                graph.Execute();
                if (!WaitForLiberaGpuReadback(commandList, readback)) return false;
                const auto* data = readback.Lock(size);
                if (data) liberafx::gpu::fullGpuParticles(bytes.GetData(), data, size / state->ParticleBytes(), state->ParticleLayout);
                readback.Unlock();
                return data != nullptr;
            };
            copied = read(resources->PreviousParticles, 0, previous) && read(resources->DrawnParticles(), resources->DrawnBase(), drawn);
        });
    FlushRenderingCommands();
    if (!copied) report = TEXT("The previous or drawn particles could not be read back.");
    return copied;
}
#endif
