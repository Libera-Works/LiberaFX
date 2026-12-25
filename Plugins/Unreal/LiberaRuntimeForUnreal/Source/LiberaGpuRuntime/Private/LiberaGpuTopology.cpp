// GPU Topology build and draw passes (W6-2).
#include "LiberaGpuTopology.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuState.h"

// Custom Topology: rank by birth, run the rule graph per particle, then emit one strip per link.
static void AddLiberaGpuTopologyCustomPasses(FRDGBuilder& graph, FLiberaGpuTopology& topology, FRDGBufferRef particles,
    FRDGBufferRef drawn, ELiberaGpuTopologyStage stage, int32 capacity, float time, FRDGBufferRef points, FRDGBufferRef segments, FRDGBufferRef counters, uint32 pointCapacity,
    FIntVector groups, const TCHAR* profileName)
{
    const auto& draw = topology.Draw;
    const auto& packet = draw.CustomPacket;
    const auto registerCount = packet.Num() >= 64 ? *reinterpret_cast<const uint32*>(packet.GetData() + 16) : 0u;
    if (registerCount == 0 || uint64(capacity) * registerCount * 4ull > 1024ull * 1024 * 1024) return;
    auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.TopologyCustomProgram"), 16, packet.Num() / 16, packet.GetData(), packet.Num());
    const auto step = stage != ELiberaGpuTopologyStage::Frame;
    if (!step && (!topology.CustomRanks || !topology.CustomOutputs)) return;
    // Build reads no registers: a frame (#277) binds none, and takes the step's ranks and outputs.
    auto registers = step ? graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(capacity) * registerCount),
        TEXT("LiberaGpu.TopologyCustomRegisters")) : nullptr;
    auto ranks = step ? graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 2u * uint32(capacity) + 1u),
        TEXT("LiberaGpu.TopologyCustomRanks")) : graph.RegisterExternalBuffer(topology.CustomRanks);
    auto outputs = step ? graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(capacity) * draw.CustomStride),
        TEXT("LiberaGpu.TopologyCustomOutputs")) : graph.RegisterExternalBuffer(topology.CustomOutputs);
    if (step)
    {
        AddClearUAVPass(graph, graph.CreateUAV(ranks), 0u);
        AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
    }
    if (stage == ELiberaGpuTopologyStage::Step)
    {
        topology.CustomRanks = graph.ConvertToExternalBuffer(ranks);
        topology.CustomOutputs = graph.ConvertToExternalBuffer(outputs);
    }
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto pass = [&](auto shader, const TCHAR* name)
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyCustomParameters>();
        parameters->LiberaGpuTopologyCustomParticles = graph.CreateSRV(particles);
        parameters->LiberaGpuTopologyCustomInstructions = graph.CreateSRV(program);
        parameters->LiberaGpuTopologyCustomDrawn = graph.CreateSRV(drawn);
        parameters->LiberaGpuTopologyCustomRegisters = registers ? graph.CreateUAV(registers) : nullptr;
        parameters->LiberaGpuTopologyCustomRanks = graph.CreateUAV(ranks);
        parameters->LiberaGpuTopologyCustomOutputs = graph.CreateUAV(outputs);
        parameters->LiberaGpuTopologyCustomPoints = graph.CreateUAV(points);
        parameters->LiberaGpuTopologyCustomSegments = graph.CreateUAV(segments);
        parameters->LiberaGpuTopologyCustomCounters = graph.CreateUAV(counters);
        parameters->LiberaGpuTopologyCustomCapacity = uint32(capacity);
        parameters->LiberaGpuTopologyCustomPointCapacity = pointCapacity;
        parameters->LiberaGpuTopologyCustomSegmentCapacity = pointCapacity;
        parameters->LiberaGpuTopologyCustomOutputStride = draw.CustomStride;
        // Layout.w: bit 0 wrap, bit 1 identify (#193 link topologies: lane y of each point's third vector = its source slot),
        // bits 2-3 the value rows (#341).
        parameters->LiberaGpuTopologyCustomLayout = FUintVector4(draw.CustomLinkTo, draw.CustomWidth, draw.CustomColor,
            (draw.bCustomWrap ? 1u : 0u) | (draw.Links != 0 ? 2u : 0u) | draw.ValueRows << 2);
        parameters->LiberaGpuTopologyCustomUvMode = draw.UvMode;
        parameters->LiberaGpuTopologyCustomInputCount = uint32(FMath::Min(draw.CustomInputs.Num(), 32));
        parameters->LiberaGpuTopologyCustomWidthScale = draw.Width;
        parameters->LiberaGpuTopologyCustomFilterLength = draw.FilterLength;
        parameters->LiberaGpuTopologyCustomTime = time;
        parameters->LiberaGpuTopologyCustomUv = draw.Uv;
        parameters->LiberaGpuTopologyCustomTint = FVector4f(draw.Tint.R, draw.Tint.G, draw.Tint.B, draw.Tint.A);
        for (auto row = 0; row < 3; ++row)
            parameters->LiberaGpuTopologyCustomPointRows[row] = FVector4f(topology.PointsToEffect.M[row][0],
                topology.PointsToEffect.M[row][1], topology.PointsToEffect.M[row][2], topology.PointsToEffect.M[row][3]);
        for (auto index = 0; index < 32; ++index)
            parameters->LiberaGpuTopologyCustomInputs[index] = index < draw.CustomInputs.Num() ? draw.CustomInputs[index] : FVector4f(0, 0, 0, 0);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyCustom%s", profileName, name), shader, parameters, groups);
    };
    if (step)
    {
        pass(TShaderMapRef<FLiberaGpuTopologyCustomRankCS>(shaderMap), TEXT("Rank"));
        pass(TShaderMapRef<FLiberaGpuTopologyCustomEvaluateCS>(shaderMap), TEXT("Evaluate"));
    }
    if (stage != ELiberaGpuTopologyStage::Step)
        pass(TShaderMapRef<FLiberaGpuTopologyCustomBuildCS>(shaderMap), TEXT("Build"));
}

