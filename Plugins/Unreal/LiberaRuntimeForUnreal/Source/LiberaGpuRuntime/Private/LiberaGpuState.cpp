// FLiberaGpuState: render views, sprite timelines, Fluid 2D dispatch and inactive recording; particle resources and leases.
#include "LiberaGpuState.h"
#include "Render/LiberaRenderViewTokens.h"

using liberafx::gpu::kLbGpuParticleStrideBytes;

FRHITexture* FLiberaGpuRenderTexture::GetTexture() const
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
        LiberaGpuPrivate::enqueueRetirement(MoveTemp(buffers),MoveTemp(consumers),
            std::move(host),std::move(physicalBudget),std::move(materialLifetime));
        return;
    }
    auto retire = [buffers = MoveTemp(buffers), consumers = MoveTemp(consumers), host = std::move(host),
        physicalBudget=std::move(physicalBudget)](FRHICommandListImmediate& commands) mutable
    {
        const auto fence = RHICreateGPUFence(TEXT("LiberaGpu.LastRecordedConsumer"));
        if (fence)
        {
            commands.WriteGPUFence(fence);
            commands.SubmitAndBlockUntilGPUIdle();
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
        UE_LOG(LogTemp, Error, TEXT("Libera GPU private retirement fence failed/timed out; buffers quarantined."));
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

FLiberaGpuParticleResources::~FLiberaGpuParticleResources()
{
    LiberaGpuCountParticleResources(-1);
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

auto FLiberaGpuParticleResources::RegisterConsumer(const FGPUFenceRHIRef& fence) const -> bool
{
    const auto lock = std::lock_guard<std::mutex>(ConsumerMutex);
    ConsumerFences.RemoveAll([](const FGPUFenceRHIRef& completed)
    {
        return completed && completed->Poll();
    });
    if (ConsumerFences.Num() >= 1024)
    {
        UE_LOG(LogTemp, Error, TEXT("Libera GPU selected consumer fence budget exhausted; draw rejected."));
        return false;
    }
    // A missing/unwritten fence deliberately prevents retirement.
    ConsumerFences.Add(fence);
    return bool(fence);
}

auto FLiberaGpuParticleConsumerLease::CanSubmit() const -> bool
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

FLiberaGpuRenderView FLiberaGpuState::RenderView(const FSceneView& view, const FLiberaGpuFlowStep& step) const
{
    // #128: a stereo eye faces the centre of its pair unless Libera.RenderViews.StereoFacing is 1.
    auto inverseView = FMatrix{};
    auto origin = FVector{};
    LiberaRenderViews::FacingCamera(view, inverseView, origin);
    return RenderView(inverseView, origin,
        view.Family ? float(view.Family->Time.GetWorldTimeSeconds()) : 0.0f, step,
        LiberaHostProjection(view.ViewMatrices.GetViewToClip(), view.NearClippingDistance));
}

FLiberaGpuRenderView FLiberaGpuState::RenderView(const FMatrix& inverseView, const FVector& origin, float time,
    const FLiberaGpuFlowStep& step, const FVector4d& hostProjection) const
{
    FLiberaGpuRenderView render;
    render.Step = &step;
    render.View = LiberaGpuRenderViewMatrix(inverseView, origin, bHasRenderBasis ? &RenderBasis : nullptr, &EffectOrigin);
    render.Draw = EffectToHost.Inverse() * DrawTransform;
    render.EffectToHost = EffectToHost;
    render.HostOrigin = HostOrigin;
    render.UnitsPerMetre = UnitsPerMetre;
    render.SizeScale = step.SizeScale;
    render.Time = time;
    render.QualityTier = QualityTier;
    render.Finish = Finish;
    render.Projection = LiberaGpuRenderProjection(hostProjection, bHasRenderBasis ? &RenderBasis : nullptr, UnitsPerMetre);
    return render;
}

FRDGBufferRef FLiberaGpuState::SpriteBuffer(FRDGBuilder &graph, const FLiberaGpuFlowStep &step)
{
    if (!step.bSpriteAnimation || step.SpriteValues.IsEmpty())
    {
        return nullptr;
    }
    auto &stored = SpriteBuffers.FindOrAdd(step.Id);
    if (!stored)
    {
        auto data = CreateStructuredBuffer(graph, TEXT("LiberaGpu.SpriteTimeline"), 16, step.SpriteValues.Num() / 4,
                                           step.SpriteValues.GetData(), step.SpriteValues.Num() * sizeof(float));
        stored = graph.ConvertToExternalBuffer(data);
    }
    return graph.RegisterExternalBuffer(stored);
}

FMatrix44f FLiberaGpuState::FluidDomainToHost() const
{
    auto matrix = FluidLocalToWorld;
    if (FluidSettings.model == 2)
        for (auto row = 0; row < 4; ++row) Swap(matrix.M[row][1], matrix.M[row][2]);
    return matrix;
}

void FLiberaGpuState::RestartFluid(FRHICommandListImmediate& commands)
{
    bFluidStarted = false;
    FluidSimulationTime = 0;
    FluidServed = 0;
    if (Volume)
    {
        Volume->Started = false;
        Volume->Time = 0;
        Volume->SurfaceEvents.Stop(commands);
    }
    if (FluidField) FluidField->ForgetGrid();
    if (FieldReadback) FieldReadback->Forget(); // the points of a Fluid 3D
}

void FLiberaGpuState::DispatchFluid(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& gpuFrame)
{
    using namespace liberafx::gpu;
    auto frame = Fluid2DFrame{};

    if (!makeFluid2DFrame(FluidSettings, gpuFrame.Delta, frame)) return;
    const auto readers = FluidField ? FluidField->Readers.load() : 0u;
    updateFluidServed(readers, FluidField && FluidField->bLost, FluidServed);
    if (FluidField) FluidField->bLost = false;
    if (fluid2DStandsStill(FluidSettings, readers, FluidServed))
    {
        if (FluidField) FluidField->BeginStep(); // takes the read-back when it is there
        return;
    }
    FluidDiscardedDelta += frame.discardedDelta;
    if (FluidFields.Num() != 7 || !FluidFields.IsValidIndex(0) || !FluidFields[0])
    {
        // #123: the grids and outputs come from the pool (an idle set after Prewarm or a previous play).
        if (bFluidDropped) return;
        auto acquired = FluidGridAcquire{};
        FluidGrid = AcquireLiberaFluidGrid(fluidGridKey(FluidSettings), acquired);
        if (!FluidGrid)
        {
            bFluidDropped = true;
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: a Fluid 2D (%ux%u) did not start: %s."), FluidSettings.width, FluidSettings.height,
                acquired == FluidGridAcquire::Dropped ? TEXT("the fluid memory cap (fluidMemoryMiB) is full")
                    : TEXT("its grid could not be allocated"));
            return;
        }
        FluidFields = FluidGrid->Grid.Fields;
        FluidOutput = FluidGrid->Grid.Outputs[0];
        FluidFieldOutput = FluidGrid->Grid.Outputs[1];
        FluidColorOutput = FluidGrid->Grid.Outputs[2];
        bFluidStarted = false;
    }
    const auto firstUse = !bFluidStarted;
    bFluidStarted = true;
    FRDGBuilder graph(commandList);
    auto fields = TArray<FRDGBufferRef>{};
    fields.SetNum(7);
    for (auto index = 0; index < fields.Num(); ++index)
    {
        fields[index] = graph.RegisterExternalBuffer(FluidFields[index]);
        if (firstUse) AddClearUAVPass(graph, graph.CreateUAV(fields[index]), 0);
    }
    auto output = graph.RegisterExternalTexture(FluidOutput.GetReference());
    auto fieldOutput = graph.RegisterExternalTexture(FluidFieldOutput.GetReference());
    auto colorOutput = graph.RegisterExternalTexture(FluidColorOutput.GetReference());
    if (firstUse)
    {
        AddClearUAVPass(graph, graph.CreateUAV(output), FLinearColor::Transparent);
        AddClearUAVPass(graph, graph.CreateUAV(fieldOutput), FLinearColor::Transparent);
        AddClearUAVPass(graph, graph.CreateUAV(colorOutput), FLinearColor::Transparent);
    }

    auto plan = Fluid2DPlan{};
    if (!makeFluid2DPlan(FluidSettings, plan)) return;
    // Pushed by: the packed World Fields, and the domain placement in effect space
    // (domain metres -> surface units -> Unreal world -> effect).
    const auto* worldWords = gpuFrame.WorldFields.Get();
    auto wordCount = 0u;
    const auto worldFields = AddLiberaGpuWorldFieldWords(graph, FluidSettings.pushedBy >= 0 ? worldWords : nullptr, 0, FluidSettings.inLoop != 0,
        TEXT("LiberaFluid.WorldFields"), wordCount);
    if (FluidField) FluidField->BeginGrid(graph);
    auto domainToEffect = FMatrix44f::Identity;
    {
        auto scale = FMatrix44f::Identity;
        scale.M[0][0] = scale.M[1][1] = scale.M[2][2] = FluidSizeScale;
        domainToEffect = FluidEffectToHost.Inverse() * FluidDomainToHost() * scale;
    }
    double domainToEffectColumns[16];
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) domainToEffectColumns[column * 4 + row] = domainToEffect.M[row][column];
    const auto placeDomain = [&](Fluid2DUniforms& uniforms)
    {
        uniforms.worldFieldWordCount = wordCount;
        setFluid2DDomainToEffect(uniforms, domainToEffectColumns);
    };
    TShaderMapRef<FLiberaFluidClearCS> clearShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidAdvectVelocityCS> advectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidApplyForcesCS> applyForcesShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidDivergenceCS> divergenceShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidJacobiCS> jacobiShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidProjectVelocityCS> projectVelocityShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidAdvectDyeCS> advectDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidPublishCS> publishShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidRenderDyeCS> renderDyeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidInitializeWaterCS> initializeWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidShallowWaterCS> shallowWaterShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidRenderFieldsCS> renderFieldsShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FLiberaFluidRenderColorCS> renderColorShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    if (firstUse && (FluidSettings.model == 1 || FluidSettings.model == 2))
    {
        const auto uniforms = makeFluid2DUniforms(FluidSettings, 0);
        const auto initialize = Fluid2DDispatch{Fluid2DPass::InitializeWater, Fluid2DField::None,
            Fluid2DField::None, Fluid2DField::Dye};
        AddLiberaFluidComputePass(graph, initializeWaterShader, initialize, uniforms, fields, output,
            FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.InitializeWater"), worldFields);
        const auto render = Fluid2DDispatch{Fluid2DPass::RenderDye, Fluid2DField::Dye};
        AddLiberaFluidComputePass(graph, renderDyeShader, render, uniforms, fields, output,
            FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.InitialWaterOutput"), worldFields);
        const auto raw = Fluid2DDispatch{Fluid2DPass::RenderFields, Fluid2DField::Velocity, Fluid2DField::Dye};
        AddLiberaFluidComputePass(graph, renderFieldsShader, raw, uniforms, fields, fieldOutput,
            FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.InitialFields"), worldFields);
        const auto color = Fluid2DDispatch{Fluid2DPass::RenderColor, Fluid2DField::Dye};
        AddLiberaFluidComputePass(graph, renderColorShader, color, uniforms, fields, colorOutput,
            FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.InitialColor"), worldFields);
    }
    for (auto substep = uint32{0}; substep < frame.substeps; ++substep)
    {
        auto uniforms = makeFluid2DUniforms(FluidSettings, frame.stepDelta, FluidSimulationTime);
        placeDomain(uniforms);
        FluidLastUniforms = uniforms;
        FluidSimulationTime += frame.stepDelta;
        for (auto index = uint32{0}; index < plan.count; ++index)
        {
            const auto& dispatch = plan.passes[index];
            switch (dispatch.pass)
            {
            case Fluid2DPass::Clear:
                AddLiberaFluidComputePass(graph, clearShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.Clear"), worldFields);
                break;
            case Fluid2DPass::AdvectVelocity:
                AddLiberaFluidComputePass(graph, advectVelocityShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.AdvectVelocity"), worldFields);
                break;
            case Fluid2DPass::ApplyForces:
                AddLiberaFluidComputePass(graph, applyForcesShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.ApplyForces"), worldFields);
                break;
            case Fluid2DPass::Divergence:
                AddLiberaFluidComputePass(graph, divergenceShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.Divergence"), worldFields);
                break;
            case Fluid2DPass::Jacobi:
                AddLiberaFluidComputePass(graph, jacobiShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.Jacobi"), worldFields);
                break;
            case Fluid2DPass::ProjectVelocity:
                AddLiberaFluidComputePass(graph, projectVelocityShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.ProjectVelocity"), worldFields);
                break;
            case Fluid2DPass::AdvectDye:
                AddLiberaFluidComputePass(graph, advectDyeShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.AdvectDye"), worldFields);
                break;
            case Fluid2DPass::MoveWater:
                AddLiberaFluidComputePass(graph, TShaderMapRef<FLiberaFluidMoveWaterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), dispatch, uniforms,
                    fields, output, FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.MoveWater"), worldFields);
                break;
            case Fluid2DPass::WaterNormal:
                AddLiberaFluidComputePass(graph, TShaderMapRef<FLiberaFluidWaterNormalCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), dispatch, uniforms,
                    fields, output, FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.WaterNormal"), worldFields);
                break;
            case Fluid2DPass::SharpenWater:
                AddLiberaFluidComputePass(graph, TShaderMapRef<FLiberaFluidSharpenWaterCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), dispatch, uniforms,
                    fields, output, FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.SharpenWater"), worldFields);
                break;
            case Fluid2DPass::Publish:
                AddLiberaFluidComputePass(graph, publishShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.Publish"), worldFields);
                break;
            case Fluid2DPass::RenderDye:
                AddLiberaFluidComputePass(graph, renderDyeShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.RenderDye"), worldFields);
                break;
            case Fluid2DPass::ShallowWater:
                AddLiberaFluidComputePass(graph, shallowWaterShader, dispatch, uniforms, fields, output,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.ShallowWater"), worldFields);
                break;
            case Fluid2DPass::InitializeWater:
                break;
            case Fluid2DPass::FlowMap:
                AddLiberaFluidComputePass(graph, TShaderMapRef<FLiberaFluidFlowMapCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), dispatch, uniforms,
                    fields, output, FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.FlowMap"), worldFields, FluidTexture.GetReference());
                break;
            case Fluid2DPass::RenderFields:
                AddLiberaFluidComputePass(graph, renderFieldsShader, dispatch, uniforms, fields, fieldOutput,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.RenderFields"), worldFields);
                break;
            case Fluid2DPass::RenderColor:
                AddLiberaFluidComputePass(graph, renderColorShader, dispatch, uniforms, fields, colorOutput,
                    FluidSettings.width, FluidSettings.height, TEXT("LiberaFluid.RenderColor"), worldFields);
                break;
            }
        }
    }
    // Fluid Field (field-kinds.md §7.1): the coarse grid into the Divergence scratch, for its readers.
    // That of the CPU first: its copy is queued before the GPU's is written over it.
    const auto free = FluidField ? FluidField->BeginStep() : -1;
    if (FluidField && (free >= 0 || FluidField->ReadByGpu()))
    {
        auto uniforms = makeFluid2DUniforms(FluidSettings, 0, FluidSimulationTime);
        placeDomain(uniforms);
        auto matrix = std::array<double, 16>{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = domainToEffect.M[row][column];
        const auto cells = fields[int32(Fluid2DField::Divergence)];
        if (free >= 0)
        {
            TShaderMapRef<FLiberaFluidFieldGridCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
            AddLiberaFluidComputePass(graph, shader, kLbFluid2DFieldGridDispatch, uniforms, fields, output,
                FluidField->Source.Dims.X, FluidField->Source.Dims.Y, TEXT("LiberaFluid.FieldGrid"), worldFields);
            FluidField->Enqueue(graph, free, cells, matrix);
            if (bFluidTextureWhole.load() && frame.substeps != 0) FluidServed |= kLbFluidReadByCpu;
        }
        if (FluidField->ReadByGpu())
        {
            TShaderMapRef<FLiberaFluidFieldGridGpuCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
            AddLiberaFluidComputePass(graph, shader, kLbFluid2DFieldGridGpuDispatch, uniforms, fields, output,
                FluidField->Source.GpuDims[0], FluidField->Source.GpuDims[1], TEXT("LiberaFluid.FieldGridGpu"), worldFields);
            FluidField->GridMade(graph, cells, matrix);
            if (bFluidTextureWhole.load() && frame.substeps != 0) FluidServed |= kLbFluidReadByGpu;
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

void FLiberaGpuState::Dispatch(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame)
{
    if (bFluid2D)
    {
        DispatchFluid(commandList, frame);
        ++StepsRecorded;
        return;
    }
    if (Volume)
    {
        Volume->Dispatch(commandList, frame.Delta, frame.WorldFields.Get(), FieldReadback.Get(), *ProfileName, FluidField.Get());
        ++StepsRecorded;
        return;
    }
    DispatchParticles(commandList, frame, ParticleResources);
}

auto FLiberaGpuState::RecordInactiveFrame(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& frame, FString& error,
    TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe> sourceOverride,
    liberafx::gpu::VerificationHostFrame::Frame preparedHost,
    std::shared_ptr<void> physicalBudget)
    -> TSharedPtr<FLiberaGpuParticleResources, ESPMode::ThreadSafe>
{
    error.Reset();
    if (!IsInRenderingThread())
    {
        error = TEXT("Inactive particle recording requires the render thread.");
        return nullptr; // Do not read the mutable selected owner on GT.
    }
    const auto source = sourceOverride ? sourceOverride.ToSharedRef() : ParticleResources;
    if (source->ScopeEpoch != ScopeEpoch ||
        !liberafx::gpu::generationOpen(ScopeEpoch) ||
        !liberafx::gpu::generationOpen(source->Epoch) ||
        (source->bWriteSealed && !source->ParticleReceipt) ||
        (source->SourceTicket.origin && source->SourceTicket.origin != ScopeEpoch) ||
        (source->SourceTicket.origin && !source->SourceTicket.isCurrent()) ||
        bFluid2D || Volume || Capacity <= 0 || Capacity > 4096 || !source->ParticleBuffer() || !source->CustomBuffer() || !source->Registers ||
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
    if (customCount > maxBytes / 4 || registerCount > maxBytes / 4 ||
        uint64(Capacity) * kLbGpuParticleStrideBytes + customCount * 4 + registerCount * 4 +
            (uint64(Capacity) + 1) * 8 + uint64(Capacity) * 12 + 84 > maxBytes)
    {
        error = TEXT("Active and inactive particle buffers exceed the 256 MiB per-pair bound.");
        return nullptr;
    }
    const auto sourceLease = FLiberaGpuParticleConsumerLease(source);
    const auto pending = MakeShared<FLiberaGpuParticleResources, ESPMode::ThreadSafe>(ScopeEpoch, sourceLease.ScopeTicket);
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
