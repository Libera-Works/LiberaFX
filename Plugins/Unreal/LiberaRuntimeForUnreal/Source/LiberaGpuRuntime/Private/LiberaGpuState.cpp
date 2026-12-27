// FLiberaGpuState: render views, sprite timelines, Fluid 2D dispatch; particle resources and leases.
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"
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

FLiberaGpuParticleResources::~FLiberaGpuParticleResources()
{
    LiberaGpuCountParticleResources(-1);
    RetirePhysical(); // not the scope: it may have other buffers
}

auto FLiberaGpuParticleConsumerLease::CanSubmit() const -> bool
{
    // The game thread may be at the next step while the render thread records this one, so a newer
    // revision does not drop a draw. A stopped scope and closed buffers do.
    return Ticket.origin && Ticket.origin->value() != 0 &&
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
    return FLiberaGpuFluid2DConfiguration::DomainToHost(FluidLocalToWorld, FluidSettings.model);
}

void FLiberaGpuState::RestartFluid(FRHICommandListImmediate& commands)
{
    FluidWork = {};
    if (Volume) Volume->Stop(commands);
    if (FluidField) FluidField->ForgetGrid();
    if (FieldReadback) FieldReadback->Forget(); // the points of a Fluid 3D
}

void FLiberaGpuState::DispatchFluid(FRHICommandListImmediate& commandList, const FLiberaGpuFrame& gpuFrame)
{
    using namespace liberafx::gpu;
    using namespace liberafx::gpu_work;
    auto frame = Fluid2DFrame{};
    if (!makeFluid2DFrame(FluidSettings, gpuFrame.Delta, frame)) return;
    const auto needed = fluid2DNeedsStep(FluidWork, FluidSettings, FluidField ? FluidField->Readers.load() : 0u, FluidField && FluidField->Copies.takeLost());
    if (FluidField) FluidField->TakeArrived();
    if (!needed) return;
    if (FluidFields.Num() != kLbFluid2DFields || !FluidFields[0])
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
        FluidWork = {};
    }
    if (FluidWork.started != 0 && frame.substeps == 0) return; // what the readers have stays

    FRDGBuilder graph(commandList);
    auto inputs = TArray<FLiberaGpuWorkInput, TInlineAllocator<16>>{};
    const auto give = [&](const FLiberaGpuWorkInput& input) { return uint32(inputs.Add(input)); };
    auto step = Fluid2DStep{};
    step.delta = gpuFrame.Delta;
    // Domain metres -> surface units -> Unreal world -> effect.
    const auto domainToEffect = FLiberaGpuFluid2DConfiguration::DomainToEffect(FluidDomainToHost(), FluidEffectToHost, FluidSizeScale);
    auto matrix = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = step.domainToEffect[row * 4 + column] = domainToEffect.M[row][column];
    const auto cells = graph.RegisterExternalBuffer(FluidFields[int32(Fluid2DField::Divergence)]); // holds the grids after the steps
    for (auto index = 0; index < FluidFields.Num(); ++index) step.fields[index] = give({graph.RegisterExternalBuffer(FluidFields[index])});
    const auto image = [&](const TRefCountPtr<IPooledRenderTarget>& output)
    {
        const auto texture = graph.RegisterExternalTexture(output);
        graph.SetTextureAccessFinal(texture, ERHIAccess::SRVMask);
        return give({nullptr, nullptr, nullptr, graph.CreateUAV(texture)});
    };
    step.dye = image(FluidOutput);
    step.raw = image(FluidFieldOutput);
    step.color = image(FluidColorOutput);
    if (auto* texture = FluidTexture.GetReference()) step.sourceMap = give({nullptr, nullptr, texture});
    step.sourceMapWhole = bFluidTextureWhole.load() || FluidSettings.model != 4 ? 1 : 0;
    if (const auto* words = gpuFrame.WorldFields.Get(); FluidSettings.pushedBy >= 0 && words && !words->IsEmpty())
        step.worldFields = give({AddLiberaGpuWorldFieldWords(graph, words, 0, FluidSettings.inLoop != 0, TEXT("LiberaFluid.WorldFields"), step.worldFieldWords)});
    // Fluid Field (field-kinds.md §7.1): the coarse grids for its readers.
    FRHIGPUBufferReadback* readback = nullptr;
    auto copySlot = -1;
    if (FluidField)
    {
        FluidField->BeginGrid(graph);
        copySlot = FluidField->Copies.begin(FluidField->GridReaders(), matrix);
        if (copySlot >= 0)
        {
            step.cpuGrid = 1;
            readback = FluidField->Take(copySlot);
        }
        step.gpuGrid = FluidField->ReadByGpu() ? 1 : 0;
    }

    static auto builder = Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto result = addFluid2DStep(builder, FluidWork, FluidSettings, step);
    const auto list = builder.view();
    if (!result.recorded && copySlot >= 0) FluidField->Copies.abandon(copySlot); // no list, no copy
    if (result.recorded && result.substeps != 0) FMemory::Memcpy(&FluidLastUniforms, list.data + result.constants, sizeof(FluidLastUniforms));
    AddLiberaGpuWork(graph, list, inputs, nullptr, nullptr, GMaxRHIFeatureLevel, MakeArrayView(&readback, 1));
    if (step.gpuGrid && result.recorded) FluidField->GridMade(graph, cells, matrix);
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
