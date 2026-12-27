// GPU Topology build and draw passes (W6-2).
#include "LiberaGpuTopology.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"

// The settings of the topology and the values of this step, for Core.
static liberafx::gpu_work::TopologyInput TopologyInputOf(const FLiberaGpuTopology& topology, int32 capacity, float time, ELiberaGpuTopologyStage stage)
{
    const auto& draw = topology.Draw;
    auto input = liberafx::gpu_work::TopologyInput{};
    input.stage = stage == ELiberaGpuTopologyStage::All ? liberafx::gpu_work::TopologyStage::All
        : stage == ELiberaGpuTopologyStage::Step ? liberafx::gpu_work::TopologyStage::Step : liberafx::gpu_work::TopologyStage::Frame;
    input.capacity = uint32(capacity);
    input.builtCapacity = draw.BuiltCapacity(capacity);
    input.reset = topology.Meta ? 0u : 1u;
    input.rule = draw.Rule;
    input.metric = draw.Metric;
    input.falloff = draw.Falloff;
    input.aggregate = draw.Aggregate;
    input.passes = draw.Passes;
    input.includeSelf = draw.bIncludeSelf;
    input.links = draw.Links;
    input.trailPoints = draw.TrailPoints;
    input.maxNeighbors = draw.MaxNeighbors;
    input.subdivisions = draw.Subdivisions;
    input.curve = draw.Curve;
    input.crossRibbon = draw.bCrossRibbon;
    input.loop = draw.bLoop;
    input.valueRows = draw.ValueRows;
    input.uvMode = draw.UvMode;
    input.time = time;
    input.maxAge = draw.MaxAge;
    input.minDistance = draw.MinDistance;
    input.maxSegment = draw.MaxSegment;
    input.maxLength = draw.MaxLength;
    input.tailWidth = draw.TailWidth;
    input.tailAlpha = draw.TailAlpha;
    input.width = draw.Width;
    input.radius = draw.Radius;
    input.maxDistance = draw.MaxDistance;
    input.blendWeight = draw.BlendWeight;
    input.filterLength = draw.FilterLength;
    for (auto lane = 0; lane < 4; ++lane) input.uv[lane] = draw.Uv[lane];
    for (auto lane = 0; lane < 4; ++lane) input.tint[lane] = draw.Tint.Component(lane);
    for (auto axis = 0; axis < 3; ++axis) input.center[axis] = draw.Center[axis];
    for (auto row = 0; row < 3; ++row)
        for (auto lane = 0; lane < 4; ++lane) input.pointRows[row][lane] = topology.PointsToEffect.M[row][lane];
    input.custom.packet = draw.CustomPacket.GetData();
    input.custom.packetSize = uint32(draw.CustomPacket.Num());
    input.custom.outputStride = draw.CustomStride;
    input.custom.linkTo = draw.CustomLinkTo;
    input.custom.width = draw.CustomWidth;
    input.custom.color = draw.CustomColor;
    input.custom.wrap = draw.bCustomWrap;
    input.custom.inputCount = uint32(draw.CustomInputs.Num());
    input.custom.inputs = reinterpret_cast<const float*>(draw.CustomInputs.GetData());
    return input;
}

