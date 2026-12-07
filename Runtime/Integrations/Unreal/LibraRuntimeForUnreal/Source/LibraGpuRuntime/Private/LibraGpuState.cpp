// FLibraGpuState: render views, sprite timelines, Fluid 2D dispatch and inactive recording; particle resources and leases.
#include "LibraGpuState.h"

FRHITexture* FLibraGpuRenderTexture::GetTexture() const
{
    if (bBuiltinWhite) return GWhiteTexture ? GWhiteTexture->TextureRHI.GetReference() : nullptr;
    if (bGenerated)
    {
        const auto& producer = GeneratedOwner;
        if (!producer) return nullptr;
        const auto& output = bGeneratedFields ? producer->FluidFieldOutput : bGeneratedStraight ? producer->FluidColorOutput : producer->FluidOutput;
        return output ? output->GetRHI() : nullptr;
    }
    return Reference.GetReference();
}

void RetireRecordedParticleBuffers(TArray<TRefCountPtr<FRDGPooledBuffer>> buffers,
    TArray<FGPUFenceRHIRef> consumers, liberafx::gpu::VerificationHostFrame::Frame host,
    std::shared_ptr<void> physicalBudget, std::shared_ptr<void> materialLifetime)
{
    if (physicalBudget || materialLifetime)
    {
        // Continuous private Ribbon path: bounded, asynchronous whole-cohort
        // retirement. No per-generation GPU flush, sleep or render-thread wait.
        LibraGpuPrivate::enqueueRetirement(MoveTemp(buffers),MoveTemp(consumers),
            std::move(host),std::move(physicalBudget),std::move(materialLifetime));
        return;
    }
    auto retire = [buffers = MoveTemp(buffers), consumers = MoveTemp(consumers), host = std::move(host),
        physicalBudget=std::move(physicalBudget)](FRHICommandListImmediate& commands) mutable
    {
        const auto fence = RHICreateGPUFence(TEXT("LibraGpu.LastRecordedConsumer"));
        if (fence)
        {
            commands.WriteGPUFence(fence);
            commands.SubmitCommandsAndFlushGPU();
            commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            const auto deadline = FPlatformTime::Seconds() + 5.0;
            const auto completed = [&]()
            {
                if (!fence->Poll()) return false;
                for (const auto& consumer : consumers)
                {
                    if (!consumer || !consumer->Poll()) return false;
                }
                return true;
            };
            while (!completed() && FPlatformTime::Seconds() < deadline)
            {
                FPlatformProcess::SleepNoStats(0.001f);
            }
            if (completed())
            {
                buffers.Reset(); // GPU completion, not RHI-thread flush alone.
                host.reset(); // Same cohort's immutable portable CPU state.
                physicalBudget.reset(); // Admission returns ONLY after final GPU completion.
                return;
            }
        }
        // No callback into an expired State/module owner. Intentionally retain
        // failed retirements until process teardown, never recycle them.
        static auto* quarantine = new TArray<TArray<TRefCountPtr<FRDGPooledBuffer>>>();
        static auto* quarantinedFences = new TArray<TArray<FGPUFenceRHIRef>>();
        static auto* quarantinedHosts = new TArray<liberafx::gpu::VerificationHostFrame::Frame>();
        static auto* quarantinedBudgets = new TArray<std::shared_ptr<void>>();
        quarantine->Add(MoveTemp(buffers));
        quarantinedFences->Add(MoveTemp(consumers));
        quarantinedHosts->Add(std::move(host));
        quarantinedBudgets->Add(std::move(physicalBudget));
        UE_LOG(LogTemp, Error, TEXT("Libra GPU private retirement fence failed/timed out; buffers quarantined."));
    };
    // Never block from an RDG pass destructor: its parallel command list may
    // still need the current render command to finish before submission.
    // ENQUEUE_RENDER_COMMAND can execute inline when already on RT.
    FFunctionGraphTask::CreateAndDispatchWhenReady(
        [retire = MoveTemp(retire)]() mutable
        {
            retire(FRHICommandListExecutor::GetImmediateCommandList());
        }, TStatId(), nullptr, ENamedThreads::GetRenderThread());
}

