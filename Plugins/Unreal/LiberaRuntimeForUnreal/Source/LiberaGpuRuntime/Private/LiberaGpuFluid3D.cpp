// Fluid 3D simulation, Collect and volume draw (docs/design/fluid-3d.md).
#include "LiberaGpuFluid3D.h"
#include "LiberaGpuState.h"
#include "SystemTextures.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"

// #128: engine-wide GPU time for "stat gpu" (per effect GPU time is not measured: limit gpu-time-per-effect).
DECLARE_GPU_STAT_NAMED(LiberaFxGpuFluid3D, TEXT("LiberaFX GPU Fluid 3D"));

void FLiberaGpuFluid3D::Dispatch(FRHICommandListImmediate& commandList, double delta, const TArray<uint32>* worldFieldWords,
    FLiberaGpuFieldReadback* readback, const TCHAR* profileName, FLiberaGpuFluidFieldReadback* fluidField)
{
    using namespace liberafx::gpu;
    auto frame = Fluid3DFrame{};
    auto plan = Fluid3DPlan{};
    if (!makeFluid3DFrame(Settings, delta, frame) || !makeFluid3DPlan(Settings, plan)) return;
    if (!HasPublished() || !Fields[0])
    {
        // #123: the grids come from the pool (an idle set after Prewarm or a previous play).
        if (bDropped) return;
        auto acquired = FluidGridAcquire{};
        Grid = AcquireLiberaFluidGrid(fluidGridKey(Settings), acquired);
        if (!Grid)
        {
            bDropped = true;
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: a Fluid 3D (%ux%ux%u) did not start: %s."), Settings.width, Settings.height,
                Settings.depth, acquired == FluidGridAcquire::Dropped ? TEXT("the fluid memory cap (fluidMemoryMiB) is full")
                    : TEXT("its grid could not be allocated"));
            return;
        }
        Fields = Grid->Grid.Fields;
    }
    DiscardedDelta += frame.discardedDelta;
    FRDGBuilder graph(commandList);
    AddPasses(graph, frame, plan, worldFieldWords, readback, profileName, fluidField);
    graph.Execute();
}

