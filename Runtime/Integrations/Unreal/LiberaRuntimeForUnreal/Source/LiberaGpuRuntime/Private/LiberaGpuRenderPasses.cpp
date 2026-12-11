// Diagnostic billboard, Fluid 2D surface and diagnostic raster passes; flow-map texture binding.
// Sprites draw as engine quad instances with their material (LiberaGpuModelRenderer.cpp); the
// billboard raster only renders particles in tests and verification.
#include "LiberaGpuState.h"

// #128: engine-wide GPU time for "stat gpu" (per effect GPU time is not measured: limit gpu-time-per-effect).
DECLARE_GPU_STAT_NAMED(LiberaFxGpuRenderGraph, TEXT("LiberaFX GPU Render Graph"));

#define LIBERA_GPU_BIND_FLOWMAP_TEXTURE(Index) \
    case Index: parameters.LiberaGpuFlowMap##Index = texture; break

void BindFlowMapTexture(FLiberaGpuInterpreterCS::FParameters& parameters, int32 textureIndex, FRHITexture* texture)
{
    switch (textureIndex)
    {
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(0);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(1);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(2);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(3);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(4);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(5);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(6);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(7);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(8);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(9);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(10);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(11);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(12);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(13);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(14);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(15);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(16);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(17);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(18);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(19);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(20);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(21);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(22);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(23);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(24);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(25);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(26);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(27);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(28);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(29);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(30);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(31);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(32);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(33);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(34);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(35);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(36);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(37);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(38);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(39);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(40);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(41);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(42);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(43);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(44);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(45);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(46);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(47);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(48);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(49);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(50);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(51);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(52);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(53);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(54);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(55);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(56);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(57);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(58);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(59);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(60);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(61);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(62);
        LIBERA_GPU_BIND_FLOWMAP_TEXTURE(63);
        default:
        {
            checkNoEntry();
            break;
        }
    }
}

#undef LIBERA_GPU_BIND_FLOWMAP_TEXTURE

FMatrix44f LiberaGpuRenderViewMatrix(const FMatrix& inverseView, const FVector& origin,
    const liberafx::CoordinateBasis* basis)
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
        if (liberafx::renderViewFromHost(*basis, host, converted) == liberafx::Result::Ok)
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
        FMemory::Memcpy(effect, liberafx::defaultRenderProjection, sizeof(effect));
    return FVector4f(float(effect[0]), float(effect[1]), float(effect[2]), float(effect[3]));
}