void AddLiberaGpuTopologyBuildPasses(FRDGBuilder& graph, FLiberaGpuTopology& topology,
    FRDGBufferRef particles, FRDGBufferRef drawn, int32 capacity, float time, ELiberaGpuTopologyStage stage, const TCHAR* profileName)
{
    const auto& draw = topology.Draw;
    if (capacity <= 0 || !particles) return;
    if (draw.bPublishOnly)
    {
        if (stage == ELiberaGpuTopologyStage::Frame) return; // whole after its step
        stage = ELiberaGpuTopologyStage::All;
    }
    const auto step = stage != ELiberaGpuTopologyStage::Frame;
    if (!step && !topology.Meta) return; // no step has run yet
    if (step || !drawn) drawn = particles;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Topology");
    const auto input = TopologyInputOf(topology, capacity, time, stage);
    const auto sizes = liberafx::gpu_work::topologySizes(input);
    const auto interpolate = sizes.starts != 0; // #409: the build then writes a set of its own
    const auto persistent = [&](TRefCountPtr<FRDGPooledBuffer>& stored, uint32 stride, uint32 count, const TCHAR* name, bool clear)
    {
        if (stored && stored->Desc.NumElements == count && stored->Desc.BytesPerElement == stride)
            return graph.RegisterExternalBuffer(stored);
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(stride, count), name);
        if (clear) AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
        stored = graph.ConvertToExternalBuffer(buffer);
        return buffer;
    };
    auto history = persistent(topology.History, 16, sizes.history, TEXT("LiberaGpu.TopologyHistory"), false);
    auto meta = persistent(topology.Meta, 16, sizes.meta, TEXT("LiberaGpu.TopologyMeta"), true);
    auto points = persistent(interpolate ? topology.BuiltPoints : topology.Points, 16, sizes.points, TEXT("LiberaGpu.TopologyPoints"), false);
    auto segments = persistent(interpolate ? topology.BuiltSegments : topology.Segments, 4, sizes.segments, TEXT("LiberaGpu.TopologySegments"), false);
    auto counters = persistent(interpolate ? topology.BuiltCounters : topology.Counters, 4, sizes.counters, TEXT("LiberaGpu.TopologyCounters"), false);
    if (step) AddClearUAVPass(graph, graph.CreateUAV(counters), 0u);
    else // #277: a frame's build starts from no points and segments; the step's reached distances stay
    {
        const uint32 none[2] = {0, 0};
        AddCopyBufferPass(graph, counters, 0, CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyNoPoints"), 4, 2, none, sizeof(none)), 0, sizeof(none));
    }
    // #92: rows 0..2 of simulation space -> effect world.
    // #479: then the corners of its surface (none: no lines) and how many particles were born.
    FVector4f rows[4];
    rows[3] = FVector4f(topology.Surface.IsValid() ? float(topology.Surface->Corners) : 0.0f, float(topology.Born >> 16), float(topology.Born & 0xffffu), 0);
    for (auto row = 0; row < 3; ++row)
        rows[row] = FVector4f(topology.PointsToEffect.M[row][0], topology.PointsToEffect.M[row][1],
            topology.PointsToEffect.M[row][2], topology.PointsToEffect.M[row][3]);
    auto pointRows = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyPointRows"), sizeof(FVector4f), UE_ARRAY_COUNT(rows), rows, sizeof(rows));
    if (draw.SurfaceSet >= 0 && topology.Surface.IsValid() && !topology.Surface->Rows.IsEmpty())
    {
        // #479: the surface behind the rows. It goes up when it changes; the rows are new in every build.
        const auto& packed = topology.Surface->Rows;
        const auto vectors = uint32(packed.Num()) / 4;
        if (topology.UploadedSurface != topology.Surface)
        {
            topology.SurfaceRows = graph.ConvertToExternalBuffer(CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologySurface"),
                sizeof(FVector4f), vectors, packed.GetData(), packed.Num() * sizeof(float)));
            topology.UploadedSurface = topology.Surface;
        }
        auto joined = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), UE_ARRAY_COUNT(rows) + vectors),
            TEXT("LiberaGpu.TopologySurfaceRows"));
        AddCopyBufferPass(graph, joined, 0, pointRows, 0, sizeof(rows));
        AddCopyBufferPass(graph, joined, sizeof(rows), graph.RegisterExternalBuffer(topology.SurfaceRows), 0, uint64(vectors) * sizeof(FVector4f));
        pointRows = joined;
    }
    auto buffers = liberafx::gpu_work::TopologyBuffers{0, 1, 2, 3, 4, 5, 6, 7};
    auto given = TArray<FLiberaGpuWorkInput, TInlineAllocator<16>>{};
    const auto give = [&](FRDGBufferRef buffer) { return uint32(given.Add({buffer, nullptr})); };
    for (const auto buffer : {particles, drawn, pointRows, history, meta, points, segments, counters}) give(buffer);
    if (sizes.ranks != 0 && (step || (topology.CustomRanks && topology.CustomOutputs)))
    {
        // #277: a frame takes the ranks and outputs of its step.
        auto ranks = step ? graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, sizes.ranks), TEXT("LiberaGpu.TopologyCustomRanks"))
            : graph.RegisterExternalBuffer(topology.CustomRanks);
        auto outputs = step ? graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, sizes.outputs), TEXT("LiberaGpu.TopologyCustomOutputs"))
            : graph.RegisterExternalBuffer(topology.CustomOutputs);
        if (step)
        {
            AddClearUAVPass(graph, graph.CreateUAV(ranks), 0u);
            AddClearUAVPass(graph, graph.CreateUAV(outputs), 0u);
        }
        if (stage == ELiberaGpuTopologyStage::Step)
        {
            topology.CustomRanks = graph.ConvertToExternalBuffer(ranks);
            topology.CustomOutputs = graph.ConvertToExternalBuffer(outputs);
        }
        buffers.ranks = give(ranks);
        buffers.outputs = give(outputs);
    }
    if (interpolate && stage != ELiberaGpuTopologyStage::Step)
    {
        counters = persistent(topology.Counters, 4, sizes.drawnCounters, TEXT("LiberaGpu.TopologyInterpolatedCounters"), false);
        buffers.drawnPoints = give(persistent(topology.Points, 16, sizes.drawnPoints, TEXT("LiberaGpu.TopologyInterpolatedPoints"), false));
        buffers.drawnSegments = give(persistent(topology.Segments, 4, sizes.drawnSegments, TEXT("LiberaGpu.TopologyInterpolatedSegments"), false));
        buffers.drawnCounters = give(counters);
        buffers.starts = give(persistent(topology.Starts, 4, sizes.starts, TEXT("LiberaGpu.TopologyInterpolateStarts"), false));
    }
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addTopology(builder, input, buffers);
    AddLiberaGpuWork(graph, builder.view(), given, nullptr, profileName);
    if (stage == ELiberaGpuTopologyStage::Step) return; // the frame builds and draws
    // Counters 4..7 are FRHIDrawIndirectParameters (vertices, 1 instance, 0, 0).
    FRDGBufferRef args = topology.Args ? graph.RegisterExternalBuffer(topology.Args) : nullptr;
    if (!args)
    {
        args = graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(1), TEXT("LiberaGpu.TopologyArgs"));
        topology.Args = graph.ConvertToExternalBuffer(args);
    }
    AddCopyBufferPass(graph, args, 0, counters, 16, sizeof(FRHIDrawIndirectParameters));
    topology.bBuilt = true;
    topology.bValuesStale = draw.ValueRows != 0;
    topology.Time = time;
}