void FLiberaGpuFluid3D::AddPasses(FRDGBuilder& graph, const liberafx::gpu::Fluid3DFrame& frame, const liberafx::gpu::Fluid3DPlan& plan,
    const TArray<uint32>* worldFieldWords, FLiberaGpuFieldReadback* readback, const TCHAR* profileName,
    FLiberaGpuFluidFieldReadback* fluidField)
{
    using namespace liberafx::gpu;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuFluid3D, "LiberaFluid3D");
    // The first step after Play: the pooled grids are cleared (a reused set holds the last play).
    const auto first = !Started;
    Started = true;
    auto fields = TArray<FRDGBufferRef>{};
    fields.SetNum(kLbFluid3DFieldCount);
    for (auto index = 0; index < kLbFluid3DFieldCount; ++index)
    {
        fields[index] = graph.RegisterExternalBuffer(Fields[index]);
        if (first) AddClearUAVPass(graph, graph.CreateUAV(fields[index]), 0u);
    }
    if (!Nodes)
    {
        const auto nodes = makeFluid3DNodes(Settings);
        Nodes = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaFluid3D.Nodes"),
            sizeof(FVector4f), uint32(nodes.size()), nodes.data(), uint32(sizeof(nodes))));
    }
    const auto nodes = graph.RegisterExternalBuffer(Nodes);
    auto words = 0u;
    const auto world = AddLiberaGpuWorldFieldWords(graph, worldFieldWords, 0, Settings.inLoop != 0, TEXT("LiberaFluid3D.WorldFields"), words);
    if (fluidField) fluidField->BeginGrid(graph);
    static const FVector4f zero(0, 0, 0, 0);
    // Unused bindings: every generated kernel declares all module resources.
    const auto noRead = CreateStructuredBuffer(graph, TEXT("LiberaFluid3D.NoRead"), sizeof(FVector4f), 1, &zero, sizeof(zero));
    const auto noWrite0 = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("LiberaFluid3D.NoWrite0"));
    const auto noWrite1 = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), 1), TEXT("LiberaFluid3D.NoWrite1"));
    const auto noCells = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 1), TEXT("LiberaFluid3D.NoCells"));
    const auto groups = FIntVector(FMath::DivideAndRoundUp(Settings.width, 4u),
        FMath::DivideAndRoundUp(Settings.height, 4u), FMath::DivideAndRoundUp(Settings.depth, 4u));
    auto placed = Fluid3DConstants{};
    auto effectToDomain = FMatrix44f{};
    auto collectThreshold = 0.f;
    {
        auto columns = std::array<float, 16>{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) columns[column * 4 + row] = DomainToEffect.M[row][column];
        const auto volume = setFluid3DDomainToEffect(placed, columns);
        collectThreshold = volume ? Settings.publishThreshold : MAX_flt;
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) effectToDomain.M[row][column] = placed.effectToDomain[column * 4 + row];
    }
    const auto field = [&](Fluid3DField value) { return value == Fluid3DField::None ? FRDGBufferRef{} : fields[int32(value)]; };
    const auto parametersFor = [&](const Fluid3DDispatch& dispatch, const Fluid3DConstants& constants)
    {
        auto* parameters = graph.AllocParameters<FLiberaFluid3DParameters>();
        const auto read0 = field(dispatch.read0), read1 = field(dispatch.read1);
        const auto write0 = field(dispatch.write0), write1 = field(dispatch.write1);
        parameters->LiberaFluid3DRead0 = graph.CreateSRV(read0 ? read0 : noRead);
        parameters->LiberaFluid3DRead1 = graph.CreateSRV(read1 ? read1 : noRead);
        parameters->LiberaFluid3DWrite0 = graph.CreateUAV(write0 ? write0 : noWrite0);
        parameters->LiberaFluid3DWrite1 = graph.CreateUAV(write1 ? write1 : noWrite1);
        parameters->LiberaFluid3DNodes = graph.CreateSRV(nodes);
        parameters->LiberaFluid3DCells = graph.CreateUAV(noCells);
        parameters->LiberaFluid3DWorldFieldData = graph.CreateSRV(world);
        parameters->LiberaFluid3DWorldFieldWordCount = words;
        parameters->LiberaFluid3DGrid = LiberaFluid3DVector(constants.grid);
        parameters->LiberaFluid3DDomain = LiberaFluid3DVector(constants.domain);
        parameters->LiberaFluid3DMotion = LiberaFluid3DVector(constants.motion);
        parameters->LiberaFluid3DSource = LiberaFluid3DVector(constants.source);
        parameters->LiberaFluid3DSourceVelocity = LiberaFluid3DVector(constants.sourceVelocity);
        parameters->LiberaFluid3DModel = LiberaFluid3DVector(constants.model);
        parameters->LiberaFluid3DReaction = LiberaFluid3DVector(constants.reaction);
        parameters->LiberaFluid3DColor = LiberaFluid3DVector(constants.color);
        parameters->LiberaFluid3DTime = LiberaFluid3DVector(constants.time);
        parameters->LiberaFluid3DDomainToEffect = DomainToEffect.GetTransposed();
        parameters->LiberaFluid3DEffectToDomain = effectToDomain.GetTransposed();
        parameters->LiberaFluid3DSlotCount = readback ? uint32(readback->Source.Slots) : 0u;
        parameters->LiberaFluid3DCell = readback ? readback->Source.Cell : 1.0f;
        parameters->LiberaFluid3DThreshold = collectThreshold;
        return parameters;
    };
    const auto add = [&](const Fluid3DDispatch& dispatch, const Fluid3DConstants& constants)
    {
        auto* parameters = parametersFor(dispatch, constants);
        switch (dispatch.pass)
        {
        case Fluid3DPass::Clear: AddLiberaFluid3DKernel<FLiberaFluid3DClearCS>(graph, parameters, groups, TEXT("Clear")); break;
        case Fluid3DPass::InitializeWater: AddLiberaFluid3DKernel<FLiberaFluid3DInitializeWaterCS>(graph, parameters, groups, TEXT("InitializeWater")); break;
        case Fluid3DPass::AdvectVelocity: AddLiberaFluid3DKernel<FLiberaFluid3DAdvectVelocityCS>(graph, parameters, groups, TEXT("AdvectVelocity")); break;
        case Fluid3DPass::ApplyForces: AddLiberaFluid3DKernel<FLiberaFluid3DApplyForcesCS>(graph, parameters, groups, TEXT("ApplyForces")); break;
        case Fluid3DPass::Divergence: AddLiberaFluid3DKernel<FLiberaFluid3DDivergenceCS>(graph, parameters, groups, TEXT("Divergence")); break;
        case Fluid3DPass::Jacobi: AddLiberaFluid3DKernel<FLiberaFluid3DJacobiCS>(graph, parameters, groups, TEXT("Jacobi")); break;
        case Fluid3DPass::ProjectVelocity: AddLiberaFluid3DKernel<FLiberaFluid3DProjectVelocityCS>(graph, parameters, groups, TEXT("ProjectVelocity")); break;
        case Fluid3DPass::AdvectState: AddLiberaFluid3DKernel<FLiberaFluid3DAdvectStateCS>(graph, parameters, groups, TEXT("AdvectState")); break;
        case Fluid3DPass::WaterSides: AddLiberaFluid3DKernel<FLiberaFluid3DWaterSidesCS>(graph, parameters, groups, TEXT("WaterSides")); break;
        case Fluid3DPass::MoveWater: AddLiberaFluid3DKernel<FLiberaFluid3DMoveWaterCS>(graph, parameters, groups, TEXT("MoveWater")); break;
        case Fluid3DPass::WaterNormal: AddLiberaFluid3DKernel<FLiberaFluid3DWaterNormalCS>(graph, parameters, groups, TEXT("WaterNormal")); break;
        case Fluid3DPass::SharpenWater: AddLiberaFluid3DKernel<FLiberaFluid3DSharpenWaterCS>(graph, parameters, groups, TEXT("SharpenWater")); break;
        case Fluid3DPass::Publish: AddLiberaFluid3DKernel<FLiberaFluid3DPublishCS>(graph, parameters, groups, TEXT("Publish")); break;
        case Fluid3DPass::Output: AddLiberaFluid3DKernel<FLiberaFluid3DOutputCS>(graph, parameters, groups, TEXT("Output")); break;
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
    SurfaceEvents.AddPasses(graph, Settings, DomainToEffect, fields[int32(Fluid3DField::Published)],
        double(frame.stepDelta) * frame.substeps, profileName);
    // W6-3 for volumes: dense cells become World Field points while a Field takes the tags.
    if (readback && readback->Source.IsSource())
    {
        const auto free = readback->BeginStep();
        if (free >= 0)
        {
            const auto table = readback->ClearedCells(graph);
            auto* parameters = parametersFor({Fluid3DPass::Output, Fluid3DField::Published}, makeFluid3DConstants(Settings, 0, Time));
            parameters->LiberaFluid3DCells = graph.CreateUAV(table);
            AddLiberaFluid3DKernel<FLiberaFluid3DCollectCS>(graph, parameters, groups, TEXT("Collect"));
            readback->Enqueue(graph, free, table);
        }
    }
    // Fluid Field (field-kinds.md §7.1): the coarse grid into the Divergence scratch, for its readers.
    // That of the CPU first: its copy is queued before the GPU's is written over it.
    if (fluidField)
    {
        fluidField->TakeArrived();
        const auto constants = makeFluid3DConstants(Settings, 0, Time);
        const auto cells = fields[int32(Fluid3DField::Divergence)];
        // One thread for each cell of the coarse grid, not of the fluid's.
        const auto groupsOf = [](uint32 x, uint32 y, uint32 z)
        {
            return FIntVector(FMath::DivideAndRoundUp(x, 4u), FMath::DivideAndRoundUp(y, 4u), FMath::DivideAndRoundUp(z, 4u));
        };
        const auto& grid = fluidField->Source;
        auto matrix = std::array<double, 16>{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = DomainToEffect.M[row][column];
        if (const auto slot = fluidField->Copies.begin(fluidField->GridReaders(), matrix); slot >= 0)
        {
            AddLiberaFluid3DKernel<FLiberaFluid3DFieldGridCS>(graph, parametersFor(kLbFluid3DFieldGridDispatch, constants),
                groupsOf(grid.Dims.X, grid.Dims.Y, grid.Dims.Z), TEXT("FieldGrid"));
            fluidField->Enqueue(graph, slot, cells);
        }
        if (fluidField->ReadByGpu())
        {
            AddLiberaFluid3DKernel<FLiberaFluid3DFieldGridGpuCS>(graph, parametersFor(kLbFluid3DFieldGridGpuDispatch, constants),
                groupsOf(grid.GpuDims[0], grid.GpuDims[1], grid.GpuDims[2]), TEXT("FieldGridGpu"));
            fluidField->GridMade(graph, cells, matrix);
        }
    }
    if (VolumeSource.Kind == FLiberaFluid3DVolumeSource::EKind::Simulation)
        AddVolumeTextureCopy(graph, fields[int32(Fluid3DField::Published)]);
    Light.MadeFrom = 0;
    for (auto index = 0; index < kLbFluid3DFieldCount; ++index)
        Fields[index] = graph.ConvertToExternalBuffer(fields[index]);
}

void FLiberaGpuFluid3D::AddVolumeTextureCopy(FRDGBuilder& graph, FRDGBufferRef published)
{
    const auto size = FIntVector(int32(Settings.width), int32(Settings.height), int32(Settings.depth));
    const auto texture = [&](TRefCountPtr<IPooledRenderTarget>& external, const TCHAR* name)
    {
        if (external.IsValid() && external->GetDesc().GetSize() == size) return graph.RegisterExternalTexture(external);
        auto created = graph.CreateTexture(FRDGTextureDesc::Create3D(size, PF_FloatRGBA, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV), name);
        external = graph.ConvertToExternalTexture(created);
        return created;
    };
    const auto fieldsTexture = texture(VolumeSource.SimulationFields, TEXT("LiberaFluid3D.VolumeFields"));
    const auto heatTexture = texture(VolumeSource.SimulationHeat, TEXT("LiberaFluid3D.VolumeHeat"));
    auto* parameters = graph.AllocParameters<FLiberaFluid3DTextureCopyCS::FParameters>();
    parameters->LiberaFluid3DTexturePublished = graph.CreateSRV(published);
    parameters->LiberaFluid3DTextureFields = graph.CreateUAV(fieldsTexture);
    parameters->LiberaFluid3DTextureHeat = graph.CreateUAV(heatTexture);
    parameters->LiberaFluid3DTextureGrid = FUintVector4(Settings.width, Settings.height, Settings.depth, 0);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaFluid3D.VolumeTextureCopy"),
        TShaderMapRef<FLiberaFluid3DTextureCopyCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), parameters,
        FIntVector(FMath::DivideAndRoundUp(Settings.width, 4u), FMath::DivideAndRoundUp(Settings.height, 4u),
            FMath::DivideAndRoundUp(Settings.depth, 4u)));
}