const FLiberaGpuFlowStep& LiberaGpuDiagnosticSpriteStep()
{
    static const FLiberaGpuFlowStep step = []
    {
        FLiberaGpuFlowStep value;
        value.Kind = TEXT("RenderSprite");
        FBase64::Decode(FString(
        TEXT("TEdQSwEAAABAAAAAJgAAACEAAAACAAAAUAAAADAAAAAYgzueqtF0GbMJJcfr9xzRAAAAAAAAAAAAAAAAAAAAAAEAAAAAAAAA////")
        TEXT("////////////BQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAQAAAP///////////////wAA")
        TEXT("AAAAAAAA/////wAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAAAIAAAAAAAAA//////////8AAAAAAAAAAP////8A")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABEAAAADAAAAAAAAAP//////////AAAAAAEAAAD/////AAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAARAAAABAAAAAAAAAD//////////wAAAAACAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAADgAAAAUAAAACAAAAAwAAAAQAAAAGAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA")
        TEXT("AAAGAAAA////////////////BgAAABEAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAhAAAABwAAAAYAAAAF")
        TEXT("AAAA/////wAAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAAAgAAAD///////////////8GAAAA")
        TEXT("EgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACEAAAAJAAAACAAAAAUAAAD/////AAAAAAAAAAD/////AAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAACgAAAP///////////////wYAAAATAAAA/////wAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAIQAAAAsAAAAKAAAABQAAAP////8AAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAA4AAAAMAAAABwAAAAkAAAALAAAABQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAA")
        TEXT("DQAAAP///////////////wYAAAANAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAAA4AAAANAAAA////")
        TEXT("//////8AAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAPAAAA////////////////BgAAAA4A")
        TEXT("AAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAARAAAAEAAAAA8AAAD//////////wAAAAAAAAAA/////wAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAABEAAAD///////////////8GAAAADwAAAP////8AAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAABEAAAASAAAAEQAAAP//////////AAAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAOAAAAEwAAAA4AAAAQAAAAEgAAAAUAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgAAABQA")
        TEXT("AAD///////////////8GAAAADQAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABEAAAAVAAAAFAAAAP//////")
        TEXT("////AAAAAAEAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAFgAAAP///////////////wYAAAAOAAAA")
        TEXT("/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEQAAABcAAAAWAAAA//////////8AAAAAAQAAAP////8AAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIAAAAYAAAA////////////////BgAAAA8AAAD/////AAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAARAAAAGQAAABgAAAD//////////wAAAAABAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAADgAAABoAAAAVAAAAFwAAABkAAAAFAAAAAAAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEAAAAbAAAA")
        TEXT("////////////////BAAAAAMAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAACAAAAHAAAAP//////////////")
        TEXT("/wAAAAAVAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAB0AAAD///////////////8AAAAAAAAAAP//")
        TEXT("//8AAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAUAAAAeAAAAHAAAAB0AAAD/////AAAAAAAAAAD/////AAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFAAAAHwAAABsAAAAeAAAA/////wQAAAAAAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAQAAACAAAAD///////////////8GAAAAAgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA")
        TEXT("ABIAAAD/////DAAAAP//////////BQAAAAAAAAD/////AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASAAAA/////xMA")
        TEXT("AAD//////////wUAAAADAAAA/////wAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEgAAAP////8aAAAA//////////8F")
        TEXT("AAAABgAAAP////8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABIAAAD/////HwAAAP//////////BAAAAAkAAAD/////")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAASAAAA/////yAAAAD//////////wYAAAALAAAA/////wAAAAAAAAAAAAAA")
        TEXT("AAAAAAAAAAAAAAAAAAAAAAAAAAAA")), value.RenderPacket);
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

FRDGBufferRef AddLiberaGpuRenderGraphPass(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferSRVRef customData, int32 count,
    const FLiberaGpuRenderView& render, ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName)
{
    const auto* step = render.Step;
    if (!step || step->RenderPacket.Num() < 64 || step->RenderStride <= 0 || count <= 0 || !particles)
    {
        return nullptr;
    }
    const auto word = [&](int32 offset)
    {
        return uint32(step->RenderPacket[offset]) | uint32(step->RenderPacket[offset + 1]) << 8 |
            uint32(step->RenderPacket[offset + 2]) << 16 | uint32(step->RenderPacket[offset + 3]) << 24;
    };
    const auto registerCount = word(16);
    if (registerCount == 0 || uint64(count) * registerCount * 16ull > 1024ull * 1024 * 1024)
    {
        return nullptr;
    }
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    RDG_EVENT_SCOPE(graph, "LiberaGpu.RenderGraph");
    RDG_GPU_STAT_SCOPE(graph, LiberaFxGpuRenderGraph);
    auto program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.RenderGraphProgram"), 16,
        step->RenderPacket.Num() / 16, step->RenderPacket.GetData(), step->RenderPacket.Num());
    auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * registerCount),
        TEXT("LiberaGpu.RenderGraphRegisters"));
    auto outputs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count) * uint32(step->RenderStride)),
        TEXT("LiberaGpu.RenderGraphOutputs"));
    AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
    auto evaluate = graph.AllocParameters<FLiberaGpuRenderGraphCS::FParameters>();
    evaluate->LiberaGpuRenderParticles = particles;
    if (!customData)
    {
        const auto zero = 0u;
        customData = graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.RenderGraphNoCustom"), 4, 1, &zero, sizeof(zero)));
    }
    evaluate->LiberaGpuRenderCustomData = customData;
    evaluate->LiberaGpuRenderInstructions = graph.CreateSRV(program);
    evaluate->LiberaGpuRenderRegisters = graph.CreateUAV(registers);
    evaluate->LiberaGpuRenderOutputs = graph.CreateUAV(outputs);
    evaluate->LiberaGpuRenderCapacity = uint32(count);
    evaluate->LiberaGpuRenderOutputStride = uint32(step->RenderStride);
    evaluate->LiberaGpuRenderTime = render.Time;
    evaluate->LiberaGpuRenderSizeScale = render.SizeScale;
    evaluate->LiberaGpuRenderQualityTier = render.QualityTier;
    evaluate->LiberaGpuRenderViewProjection = render.Projection;
    for (auto row = 0; row < 4; ++row)
    {
        evaluate->LiberaGpuRenderRows[row] = FVector4f(render.View.M[row][0], render.View.M[row][1], render.View.M[row][2], render.View.M[row][3]);
        evaluate->LiberaGpuRenderRows[row + 4] = FVector4f(render.Draw.M[row][0], render.Draw.M[row][1], render.Draw.M[row][2], render.Draw.M[row][3]);
    }
    TShaderMapRef<FLiberaGpuRenderGraphCS> evaluator(shaderMap);
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.RenderGraph", profileName), evaluator, evaluate,
        FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
    return outputs;
}

