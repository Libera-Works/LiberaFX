// Verification-only (non-shipping) reads and checks of ULiberaGpuEffectRuntime.
#include "LiberaGpuState.h"
#include "LiberaTestCapture.h"
#include "RenderTargetPool.h"

using liberafx::gpu::kLbGpuParticleAliveOffset;
using liberafx::gpu::kLbGpuParticleCustom2Offset;
using liberafx::gpu::kLbGpuParticleStrideBytes;

bool WaitForLiberaGpuReadback(FRHICommandListImmediate& commandList, FRHIGPUMemoryReadback& readback)
{
    if (RHIGetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        readback.Wait(commandList, readback.GetLastCopyGPUMask());
        return true;
    }
    // The D3D12 fence can exist before its command list has been submitted.
    commandList.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
    const auto deadline = FPlatformTime::Seconds() + 5.0;
    while (!readback.IsReady())
    {
        if (FPlatformTime::Seconds() >= deadline)
        {
            return false;
        }
        FPlatformProcess::SleepNoStats(0.001f);
    }
    return true;
}

#if !UE_BUILD_SHIPPING
bool ULiberaGpuEffectRuntime::SetSceneDepthForTest(const TArray<float>& depth, int32 width, int32 height,
    const FMatrix& worldToView, float p00, float p11)
{
    if (!State || GUsingNullRHI || width <= 0 || height <= 0 || depth.Num() != width * height || !(p00 > 0) || !(p11 > 0)) return false;
    auto state = State;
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

bool ULiberaGpuEffectRuntime::ReadParticlesForTest(int32 count, TArray<uint8>& bytes, FString& report)
{
    bytes.Reset();
    if (!State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || State->PrivateSelection.load())
    {
        report = TEXT("No playing SM5 GPU instance with a legacy particle buffer.");
        return false;
    }
    auto state = State;
    count = FMath::Clamp(count, 1, int32(state->Capacity));
    bytes.SetNumZeroed(count * kLbGpuParticleStrideBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestParticleReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit() || !consumer->Owner->ParticleBuffer()) return;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.TestParticles"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, consumer->Owner->ParticleBuffer(),
            consumer->Owner->ParticleBase(), uint32(state->Capacity)), bytes.Num()); // #278: its pool slot
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback) || !consumer->IsCurrent()) return;
        if (const auto* data = readback.Lock(bytes.Num()))
        {
            FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
            copied = true;
        }
        readback.Unlock();
    });
    FlushRenderingCommands();
    if (!copied) { bytes.Reset(); report = TEXT("GPU particle readback was not available."); }
    return copied;
}

bool ULiberaGpuEffectRuntime::ReadPoolSlotForTest(uint64& pool, int32& slot)
{
    pool = 0;
    slot = -1;
    if (!State) return false;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestPoolSlot)([state, &pool, &slot](FRHICommandListImmediate&)
    {
        const auto& owner = state->ParticleResources;
        if (owner->PoolSlot)
        {
            pool = reinterpret_cast<uint64>(owner->PoolSlot->Pool.Get());
            slot = int32(owner->PoolSlot->Slot);
        }
    });
    FlushRenderingCommands();
    return true;
}

void ULiberaGpuEffectRuntime::ReadStepCountsForTest(uint32& given, uint32& recorded)
{
    FlushRenderingCommands();
    given = uint32(FrameIndex);
    recorded = State ? State->StepsRecorded.load() : 0u;
}

void ULiberaGpuEffectRuntime::LoseFluidReadbacksForTest(int32 count)
{
    FLiberaGpuFluidFieldReadback::LoseNext = count;
}

double ULiberaGpuEffectRuntime::ReadFluidTimeForTest()
{
    if (!State || (!State->Volume && !FluidConfiguration)) return -1;
    FlushRenderingCommands();
    return State->Volume ? State->Volume->Time : State->FluidSimulationTime;
}

void ULiberaGpuEffectRuntime::ReadFluidFieldStateForTest(uint32& readers, int32& grids, int32& pending)
{
    readers = 0;
    grids = 0;
    pending = 0;
    if (!State || !State->FluidField) return;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTestFluidField)([state, &readers, &grids, &pending](FRHICommandListImmediate&)
    {
        readers = state->FluidField->Readers.load();
        grids = state->FluidField->GridsMade.load();
        for (const auto inFlight : state->FluidField->bPending) pending += inFlight ? 1 : 0;
    });
    FlushRenderingCommands();
}

