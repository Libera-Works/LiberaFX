// Diagnostic billboard, Fluid 2D surface and diagnostic raster passes; flow-map texture binding.
// Sprites draw as engine quad instances with their material (LiberaGpuModelRenderer.cpp); the
// billboard raster only renders particles in tests and verification.
#include "LiberaGpuState.h"
#include "LiberaGpuStages.h"
#include "Misc/Base64.h"

LIBERA_GPU_STAGE_PASS(FLiberaGpuRenderGraphStagePass, FLiberaGpuRenderGraphCS::FParameters)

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
        default:
        {
            checkNoEntry();
            break;
        }
    }
}

#undef LIBERA_GPU_BIND_FLOWMAP_TEXTURE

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
        TEXT("TEdQSwEAAAAgAAAAIAAAABQAAAACAAAAU6+eSwEAAAAYgzueqtF0GbMJJcfr9xzRAAAAAAAAAAAAAAAAAQAAAAEABQAAAAAA////")
        TEXT("/////////////////wAAAAAAAAAADgAGAAAAAAAAAAAAAQAAAAIAAAAAAACAAAAAAAAAAAACAAYABAAAAP//////////////////")
        TEXT("//8RAAAAAAAAACEAAAAEAAAABAAABgAAAAb//////////wAAAAAAAAAAAgAGAAgAAAD/////////////////////EgAAAAAAAAAh")
        TEXT("AAAABQAAAAgAAAYAAAAG//////////8AAAAAAAAAAAIABgAIAAAA/////////////////////xMAAAAAAAAAIQAAAAAAAAAIAAAG")
        TEXT("AAAABv//////////AAAAAAAAAAAOAAUAAAAAAAQAAAAFAAAAAAAAAP////8AAAAAAAAAAAIABgAEAAAA////////////////////")
        TEXT("/w0AAAAAAAAAAgAGAAgAAAD/////////////////////DgAAAAAAAAACAAYADAAAAP////////////////////8PAAAAAAAAAA4A")
        TEXT("BQAQAAAABAAAAAgAAAAMAAAA/////wAAAAAAAAAADgAFAAQAAAAFAAAACQAAAA0AAAD/////AAAAAAAAAAABAAAAAwAAAP//////")
        TEXT("//////////////8EAAAAAAAAAAgAAAAHAAAAAwAAAP///////////////wAAAAAAAAAABwAAAAMAAAADAAAA////////////////")
        TEXT("AAAAAAAAAAAFAAUACAAAABAAAAUHAAAA//////////8AAAAAAAAAAAUABQAMAAAABAAABQMAAAD//////////wAAAAAAAAAAAwAF")
        TEXT("AAgAAAAIAAAFDAAABf//////////AAAAAAAAAAAFAAUABAAAAAQAAAUHAAAA//////////8AAAAAAAAAAAUABQAMAAAAEAAABQMA")
        TEXT("AAD//////////wAAAAAAAAAABAAFAAQAAAAEAAAFDAAABf//////////AAAAAAAAAAABAAQADAAAAP////////////////////8D")
        TEXT("AAAAAAAAAAIAAAADAAAA/////////////////////xUAAAAAAAAABQAEAAwAAAAMAAAEAwAAAP//////////AAAAAAAAAAABAAYA")
        TEXT("EAAAAP////////////////////8CAAAAAAAAABIABQD/////AAAABf///////////////wAAAAAAAAAAEgAFAP////8IAAAF////")
        TEXT("////////////AwAAAAAAAAASAAUA/////wQAAAX///////////////8GAAAAAAAAABIABAD/////DAAABP///////////////wkA")
        TEXT("AAAAAAAAEgAGAP////8QAAAG////////////////CwAAAAAAAAAAAIA/AAAAAAAAAAAAAAAA")), value.RenderPacket);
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

namespace
{
// The program, registers and cleared outputs of a Render Graph dispatch (false when the step has no valid graph).
bool LiberaGpuRenderGraphBuffers(FRDGBuilder& graph, const FLiberaGpuFlowStep* step, int32 count, FRDGBufferRef& program,
    FRDGBufferRef& registers, FRDGBufferRef& outputs)
{
    if (!step || step->RenderPacket.Num() < 64 || step->RenderStride <= 0 || count <= 0)
    {
        return false;
    }
    const auto word = [&](int32 offset)
    {
        return uint32(step->RenderPacket[offset]) | uint32(step->RenderPacket[offset + 1]) << 8 |
            uint32(step->RenderPacket[offset + 2]) << 16 | uint32(step->RenderPacket[offset + 3]) << 24;
    };
    const auto registerCount = word(16);
    if (registerCount == 0 || uint64(count) * registerCount * 4ull > 1024ull * 1024 * 1024)
    {
        return false;
    }
    program = CreateStructuredBuffer(graph, TEXT("LiberaGpu.RenderGraphProgram"), 16,
        step->RenderPacket.Num() / 16, step->RenderPacket.GetData(), step->RenderPacket.Num());
    registers = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count) * registerCount), // #225: words
        TEXT("LiberaGpu.RenderGraphRegisters"));
    outputs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, uint32(count) * uint32(step->RenderStride)),
        TEXT("LiberaGpu.RenderGraphOutputs"));
    AddClearUAVFloatPass(graph, graph.CreateUAV(outputs), 0.0f);
    return true;
}

FRDGBufferSRVRef LiberaGpuRenderGraphCustom(FRDGBuilder& graph, FRDGBufferSRVRef customData)
{
    if (customData) return customData;
    const auto zero = 0u;
    return graph.CreateSRV(CreateStructuredBuffer(graph, TEXT("LiberaGpu.RenderGraphNoCustom"), 4, 1, &zero, sizeof(zero)));
}
}