void AddLiberaGpuBillboardRasterPass(FRDGBuilder &graph, FLiberaGpuBillboardPassParameters *parameters,
                                           FIntRect rect, int32 count, ERHIFeatureLevel::Type featureLevel,
                                           const TCHAR *profileName,
                                           ELiberaGpuBillboardBlend blend,
                                           const FLiberaGpuRenderView &render,
                                           FRDGBufferRef spriteBuffer, uint32 spriteParts,
                                           bool spriteEnabled,
                                           TSharedPtr<const FLiberaGpuParticleConsumerLease, ESPMode::ThreadSafe> consumer)
{
    if (spriteEnabled && spriteParts == 0)
    {
        return;
    }
    // A pass without a bound pixel program draws the builtin white material.
    // Do not trust PixelCount alone: callers that never bind a material leave it unset.
    if (parameters->PS.PixelCount == 0 || !parameters->PS.PixelProgram)
    {
        parameters->PS.PixelProgram = parameters->PS.PixelTexture0 = parameters->PS.PixelTexture1 =
            parameters->PS.PixelTexture2 = parameters->PS.PixelTexture3 = GWhiteTexture->TextureRHI;
        parameters->PS.PixelCount = 0; parameters->PS.PixelOutput = 0; parameters->PS.PixelTime = 0; parameters->PS.PixelEmission = 1;
    }
    if (!parameters->PS.PixelCustomData)
    {
        const auto zeroCustom = 0.0f;
        auto empty = CreateStructuredBuffer(graph, TEXT("LiberaGpu.EmptyCustom"), 4, 1, &zeroCustom, sizeof(zeroCustom));
        parameters->PS.PixelCustomData = graph.CreateSRV(empty);
        parameters->PS.PixelCustomStride = 0;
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
    auto outputs = AddLiberaGpuRenderGraphPass(graph, parameters->VS.ParticleData, nullptr, count, render, featureLevel, profileName);
    if (!outputs)
    {
        return;
    }
    parameters->VS.RenderOutputs = graph.CreateSRV(outputs);
    parameters->VS.RenderStride = uint32(step->RenderStride);
    parameters->VS.RenderSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderSizeSlot);
    parameters->VS.RenderColorSlot = uint32(step->RenderColorSlot);
    const auto& host = render.EffectToHost;
    parameters->VS.EffectToHost0 = FVector4f(host.M[0][0], host.M[0][1], host.M[0][2], host.M[0][3]);
    parameters->VS.EffectToHost1 = FVector4f(host.M[1][0], host.M[1][1], host.M[1][2], host.M[1][3]);
    parameters->VS.EffectToHost2 = FVector4f(host.M[2][0], host.M[2][1], host.M[2][2], host.M[2][3]);
    parameters->VS.UnitsPerMetre = render.UnitsPerMetre;
    parameters->VS.ExpectedSelector = LiberaGpuSelectedSelector(consumer);
    if (parameters->VS.ExpectedSelector == 0)
    {
        parameters->VS.SelectedReceipt = nullptr;
        parameters->VS.SelectedSelector = nullptr;
    }
    auto permutation = FLiberaGpuBillboardVS::FPermutationDomain{};
    permutation.Set<FLiberaGpuBillboardVS::FSelected>(parameters->VS.ExpectedSelector != 0);
    TShaderMapRef<FLiberaGpuBillboardVS> vertexShader(shaderMap, permutation);
    TShaderMapRef<FLiberaGpuBillboardPS> pixelShader(shaderMap);
    const auto completion = parameters->VS.ExpectedSelector != 0 ?
        RHICreateGPUFence(TEXT("LiberaGpu.SelectedConsumer")) : FGPUFenceRHIRef{};
    RDG_EVENT_SCOPE(graph, "LiberaGpu.Billboards");
    graph.AddPass(
        RDG_EVENT_NAME("%s.Billboards", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, count, blend, spriteParts, consumer, completion](FRHICommandList &commandList)
        {
            // Register only executed passes: a culled RDG pass never writes
            // its fence and must not leave an unwritten retirement dependency.
            if (parameters->VS.ExpectedSelector != 0 && !RegisterLiberaGpuSelectedConsumer(consumer, completion))
            {
                return; // Cannot submit a selected consumer without a GPU fence.
            }
            if (consumer && !CanSubmitLiberaGpuConsumer(consumer))
            {
                if (completion) commandList.WriteGPUFence(completion);
                return; // Scope closed after acquisition; retain but do not submit.
            }
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = blend == ELiberaGpuBillboardBlend::Additive ?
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
            commandList.DrawPrimitive(0, 2 * spriteParts, count);
            if (completion) commandList.WriteGPUFence(completion);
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
    parameters->Shader.LiberaFluid2DSurfaceCameraPosition = settings.Camera;
    const auto triangles = static_cast<uint32>(settings.Cells.X * settings.Cells.Y * 2);
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<FLiberaFluidPlaneVS> vertexShader(shaderMap);
    TShaderMapRef<FLiberaFluidPlanePS> pixelShader(shaderMap);
    graph.AddPass(RDG_EVENT_NAME("%s.FluidPlane", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, triangles](FRHICommandList& commandList)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            // RenderDye is premultiplied; preserve its already-multiplied RGB.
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
            SetShaderParameters(commandList, vertexShader, vertexShader.GetVertexShader(), parameters->Shader);
            SetShaderParameters(commandList, pixelShader, pixelShader.GetPixelShader(), parameters->Shader);
            commandList.SetStreamSource(0, nullptr, 0);
            commandList.DrawPrimitive(0, triangles, 1);
        });
}