void FLiberaFluid3DVolumeSource::Resolve(FRDGBuilder& graph, FRDGTextureRef& fields, FRDGTextureRef& heat) const
{
    if (Kind == EKind::Simulation)
    {
        fields = graph.RegisterExternalTexture(SimulationFields);
        heat = graph.RegisterExternalTexture(SimulationHeat);
        return;
    }
    fields = graph.RegisterExternalTexture(CreateRenderTarget(AssetFields, TEXT("LiberaFluid3D.AssetFields")));
    heat = AssetHeat.IsValid() ? graph.RegisterExternalTexture(CreateRenderTarget(AssetHeat, TEXT("LiberaFluid3D.AssetHeat")))
        : GSystemTextures.GetVolumetricBlackDummy(graph);
}

FLiberaFluid3DScene FLiberaFluid3DScene::Of(const FSceneView& view, const FVector& hostOrigin, FRDGTextureRef depth, FIntRect depthRect, FIntRect rect)
{
    auto scene = FLiberaFluid3DScene{};
    scene.Forward = view.GetViewDirection();
    scene.Eye = view.ViewMatrices.GetViewOrigin() - hostOrigin;
    scene.bOrthographic = !view.IsPerspectiveProjection();
    if (!depth || rect.Area() <= 0 || depthRect.Area() <= 0) return scene;
    scene.Depth = depth;
    // The engine's ConvertFromDeviceZ: d * X + Y + 1 / (d * Z - W).
    const auto& z = view.InvDeviceZToWorldZTransform;
    const auto perspective = view.IsPerspectiveProjection();
    if (FMath::IsNearlyZero(perspective ? z.Z : z.X, 1.e-30f)) return FLiberaFluid3DScene{nullptr, scene.Read, scene.Map, scene.Forward, scene.Eye, scene.bOrthographic};
    scene.Read = perspective ? FVector4f(1 / z.Z, -z.W / z.Z, 0, 0) : FVector4f(z.X, (z.Y - (z.W != 0 ? 1 / z.W : 0)) / z.X, 1, 0);
    const auto scale = FVector2f(float(depthRect.Width()) / rect.Width(), float(depthRect.Height()) / rect.Height());
    scene.Map = FVector4f(scale.X, scale.Y, depthRect.Min.X - rect.Min.X * scale.X, depthRect.Min.Y - rect.Min.Y * scale.Y);
    return scene;
}