FRDGBufferRef AddLiberaGpuRenderGraphPass(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferSRVRef customData, int32 count,
    const FLiberaGpuRenderView& render, ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName, uint32 particleBase,
    FLiberaGpuStages* stages)
{
    const auto* step = render.Step;
    FRDGBufferRef program = nullptr, registers = nullptr, outputs = nullptr;
    if (!particles) return nullptr;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuRenderGraph, "LiberaGpu.RenderGraph");
    if (!LiberaGpuRenderGraphBuffers(graph, step, count, program, registers, outputs)) return nullptr;
    auto shaderMap = GetGlobalShaderMap(featureLevel);
    auto evaluate = graph.AllocParameters<FLiberaGpuRenderGraphCS::FParameters>();
    evaluate->LiberaGpuRenderParticles = particles;
    evaluate->LiberaGpuRenderCustomData = LiberaGpuRenderGraphCustom(graph, customData);
    evaluate->LiberaGpuRenderInstructions = graph.CreateSRV(program);
    evaluate->LiberaGpuRenderRegisters = graph.CreateUAV(registers);
    evaluate->LiberaGpuRenderOutputs = graph.CreateUAV(outputs);
    evaluate->LiberaGpuRenderCapacity = uint32(count);
    evaluate->LiberaGpuRenderParticleBase = particleBase; // #278
    evaluate->LiberaGpuRenderParticleLayout = step->ParticleLayout;
    evaluate->LiberaGpuRenderOutputStride = uint32(step->RenderStride);
    evaluate->LiberaGpuRenderTime = render.Time;
    evaluate->LiberaGpuRenderSizeScale = render.SizeScale;
    evaluate->LiberaGpuRenderQualityTier = render.QualityTier;
    evaluate->LiberaGpuRenderFinishTime = render.Finish.X; // #290
    evaluate->LiberaGpuRenderFinishProgress = render.Finish.Y;
    evaluate->LiberaGpuRenderViewProjection = render.Projection;
    for (auto row = 0; row < 4; ++row)
    {
        evaluate->LiberaGpuRenderRows[row] = FVector4f(render.View.M[row][0], render.View.M[row][1], render.View.M[row][2], render.View.M[row][3]);
        evaluate->LiberaGpuRenderRows[row + 4] = FVector4f(render.Draw.M[row][0], render.Draw.M[row][1], render.Draw.M[row][2], render.Draw.M[row][3]);
    }
    TShaderMapRef<FLiberaGpuRenderGraphCS> evaluator(shaderMap);
    const auto groups = FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1);
    if (stages)
        stages->Add<FLiberaGpuRenderGraphStagePass>(ELiberaGpuStage::RenderGraph, 0, evaluator, evaluate, groups);
    else
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.RenderGraph", profileName), evaluator, evaluate, groups);
    return outputs;
}

FRDGBufferRef AddLiberaGpuRenderGraphBatchPass(FRDGBuilder& graph, FRDGBufferSRVRef particles, FRDGBufferSRVRef customData,
    FRDGBufferSRVRef segments, FRDGBufferSRVRef segmentOf, int32 count, const FLiberaGpuRenderView& render,
    ERHIFeatureLevel::Type featureLevel, const TCHAR* profileName)
{
    const auto* step = render.Step;
    FRDGBufferRef program = nullptr, registers = nullptr, outputs = nullptr;
    if (!particles || !segments || !segmentOf) return nullptr;
    RDG_EVENT_SCOPE_STAT(graph, LiberaFxGpuRenderGraph, "LiberaGpu.RenderGraphBatch");
    if (!LiberaGpuRenderGraphBuffers(graph, step, count, program, registers, outputs)) return nullptr;
    auto evaluate = graph.AllocParameters<FLiberaGpuRenderGraphBatchCS::FParameters>();
    evaluate->LiberaGpuRenderBatchParticles = particles;
    evaluate->LiberaGpuRenderBatchCustomData = LiberaGpuRenderGraphCustom(graph, customData);
    evaluate->LiberaGpuRenderBatchInstructions = graph.CreateSRV(program);
    evaluate->LiberaGpuRenderBatchRegisters = graph.CreateUAV(registers);
    evaluate->LiberaGpuRenderBatchOutputs = graph.CreateUAV(outputs);
    evaluate->LiberaGpuRenderBatchSegments = segments;
    evaluate->LiberaGpuRenderBatchSegmentOf = segmentOf;
    evaluate->LiberaGpuRenderBatchCapacity = uint32(count);
    evaluate->LiberaGpuRenderBatchOutputStride = uint32(step->RenderStride);
    evaluate->LiberaGpuRenderBatchTime = render.Time;
    evaluate->LiberaGpuRenderBatchViewProjection = render.Projection;
    evaluate->LiberaGpuRenderBatchPositionSlot = uint32(step->RenderPositionSlot);
    evaluate->LiberaGpuRenderBatchParticleLayout = step->ParticleLayout;
    TShaderMapRef<FLiberaGpuRenderGraphBatchCS> evaluator(GetGlobalShaderMap(featureLevel));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("%s.RenderGraphBatch", profileName), evaluator, evaluate,
        FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1));
    return outputs;
}

void AddLiberaGpuBillboardRasterPass(FRDGBuilder &graph, FLiberaGpuBillboardPassParameters *parameters,
                                           FIntRect rect, int32 count, ERHIFeatureLevel::Type featureLevel,
                                           const TCHAR *profileName,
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
        parameters->PS.PixelProgram = GWhiteTexture->TextureRHI;
        for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot) parameters->PS.PixelTexture[slot] = GWhiteTexture->TextureRHI;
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
        [parameters, vertexShader, pixelShader, rect, count, spriteParts, consumer, completion](FRHICommandList &commandList)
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
