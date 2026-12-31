// Diagnostic billboard, Fluid 2D surface and diagnostic raster passes; flow-map texture binding.
// Sprites draw as engine quad instances with their material (LiberaGpuModelRenderer.cpp); the
// billboard raster only renders particles in tests and verification.
#include "LiberaGpuState.h"
#include "LiberaGpuStages.h"
#include "LiberaGpuWork.h"
#include "Misc/Base64.h"


// #128: engine-wide GPU time for "stat gpu" (per effect GPU time is not measured: limit gpu-time-per-effect).
DECLARE_GPU_STAT_NAMED(LiberaFxGpuRenderGraph, TEXT("LiberaFX GPU Render Graph"));

FMatrix44f LiberaGpuRenderViewMatrix(const FMatrix& inverseView, const FVector& origin,
    const liberafx::CoordinateBasis* basis, const FVector* effectOrigin)
{
    const auto right = inverseView.GetUnitAxis(EAxis::X);
    const auto up = inverseView.GetUnitAxis(EAxis::Y);
    const auto forward = inverseView.GetUnitAxis(EAxis::Z);
    double camera[16]{right.X, up.X, forward.X, origin.X, right.Y, up.Y, forward.Y, origin.Y,
        right.Z, up.Z, forward.Z, origin.Z, 0, 0, 0, 1};
    if (basis)
    {
        // Same conversion as the CPU Render Graph: host camera columns Right, Up, Forward, Position.
        const double host[16]{right.X, up.X, forward.X, origin.X, right.Y, up.Y, forward.Y, origin.Y,
            right.Z, up.Z, forward.Z, origin.Z, 0, 0, 0, 1};
        double converted[16]{};
        const double relative[3]{effectOrigin ? effectOrigin->X : 0, effectOrigin ? effectOrigin->Y : 0,
            effectOrigin ? effectOrigin->Z : 0};
        if (liberafx::renderViewFromHost(*basis, host, converted, relative) == liberafx::Result::Ok)
            FMemory::Memcpy(camera, converted, sizeof(camera));
    }
    auto matrix = FMatrix44f::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[row][column] = float(camera[row * 4 + column]);
    return matrix;
}

FVector4f LiberaGpuRenderProjection(const FVector4d& hostProjection, const liberafx::CoordinateBasis* basis,
    float unitsPerMetre)
{
    const double host[4]{hostProjection.X, hostProjection.Y, hostProjection.Z, hostProjection.W};
    double effect[4]{};
    auto fallback = liberafx::CoordinateBasis{};
    fallback.unitsPerMetre = unitsPerMetre > 0 ? unitsPerMetre : 1;
    if (liberafx::renderProjectionFromHost(basis ? *basis : fallback, host, effect) != liberafx::Result::Ok)
        FMemory::Memcpy(effect, liberafx::kLbDefaultRenderProjection, sizeof(effect));
    return FVector4f(float(effect[0]), float(effect[1]), float(effect[2]), float(effect[3]));
}