// The far side of the box, premultiplied over the scene colour. light: what the target stores for 1.0 of light; 0: the values as they are.
template<typename VertexShader, typename PixelShader, typename Parameters>
static void AddLiberaFluid3DDraw(FRDGBuilder& graph, Parameters* parameters, ERHIFeatureLevel::Type featureLevel, FIntRect rect,
    const TCHAR* profileName, float light)
{
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<VertexShader> vertexShader(shaderMap);
    TShaderMapRef<PixelShader> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.Fluid3DVolume", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, light](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = light > 0 ? TStaticBlendState<CW_RGBA, BO_Add, BF_ConstantBlendFactor, BF_InverseSourceAlpha,
                BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI() : TStaticBlendState<>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetBlendFactor(FLinearColor(light, light, light, 1));
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), *parameters);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), *parameters);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, 12, 1); // 6 faces × 2 triangles
        });
}

void FLiberaGpuFluid3D::AddVolumePass(FRDGBuilder& graph, const FMatrix44f& translatedViewProjection, const FVector& preViewTranslation,
    ERHIFeatureLevel::Type featureLevel, FRDGTextureRef target, FIntRect rect,
    const TCHAR* profileName, float light, const FLiberaFluid3DScene& scene, FRDGTextureRef extent, FIntRect extentRect)
{
    if (!bVisible || !VolumeSource.IsReady()) return;
    FRDGTextureRef fields = nullptr, heat = nullptr, lightGrid = nullptr;
    VolumeSource.Resolve(graph, fields, heat);
    // The textures' size: the simulation grid, or the asset's texels (cells of the same domain box).
    const auto asset = VolumeSource.Kind == FLiberaFluid3DVolumeSource::EKind::Asset;
    const auto cells = asset ? VolumeSource.AssetFields->GetSizeXYZ() : FIntVector(Settings.width, Settings.height, Settings.depth);
    auto drawView = liberafx::gpu::Fluid3DDrawView{};
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 4; ++column) drawView.domainToHost[column * 4 + row] = DomainToHost.M[row][column];
        drawView.eye[row] = scene.Eye[row];
        drawView.forward[row] = scene.Forward[row];
        drawView.cells[row] = static_cast<uint32>(cells[row]);
    }
    drawView.orthographic = scene.bOrthographic ? 1 : 0;
    auto draw = liberafx::gpu::Fluid3DDrawConstants{};
    if (!liberafx::gpu::makeFluid3DDraw(Settings, drawView, draw)) return;
    // Both draws have the same constants under their module's names; the lit one adds the light grid and its colours.