FLibraGpuParticleResources::~FLibraGpuParticleResources()
{
    RetirePhysical(); // Must NOT revoke the shared scope.
    if (ParticleReceipt || bStrictRetirement)
    {
        auto retired = TArray<TRefCountPtr<FRDGPooledBuffer>>{
            MoveTemp(Particles), MoveTemp(CustomData), MoveTemp(Registers),
            MoveTemp(ExecutionTrace), MoveTemp(IdentityIds), MoveTemp(ExpectedBirths), MoveTemp(ParticleReceipt),
            MoveTemp(FrameSelector)};
        retired.Append(MoveTemp(RecordedPrograms));
        RetireRecordedParticleBuffers(MoveTemp(retired), MoveTemp(ConsumerFences), std::move(VerificationHost),
            std::move(PhysicalBudget),std::move(MaterialLifetime));
    }
}

auto FLibraGpuParticleResources::RegisterConsumer(const FGPUFenceRHIRef& fence) const -> bool
{
    const auto lock = std::lock_guard<std::mutex>(ConsumerMutex);
    ConsumerFences.RemoveAll([](const FGPUFenceRHIRef& completed)
    {
        return completed && completed->Poll();
    });
    if (ConsumerFences.Num() >= 1024)
    {
        UE_LOG(LogTemp, Error, TEXT("Libra GPU selected consumer fence budget exhausted; draw rejected."));
        return false;
    }
    // A missing/unwritten fence deliberately prevents retirement.
    ConsumerFences.Add(fence);
    return bool(fence);
}

auto FLibraGpuParticleConsumerLease::CanSubmit() const -> bool
{
    if (Selector != 0)
    {
        return IsCurrent() && IsImmutable() && SelectedTicket.isCurrent();
    }
    // GT may already be scheduling N+1 while RT records frame N. A normal
    // mutable draw is NOT an immutable generation lease: revision changes
    // cannot drop it. Terminal stop/physical close still prevents new work.
    return !Owner->bWriteSealed && !Owner->ParticleReceipt && !Owner->SourceTicket.origin &&
        Ticket.origin && Ticket.origin->value() != 0 &&
        ScopeTicket.origin == Owner->ScopeEpoch && ScopeTicket.origin && ScopeTicket.origin->value() != 0;
}

FLibraGpuRenderView FLibraGpuState::RenderView(const FSceneView& view, const FLibraGpuFlowStep& step) const
{
    FLibraGpuRenderView render;
    render.Step = &step;
    render.View = LibraGpuRenderViewMatrix(view.ViewMatrices.GetInvViewMatrix(), view.ViewMatrices.GetViewOrigin(),
        bHasRenderBasis ? &RenderBasis : nullptr);
    render.Draw = EffectToHost.Inverse() * DrawTransform;
    render.EffectToHost = EffectToHost;
    render.UnitsPerMetre = UnitsPerMetre;
    render.SizeScale = step.SizeScale;
    render.Time = view.Family ? float(view.Family->Time.GetWorldTimeSeconds()) : 0.0f;
    return render;
}

FRDGBufferRef FLibraGpuState::SpriteBuffer(FRDGBuilder &graph, const FLibraGpuFlowStep &step)
{
    if (!step.bSpriteAnimation || step.SpriteValues.IsEmpty())
    {
        return nullptr;
    }
    auto &stored = SpriteBuffers.FindOrAdd(step.Id);
    if (!stored)
    {
        auto data = CreateStructuredBuffer(graph, TEXT("LibraGpu.SpriteTimeline"), 16, step.SpriteValues.Num() / 4,
                                           step.SpriteValues.GetData(), step.SpriteValues.Num() * sizeof(float));
        stored = graph.ConvertToExternalBuffer(data);
    }
    return graph.RegisterExternalBuffer(stored);
}