bool ULiberaGpuEffectRuntime::ReadSpawnStateForTest(TArray<uint32>& words, FString& report)
{
    words.Reset();
    if (!State || GUsingNullRHI || State->EventSpawnPerEvent == 0)
    {
        report = TEXT("No playing GPU instance with an event spawn.");
        return false;
    }
    auto state = State;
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

#endif

const FLiberaGpuFieldSource* ULiberaGpuEffectRuntime::GetFieldSource() const
{
    return State && State->FieldReadback ? &State->FieldReadback->Source : nullptr;
}

void ULiberaGpuEffectRuntime::SetFieldReduceEnabled(bool enabled)
{
    if (State && State->FieldReadback) State->FieldReadback->bEnabled.store(enabled);
}

bool ULiberaGpuEffectRuntime::ConsumeFieldPoints(TArray<double>& points, TArray<uint64>& ids, int32& latencySteps)
{
    if (!State || !State->FieldReadback || !State->FieldReadback->Consume(points, ids, latencySteps)) return false;
    LastFieldPointCount = ids.Num();
    if (!ids.IsEmpty()) LastFieldPoints = points;
    if (!ids.IsEmpty()) ++FieldPointDeliveries;
    return true;
}

#if !UE_BUILD_SHIPPING
int32 ULiberaGpuEffectRuntime::GetTopologyCount() const
{
    return State ? State->Topologies.Num() : 0;
}

bool ULiberaGpuEffectRuntime::ReadTopologyForTest(int32 index, int32 pointCount, TArray<uint32>& counters,
    TArray<FVector4f>& points, FString& report)
{
    counters.Reset();
    points.Reset();
    if (!State || GUsingNullRHI || !State->Topologies.IsValidIndex(index))
    {
        report = TEXT("No playing GPU instance with that topology.");
        return false;
    }
    auto state = State;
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

bool ULiberaGpuEffectRuntime::VerifyGpuSmoke(FString& report)
{
    if (!State || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No playing SM5 GPU instance.");
        return false;
    }
    auto state = State;
    auto sampleCount = FMath::Min(state->Capacity, 32);
    TArray<uint8> bytes;
    bytes.SetNumZeroed(sampleCount * kLbGpuParticleStrideBytes);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuDevelopmentReadback)([state, &bytes, &copied](FRHICommandListImmediate& commandList)
    {
        auto consumer = TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe>{};
        if (state->PrivateSelection.load())
        {
            const auto selected = LiberaLoadSelected(*state);
            if (!selected || selected->Selector == 0) return;
#if WITH_DEV_AUTOMATION_TESTS
            copied = ReadLiberaGpuSelectedDiagnostic(commandList, selected, bytes);
#endif
            return;
        }
        else consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->CanSubmit()) return;
        const auto resourceOwner = consumer->Owner;
        if (!resourceOwner->ParticleBuffer()) return;
        FRHIGPUBufferReadback readback(TEXT("LiberaGpu.DevelopmentSmoke"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &readback, LiberaGpuOwnParticles(graph, resourceOwner->ParticleBuffer(),
            resourceOwner->ParticleBase(), uint32(state->Capacity)), bytes.Num()); // #278: its pool slot
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback))
        {
            return;
        }
        if (!consumer->IsCurrent()) return;
        auto data = readback.Lock(bytes.Num());
        if (data)
        {
            FMemory::Memcpy(bytes.GetData(), data, bytes.Num());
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
    auto firstCustom2 = 0.0f;
    for (auto i = 0; i < sampleCount; ++i)
    {
        uint32 live = 0;
        FMemory::Memcpy(&live, bytes.GetData() + i * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset, sizeof(live));
        if (live == 0) continue;
        ++alive;
        if (alive == 1) FMemory::Memcpy(&firstCustom2, bytes.GetData() + i * kLbGpuParticleStrideBytes + kLbGpuParticleCustom2Offset, sizeof(firstCustom2));
        for (auto offset = 0; offset < 64; offset += 4)
        {
            uint32 bits = 0;
            FMemory::Memcpy(&bits, bytes.GetData() + i * kLbGpuParticleStrideBytes + offset, sizeof(bits));
            if ((bits & 0x7f800000u) == 0x7f800000u)
            {
                report = TEXT("GPU readback contained a nonfinite live particle.");
                return false;
            }
        }
    }
    report = FString::Printf(TEXT("GpuRegisterInterpreter capacity=%d sampled=%d alive=%d nativeTextures=%d custom2=%.3f pixelCount=%u"),
        state->Capacity, sampleCount, alive, state->Textures.Num(), firstCustom2, state->PixelCount);
    return alive > 0;
}

bool ULiberaGpuEffectRuntime::VerifyGeneratedTextureFramebuffer(FString& report)
{
    if (!State || State->bFluid2D || GUsingNullRHI) return false;
    auto state = State;
    int32 colored = 0;
    int32 lit = 0;
    FColor sample = FColor::Black;
    bool resolved = false;
    int32 reason = 0;
    ENQUEUE_RENDER_COMMAND(LiberaGpuGeneratedFramebuffer)([state, &colored, &lit, &sample, &resolved, &reason](FRHICommandListImmediate& commandList)
    {
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer) { reason = 1; return; }
        const auto resourceOwner = consumer->Owner;
        if (!resourceOwner->ParticleBuffer()) { reason = 2; return; }
        if (state->Textures.Num() != 1) { reason = 100 + state->Textures.Num(); return; }
        if (!state->Textures[0].bGenerated) { reason = 3; return; }
        auto owner = state->Textures[0].GeneratedOwner;
        if (!owner) { reason = 4; return; }
        // The source plane's visibility is not this check's concern: GPU sprites sample textures through
        // their material, so a kernel-readable generated texture no longer replaces the automatic plane.
        if (!state->Textures[0].GetTexture()) { reason = 6; return; }
        resolved = true;
        FRHIGPUTextureReadback readback(TEXT("LiberaGpu.GeneratedFramebuffer"));
        FRDGBuilder graph(commandList);
        auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(128, 128),
            PF_R8G8B8A8, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource),
            TEXT("LiberaGpu.GeneratedFramebuffer"));
        AddClearRenderTargetPass(graph, target);
        auto draw = graph.AllocParameters<FLiberaGpuBillboardPassParameters>();
        draw->VS.ParticleData = graph.CreateSRV(LiberaGpuOwnParticles(graph, resourceOwner->ParticleBuffer(),
            resourceOwner->ParticleBase(), uint32(state->Capacity))); // #278
        // Orthographic, sized to the billboard: a size-1 particle at the origin covers ~40% of the target
        // whatever the host units (0.008 per unit only fitted centimetre-scaled sizes).
        const auto zoom = .8f / FMath::Max(state->Flow.Last().SizeScale, 1.e-3f);
        draw->VS.ViewProjection = FMatrix44f(FPlane4f(zoom, 0, 0, 0), FPlane4f(0, zoom, 0, 0),
            FPlane4f(0, 0, 0, 0), FPlane4f(0, 0, .5f, 1));
        draw->VS.PreViewTranslation = FVector3f::ZeroVector;
        draw->PS.BillboardTexture = state->Textures[0].GetTexture();
        draw->PS.TextureFlags = 3;
        draw->PS.BillboardSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
        draw->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
        AddLiberaGpuBillboardRasterPass(graph, draw, FIntRect(0, 0, 128, 128), state->Capacity, GMaxRHIFeatureLevel,
                                       TEXT("LiberaGpu.GeneratedConsumer"),
                                       LiberaGpuDiagnosticView(FVector3f(1, 0, 0), FVector3f(0, 1, 0), state->Flow.Last().SizeScale,
                                           FMatrix44f::Identity, &state->Flow.Last()),
                                       state->SpriteBuffer(graph, state->Flow.Last()),
                                       state->Flow.Last().bSpriteAnimation ? state->Flow.Last().SpritePartCount : 1,
                                       state->Flow.Last().bSpriteAnimation, consumer);
        AddEnqueueCopyPass(graph, &readback, target);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback)) return;
        if (!consumer->IsCurrent()) return;
        int32 pitch = 0;
        if (auto pixels = static_cast<const uint8*>(readback.Lock(pitch)))
            for (auto y = 0; y < 128; ++y)
                for (auto x = 0; x < 128; ++x)
                {
                    const auto* pixel = pixels + (y * pitch + x) * 4;
                    if (pixel[0] > 2 && pixel[0] > pixel[1] * 1.4f && pixel[1] > pixel[2]) ++colored;
                    if (pixel[0] > 2 || pixel[1] > 2 || pixel[2] > 2)
                    {
                        if (lit++ == 0) sample = FColor(pixel[0], pixel[1], pixel[2], pixel[3]);
                    }
                }
        readback.Unlock();
    });
    FlushRenderingCommands();
    report = FString::Printf(TEXT("Generated DyeOutput GPU texture: unresolved reason=%d, native binding=%d, consumer colored pixels=%d (lit %d, first %s, size scale %.4f, render packet %d bytes)"),
        reason, resolved, colored, lit, *sample.ToString(), state->Flow.Last().SizeScale, state->Flow.Last().RenderPacket.Num());
    return resolved && colored > 0;
}