#define LIBERA_FLUID3D_DRAW_CONSTANTS(Name) \
    parameters->Name##Fields = fields; \
    parameters->Name##Heat = heat; \
    parameters->Name##Linear = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI(); \
    parameters->Name##DomainToHost = DomainToHost.GetTransposed(); \
    parameters->Name##ViewProjection = translatedViewProjection; \
    parameters->Name##PreViewTranslation = FVector4f(FVector3f(preViewTranslation), 0); \
    parameters->Name##Camera = LiberaFluid3DVector(draw.camera); \
    parameters->Name##Grid = LiberaFluid3DVector(draw.grid); \
    parameters->Name##Domain = LiberaFluid3DVector(draw.domain); \
    parameters->Name##Color = LiberaFluid3DVector(draw.color); \
    parameters->Name##Look = LiberaFluid3DVector(draw.look); \
    parameters->Name##Light = LiberaFluid3DVector(draw.light); \
    parameters->Name##SceneDepth = scene.Depth ? scene.Depth : GSystemTextures.GetBlackDummy(graph); \
    parameters->Name##Scene = FVector4f(scene.Read.X, scene.Read.Y, scene.Read.Z, scene.Depth ? 1.0f : 0.0f); \
    parameters->Name##SceneMap = scene.Map; \
    parameters->Name##Forward = LiberaFluid3DVector(draw.forward); \
    parameters->RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    if (Light.Update(graph, Settings, DomainToHost, fields, heat, lightGrid))
    {
        auto* parameters = graph.AllocParameters<FLiberaFluid3DLitParameters>();
        LIBERA_FLUID3D_DRAW_CONSTANTS(LiberaFluid3DLit)
        parameters->LiberaFluid3DLitLightGrid = lightGrid;
        parameters->LiberaFluid3DLitSunDirection = LiberaFluid3DVector(Light.Plan.draw[0]);
        parameters->LiberaFluid3DLitSun = LiberaFluid3DVector(Light.Plan.draw[1]);
        parameters->LiberaFluid3DLitAmbient = LiberaFluid3DVector(Light.Plan.draw[2]);
        parameters->LiberaFluid3DLitShadowColor = LiberaFluid3DVector(Light.Plan.draw[3]);
        parameters->LiberaFluid3DLitSmokeColor = LiberaFluid3DVector(Light.Plan.draw[4]);
        AddLiberaFluid3DDraw<FLiberaFluid3DLitVS, FLiberaFluid3DLitPS>(graph, parameters, featureLevel, rect, profileName, light);
        return;
    }
    auto* parameters = graph.AllocParameters<FLiberaFluid3DVolumeParameters>();
    LIBERA_FLUID3D_DRAW_CONSTANTS(LiberaFluid3DVolume)