// #225: the default Sprite Render Graph in the 32-byte LGPK (transcoded from the 64-byte packet it replaced).
const FLiberaGpuFlowStep& LiberaGpuDiagnosticSpriteStep()
{
    static const FLiberaGpuFlowStep step = []
    {
        FLiberaGpuFlowStep value;
        value.Kind = TEXT("RenderSprite");
        FBase64::Decode(FString(
        TEXT("TEdQSwEAAAAgAAAAIAAAABQAAAACAAAAMUAecgEAAAAYgzueqtF0GbMJJcfr9xzRAAAAAMQAAAAAAAAAAQAAAAEABQAA")
        TEXT("AAAA/////////////////////wAAAAAAAAAADgAGAAAAAAAAAAAAAQAAAAIAAAAAAACAAAAAAAAAAAACAAYABAAAAP//")
        TEXT("//////////////////8RAAAAAAAAACEAAAAEAAAABAAABgAAAAb//////////wAAAAAAAAAAAgAGAAgAAAD/////////")
        TEXT("////////////EgAAAAAAAAAhAAAABQAAAAgAAAYAAAAG//////////8AAAAAAAAAAAIABgAIAAAA////////////////")
        TEXT("/////xMAAAAAAAAAIQAAAAAAAAAIAAAGAAAABv//////////AAAAAAAAAAAOAAUAAAAAAAQAAAAFAAAAAAAAAP////8A")
        TEXT("AAAAAAAAAAIABgAEAAAA/////////////////////w0AAAAAAAAAAgAGAAgAAAD/////////////////////DgAAAAAA")
        TEXT("AAACAAYADAAAAP////////////////////8PAAAAAAAAAA4ABQAQAAAABAAAAAgAAAAMAAAA/////wAAAAAAAAAADgAF")
        TEXT("AAQAAAAFAAAACQAAAA0AAAD/////AAAAAAAAAAABAAAAAwAAAP////////////////////8EAAAAAAAAAAgAAAAHAAAA")
        TEXT("AwAAAP///////////////wAAAAAAAAAABwAAAAMAAAADAAAA////////////////AAAAAAAAAAAFAAUACAAAABAAAAUH")
        TEXT("AAAA//////////8AAAAAAAAAAAUABQAMAAAABAAABQMAAAD//////////wAAAAAAAAAAAwAFAAgAAAAIAAAFDAAABf//")
        TEXT("////////AAAAAAAAAAAFAAUABAAAAAQAAAUHAAAA//////////8AAAAAAAAAAAUABQAMAAAAEAAABQMAAAD/////////")
        TEXT("/wAAAAAAAAAABAAFAAQAAAAEAAAFDAAABf//////////AAAAAAAAAAABAAQADAAAAP////////////////////8DAAAA")
        TEXT("AAAAAAIAAAADAAAA/////////////////////xUAAAAAAAAABQAEAAwAAAAMAAAEAwAAAP//////////AAAAAAAAAAAB")
        TEXT("AAYAEAAAAP////////////////////8CAAAAAAAAABIABQD/////AAAABf///////////////wAAAAAAAAAAEgAFAP//")
        TEXT("//8IAAAF////////////////AwAAAAAAAAASAAUA/////wQAAAX///////////////8GAAAAAAAAABIABAD/////DAAA")
        TEXT("BP///////////////wkAAAAAAAAAEgAGAP////8QAAAG////////////////CwAAAAAAAAAAAIA/AAAAAAAAAAAAAAAA")), value.RenderPacket);
        value.RenderStride = 15;
        value.RenderPositionSlot = 0;
        value.RenderRightSlot = 3;
        value.RenderUpSlot = 6;
        value.RenderSizeSlot = 9;
        value.RenderColorSlot = 11;
        return value;
    }();
    return step;
}

FLiberaGpuRenderView LiberaGpuDiagnosticView(const FVector3f& right, const FVector3f& up, float sizeScale,
    const FMatrix44f& draw, const FLiberaGpuFlowStep* step)
{
    FLiberaGpuRenderView render;
    render.Step = step && !step->RenderPacket.IsEmpty() ? step : &LiberaGpuDiagnosticSpriteStep();
    const auto forward = FVector3f::CrossProduct(right, up);
    for (auto row = 0; row < 3; ++row)
    {
        render.View.M[row][0] = right[row];
        render.View.M[row][1] = up[row];
        render.View.M[row][2] = forward[row];
        render.View.M[row][3] = 0;
    }
    render.Draw = draw;
    render.SizeScale = sizeScale;
    return render;
}