void FLibraGpuState::DispatchFluid(FRHICommandListImmediate& commandList, double delta)
{
    using namespace liberafx::gpu;
    auto frame = Fluid2DFrame{};

    if (!makeFluid2DFrame(FluidSettings, delta, frame)) return;
    FluidDiscardedDelta += frame.discardedDelta;
    FRDGBuilder graph(commandList);
    auto fields = TArray<FRDGBufferRef>{};
    auto output = FRDGTextureRef{};
    auto firstUse = FluidFields.Num() != 7 || !FluidFields.IsValidIndex(0) || !FluidFields[0];
    if (firstUse)
    {
        FluidFields.SetNum(7);
        fields.SetNum(7);
        const auto cellCount = FluidSettings.width * FluidSettings.height;
        for (auto index = 0; index < FluidFields.Num(); ++index)
        {
            fields[index] = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(
                sizeof(FVector4f), cellCount), *FString::Printf(TEXT("LibraFluid.Field%d"), index));
            AddClearUAVPass(graph, graph.CreateUAV(fields[index]), 0);
            FluidFields[index] = graph.ConvertToExternalBuffer(fields[index]);
        }
        auto textureDescription = FRDGTextureDesc::Create2D(
            FIntPoint(FluidSettings.width, FluidSettings.height), PF_FloatRGBA,
            FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource);
        output = graph.CreateTexture(textureDescription, TEXT("LibraFluid.DyeOutput"));
        AddClearUAVPass(graph, graph.CreateUAV(output), FLinearColor::Transparent);
    }
    else
    {
        fields.SetNum(7);
        for (auto index = 0; index < fields.Num(); ++index)
            fields[index] = graph.RegisterExternalBuffer(FluidFields[index]);
        if (FluidOutput) output = graph.RegisterExternalTexture(FluidOutput.GetReference());
    }
    if (!output)
    {
        auto textureDescription = FRDGTextureDesc::Create2D(
            FIntPoint(FluidSettings.width, FluidSettings.height), PF_FloatRGBA,
            FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource);
        output = graph.CreateTexture(textureDescription, TEXT("LibraFluid.DyeOutput"));
        AddClearUAVPass(graph, graph.CreateUAV(output), FLinearColor::Transparent);
    }
    auto fieldOutput = FluidFieldOutput ? graph.RegisterExternalTexture(FluidFieldOutput.GetReference()) :
        graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(FluidSettings.width, FluidSettings.height),
            PF_A32B32G32R32F, FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource), TEXT("LibraFluid.FieldOutput"));
    auto colorOutput = FluidColorOutput ? graph.RegisterExternalTexture(FluidColorOutput.GetReference()) :
        graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(FluidSettings.width, FluidSettings.height),
            PF_FloatRGBA, FClearValueBinding::Transparent, TexCreate_UAV | TexCreate_ShaderResource), TEXT("LibraFluid.ColorOutput"));
    if (!FluidFieldOutput) AddClearUAVPass(graph, graph.CreateUAV(fieldOutput), FLinearColor::Transparent);
    if (!FluidColorOutput) AddClearUAVPass(graph, graph.CreateUAV(colorOutput), FLinearColor::Transparent);

    auto plan = Fluid2DPlan{};
    if (!makeFluid2DPlan(FluidSettings, plan)) return;
    TShaderMapRef<FLibraFluidClearCS> clearShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidAdvectVelocityCS> advectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidApplyForcesCS> applyForcesShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidDivergenceCS> divergenceShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidJacobiCS> jacobiShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidProjectVelocityCS> projectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidAdvectDyeCS> advectDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidPublishCS> publishShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidRenderDyeCS> renderDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidInitializeWaterCS> initializeWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidShallowWaterCS> shallowWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidRenderFieldsCS> renderFieldsShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLibraFluidRenderColorCS> renderColorShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    if (firstUse && (FluidSettings.model == 1 || FluidSettings.model == 2))
    {
        const auto uniforms = makeFluid2DUniforms(FluidSettings, 0);
        const auto initialize = Fluid2DDispatch{Fluid2DPass::InitializeWater, Fluid2DField::None,
            Fluid2DField::None, Fluid2DField::Dye};
        AddLibraFluidComputePass(graph, initializeWaterShader, initialize, uniforms, fields, output,
            FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitializeWater"));
        const auto render = Fluid2DDispatch{Fluid2DPass::RenderDye, Fluid2DField::Dye};
        AddLibraFluidComputePass(graph, renderDyeShader, render, uniforms, fields, output,
            FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialWaterOutput"));
        const auto raw = Fluid2DDispatch{Fluid2DPass::RenderFields, Fluid2DField::Velocity, Fluid2DField::Dye};
        AddLibraFluidComputePass(graph, renderFieldsShader, raw, uniforms, fields, fieldOutput,
            FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialFields"));
        const auto color = Fluid2DDispatch{Fluid2DPass::RenderColor, Fluid2DField::Dye};
        AddLibraFluidComputePass(graph, renderColorShader, color, uniforms, fields, colorOutput,
            FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.InitialColor"));
    }
    for (auto substep = uint32{0}; substep < frame.substeps; ++substep)
    {
        auto uniforms = makeFluid2DUniforms(FluidSettings, frame.stepDelta, FluidSimulationTime);
        FluidSimulationTime += frame.stepDelta;
        for (auto index = uint32{0}; index < plan.count; ++index)
        {
            const auto& dispatch = plan.passes[index];
            switch (dispatch.pass)
            {
            case Fluid2DPass::Clear:
                AddLibraFluidComputePass(graph, clearShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Clear"));
                break;
            case Fluid2DPass::AdvectVelocity:
                AddLibraFluidComputePass(graph, advectVelocityShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.AdvectVelocity"));
                break;
            case Fluid2DPass::ApplyForces:
                AddLibraFluidComputePass(graph, applyForcesShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ApplyForces"));
                break;
            case Fluid2DPass::Divergence:
                AddLibraFluidComputePass(graph, divergenceShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Divergence"));
                break;
            case Fluid2DPass::Jacobi:
                AddLibraFluidComputePass(graph, jacobiShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Jacobi"));
                break;
            case Fluid2DPass::ProjectVelocity:
                AddLibraFluidComputePass(graph, projectVelocityShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ProjectVelocity"));
                break;
            case Fluid2DPass::AdvectDye:
                AddLibraFluidComputePass(graph, advectDyeShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.AdvectDye"));
                break;
            case Fluid2DPass::Publish:
                AddLibraFluidComputePass(graph, publishShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.Publish"));
                break;
            case Fluid2DPass::RenderDye:
                AddLibraFluidComputePass(graph, renderDyeShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderDye"));
                break;
            case Fluid2DPass::ShallowWater:
                AddLibraFluidComputePass(graph, shallowWaterShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.ShallowWater"));
                break;
            case Fluid2DPass::InitializeWater:
                break;
            case Fluid2DPass::RenderFields:
                AddLibraFluidComputePass(graph, renderFieldsShader, dispatch, uniforms, fields, fieldOutput,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderFields"));
                break;
            case Fluid2DPass::RenderColor:
                AddLibraFluidComputePass(graph, renderColorShader, dispatch, uniforms, fields, colorOutput,
                    FluidSettings.width, FluidSettings.height, TEXT("LibraFluid.RenderColor"));
                break;
            }
        }
    }
    for (auto index = 0; index < FluidFields.Num(); ++index)
        FluidFields[index] = graph.ConvertToExternalBuffer(fields[index]);
    FluidOutput = graph.ConvertToExternalTexture(output);
    FluidFieldOutput = graph.ConvertToExternalTexture(fieldOutput);
    FluidColorOutput = graph.ConvertToExternalTexture(colorOutput);
    graph.SetTextureAccessFinal(output, ERHIAccess::SRVMask);
    graph.SetTextureAccessFinal(fieldOutput, ERHIAccess::SRVMask);
    graph.SetTextureAccessFinal(colorOutput, ERHIAccess::SRVMask);
    graph.Execute();
}

void FLibraGpuState::Dispatch(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame)
{
    if (bFluid2D)
    {
        DispatchFluid(commandList, frame.Delta);
        return;
    }
    if (Volume)
    {
        Volume->Dispatch(commandList, frame.Delta, frame.WorldFields.Get(), FieldReadback.Get(), *ProfileName);
        return;
    }
    DispatchParticles(commandList, frame, ParticleResources);
}

auto FLibraGpuState::RecordInactiveFrame(FRHICommandListImmediate& commandList, const FLibraGpuFrame& frame, FString& error,
    TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe> sourceOverride,
    liberafx::gpu::VerificationHostFrame::Frame preparedHost,
    std::shared_ptr<void> physicalBudget)
    -> TSharedPtr<FLibraGpuParticleResources, ESPMode::ThreadSafe>
{
    error.Reset();
    if (!IsInRenderingThread())
    {
        error = TEXT("Inactive particle recording requires the render thread.");
        return nullptr; // Do not read the mutable selected owner on GT.
    }
    const auto source = sourceOverride ? sourceOverride.ToSharedRef() : ParticleResources;
    if (source->ScopeEpoch != ScopeEpoch ||
        !liberafx::gpu::captureGeneration(ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(source->Epoch).isCurrent() ||
        (source->bWriteSealed && !source->ParticleReceipt) ||
        (source->SourceTicket.origin && source->SourceTicket.origin != ScopeEpoch) ||
        (source->SourceTicket.origin && !source->SourceTicket.isCurrent()) ||
        bFluid2D || Volume || Capacity <= 0 || Capacity > 4096 || !source->Particles || !source->CustomData || !source->Registers ||
        Programs.Num() != Kernels.Num() || Programs.IsEmpty() ||
        frame.SpawnStart > uint32(Capacity) || frame.SpawnCount > uint32(Capacity) ||
        (frame.SpawnStart == uint32(Capacity) && frame.SpawnCount != 0) ||
        !FMath::IsFinite(frame.Delta) || frame.Delta < 0 ||
        !FMath::IsFinite(frame.Time) || frame.Time < 0)
    {
        error = TEXT("Inactive particle recording requires initialized storage and valid frame inputs.");
        return nullptr;
    }
    const auto customCount = FMath::Max(uint64(1), uint64(Capacity) * CustomFloatStride);
    const auto registerCount = FMath::Max(uint64(1), uint64(Capacity) * MaximumRegisters);
    constexpr auto maxBytes = 128ull * 1024 * 1024;
    // This is a per-pair buffer bound, not an engine-wide memory budget.
    if (customCount > maxBytes / 4 || registerCount > maxBytes / 16 ||
        uint64(Capacity) * 80 + customCount * 4 + registerCount * 16 +
            (uint64(Capacity) + 1) * 8 + uint64(Capacity) * 12 + 84 > maxBytes)
    {
        error = TEXT("Active and inactive particle buffers exceed the 256 MiB per-pair bound.");
        return nullptr;
    }
    const auto sourceLease = FLibraGpuParticleConsumerLease(source);
    const auto pending = MakeShared<FLibraGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch, sourceLease.ScopeTicket);
    pending->VerificationHost = std::move(preparedHost);
    pending->PhysicalBudget=std::move(physicalBudget);
    pending->MaterialLifetime=source->MaterialLifetime;
    pending->RecordedNonce = liberafx::gpu::allocateRecordedNonce();
    pending->RecordedScope = source->ParticleReceipt ? source->RecordedScope : pending->RecordedNonce;
    pending->RecordedSourceSelector = source->ParticleReceipt ?
        (((source->RecordedSourceSelector >> 1u) + 1u) << 1u) | ((source->RecordedSourceSelector & 1u) ^ 1u) : 2u;
    if (pending->RecordedNonce == 0 || (pending->RecordedSourceSelector >> 1u) == 0x7fffffffu)
    {
        error = TEXT("Private receipt scope/generation exhausted.");
        return nullptr;
    }
    if (!sourceLease.IsCurrent() ||
        !DispatchParticles(commandList, frame, pending, &sourceLease.Owner.Get()) ||
        !sourceLease.IsCurrent())
    {
        error = TEXT("Inactive particle recording aborted because its source scope or physical payload was revoked.");
        return nullptr;
    }
    pending->bWriteSealed = true; // Producer recorded, NOT a GPU completion receipt.
    return pending;
}