bool ULiberaGpuEffectRuntime::VerifyFluid2DReadback(TArray<FLinearColor>& pixels, FString& report)
{
    pixels.Reset();
    if (!State || !State->bFluid2D || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active 2D fluid instance on a real SM5 GPU.");
        return false;
    }
    auto state = State;
    auto width = static_cast<int32>(state->FluidSettings.width);
    auto height = static_cast<int32>(state->FluidSettings.height);
    auto copied = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidReadback)(
        [state, width, height, &pixels, &copied](FRHICommandListImmediate& commandList)
        {
            if (!state->FluidOutput) return;
            FRHIGPUTextureReadback readback(TEXT("LiberaGpu.Fluid2DOutput"));
            FRDGBuilder graph(commandList);
            AddEnqueueCopyPass(graph, &readback,
                graph.RegisterExternalTexture(state->FluidOutput.GetReference()));
            graph.Execute();
            if (!WaitForLiberaGpuReadback(commandList, readback)) return;
            auto rowPitch = int32{};
            const auto* data = static_cast<const uint8*>(readback.Lock(rowPitch));
            if (!data) return;
            pixels.Reserve(width * height);
            for (auto y = 0; y < height; ++y)
            {
                auto row = reinterpret_cast<const FFloat16*>(data + y * rowPitch * 4 * sizeof(FFloat16));
                for (auto x = 0; x < width; ++x)
                {
                    const auto* rgba = row + x * 4;
                    pixels.Emplace(rgba[0].GetFloat(), rgba[1].GetFloat(),
                        rgba[2].GetFloat(), rgba[3].GetFloat());
                }
            }
            readback.Unlock();
            copied = true;
        });
    FlushRenderingCommands();
    if (!copied || pixels.Num() != width * height)
    {
        pixels.Reset();
        report = TEXT("The fluid output texture readback was unavailable.");
        return false;
    }
    auto nonzero = 0;
    for (const auto& pixel : pixels)
    {
        if (!FMath::IsFinite(pixel.R) || !FMath::IsFinite(pixel.G) ||
            !FMath::IsFinite(pixel.B) || !FMath::IsFinite(pixel.A))
        {
            pixels.Reset();
            report = TEXT("Fluid output contained a nonfinite RGBA16F texel.");
            return false;
        }
        if (pixel.R > 0.0001f || pixel.G > 0.0001f || pixel.B > 0.0001f || pixel.A > 0.0001f)
            ++nonzero;
    }
    report = FString::Printf(TEXT("Fluid2D RGBA16F readback: %dx%d, nonzero=%d"),
        width, height, nonzero);
    return true;
}