// The Render Graph's outputs, or null when the step has no valid graph. segments and segmentOf: #265, a batch.
static FRDGBufferRef AddRenderGraphWork(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferSRVRef segments,
    FRDGBufferSRVRef segmentOf, int32 count, const FLiberaGpuRenderView& render, ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName,
    uint32 particleBase, FLiberaGpuStages* stages)
{
    const auto* step = render.Step;
    if (!step || step->RenderStride <= 0 || count <= 0) return nullptr;
    auto input = liberafx::gpu_work::RenderGraphInput{};
    input.count = uint32(count);
    input.particleBase = particleBase; // #278
    input.particleLayout = step->ParticleLayout;
    input.outputStride = uint32(step->RenderStride);
    input.positionSlot = uint32(step->RenderPositionSlot);
    input.qualityTier = render.QualityTier;
    input.packet = step->RenderPacket.GetData();
    input.packetSize = uint64(step->RenderPacket.Num());
    input.time = render.Time;
    input.sizeScale = render.SizeScale;
    input.finishTime = render.Finish.X; // #290
    input.finishProgress = render.Finish.Y;
    std::copy(render.Clock.begin(), render.Clock.end(), input.clock);
    for (auto cell = 0; cell < 16; ++cell)
    {
        input.view[cell] = render.View.M[cell / 4][cell % 4];
        input.draw[cell] = render.Draw.M[cell / 4][cell % 4];
    }
    for (auto lane = 0; lane < 4; ++lane) input.projection[lane] = render.Projection[lane];
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    constexpr auto none = liberafx::gpu_work::kLbUnbound;
    const auto outputs = liberafx::gpu_work::addRenderGraph(builder, input,
        {0, 1, segments ? 2u : none, segments ? 3u : none});
    if (outputs == none) return nullptr;
    const auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.RenderGraphProgram"), 16,
        step->RenderPacket.Num() / 16, step->RenderPacket.GetData(), step->RenderPacket.Num());
    const auto bufferOf = [](FRDGBufferSRVRef view) { return FLiberaGpuWorkInput{view ? view->GetParent() : nullptr, view}; };
    const FLiberaGpuWorkInput given[]{bufferOf(particles), {program, nullptr}, bufferOf(segments), bufferOf(segmentOf)};
    return AddLiberaGpuWork(graph, builder.view(), given, stages, profileName, featureLevel)[int32(outputs)];
}

FRDGBufferRef AddLiberaGpuRenderGraphPass(FRDGBuilder& graph, FRDGBufferSRVRef particles, int32 count,
    const FLiberaGpuRenderView& render, ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName, uint32 particleBase,
    FLiberaGpuStages* stages)
{
    if (!particles) return nullptr;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuRenderGraph, "LiberaGpu.RenderGraph");
    return AddRenderGraphWork(graph, particles, nullptr, nullptr, count, render, featureLevel, profileName, particleBase, stages);
}

FRDGBufferRef AddLiberaGpuRenderGraphBatchPass(FRDGBuilder& graph, FRDGBufferSRVRef particles,
    FRDGBufferSRVRef segments, FRDGBufferSRVRef segmentOf, int32 count, const FLiberaGpuRenderView& render,
    ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName)
{
    if (!particles || !segments || !segmentOf) return nullptr;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuRenderGraph, "LiberaGpu.RenderGraphBatch");
    return AddRenderGraphWork(graph, particles, segments, segmentOf, count, render, featureLevel, profileName, 0, nullptr);
}

