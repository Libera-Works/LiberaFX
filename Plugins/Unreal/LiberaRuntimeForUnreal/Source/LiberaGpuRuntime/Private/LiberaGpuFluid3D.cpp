// Fluid 3D simulation, Collect and volume draw (docs/design/fluid-3d.md).
#include "LiberaGpuFluid3D.h"
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"
#include "SystemTextures.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

// #128: engine-wide GPU time for "stat gpu" (per effect GPU time is not measured: limit gpu-time-per-effect).
DECLARE_GPU_STAT_NAMED(LiberaFxGpuFluid3D, TEXT("LiberaFX GPU Fluid 3D"));

void FLiberaGpuFluid3D::Dispatch(FRHICommandListImmediate& commandList, double delta, const TArray<uint32>* worldFieldWords,
    FLiberaGpuFieldReadback* readback, const TCHAR* profileName, FLiberaGpuFluidFieldReadback* fluidField)
{
    using namespace liberafx::gpu;
    auto frame = Fluid3DFrame{};
    if (!makeFluid3DFrame(Settings, delta, frame)) return;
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
    FRDGBuilder graph(commandList);
    AddPasses(graph, frame, delta, worldFieldWords, readback, profileName, fluidField);
    graph.Execute();
}

void FLiberaGpuFluid3D::Stop(FRHICommandListImmediate& commandList)
{
    // Core's list for a stop clears the records of the spray. Here they live for one graph, and the publishers keep the points.
    const auto sprayed = Work.sprayed != 0;
    Work = {};
    if (!sprayed) return;
    FRDGBuilder graph(commandList);
    for (const auto& spray : Sprays) spray.Publish->Forget(graph);
    graph.Execute();
}

