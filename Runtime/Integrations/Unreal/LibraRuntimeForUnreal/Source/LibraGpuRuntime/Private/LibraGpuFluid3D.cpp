// Fluid 3D simulation, Collect and volume draw (docs/design/fluid-3d.md).
#include "LibraGpuFluid3D.h"
#include "LibraGpuState.h"

void FLibraGpuFluid3D::Dispatch(FRHICommandListImmediate& commandList, double delta, const TArray<uint32>* worldFieldWords,
    FLibraGpuFieldReadback* readback, const TCHAR* profileName)
{
    using namespace liberafx::gpu;
    auto frame = Fluid3DFrame{};
    auto plan = Fluid3DPlan{};
    if (!makeFluid3DFrame(Settings, delta, frame) || !makeFluid3DPlan(Settings, plan)) return;
    DiscardedDelta += frame.discardedDelta;
    FRDGBuilder graph(commandList);
    AddPasses(graph, frame, plan, worldFieldWords, readback);
    graph.Execute();
}

void FLibraGpuFluid3D::AddPasses(FRDGBuilder& graph, const liberafx::gpu::Fluid3DFrame& frame, const liberafx::gpu::Fluid3DPlan& plan,
    const TArray<uint32>* worldFieldWords, FLibraGpuFieldReadback* readback)
{
    using namespace liberafx::gpu;
    RDG_EVENT_SCOPE(graph, "LibraFluid3D");
    const auto cells = uint32(fluid3DCellCount(Settings));
    const auto first = !HasPublished() || !Fields[0];
    auto fields = TArray<FRDGBufferRef>{};
    fields.SetNum(fluid3DFieldCount);
    if (first)
    {
        Fields.SetNum(fluid3DFieldCount);
        for (auto index = 0; index < fluid3DFieldCount; ++index)
        {
            const auto published = index == int32(Fluid3DField::Published);
            fields[index] = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f),
                published ? cells * 2 : cells), *FString::Printf(TEXT("LibraFluid3D.Field%d"), index));
            AddClearUAVPass(graph, graph.CreateUAV(fields[index]), 0u);
        }
    }
    else
    {
        for (auto index = 0; index < fluid3DFieldCount; ++index)
            fields[index] = graph.RegisterExternalBuffer(Fields[index]);
    }
    if (!Nodes)
    {
        const auto nodes = makeFluid3DNodes(Settings);
        Nodes = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LibraFluid3D.Nodes"),
            sizeof(FVector4f), uint32(nodes.size()), nodes.data(), uint32(sizeof(nodes))));
    }
    const auto nodes = graph.RegisterExternalBuffer(Nodes);
    static const uint32 noWorldFields = 0;
    const auto words = worldFieldWords ? worldFieldWords->Num() : 0;
    const auto world = CreateStructuredBuffer(graph, TEXT("LibraFluid3D.WorldFields"), 4, FMath::Max(words, 1),
        words ? worldFieldWords->GetData() : &noWorldFields, words ? uint32(words) * 4 : 4);
    static const FVector4f zero(0, 0, 0, 0);
    // Unused bindings: every generated kernel declares all module resources.
    const auto noRead = CreateStructuredBuffer(graph, TEXT("LibraFluid3D.NoRead"), sizeof(FVector4f), 1, &zero, sizeof(zero));
    const auto noWrite0 = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("LibraFluid3D.NoWrite0"));
    const auto noWrite1 = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("LibraFluid3D.NoWrite1"));
    const auto noCells = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LibraFluid3D.NoCells"));
    const auto groups = FIntVector(FMath::DivideAndRoundUp(Settings.width, 4u),
        FMath::DivideAndRoundUp(Settings.height, 4u), FMath::DivideAndRoundUp(Settings.depth, 4u));
    const auto effectToDomain = DomainToEffect.Inverse();
    const auto field = [&](Fluid3DField value) { return value == Fluid3DField::None ? FRDGBufferRef{} : fields[int32(value)]; };
    const auto parametersFor = [&](const Fluid3DDispatch& dispatch, const Fluid3DConstants& constants)
    {
        auto* parameters = graph.AllocParameters<FLibraFluid3DParameters>();
        const auto read0 = field(dispatch.read0), read1 = field(dispatch.read1);
        const auto write0 = field(dispatch.write0), write1 = field(dispatch.write1);
        parameters->LibraFluid3DRead0 = graph.CreateSRV(read0 ? read0 : noRead);
        parameters->LibraFluid3DRead1 = graph.CreateSRV(read1 ? read1 : noRead);
        parameters->LibraFluid3DWrite0 = graph.CreateUAV(write0 ? write0 : noWrite0);
        parameters->LibraFluid3DWrite1 = graph.CreateUAV(write1 ? write1 : noWrite1);
        parameters->LibraFluid3DNodes = graph.CreateSRV(nodes);
        parameters->LibraFluid3DCells = graph.CreateUAV(noCells);
        parameters->LibraWorldFieldData = graph.CreateUAV(world);
        parameters->LibraWorldFieldWordCount = uint32(words);
        parameters->LibraFluid3DGrid = LibraFluid3DVector(constants.grid);
        parameters->LibraFluid3DDomain = LibraFluid3DVector(constants.domain);
        parameters->LibraFluid3DMotion = LibraFluid3DVector(constants.motion);
        parameters->LibraFluid3DSource = LibraFluid3DVector(constants.source);
        parameters->LibraFluid3DSourceVelocity = LibraFluid3DVector(constants.sourceVelocity);
        parameters->LibraFluid3DModel = LibraFluid3DVector(constants.model);
        parameters->LibraFluid3DReaction = LibraFluid3DVector(constants.reaction);
        parameters->LibraFluid3DColor = LibraFluid3DVector(constants.color);
        parameters->LibraFluid3DTime = LibraFluid3DVector(constants.time);
        parameters->LibraFluid3DDomainToEffect = DomainToEffect.GetTransposed();
        parameters->LibraFluid3DEffectToDomain = effectToDomain.GetTransposed();
        parameters->LibraFluid3DSlotCount = readback ? uint32(readback->Source.Slots) : 0u;
        parameters->LibraFluid3DCell = readback ? readback->Source.Cell : 1.0f;
        parameters->LibraFluid3DThreshold = Settings.publishThreshold;
        return parameters;
    };
    const auto add = [&](const Fluid3DDispatch& dispatch, const Fluid3DConstants& constants)
    {
        auto* parameters = parametersFor(dispatch, constants);
        switch (dispatch.pass)
        {
        case Fluid3DPass::Clear: AddLibraFluid3DKernel<FLibraFluid3DClearCS>(graph, parameters, groups, TEXT("Clear")); break;
        case Fluid3DPass::InitializeWater: AddLibraFluid3DKernel<FLibraFluid3DInitializeWaterCS>(graph, parameters, groups, TEXT("InitializeWater")); break;
        case Fluid3DPass::AdvectVelocity: AddLibraFluid3DKernel<FLibraFluid3DAdvectVelocityCS>(graph, parameters, groups, TEXT("AdvectVelocity")); break;
        case Fluid3DPass::ApplyForces: AddLibraFluid3DKernel<FLibraFluid3DApplyForcesCS>(graph, parameters, groups, TEXT("ApplyForces")); break;
        case Fluid3DPass::Divergence: AddLibraFluid3DKernel<FLibraFluid3DDivergenceCS>(graph, parameters, groups, TEXT("Divergence")); break;
        case Fluid3DPass::Jacobi: AddLibraFluid3DKernel<FLibraFluid3DJacobiCS>(graph, parameters, groups, TEXT("Jacobi")); break;
        case Fluid3DPass::ProjectVelocity: AddLibraFluid3DKernel<FLibraFluid3DProjectVelocityCS>(graph, parameters, groups, TEXT("ProjectVelocity")); break;
        case Fluid3DPass::AdvectState: AddLibraFluid3DKernel<FLibraFluid3DAdvectStateCS>(graph, parameters, groups, TEXT("AdvectState")); break;
        case Fluid3DPass::Publish: AddLibraFluid3DKernel<FLibraFluid3DPublishCS>(graph, parameters, groups, TEXT("Publish")); break;
        case Fluid3DPass::Output: AddLibraFluid3DKernel<FLibraFluid3DOutputCS>(graph, parameters, groups, TEXT("Output")); break;
        }
    };
    if (first)
    {
        const auto constants = makeFluid3DConstants(Settings, 0, Time);
        if (Settings.model == 2)
            add({Fluid3DPass::InitializeWater, Fluid3DField::None, Fluid3DField::None, Fluid3DField::State}, constants);
        add({Fluid3DPass::Output, Fluid3DField::Velocity, Fluid3DField::State, Fluid3DField::Published}, constants);
    }
    for (auto substep = uint32{0}; substep < frame.substeps; ++substep)
    {
        const auto constants = makeFluid3DConstants(Settings, frame.stepDelta, Time);
        Time += frame.stepDelta;
        for (auto index = uint32{0}; index < plan.count; ++index) add(plan.passes[index], constants);
    }
    // W6-3 for volumes: dense cells become World Field points while a Field takes the tags.
    if (readback && readback->Source.IsSource())
    {
        const auto free = readback->BeginStep();
        if (free >= 0)
        {
            const auto table = readback->ClearedCells(graph);
            auto* parameters = parametersFor({Fluid3DPass::Output, Fluid3DField::Published}, makeFluid3DConstants(Settings, 0, Time));
            parameters->LibraFluid3DCells = graph.CreateUAV(table);
            AddLibraFluid3DKernel<FLibraFluid3DCollectCS>(graph, parameters, groups, TEXT("Collect"));
            readback->Enqueue(graph, free, table);
        }
    }
    for (auto index = 0; index < fluid3DFieldCount; ++index)
        Fields[index] = graph.ConvertToExternalBuffer(fields[index]);
}

