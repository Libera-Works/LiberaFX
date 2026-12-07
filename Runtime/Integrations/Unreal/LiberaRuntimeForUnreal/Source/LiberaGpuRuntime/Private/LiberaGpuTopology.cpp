// GPU Topology build and draw passes (W6-2).
#include "LiberaGpuTopology.h"
#include "LiberaGpuState.h"

void AddLiberaGpuTopologyBuildPasses(FRDGBuilder& graph, FLiberaGpuTopology& topology,
    FRDGBufferRef particles, int32 capacity, float time, const TCHAR* profileName)
{
    const auto& draw = topology.Draw;
    if (capacity <= 0 || !particles) return;
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Topology");
    const auto pointCapacity = FMath::Max(draw.PointCapacity(capacity), 2u);
    const auto trail = draw.Rule == 1;
    const auto neighbours = draw.Neighbours();
    // Trail: TrailPoints x 3 vectors per slot. Neighbour rules: 16 vectors of neighbour slots and 2 colours.
    const auto historyCount = trail ? uint32(capacity) * draw.TrailPoints * 3 : neighbours ? uint32(capacity) * 18 : 1u;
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
    auto points = persistent(topology.Points, 16, pointCapacity * 3, TEXT("LiberaGpu.TopologyPoints"), false);
    auto segments = persistent(topology.Segments, 4, pointCapacity, TEXT("LiberaGpu.TopologySegments"), false);
    // Neighbour rules add the per-slot reached distances (Shortest Path) after 16 shared counters.
    auto counters = persistent(topology.Counters, 4, neighbours ? 16u + uint32(capacity) : 8u, TEXT("LiberaGpu.TopologyCounters"), false);
    AddClearUAVPass(graph, graph.CreateUAV(counters), 0u);
    const auto fill = [&](FLiberaGpuTopologyBuildParameters* parameters, uint32 pass)
    {
        parameters->LiberaGpuTopologyParticles = graph.CreateSRV(particles);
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
        parameters->LiberaGpuTopologySubdivisions = FMath::Clamp(draw.Subdivisions, 1u, 16u);
        parameters->LiberaGpuTopologyPlanes = draw.Planes();
        parameters->LiberaGpuTopologyUvRepeat = draw.bRepeat ? 1u : 0u;
        parameters->LiberaGpuTopologyReset = reset;
        parameters->LiberaGpuTopologyTime = time;
        parameters->LiberaGpuTopologyMaxAge = draw.MaxAge;
        parameters->LiberaGpuTopologyMinDistance = draw.MinDistance;
        parameters->LiberaGpuTopologyMaxSegment = draw.MaxSegment;
        parameters->LiberaGpuTopologyTailWidth = draw.TailWidth;
        parameters->LiberaGpuTopologyTailAlpha = draw.TailAlpha;
        parameters->LiberaGpuTopologyWidthScale = draw.Width;
        parameters->LiberaGpuTopologyRepeatLength = draw.RepeatLength;
        parameters->LiberaGpuTopologyTint = FVector4f(draw.Tint.R, draw.Tint.G, draw.Tint.B, draw.Tint.A);
        parameters->LiberaGpuTopologyCenter = FVector4f(draw.Center.X, draw.Center.Y, draw.Center.Z, 0);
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
    if (trail) pass(TShaderMapRef<FLiberaGpuTopologyTrailCS>(shaderMap), TEXT("Trail"), 0);
    if (neighbours) pass(TShaderMapRef<FLiberaGpuTopologyNeighborsCS>(shaderMap), TEXT("Neighbors"), 0);
    if (draw.Rule == 4) pass(TShaderMapRef<FLiberaGpuTopologySeedCS>(shaderMap), TEXT("Seed"), 0);
    if (draw.Rule == 4 || draw.Rule == 5)
        for (uint32 relax = 0; relax < draw.Passes; ++relax)
            pass(TShaderMapRef<FLiberaGpuTopologyRelaxCS>(shaderMap), TEXT("Relax"), relax);
    {
        auto parameters = graph.AllocParameters<FLiberaGpuTopologyBuildParameters>();
        fill(parameters, 0);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyBuild", profileName),
            TShaderMapRef<FLiberaGpuTopologyBuildCS>(shaderMap), parameters, groups);
    }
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
}

void AddLiberaGpuTopologyDrawPass(FRDGBuilder& graph, const FSceneView& view, const FLiberaGpuTopology& topology,
    const FLiberaGpuRenderView& render, FRDGTextureRef target, FIntRect rect, const TCHAR* profileName)
{
    if (!topology.bBuilt || !topology.Points || !topology.Segments || !topology.Counters || !topology.Args) return;
    const auto& draw = topology.Draw;
    auto parameters = graph.AllocParameters<FLiberaGpuTopologyDrawPassParameters>();
    parameters->VS.LiberaGpuTopologyDrawPoints = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Points));
    parameters->VS.LiberaGpuTopologyDrawSegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
    parameters->VS.LiberaGpuTopologyDrawCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
    // The generated shader applies matrices to row vectors (LIBERA_TRANSFORM = mul(v, M)), as Unreal uploads them.
    parameters->VS.LiberaGpuTopologyDrawSimToHost = LiberaGpuTopologySimToHost(render).GetTransposed();
    parameters->VS.LiberaGpuTopologyDrawViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
    const auto translation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
    const auto camera = FVector3f(view.ViewMatrices.GetViewOrigin() + view.ViewMatrices.GetPreViewTranslation());
    parameters->VS.LiberaGpuTopologyDrawPreViewTranslation = FVector4f(translation.X, translation.Y, translation.Z, 0);
    parameters->VS.LiberaGpuTopologyDrawCamera = FVector4f(camera.X, camera.Y, camera.Z, 1);
    parameters->VS.LiberaGpuTopologyDrawUp = FVector4f(draw.Up.X, draw.Up.Y, draw.Up.Z, 0);
    parameters->VS.LiberaGpuTopologyDrawFacing = draw.bCameraFacing && !draw.bCrossRibbon ? 1u : 0u;
    parameters->VS.LiberaGpuTopologyDrawPlanes = draw.Planes();
    parameters->VS.LiberaGpuTopologyDrawSubdivisions = FMath::Clamp(draw.Subdivisions, 1u, 16u);
    parameters->VS.LiberaGpuTopologyDrawSegmentCapacity = topology.Segments->Desc.NumElements;
    // Point widths are Size.x × Width in simulation units; like the sprite renderer (Size × SizeScale
    // × 2 across, × UnitsPerMetre) the ribbon is as wide as a sprite of the same particle.
    parameters->VS.LiberaGpuTopologyDrawWidthToHost = 2.0f * draw.SizeScale * render.UnitsPerMetre;
    parameters->PS.LiberaGpuTopologyDrawTexture = topology.GetTexture();
    parameters->PS.LiberaGpuTopologyDrawLinear = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    parameters->IndirectArgs = graph.RegisterExternalBuffer(topology.Args);
    auto shaderMap = GetGlobalShaderMap(view.GetFeatureLevel());
    TShaderMapRef<FLiberaGpuTopologyDrawVS> vertexShader(shaderMap);
    TShaderMapRef<FLiberaGpuTopologyDrawPS> pixelShader(shaderMap);
    const auto additive = draw.bAdditive;
    graph.AddPass(RDG_EVENT_NAME("%s.Topology", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, additive](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = additive ?
                TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_One, BO_Add, BF_One, BF_One>::GetRHI() :
                TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha,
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