void FLiberaGpuFluid3D::AddPasses(FRDGBuilder& graph, const liberafx::gpu::Fluid3DFrame& frame, double delta,
    const TArray<uint32>* worldFieldWords, FLiberaGpuFieldReadback* readback, const TCHAR* profileName,
    FLiberaGpuFluidFieldReadback* fluidField)
{
    using namespace liberafx::gpu;
    using namespace liberafx::gpu_work;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuFluid3D, "LiberaFluid3D");
    const auto cellSlot = readback && readback->Source.IsSource() ? readback->BeginStep() : -1;
    if (fluidField) fluidField->TakeArrived();
    const auto steps = Work.started == 0 || frame.substeps != 0;   // else what the readers have stays
    const auto sprays = frame.substeps != 0 || Work.sprayed != 0;  // also a frame that only clears the last one
    if (!steps && !sprays) return;

    enum ETag { CellsTag, GridTag, Tags };
    auto copySlot = -1;
    FRHIGPUBufferReadback* readbacks[Tags] = {};
    auto inputs = TArray<FLiberaGpuWorkInput, TInlineAllocator<24>>{};
    const auto give = [&](const FLiberaGpuWorkInput& input) { return uint32(inputs.Add(input)); };
    auto step = Fluid3DStep{};
    step.delta = delta;
    auto matrix = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = step.domainToEffect[row * 4 + column] = DomainToEffect.M[row][column];
    FRDGBufferRef fields[kLbFluid3DFieldCount];
    for (auto index = 0; index < kLbFluid3DFieldCount; ++index)
    {
        fields[index] = graph.RegisterExternalBuffer(Fields[index]);
        step.fields[index] = give({fields[index]});
    }
    const auto scratch = fields[int32(Fluid3DField::Divergence)]; // holds the grids after the steps
    if (steps)
    {
        if (!Nodes)
        {
            const auto nodes = makeFluid3DNodes(Settings);
            Nodes = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaFluid3D.Nodes"),
                sizeof(FVector4f), uint32(nodes.size()), nodes.data(), uint32(sizeof(nodes))));
        }
        step.nodes = give({graph.RegisterExternalBuffer(Nodes)});
        if (worldFieldWords && !worldFieldWords->IsEmpty())
            step.worldFields = give({AddLiberaGpuWorldFieldWords(graph, worldFieldWords, 0, Settings.inLoop != 0, TEXT("LiberaFluid3D.WorldFields"),
                step.worldFieldWords)});
        // W6-3 for volumes: dense cells become World Field points while a Field takes the tags.
        if (cellSlot >= 0)
        {
            step.cells = give({readback->CellTable(graph)});
            step.cellSlots = uint32(readback->Source.Slots);
            step.cellSize = readback->Source.Cell;
            step.cellsTag = CellsTag;
            readbacks[CellsTag] = readback->Take(cellSlot);
        }
        // Fluid Field (field-kinds.md §7.1): the coarse grids for its readers.
        if (fluidField)
        {
            fluidField->BeginGrid(graph);
            copySlot = fluidField->Copies.begin(fluidField->GridReaders(), matrix);
            if (copySlot >= 0)
            {
                step.cpuGrid = 1;
                step.cpuGridTag = GridTag;
                readbacks[GridTag] = fluidField->Take(copySlot);
            }
            step.gpuGrid = fluidField->ReadByGpu() ? 1 : 0;
        }
        if (VolumeSource.Kind == FLiberaFluid3DVolumeSource::EKind::Simulation)
        {
            step.volumeFields = give({nullptr, nullptr, nullptr, graph.CreateUAV(VolumeTexture(graph, VolumeSource.SimulationFields, TEXT("LiberaFluid3D.VolumeFields")))});
            step.volumeHeat = give({nullptr, nullptr, nullptr, graph.CreateUAV(VolumeTexture(graph, VolumeSource.SimulationHeat, TEXT("LiberaFluid3D.VolumeHeat")))});
        }
    }
    auto wanted = TArray<Fluid3DSpray, TInlineAllocator<4>>{};
    auto records = TArray<FRDGBufferRef, TInlineAllocator<4>>{};
    if (sprays)
        for (const auto& spray : Sprays)
        {
            records.Add(graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(kLbGpuParticleRowBytes, fluid3DEventPoints(Settings) * kLbGpuFullParticleRows),
                TEXT("LiberaFluid3D.SurfaceEvents")));
            wanted.Add({spray.Events, give({records.Last()})});
        }
    step.seed = Seed;
    step.sprays = wanted.GetData();
    step.sprayCount = uint32(wanted.Num());

    static auto builder = Builder{}; // render thread; keeps its memory
    builder.reset();
    const auto result = addFluid3DStep(builder, Work, Settings, step);
    AddLiberaGpuWork(graph, builder.view(), inputs, nullptr, nullptr, GMaxRHIFeatureLevel, readbacks);
    for (auto index = 0; index < records.Num(); ++index) Sprays[index].Publish->AddSnapshotPasses(graph, records[index], kLbGpuFullParticleLayout, nullptr, profileName, false);
    if (!result.valid)
    {
        // No list, no copies.
        if (copySlot >= 0) fluidField->Copies.abandon(copySlot);
        if (step.cells != kLbUnbound) readback->bPending[cellSlot] = false;
    }
    if (!result.recorded) return;
    if (step.gpuGrid) fluidField->GridMade(graph, scratch, matrix);
    Light.MadeFrom = 0;
}

FRDGTextureRef FLiberaGpuFluid3D::VolumeTexture(FRDGBuilder& graph, TRefCountPtr<IPooledRenderTarget>& kept, const TCHAR* name) const
{
    const auto size = FIntVector(int32(Settings.width), int32(Settings.height), int32(Settings.depth));
    if (kept.IsValid() && kept->GetDesc().GetSize() == size) return graph.RegisterExternalTexture(kept);
    const auto created = graph.CreateTexture(FRDGTextureDesc::Create3D(size, PF_FloatRGBA, FClearValueBinding::Black,
        TexCreate_ShaderResource | TexCreate_UAV), name);
    kept = graph.ConvertToExternalTexture(created);
    return created;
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