bool ULiberaGpuEffectRuntime::VerifyFluid2DSettings(uint32 width, uint32 height, uint32 pressureIterations)
{
    if (!State || !State->bFluid2D) return false;
    auto matches = false;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidSettingsProof)(
        [state, width, height, pressureIterations, &matches](FRHICommandListImmediate&)
        {
            matches = state->FluidSettings.width == width &&
                state->FluidSettings.height == height &&
                state->FluidSettings.pressureIterations == pressureIterations;
        });
    FlushRenderingCommands();
    return matches;
}

bool ULiberaGpuEffectRuntime::VerifyFluid2DPresentation(const FMatrix44f& localToWorld, bool visible)
{
    if (!State || !State->bFluid2D) return false;
    auto matches = false;
    auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluidPresentationProof)(
        [state, localToWorld, visible, &matches](FRHICommandListImmediate&)
        {
            matches = state->bFluidVisible == visible;
            // #144 stage 5: the presentation is relative to the instance origin; compare in the host world.
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    matches &= FMath::IsNearlyEqual(double(state->FluidLocalToWorld.M[row][column]) +
                        (column == 3 && row < 3 ? state->HostOrigin[row] : 0.0), double(localToWorld.M[row][column]), 1e-3);
        });
    FlushRenderingCommands();
    return matches;
}