FRDGBufferRef AddLiberaGpuTopologyRenderPasses(FRDGBuilder& graph, const FLiberaGpuTopology& topology,
    const FLiberaGpuRenderView& render, const TCHAR* profileName)
{
    const auto& packet = topology.Draw.RenderPacket;
    if (packet.Num() < 64 || !topology.bBuilt || !topology.Points || !topology.Counters) return nullptr;
    const auto pointCapacity = topology.PointCapacity();
    const auto registerCount = *reinterpret_cast<const uint32*>(packet.GetData() + 16);
    const auto outputStride = topology.Draw.RenderStride;
    if (pointCapacity == 0 || registerCount == 0 || uint64(pointCapacity) * registerCount * 4ull > 1024ull * 1024 * 1024)
        return nullptr;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.TopologyRender");
    auto built = graph.RegisterExternalBuffer(topology.Points);
    auto points = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, pointCapacity * 3), TEXT("LiberaGpu.TopologyRenderPoints"));
    AddCopyBufferPass(graph, points, 0, built, 0, uint64(pointCapacity) * 3 * 16);
    auto counters = graph.RegisterExternalBuffer(topology.Counters);
    auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyRenderProgram"), 16, packet.Num() / 16, packet.GetData(), packet.Num());
    auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, pointCapacity * registerCount), // #225: words
        TEXT("LiberaGpu.TopologyRenderRegisters"));
    auto outputs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, pointCapacity * outputStride),
        TEXT("LiberaGpu.TopologyRenderOutputs"));
    AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto groups = FIntVector(int32(FMath::DivideAndRoundUp(pointCapacity, 64u)), 1, 1);
    const auto pass = [&](auto shader, const TCHAR* name)
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyRenderParameters>();
        parameters->LiberaGpuTopologyRenderPoints = graph.CreateUAV(points);
        parameters->LiberaGpuTopologyRenderCounters = graph.CreateSRV(counters);
        parameters->LiberaGpuTopologyRenderInstructions = graph.CreateSRV(program);
        parameters->LiberaGpuTopologyRenderRegisters = graph.CreateUAV(registers);
        parameters->LiberaGpuTopologyRenderOutputs = graph.CreateUAV(outputs);
        parameters->LiberaGpuTopologyRenderPointCapacity = pointCapacity;
        parameters->LiberaGpuTopologyRenderOutputStride = outputStride;
        parameters->LiberaGpuTopologyRenderTime = topology.Time;
        parameters->LiberaGpuTopologyRenderQualityTier = render.QualityTier;
        parameters->LiberaGpuTopologyRenderFinishTime = render.Finish.X; // #290
        parameters->LiberaGpuTopologyRenderFinishProgress = render.Finish.Y;
        parameters->LiberaGpuTopologyRenderCurvePieces = topology.Draw.CurvePieces(); // #409
        // The view rows in effect world and the projection, as the sprite Render Graph pass takes them (uniforms 13-16, 23).
        for (auto row = 0; row < 4; ++row)
            parameters->LiberaGpuTopologyRenderViewRows[row] = FVector4f(render.View.M[row][0], render.View.M[row][1],
                render.View.M[row][2], render.View.M[row][3]);
        parameters->LiberaGpuTopologyRenderViewProjection = render.Projection;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyRender%s", profileName, name), shader, parameters, groups);
    };
    pass(TShaderMapRef<FLiberaGpuTopologyRenderMeasureCS>(shaderMap), TEXT("Measure"));
    pass(TShaderMapRef<FLiberaGpuTopologyRenderEvaluateCS>(shaderMap), TEXT("Evaluate"));
    pass(TShaderMapRef<FLiberaGpuTopologyRenderFrameCS>(shaderMap), TEXT("Frame"));
    return points;
}

