// GPU Topology build and draw passes (W6-2).
#include "LibraGpuTopology.h"
#include "LibraGpuState.h"

void AddLibraGpuTopologyBuildPasses(FRDGBuilder& graph, FLibraGpuTopology& topology,
    FRDGBufferRef particles, int32 capacity, float time, const TCHAR* profileName)
{
    const auto& draw = topology.Draw;
    if (capacity <= 0 || !particles) return;
    RDG_EVENT_SCOPE(graph, "LibraGpu.Topology");
    const auto pointCapacity = FMath::Max(draw.PointCapacity(capacity), 2u);
    const auto trail = draw.Rule == 1;
    const auto historyCount = trail ? uint32(capacity) * draw.TrailPoints * 3 : 1u;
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
    auto history = persistent(topology.History, 16, historyCount, TEXT("LibraGpu.TopologyHistory"), false);
    auto meta = persistent(topology.Meta, 16, trail ? uint32(capacity) : 1u, TEXT("LibraGpu.TopologyMeta"), true);
    auto points = persistent(topology.Points, 16, pointCapacity * 3, TEXT("LibraGpu.TopologyPoints"), false);
    auto segments = persistent(topology.Segments, 4, pointCapacity, TEXT("LibraGpu.TopologySegments"), false);
    auto counters = persistent(topology.Counters, 4, 8, TEXT("LibraGpu.TopologyCounters"), false);
    AddClearUAVPass(graph, graph.CreateUAV(counters), 0u);
    const auto fill = [&](FLibraGpuTopologyBuildParameters* parameters)
    {
        parameters->LibraGpuTopologyParticles = graph.CreateSRV(particles);
        parameters->LibraGpuTopologyHistory = graph.CreateUAV(history);
        parameters->LibraGpuTopologyMeta = graph.CreateUAV(meta);
        parameters->LibraGpuTopologyPoints = graph.CreateUAV(points);
        parameters->LibraGpuTopologySegments = graph.CreateUAV(segments);
        parameters->LibraGpuTopologyCounters = graph.CreateUAV(counters);
        parameters->LibraGpuTopologyCapacity = uint32(capacity);
        parameters->LibraGpuTopologyRule = draw.Rule;
        parameters->LibraGpuTopologyTrailPoints = trail ? draw.TrailPoints : 1u;
        parameters->LibraGpuTopologyPointCapacity = pointCapacity;
        parameters->LibraGpuTopologySegmentCapacity = pointCapacity;
        parameters->LibraGpuTopologySubdivisions = FMath::Clamp(draw.Subdivisions, 1u, 16u);
        parameters->LibraGpuTopologyPlanes = draw.Planes();
        parameters->LibraGpuTopologyUvRepeat = draw.bRepeat ? 1u : 0u;
        parameters->LibraGpuTopologyReset = reset;
        parameters->LibraGpuTopologyTime = time;
        parameters->LibraGpuTopologyMaxAge = draw.MaxAge;
        parameters->LibraGpuTopologyMinDistance = draw.MinDistance;
        parameters->LibraGpuTopologyMaxSegment = draw.MaxSegment;
        parameters->LibraGpuTopologyTailWidth = draw.TailWidth;
        parameters->LibraGpuTopologyTailAlpha = draw.TailAlpha;
        parameters->LibraGpuTopologyWidthScale = draw.Width;
        parameters->LibraGpuTopologyRepeatLength = draw.RepeatLength;
        parameters->LibraGpuTopologyTint = FVector4f(draw.Tint.R, draw.Tint.G, draw.Tint.B, draw.Tint.A);
        parameters->LibraGpuTopologyCenter = FVector4f(draw.Center.X, draw.Center.Y, draw.Center.Z, 0);
    };
    auto shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto groups = FIntVector(FMath::DivideAndRoundUp(capacity, 64), 1, 1);
    if (trail)
    {
        auto parameters = graph.AllocParameters<FLibraGpuTopologyBuildParameters>();
        fill(parameters);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyTrail", profileName),
            TShaderMapRef<FLibraGpuTopologyTrailCS>(shaderMap), parameters, groups);
    }
    {
        auto parameters = graph.AllocParameters<FLibraGpuTopologyBuildParameters>();
        fill(parameters);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyBuild", profileName),
            TShaderMapRef<FLibraGpuTopologyBuildCS>(shaderMap), parameters, groups);
    }
    {
        auto parameters = graph.AllocParameters<FLibraGpuTopologyBuildParameters>();
        fill(parameters);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.TopologyArgs", profileName),
            TShaderMapRef<FLibraGpuTopologyArgsCS>(shaderMap), parameters, FIntVector(1, 1, 1));
    }
    // Counters 4..7 are FRHIDrawIndirectParameters (vertices, 1 instance, 0, 0).
    FRDGBufferRef args = topology.Args ? graph.RegisterExternalBuffer(topology.Args) : nullptr;
    if (!args)
    {
        args = graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(1), TEXT("LibraGpu.TopologyArgs"));
        topology.Args = graph.ConvertToExternalBuffer(args);
    }
    AddCopyBufferPass(graph, args, 0, counters, 16, sizeof(FRHIDrawIndirectParameters));
    topology.bBuilt = true;
}

