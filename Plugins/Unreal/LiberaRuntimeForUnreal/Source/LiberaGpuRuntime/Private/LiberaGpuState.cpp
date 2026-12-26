// FLiberaGpuState: render views, sprite timelines, Fluid 2D dispatch; particle resources and leases.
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
    updateFluidServed(readers, FluidField && FluidField->Copies.takeLost(), FluidServed);
    if (fluid2DStandsStill(FluidSettings, readers, FluidServed))
    {
        if (FluidField) FluidField->TakeArrived();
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
    if (FluidField)
    {
        FluidField->TakeArrived();
        auto uniforms = makeFluid2DUniforms(FluidSettings, 0, FluidSimulationTime);
        placeDomain(uniforms);
        auto matrix = std::array<double, 16>{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = domainToEffect.M[row][column];
        const auto cells = fields[int32(Fluid2DField::Divergence)];
        if (const auto slot = FluidField->Copies.begin(FluidField->Readers.load(), matrix); slot >= 0)
        {
            TShaderMapRef<FLiberaFluidFieldGridCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
            AddLiberaFluidComputePass(graph, shader, kLbFluid2DFieldGridDispatch, uniforms, fields, output,
                FluidField->Source.Dims.X, FluidField->Source.Dims.Y, TEXT("LiberaFluid.FieldGrid"), worldFields);
            FluidField->Enqueue(graph, slot, cells);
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