bool ULiberaGpuEffectRuntime::ReadFluid3DForTest(TArray<FVector4f>& published, FIntVector& grid, FString& report)
{
    published.Reset();
    if (!State || !State->Volume || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active Fluid 3D instance on a real SM5 GPU.");
        return false;
    }
    auto state = State;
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

bool ULiberaGpuEffectRuntime::ReadFluid2DForTest(TArray<FVector4f>& velocity, TArray<FVector4f>& dye, FIntPoint& grid, FString& report)
{
    velocity.Reset();
    dye.Reset();
    if (!State || !State->bFluid2D || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active Fluid 2D instance on a real SM5 GPU.");
        return false;
    }
    auto state = State;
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
    report = FString::Printf(TEXT("Fluid2D readback: %dx%d, words %u, placement"), grid.X, grid.Y, State->FluidLastUniforms.worldFieldWordCount);
    for (const auto& row : State->FluidLastUniforms.placement)
        report += FString::Printf(TEXT(" (%g %g %g %g)"), row[0], row[1], row[2], row[3]);
    report += FString::Printf(TEXT(" grid.z %g simulated %.3f"), State->FluidLastUniforms.grid[2], State->FluidSimulationTime);
    return true;
}

bool ULiberaGpuEffectRuntime::VerifyFluid3DFramebuffer(int32& coveredPixels, float& orthographicDifference, FString& report,
    FVector2D* halves, const TCHAR* picture)
{
    auto shown = TArray<FLinearColor>{};
    auto sums = FVector2D::ZeroVector;
    coveredPixels = 0;
    orthographicDifference = 1;
    if (!State || !State->Volume || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        report = TEXT("No active Fluid 3D instance on a real SM5 GPU.");
        return false;
    }
    auto state = State;
    auto drawn = false;
    auto visible = false;
    ENQUEUE_RENDER_COMMAND(LiberaGpuFluid3DTestFramebuffer)([state, &coveredPixels, &orthographicDifference, &drawn, &visible, &sums, &shown](FRHICommandListImmediate& commandList)
    {
        auto* volume = state->Volume.Get();
        if (!volume || !volume->HasPublished()) return;
        visible = volume->bVisible;
        // A camera outside the box, looking at its centre (host units, Unreal Z up).
        const auto& settings = volume->Settings;
        const auto toHost = FMatrix44d(volume->DomainToHost);
        const auto host = [&toHost](double x, double y, double z)
        {
            return FVector(toHost.M[0][0] * x + toHost.M[0][1] * y + toHost.M[0][2] * z + toHost.M[0][3],
                toHost.M[1][0] * x + toHost.M[1][1] * y + toHost.M[1][2] * z + toHost.M[1][3],
                toHost.M[2][0] * x + toHost.M[2][1] * y + toHost.M[2][2] * z + toHost.M[2][3]);
        };
        const auto low = host(0, 0, 0);
        const auto high = host(settings.domainWidth, settings.domainHeight, settings.domainDepth);
        const auto centre = (low + high) * 0.5;
        const auto diagonal = FMath::Max((high - low).Size(), 1.e-3);
        const auto eye = centre + FVector(-1, -0.4, 0.35).GetSafeNormal() * diagonal * 1.8;
        const auto viewProjection = FMatrix(FLookAtMatrix(FVector::ZeroVector, centre - eye, FVector::UpVector)) *
            FMatrix(FReversedZPerspectiveMatrix(FMath::DegreesToRadians(30.0), 128.0, 128.0, diagonal * 0.05));
        FRHIGPUTextureReadback readback(TEXT("LiberaGpu.Fluid3DTestFramebuffer"));
        FRDGBuilder graph(commandList);
        auto target = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(128, 128), PF_R8G8B8A8,
            FClearValueBinding::Transparent, TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("LiberaGpu.Fluid3DTestTarget"));
        AddClearRenderTargetPass(graph, target, FLinearColor::Transparent);
        const auto toward = (eye - centre).GetSafeNormal();
        auto camera = FLiberaFluid3DScene{};
        camera.Forward = -toward;
        camera.Eye = eye;
        volume->AddVolumePass(graph, FMatrix44f(viewProjection), -eye, GMaxRHIFeatureLevel, target,
            FIntRect(0, 0, 128, 128), TEXT("LiberaGpu.Fluid3DTest"), 1.0f, camera);
        AddEnqueueCopyPass(graph, &readback, target);
        // An orthographic camera's rays are parallel: its picture is that of a perspective camera very far away.
        const auto farAway = diagonal * 1000.0;
        TUniquePtr<FRHIGPUTextureReadback> pictures[2];
        for (auto index = 0; index < 2; ++index)
        {
            const auto orthographic = index == 1;
            const auto from = centre + toward * (orthographic ? diagonal * 1.8 : farAway);
            const auto look = FMatrix(FLookAtMatrix(FVector::ZeroVector, centre - from, FVector::UpVector));
            const auto projection = orthographic
                ? FMatrix(FReversedZOrthoMatrix(diagonal * 0.6, diagonal * 0.6, 1.0 / (diagonal * 10.0), 0.0))
                : FMatrix(FReversedZPerspectiveMatrix(FMath::Atan(diagonal * 0.6 / farAway), 128.0, 128.0, diagonal * 0.05));
            auto picture = graph.CreateTexture(target->Desc, TEXT("LiberaGpu.Fluid3DTestCamera"));
            AddClearRenderTargetPass(graph, picture, FLinearColor::Transparent);
            camera.Eye = from;
            camera.bOrthographic = orthographic;
            volume->AddVolumePass(graph, FMatrix44f(look * projection), -from, GMaxRHIFeatureLevel, picture, FIntRect(0, 0, 128, 128),
                TEXT("LiberaGpu.Fluid3DTest"), 1.0f, camera);
            pictures[index] = MakeUnique<FRHIGPUTextureReadback>(TEXT("LiberaGpu.Fluid3DTestCamera"));
            AddEnqueueCopyPass(graph, pictures[index].Get(), picture);
        }
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, readback)) return;
        auto pitch = int32{};
        if (const auto* pixels = static_cast<const uint8*>(readback.Lock(pitch)))
        {
            drawn = true;
            for (auto y = 0; y < 128; ++y)
                for (auto x = 0; x < 128; ++x)
                {
                    const auto* pixel = pixels + (y * pitch + x) * 4;
                    if (pixel[0] > 2 || pixel[1] > 2 || pixel[2] > 2 || pixel[3] > 2) ++coveredPixels;
                    (x < 64 ? sums.X : sums.Y) += pixel[1] / 255.0;
                    shown.Add(FLinearColor(pixel[0] / 255.f, pixel[1] / 255.f, pixel[2] / 255.f));
                }
        }
        readback.Unlock();
        if (!WaitForLiberaGpuReadback(commandList, *pictures[0]) || !WaitForLiberaGpuReadback(commandList, *pictures[1])) return;
        int32 pitches[2]{};
        const uint8* images[2]{static_cast<const uint8*>(pictures[0]->Lock(pitches[0])), static_cast<const uint8*>(pictures[1]->Lock(pitches[1]))};
        if (images[0] && images[1])
        {
            // The mean difference over the pixels that either camera covers.
            auto sum = int64{};
            auto either = 0;
            for (auto y = 0; y < 128; ++y)
                for (auto x = 0; x < 128; ++x)
                {
                    const auto* a = images[0] + (y * pitches[0] + x) * 4;
                    const auto* b = images[1] + (y * pitches[1] + x) * 4;
                    if (a[3] <= 2 && b[3] <= 2) continue;
                    ++either;
                    for (auto channel = 0; channel < 4; ++channel) sum += FMath::Abs(int32(a[channel]) - int32(b[channel]));
                }
            if (either > 0) orthographicDifference = float(double(sum) / (either * 4.0 * 255.0));
        }
        pictures[0]->Unlock();
        pictures[1]->Unlock();
    });
    FlushRenderingCommands();
    if (halves) *halves = sums;
#if WITH_DEV_AUTOMATION_TESTS
    if (picture) LiberaTestCapture::Save(picture, 128, shown);
#endif
    report = FString::Printf(TEXT("Fluid3D volume framebuffer: drawn=%d visible=%d covered pixels=%d of 16384, orthographic against far perspective %.4f"),
        drawn, visible, coveredPixels, orthographicDifference);
    return drawn && visible;
}
#endif