void AddLibraGpuTopologyDrawPass(FRDGBuilder& graph, const FSceneView& view, const FLibraGpuTopology& topology,
    const FLibraGpuRenderView& render, FRDGTextureRef target, FIntRect rect, const TCHAR* profileName)
{
    if (!topology.bBuilt || !topology.Points || !topology.Segments || !topology.Counters || !topology.Args) return;
    const auto& draw = topology.Draw;
    auto parameters = graph.AllocParameters<FLibraGpuTopologyDrawPassParameters>();
    parameters->VS.LibraGpuTopologyDrawPoints = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Points));
    parameters->VS.LibraGpuTopologyDrawSegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
    parameters->VS.LibraGpuTopologyDrawCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
    // The generated shader applies matrices to row vectors (LIBRA_TRANSFORM = mul(v, M)), as Unreal uploads them.
    parameters->VS.LibraGpuTopologyDrawSimToHost = LibraGpuTopologySimToHost(render).GetTransposed();
    parameters->VS.LibraGpuTopologyDrawViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
    const auto translation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
    const auto camera = FVector3f(view.ViewMatrices.GetViewOrigin() + view.ViewMatrices.GetPreViewTranslation());
    parameters->VS.LibraGpuTopologyDrawPreViewTranslation = FVector4f(translation.X, translation.Y, translation.Z, 0);
    parameters->VS.LibraGpuTopologyDrawCamera = FVector4f(camera.X, camera.Y, camera.Z, 1);
    parameters->VS.LibraGpuTopologyDrawUp = FVector4f(draw.Up.X, draw.Up.Y, draw.Up.Z, 0);
    parameters->VS.LibraGpuTopologyDrawFacing = draw.bCameraFacing && !draw.bCrossRibbon ? 1u : 0u;
    parameters->VS.LibraGpuTopologyDrawPlanes = draw.Planes();
    parameters->VS.LibraGpuTopologyDrawSubdivisions = FMath::Clamp(draw.Subdivisions, 1u, 16u);
    parameters->VS.LibraGpuTopologyDrawSegmentCapacity = topology.Segments->Desc.NumElements;
    // Point widths are Size.x × Width in simulation units; like the sprite renderer (Size × SizeScale
    // × 2 across, × UnitsPerMetre) the ribbon is as wide as a sprite of the same particle.
    parameters->VS.LibraGpuTopologyDrawWidthToHost = 2.0f * draw.SizeScale * render.UnitsPerMetre;
    parameters->PS.LibraGpuTopologyDrawTexture = topology.GetTexture();
    parameters->PS.LibraGpuTopologyDrawLinear = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->PS.RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    parameters->IndirectArgs = graph.RegisterExternalBuffer(topology.Args);
    auto shaderMap = GetGlobalShaderMap(view.GetFeatureLevel());
    TShaderMapRef<FLibraGpuTopologyDrawVS> vertexShader(shaderMap);
    TShaderMapRef<FLibraGpuTopologyDrawPS> pixelShader(shaderMap);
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