void FLibraGpuFluid3D::AddVolumePass(FRDGBuilder& graph, const FMatrix44f& translatedViewProjection, const FVector& preViewTranslation,
    const FVector& origin, ERHIFeatureLevel::Type featureLevel, FRDGTextureRef target, FIntRect rect,
    const TCHAR* profileName) const
{
    if (!bVisible || !HasPublished()) return;
    auto* parameters = graph.AllocParameters<FLibraFluid3DVolumeParameters>();
    parameters->LibraFluid3DVolumeFields = graph.CreateSRV(graph.RegisterExternalBuffer(Published()));
    parameters->LibraFluid3DVolumeDomainToHost = DomainToHost.GetTransposed();
    parameters->LibraFluid3DVolumeViewProjection = translatedViewProjection;
    const auto translation = FVector3f(preViewTranslation);
    parameters->LibraFluid3DVolumePreViewTranslation = FVector4f(translation.X, translation.Y, translation.Z, 0);
    // The camera in domain metres, in double precision (host positions can be far from the origin).
    const auto hostToDomain = FMatrix44d(DomainToHost).Inverse();
    double camera[3];
    for (auto row = 0; row < 3; ++row)
        camera[row] = hostToDomain.M[row][0] * origin.X + hostToDomain.M[row][1] * origin.Y +
            hostToDomain.M[row][2] * origin.Z + hostToDomain.M[row][3];
    parameters->LibraFluid3DVolumeCamera = FVector4f(float(camera[0]), float(camera[1]), float(camera[2]), 1);
    parameters->LibraFluid3DVolumeGrid = FVector4f(Settings.width, Settings.height, Settings.depth, Settings.marchSteps);
    parameters->LibraFluid3DVolumeDomain = FVector4f(Settings.domainWidth, Settings.domainHeight, Settings.domainDepth, Settings.absorption);
    parameters->LibraFluid3DVolumeColor = FVector4f(Settings.colorR, Settings.colorG, Settings.colorB, Settings.colorA);
    parameters->LibraFluid3DVolumeLook = FVector4f(float(Settings.model), FMath::Max(Settings.sourceTemperature, 1.e-3f),
        Settings.emission, Settings.foam);
    parameters->LibraFluid3DVolumeLight = FVector4f(0.35f, 1.0f, 0.25f, 0);
    parameters->RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<FLibraFluid3DVolumeVS> vertexShader(shaderMap);
    TShaderMapRef<FLibraFluid3DVolumePS> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.Fluid3DVolume", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha,
                BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), *parameters);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), *parameters);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, 12, 1); // 6 faces × 2 triangles
        });
}

void LibraFluid3DFieldMapping(const FLibraGpuFluid3D& producer, const FMatrix44f& consumerDrawTransform, FVector4f* rows)
{
    const auto mapping = producer.DomainToHost.Inverse() * consumerDrawTransform;
    const float extent[3] = {producer.Settings.domainWidth, producer.Settings.domainHeight, producer.Settings.domainDepth};
    for (auto row = 0; row < 3; ++row)
        rows[row] = FVector4f(mapping.M[row][0], mapping.M[row][1], mapping.M[row][2], mapping.M[row][3]) / extent[row];
    rows[3] = FVector4f(producer.Settings.width, producer.Settings.height, producer.Settings.depth,
        float(liberafx::gpu::fluid3DCellCount(producer.Settings)));
}
