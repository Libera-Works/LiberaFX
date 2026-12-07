// Billboard, Fluid 2D surface and diagnostic raster passes; flow-map texture binding.
#include "LibraGpuState.h"

#define LIBRA_GPU_BIND_FLOWMAP_TEXTURE(Index) \
    case Index: parameters.LibraGpuFlowMap##Index = texture; break

void BindFlowMapTexture(FLibraGpuInterpreterCS::FParameters& parameters, int32 textureIndex, FRHITexture* texture)
{
    switch (textureIndex)
    {
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(0);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(1);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(2);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(3);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(4);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(5);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(6);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(7);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(8);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(9);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(10);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(11);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(12);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(13);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(14);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(15);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(16);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(17);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(18);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(19);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(20);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(21);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(22);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(23);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(24);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(25);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(26);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(27);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(28);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(29);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(30);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(31);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(32);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(33);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(34);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(35);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(36);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(37);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(38);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(39);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(40);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(41);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(42);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(43);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(44);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(45);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(46);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(47);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(48);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(49);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(50);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(51);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(52);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(53);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(54);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(55);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(56);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(57);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(58);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(59);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(60);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(61);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(62);
        LIBRA_GPU_BIND_FLOWMAP_TEXTURE(63);
        default:
        {
            checkNoEntry();
            break;
        }
    }
}

#undef LIBRA_GPU_BIND_FLOWMAP_TEXTURE

FMatrix44f LibraGpuRenderViewMatrix(const FMatrix& inverseView, const FVector& origin,
    const liberafx::CoordinateBasis* basis)
{
    const auto right = inverseView.GetUnitAxis(EAxis::X);
    const auto up = inverseView.GetUnitAxis(EAxis::Y);
    const auto forward = inverseView.GetUnitAxis(EAxis::Z);
    double camera[16]{right.X, up.X, forward.X, origin.X, right.Y, up.Y, forward.Y, origin.Y,
        right.Z, up.Z, forward.Z, origin.Z, 0, 0, 0, 1};
    if (basis)
    {
        // Same conversion as the CPU Render Graph: host camera with Unreal axes (X forward, Y right, Z up).
        const double host[16]{forward.X, right.X, up.X, origin.X, forward.Y, right.Y, up.Y, origin.Y,
            forward.Z, right.Z, up.Z, origin.Z, 0, 0, 0, 1};
        double converted[16]{};
        if (liberafx::renderViewFromHost(*basis, host, converted) == liberafx::Result::Ok)
            FMemory::Memcpy(camera, converted, sizeof(camera));
    }
    auto matrix = FMatrix44f::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix.M[row][column] = float(camera[row * 4 + column]);
    return matrix;
}