void AddLiberaGpuTopologyDrawPass(FRDGBuilder& graph, const FSceneView& view, const FLiberaGpuTopology& topology,
    const FLiberaGpuRenderView& render, FRDGTextureRef target, FIntRect rect, const TCHAR* profileName, float light)
{
    if (!topology.bBuilt || !topology.Points || !topology.Segments || !topology.Counters || !topology.Args) return;
    const auto& draw = topology.Draw;
    // #128: a Ribbon renderer with a Render Graph draws this view's evaluated copy of the points.
    const auto rendered = AddLiberaGpuTopologyRenderPasses(graph, topology, render, profileName);
    const auto points = rendered ? rendered : graph.RegisterExternalBuffer(topology.Points);
    AddLiberaGpuStripBoxPass(graph, topology, points, render); // #413
    auto parameters = graph.AllocParameters<FLiberaGpuTopologyDrawPassParameters>();
    parameters->VS.LiberaGpuTopologyDrawPoints = graph.CreateSRV(points);
    parameters->VS.LiberaGpuTopologyDrawSegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
    parameters->VS.LiberaGpuTopologyDrawCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
    // The generated shader applies matrices to row vectors (LIBERA_TRANSFORM = mul(v, M)), as Unreal uploads them.
    parameters->VS.LiberaGpuTopologyDrawSimToHost = LiberaGpuTopologySimToHost(render).GetTransposed();
    parameters->VS.LiberaGpuTopologyDrawViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedWorldToClip());
    // #144 stage 5: host positions are relative to O; O + PreViewTranslation in double, rounded once.
    const auto translation = FVector3f(render.HostOrigin + view.ViewMatrices.GetPreViewTranslation());
    const auto camera = FVector3f(view.ViewMatrices.GetViewOrigin() + view.ViewMatrices.GetPreViewTranslation());
    parameters->VS.LiberaGpuTopologyDrawPreViewTranslation = FVector4f(translation.X, translation.Y, translation.Z, 0);
    // Perspective: the camera position (w 1). Orthographic (#124): the direction toward the viewer, -Forward (w 0).
    const auto back = -FVector3f(view.ViewMatrices.GetViewToWorld().GetUnitAxis(EAxis::Z));
    parameters->VS.LiberaGpuTopologyDrawCamera = view.IsPerspectiveProjection() ? FVector4f(camera.X, camera.Y, camera.Z, 1)
        : FVector4f(back.X, back.Y, back.Z, 0);
    parameters->VS.LiberaGpuTopologyDrawUp = FVector4f(draw.Up.X, draw.Up.Y, draw.Up.Z, 0);
    parameters->VS.LiberaGpuTopologyDrawFacing = draw.bCameraFacing && !draw.bCrossRibbon ? 1u : 0u;
    parameters->VS.LiberaGpuTopologyDrawPlanes = draw.Planes();
    parameters->VS.LiberaGpuTopologyDrawCurvePieces = draw.CurvePieces();
    parameters->VS.LiberaGpuTopologyDrawSegmentCapacity = topology.Segments->Desc.NumElements;
    // Point widths are Size.x × Width (the Draw Matrix does not scale them), the whole width (#378): × SizeScale ×
    // UnitsPerMetre the ribbon is as wide as a sprite of the same particle and as a CPU ribbon.
    parameters->VS.LiberaGpuTopologyDrawWidthToHost = draw.SizeScale * render.UnitsPerMetre;
    parameters->VS.LiberaGpuTopologyDrawTargetLight = light;
    parameters->PS.LiberaGpuTopologyDrawTexture = GWhiteTexture->TextureRHI; // with a material it draws as a surface
    parameters->PS.LiberaGpuTopologyDrawLinear = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    parameters->IndirectArgs = graph.RegisterExternalBuffer(topology.Args);
    auto shaderMap = GetGlobalShaderMap(view.GetFeatureLevel());
    TShaderMapRef<FLiberaGpuTopologyDrawVS> vertexShader(shaderMap);
    TShaderMapRef<FLiberaGpuTopologyDrawPS> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.Topology", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha,
                BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), parameters->VS);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), parameters->PS);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitiveIndirect(parameters->IndirectArgs->GetIndirectRHICallBuffer(), 0);
        });
}