void AddLiberaGpuBillboardRasterPass(FRDGBuilder &graph, FLiberaGpuBillboardPassParameters *parameters,
                                           FIntRect rect, int32 count, ERHIFeatureLevel::Type featureLevel,
                                           const TCHAR *profileName,
                                           const FLiberaGpuRenderView &render,
                                           FRDGBufferRef spriteBuffer, uint32 spriteParts,
                                           bool spriteEnabled)
{
    if (spriteEnabled && spriteParts == 0)
    {
        return;
    }
    // A pass without a bound pixel program draws the builtin white material.
    // Do not trust PixelCount alone: callers that never bind a material leave it unset.
    if (parameters->PS.PixelCount == 0 || !parameters->PS.PixelProgram)
    {
        parameters->PS.PixelProgram = GWhiteTexture->TextureRHI;
        for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot) parameters->PS.PixelTexture[slot] = GWhiteTexture->TextureRHI;
        parameters->PS.PixelCount = 0; parameters->PS.PixelOutput = 0; parameters->PS.PixelTime = 0; parameters->PS.PixelEmission = 1;
    }
    if (!spriteBuffer)
    {
        const auto zero = FVector4f(0, 0, 0, 0);
        spriteBuffer = CreateStructuredBuffer(graph, TEXT("LiberaGpu.EmptySprite"), 16, 1, &zero, sizeof(zero));
    }
    parameters->VS.SpriteData = graph.CreateSRV(spriteBuffer);
    parameters->VS.SpriteEnabled = spriteEnabled ? 1u : 0u;
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    // The Render Graph decides position, axes, size and colour per view; without it nothing is drawn.
    const auto* step = render.Step;
    auto outputs = AddLiberaGpuRenderGraphPass(graph, parameters->VS.ParticleData, count, render, featureLevel, profileName);
    if (!outputs)
    {
        return;
    }
    parameters->VS.RenderOutputs = graph.CreateSRV(outputs);
    parameters->VS.ParticleLayout = step->ParticleLayout;
    parameters->PS.PixelParticles = parameters->VS.ParticleData;
    parameters->PS.PixelParticleRows = liberafx::gpu::gpuParticleRows(step->ParticleLayout);
    parameters->VS.RenderStride = uint32(step->RenderStride);
    parameters->VS.RenderSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderSizeSlot);
    parameters->VS.RenderColorSlot = uint32(step->RenderColorSlot);
    const auto& host = render.EffectToHost;
    parameters->VS.EffectToHost0 = FVector4f(host.M[0][0], host.M[0][1], host.M[0][2], host.M[0][3]);
    parameters->VS.EffectToHost1 = FVector4f(host.M[1][0], host.M[1][1], host.M[1][2], host.M[1][3]);
    parameters->VS.EffectToHost2 = FVector4f(host.M[2][0], host.M[2][1], host.M[2][2], host.M[2][3]);
    parameters->VS.UnitsPerMetre = render.UnitsPerMetre;
    TShaderMapRef<FLiberaGpuBillboardVS> vertexShader(shaderMap);
    TShaderMapRef<FLiberaGpuBillboardPS> pixelShader(shaderMap);
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Billboards");
    graph.AddPass(
        RDG_EVENT_NAME("%s.Billboards", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, count, spriteParts](FRHICommandList &commandList)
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
            commandList.DrawPrimitive(0, 2 * spriteParts, count);
        });
}

void AddLiberaFluidPlaneRasterPass(FRDGBuilder& graph,
    FLiberaFluidPlanePassParameters* parameters, FIntRect rect,
    ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName,
    const FLiberaFluidSurfaceParameters* surface)
{
    const auto settings = surface ? *surface : FLiberaFluidSurfaceParameters{};
    parameters->Shader.LiberaFluid2DSurfaceFields = settings.Fields ? settings.Fields : parameters->Shader.LiberaFluid2DSurfaceDye;
    parameters->Shader.LiberaFluid2DSurfaceLinear = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->Shader.LiberaFluid2DSurfaceModel = settings.Model; parameters->Shader.LiberaFluid2DSurfaceSurfaceCells = FUintVector2(settings.Cells.X, settings.Cells.Y);
    parameters->Shader.LiberaFluid2DSurfaceGrid = settings.Grid; parameters->Shader.LiberaFluid2DSurfacePhysicalDomain = settings.Domain;
    parameters->Shader.LiberaFluid2DSurfaceInitialDepth = settings.InitialDepth; parameters->Shader.LiberaFluid2DSurfaceHeightScale = settings.HeightScale;
    parameters->Shader.LiberaFluid2DSurfaceIgnition = settings.IgnitionTemperature;
    parameters->Shader.LiberaFluid2DSurfaceCamera = settings.Camera;
    parameters->Shader.LiberaFluid2DSurfaceEffectToWorld = settings.EffectToHost.GetTransposed();
    const auto triangles = static_cast<uint32>(settings.Cells.X * settings.Cells.Y * 2);
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<FLiberaFluidPlaneVS> vertexShader(shaderMap);
    TShaderMapRef<FLiberaFluidPlanePS> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.FluidPlane", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, triangles, light = settings.Light](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            // RenderDye is premultiplied; preserve its already-multiplied RGB.
            pipeline.BlendState = TStaticBlendState<CW_RGBA, BO_Add, BF_ConstantBlendFactor, BF_InverseSourceAlpha,
                BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
            pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commandList, pipeline, 0);
            commandList.SetBlendFactor(FLinearColor(light, light, light, 1));
            commandList.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), parameters->Shader);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), parameters->Shader);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, triangles, 1);
        });
}