const FLibraGpuFlowStep& LibraGpuDiagnosticSpriteStep()
{
    static const FLibraGpuFlowStep step = []
    {
        FLibraGpuFlowStep value;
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

FLibraGpuRenderView LibraGpuDiagnosticView(const FVector3f& right, const FVector3f& up, float sizeScale,
    const FMatrix44f& draw, const FLibraGpuFlowStep* step)
{
    FLibraGpuRenderView render;
    render.Step = step && !step->RenderPacket.IsEmpty() ? step : &LibraGpuDiagnosticSpriteStep();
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

void AddLibraGpuBillboardRasterPass(FRDGBuilder &graph, FLibraGpuBillboardPassParameters *parameters,
                                           FIntRect rect, int32 count, ERHIFeatureLevel::Type featureLevel,
                                           const TCHAR *profileName,
                                           ELibraGpuBillboardBlend blend,
                                           const FLibraGpuRenderView &render,
                                           FRDGBufferRef spriteBuffer, uint32 spriteParts,
                                           bool spriteEnabled,
                                           TSharedPtr<const FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe> consumer)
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
        auto empty = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptyCustom"), 4, 1, &zeroCustom, sizeof(zeroCustom));
        parameters->PS.PixelCustomData = graph.CreateSRV(empty);
        parameters->PS.PixelCustomStride = 0;
    }
    if (!spriteBuffer)
    {
        const auto zero = FVector4f(0, 0, 0, 0);
        spriteBuffer = CreateStructuredBuffer(graph, TEXT("LibraGpu.EmptySprite"), 16, 1, &zero, sizeof(zero));
    }
    parameters->VS.SpriteData = graph.CreateSRV(spriteBuffer);
    parameters->VS.SpriteEnabled = spriteEnabled ? 1u : 0u;
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    // The Render Graph decides position, axes, size and colour per view; without it nothing is drawn.
    const auto* step = render.Step;
    if (!step || step->RenderPacket.Num() < 64 || step->RenderStride <= 0 || count <= 0 || !parameters->VS.ParticleData)
    {
        return;
    }
    const auto word = [&](int32 offset)
    {
        return uint32(step->RenderPacket[offset]) | uint32(step->RenderPacket[offset + 1]) << 8 |
            uint32(step->RenderPacket[offset + 2]) << 16 | uint32(step->RenderPacket[offset + 3]) << 24;
    };
    const auto registerCount = word(16);
    if (registerCount == 0 || uint64(count) * registerCount * 16ull > 1024ull * 1024 * 1024)
    {
        return;
    }
    {
        RDG_EVENT_SCOPE(graph, "LibraGpu.RenderGraph");
        auto program = CreateStructuredBuffer(graph, TEXT("LibraGpu.RenderGraphProgram"), 16,
            step->RenderPacket.Num() / 16, step->RenderPacket.GetData(), step->RenderPacket.Num());
        auto registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(count) * registerCount),
            TEXT("LibraGpu.RenderGraphRegisters"));
        auto outputs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count) * uint32(step->RenderStride)),
            TEXT("LibraGpu.RenderGraphOutputs"));
        AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
        auto evaluate = graph.AllocParameters<FLibraGpuRenderGraphCS::FParameters>();
        evaluate->LibraGpuRenderParticles = parameters->VS.ParticleData;
        evaluate->LibraGpuRenderInstructions = graph.CreateSRV(program);
        evaluate->LibraGpuRenderRegisters = graph.CreateUAV(registers);
        evaluate->LibraGpuRenderOutputs = graph.CreateUAV(outputs);
        evaluate->LibraGpuRenderCapacity = uint32(count);
        evaluate->LibraGpuRenderOutputStride = uint32(step->RenderStride);
        evaluate->LibraGpuRenderTime = render.Time;
        evaluate->LibraGpuRenderSizeScale = render.SizeScale;
        for (auto row = 0; row < 4; ++row)
        {
            evaluate->LibraGpuRenderRows[row] = FVector4f(render.View.M[row][0], render.View.M[row][1], render.View.M[row][2], render.View.M[row][3]);
            evaluate->LibraGpuRenderRows[row + 4] = FVector4f(render.Draw.M[row][0], render.Draw.M[row][1], render.Draw.M[row][2], render.Draw.M[row][3]);
        }
        TShaderMapRef<FLibraGpuRenderGraphCS> evaluator(shaderMap);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.RenderGraph", profileName), evaluator, evaluate,
            FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
        parameters->VS.RenderOutputs = graph.CreateSRV(outputs);
    }
    parameters->VS.RenderStride = uint32(step->RenderStride);
    parameters->VS.RenderSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot, step->RenderUpSlot, step->RenderSizeSlot);
    parameters->VS.RenderColorSlot = uint32(step->RenderColorSlot);
    const auto& host = render.EffectToHost;
    parameters->VS.EffectToHost0 = FVector4f(host.M[0][0], host.M[0][1], host.M[0][2], host.M[0][3]);
    parameters->VS.EffectToHost1 = FVector4f(host.M[1][0], host.M[1][1], host.M[1][2], host.M[1][3]);
    parameters->VS.EffectToHost2 = FVector4f(host.M[2][0], host.M[2][1], host.M[2][2], host.M[2][3]);
    parameters->VS.UnitsPerMetre = render.UnitsPerMetre;
    parameters->VS.ExpectedSelector = LibraGpuSelectedSelector(consumer);
    if (parameters->VS.ExpectedSelector == 0)
    {
        parameters->VS.SelectedReceipt = nullptr;
        parameters->VS.SelectedSelector = nullptr;
    }
    auto permutation = FLibraGpuBillboardVS::FPermutationDomain{};
    permutation.Set<FLibraGpuBillboardVS::FSelected>(parameters->VS.ExpectedSelector != 0);
    TShaderMapRef<FLibraGpuBillboardVS> vertexShader(shaderMap, permutation);
    TShaderMapRef<FLibraGpuBillboardPS> pixelShader(shaderMap);
    const auto completion = parameters->VS.ExpectedSelector != 0 ?
        RHICreateGPUFence(TEXT("LibraGpu.SelectedConsumer")) : FGPUFenceRHIRef{};
    RDG_EVENT_SCOPE(graph, "LibraGpu.Billboards");
    graph.AddPass(
        RDG_EVENT_NAME("%s.Billboards", profileName), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, count, blend, spriteParts, consumer, completion](FRHICommandList &commandList)
        {
            // Register only executed passes: a culled RDG pass never writes
            // its fence and must not leave an unwritten retirement dependency.
            if (parameters->VS.ExpectedSelector != 0 && !RegisterLibraGpuSelectedConsumer(consumer, completion))
            {
                return; // Cannot submit a selected consumer without a GPU fence.
            }
            if (consumer && !CanSubmitLibraGpuConsumer(consumer))
            {
                if (completion) commandList.WriteGPUFence(completion);
                return; // Scope closed after acquisition; retain but do not submit.
            }
            FGraphicsPipelineStateInitializer pipeline;
            commandList.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = blend == ELibraGpuBillboardBlend::Additive ?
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

void AddLibraFluidPlaneRasterPass(FRDGBuilder& graph,
    FLibraFluidPlanePassParameters* parameters, FIntRect rect,
    ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName,
    const FLibraFluidSurfaceParameters* surface)
{
    const auto settings = surface ? *surface : FLibraFluidSurfaceParameters{};
    parameters->Shader.LibraFluid2DSurfaceFields = settings.Fields ? settings.Fields : parameters->Shader.LibraFluid2DSurfaceDye;
    parameters->Shader.LibraFluid2DSurfaceLinear = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
    parameters->Shader.LibraFluid2DSurfaceModel = settings.Model; parameters->Shader.LibraFluid2DSurfaceSurfaceCells = FUintVector2(settings.Cells.X, settings.Cells.Y);
    parameters->Shader.LibraFluid2DSurfaceGrid = settings.Grid; parameters->Shader.LibraFluid2DSurfacePhysicalDomain = settings.Domain;
    parameters->Shader.LibraFluid2DSurfaceInitialDepth = settings.InitialDepth; parameters->Shader.LibraFluid2DSurfaceHeightScale = settings.HeightScale;
    parameters->Shader.LibraFluid2DSurfaceIgnition = settings.IgnitionTemperature;
    parameters->Shader.LibraFluid2DSurfaceCameraPosition = settings.Camera;
    const auto triangles = static_cast<uint32>(settings.Cells.X * settings.Cells.Y * 2);
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    TShaderMapRef<FLibraFluidPlaneVS> vertexShader(shaderMap);
    TShaderMapRef<FLibraFluidPlanePS> pixelShader(shaderMap);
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