#undef LIBERA_FLUID3D_DRAW_CONSTANTS
    AddLiberaFluid3DDraw<FLiberaFluid3DVolumeVS, FLiberaFluid3DVolumePS>(graph, parameters, featureLevel, rect, profileName, light);
    if (!extent) return;
    auto* own = graph.AllocParameters<FLiberaFluid3DExtentParameters>();
    own->LiberaFluid3DExtentHeat = heat;
    own->LiberaFluid3DExtentLinear = parameters->LiberaFluid3DVolumeLinear;
    own->LiberaFluid3DExtentDomainToHost = parameters->LiberaFluid3DVolumeDomainToHost;
    own->LiberaFluid3DExtentViewProjection = parameters->LiberaFluid3DVolumeViewProjection;
    own->LiberaFluid3DExtentPreViewTranslation = parameters->LiberaFluid3DVolumePreViewTranslation;
    own->LiberaFluid3DExtentCamera = parameters->LiberaFluid3DVolumeCamera;
    own->LiberaFluid3DExtentGrid = parameters->LiberaFluid3DVolumeGrid;
    own->LiberaFluid3DExtentDomain = parameters->LiberaFluid3DVolumeDomain;
    own->LiberaFluid3DExtentForward = parameters->LiberaFluid3DVolumeForward;
    own->RenderTargets[0] = FRenderTargetBinding(extent, ERenderTargetLoadAction::ELoad);
    AddLiberaFluid3DDraw<FLiberaFluid3DExtentVS, FLiberaFluid3DExtentPS>(graph, own, featureLevel, extentRect, profileName, 0);
}