// #409: the drawn set of points, segments and counters (with the draw arguments) of the set the build wrote.
static void AddLiberaGpuTopologyInterpolatePasses(FRDGBuilder& graph, const FLiberaGpuTopologyDraw& draw, FRDGBufferRef builtPoints,
    FRDGBufferRef builtSegments, FRDGBufferRef builtCounters, FRDGBufferRef starts, FRDGBufferRef points, FRDGBufferRef segments,
    FRDGBufferRef counters, uint32 builtCapacity, const TCHAR* profileName)
{
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto pass = [&](auto shader, const TCHAR* name, uint32 threads)
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyInterpolateParameters>();
        parameters->LiberaGpuTopologyInterpolateBuiltPoints = graph.CreateSRV(builtPoints);
        parameters->LiberaGpuTopologyInterpolateBuiltSegments = graph.CreateSRV(builtSegments);
        parameters->LiberaGpuTopologyInterpolateBuiltCounters = graph.CreateSRV(builtCounters);
        parameters->LiberaGpuTopologyInterpolatePoints = graph.CreateUAV(points);
        parameters->LiberaGpuTopologyInterpolateSegments = graph.CreateUAV(segments);
        parameters->LiberaGpuTopologyInterpolateCounters = graph.CreateUAV(counters);
        parameters->LiberaGpuTopologyInterpolateStarts = graph.CreateUAV(starts);
        parameters->LiberaGpuTopologyInterpolateBuiltCapacity = builtCapacity;
        parameters->LiberaGpuTopologyInterpolatePointCapacity = builtCapacity * draw.Subdivisions;
        parameters->LiberaGpuTopologyInterpolatePieces = draw.Subdivisions;
        parameters->LiberaGpuTopologyInterpolateCurve = draw.Curve;
        parameters->LiberaGpuTopologyInterpolatePlanes = draw.Planes();
        parameters->LiberaGpuTopologyInterpolateValueRows = draw.ValueRows;
        parameters->LiberaGpuTopologyInterpolateFilterLength = draw.FilterLength;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyInterpolate%s", profileName, name), shader, parameters,
            FIntVector(int32(FMath::DivideAndRoundUp(threads, 64u)), 1, 1));
    };
    pass(TShaderMapRef<FLiberaGpuTopologyInterpolateBeginCS>(shaderMap), TEXT("Begin"), 1u);
    pass(TShaderMapRef<FLiberaGpuTopologyInterpolatePlaceCS>(shaderMap), TEXT("Place"), builtCapacity);
    pass(TShaderMapRef<FLiberaGpuTopologyInterpolateFillCS>(shaderMap), TEXT("Fill"), builtCapacity);
    pass(TShaderMapRef<FLiberaGpuTopologyInterpolateSidesCS>(shaderMap), TEXT("Sides"), builtCapacity);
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
    const auto pointCapacity = draw.BuiltCapacity(capacity); // what the build may write
    const auto interpolate = draw.Subdivisions > 1; // #409: the build then writes a set of its own
    const auto trail = draw.Rule == 1;
    const auto neighbours = draw.Neighbours();
    // Trail: TrailPoints x 3 vectors per slot, then the value rows of every trail point (#341). Neighbour rules: 16 vectors of
    // neighbour slots and 2 colours.
    const auto historyCount = trail ? uint32(capacity) * draw.TrailPoints * (3 + draw.ValueRows) : neighbours ? uint32(capacity) * 18 : 1u;
    auto reset = 0u;
    const auto persistent = [&](TRefCountPtr<FRDGPooledBuffer>& stored, uint32 stride, uint32 count, const TCHAR* name, bool clear)
    {
        if (stored && stored->Desc.NumElements == count && stored->Desc.BytesPerElement == stride)
            return graph.RegisterExternalBuffer(stored);
        auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(stride, count), name);
        if (clear) AddClearUAVPass(graph, graph.CreateUAV(buffer), 0u);
        stored = graph.ConvertToExternalBuffer(buffer);
        return buffer;
    };
    if (!topology.Meta) reset = 1u;
    auto history = persistent(topology.History, 16, historyCount, TEXT("LiberaGpu.TopologyHistory"), false);
    auto meta = persistent(topology.Meta, 16, trail || neighbours ? uint32(capacity) : 1u, TEXT("LiberaGpu.TopologyMeta"), true);
    auto points = persistent(interpolate ? topology.BuiltPoints : topology.Points, 16, pointCapacity * (3 + draw.ValueRows), TEXT("LiberaGpu.TopologyPoints"), false);
    auto segments = persistent(interpolate ? topology.BuiltSegments : topology.Segments, 4, pointCapacity, TEXT("LiberaGpu.TopologySegments"), false);
    // Neighbour rules add the per-slot reached distances (Shortest Path) after 16 shared counters.
    auto counters = persistent(interpolate ? topology.BuiltCounters : topology.Counters, 4, neighbours ? 16u + uint32(capacity) : 8u, TEXT("LiberaGpu.TopologyCounters"), false);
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
    const auto fill = [&](FLiberaGpuTopologyBuildParameters* parameters, uint32 pass)
    {
        parameters->LiberaGpuTopologyParticles = graph.CreateSRV(particles);
        parameters->LiberaGpuTopologyDrawn = graph.CreateSRV(drawn);
        parameters->LiberaGpuTopologyPointRows = graph.CreateSRV(pointRows);
        parameters->LiberaGpuTopologyHistory = graph.CreateUAV(history);
        parameters->LiberaGpuTopologyMeta = graph.CreateUAV(meta);
        parameters->LiberaGpuTopologyPoints = graph.CreateUAV(points);
        parameters->LiberaGpuTopologySegments = graph.CreateUAV(segments);
        parameters->LiberaGpuTopologyCounters = graph.CreateUAV(counters);
        parameters->LiberaGpuTopologyCapacity = uint32(capacity);
        parameters->LiberaGpuTopologyRule = draw.PackedRule(pass);
        parameters->LiberaGpuTopologyTrailPoints = trail ? draw.TrailPoints : neighbours ? draw.MaxNeighbors : 1u;
        parameters->LiberaGpuTopologyPointCapacity = pointCapacity;
        parameters->LiberaGpuTopologySegmentCapacity = pointCapacity;
        parameters->LiberaGpuTopologyPlanes = draw.BuildPlanes();
        parameters->LiberaGpuTopologyUvMode = draw.UvMode;
        parameters->LiberaGpuTopologyReset = reset;
        parameters->LiberaGpuTopologyTime = time;
        parameters->LiberaGpuTopologyMaxAge = draw.MaxAge;
        parameters->LiberaGpuTopologyMinDistance = draw.MinDistance;
        parameters->LiberaGpuTopologyMaxSegment = draw.MaxSegment;
        parameters->LiberaGpuTopologyTailWidth = draw.TailWidth;
        parameters->LiberaGpuTopologyTailAlpha = draw.TailAlpha;
        parameters->LiberaGpuTopologyWidthScale = draw.Width;
        parameters->LiberaGpuTopologyUv = draw.Uv;
        parameters->LiberaGpuTopologyTint = FVector4f(draw.Tint.R, draw.Tint.G, draw.Tint.B, draw.Tint.A);
        parameters->LiberaGpuTopologyCenter = FVector4f(draw.Center.X, draw.Center.Y, draw.Center.Z, draw.MaxLength);
        parameters->LiberaGpuTopologyNeighbors = FVector4f(draw.Radius, draw.MaxDistance, draw.BlendWeight, draw.FilterLength);
    };
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto groups = FIntVector(FMath::DivideAndRoundUp(capacity, 64), 1, 1);
    const auto pass = [&](auto shader, const TCHAR* name, uint32 relaxPass)
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyBuildParameters>();
        fill(parameters, relaxPass);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.Topology%s", profileName, name), shader, parameters, groups);
    };
    if (draw.Custom())
    {
        AddLiberaGpuTopologyCustomPasses(graph, topology, particles, drawn, stage, capacity, time, points, segments, counters, pointCapacity, groups,
            profileName);
    }
    if (step && trail) pass(TShaderMapRef<FLiberaGpuTopologyTrailCS>(shaderMap), TEXT("Trail"), 0);
    if (step && neighbours) pass(TShaderMapRef<FLiberaGpuTopologyNeighborsCS>(shaderMap), TEXT("Neighbors"), 0);
    if (step && draw.Rule == 4) pass(TShaderMapRef<FLiberaGpuTopologySeedCS>(shaderMap), TEXT("Seed"), 0);
    if (step && (draw.Rule == 4 || draw.Rule == 5))
        for (uint32 relax = 0; relax < draw.Passes; ++relax)
            pass(TShaderMapRef<FLiberaGpuTopologyRelaxCS>(shaderMap), TEXT("Relax"), relax);
    if (stage == ELiberaGpuTopologyStage::Step) return; // the frame builds and draws
    if (!draw.Custom())
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyBuildParameters>();
        fill(parameters, 0);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyBuild", profileName),
            TShaderMapRef<FLiberaGpuTopologyBuildCS>(shaderMap), parameters, groups);
    }
    if (interpolate)
    {
        auto drawnPoints = persistent(topology.Points, 16, draw.PointCapacity(capacity) * (3 + draw.ValueRows), TEXT("LiberaGpu.TopologyInterpolatedPoints"), false);
        auto drawnSegments = persistent(topology.Segments, 4, draw.PointCapacity(capacity), TEXT("LiberaGpu.TopologyInterpolatedSegments"), false);
        auto drawnCounters = persistent(topology.Counters, 4, 8u, TEXT("LiberaGpu.TopologyInterpolatedCounters"), false);
        auto starts = persistent(topology.Starts, 4, pointCapacity, TEXT("LiberaGpu.TopologyInterpolateStarts"), false);
        AddLiberaGpuTopologyInterpolatePasses(graph, draw, points, segments, counters, starts, drawnPoints, drawnSegments, drawnCounters,
            pointCapacity, profileName);
        counters = drawnCounters;
    }
    else
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyBuildParameters>();
        fill(parameters, 0);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyArgs", profileName),
            TShaderMapRef<FLiberaGpuTopologyArgsCS>(shaderMap), parameters, FIntVector(1, 1, 1));
    }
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
