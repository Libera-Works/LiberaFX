#include "LiberaProceduralGpu.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderCommandFence.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "DynamicRHI.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ShaderParameterStruct.h"
#include "UObject/Package.h"

class FLiberaProceduralCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaProceduralCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaProceduralCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaProceduralStepCount)
        SHADER_PARAMETER(int32, LiberaProceduralResultInput)
        SHADER_PARAMETER(uint32, LiberaProceduralResolution)
        SHADER_PARAMETER(float, LiberaProceduralLocalTime)
        SHADER_PARAMETER(uint32, LiberaProceduralFirstLine)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaProceduralRows)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, LiberaProceduralOutput)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LiberaProceduralTexture0)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LiberaProceduralTexture1)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LiberaProceduralTexture2)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LiberaProceduralTexture3)
        SHADER_PARAMETER_SAMPLER(SamplerState, sampler_linear_repeat)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaProceduralCS, "/LiberaGpu/Private/LiberaProcedural.usf", "Generate", SF_Compute);

struct FLiberaProceduralGpu::FState
{
    TRefCountPtr<FRDGPooledBuffer> Rows;
    FTextureRHIRef Output;
    FTextureRHIRef Textures[4];
    uint32 Resolution = 0, Steps = 0, BandLines = 0;
    int32 Result = 0;
    int32 RowFloats = 0;
    struct FUpload
    {
        TArray<float> Values;
        FRenderCommandFence Fence;
    };
    FUpload Uploads[3];
    uint32 NextUpload = 0;
};
FLiberaProceduralGpu::FLiberaProceduralGpu() : State(MakeShared<FState, ESPMode::ThreadSafe>()) {}
FLiberaProceduralGpu::~FLiberaProceduralGpu()
{
    for (auto& upload : State->Uploads)
    {
        upload.Fence.Wait();
    }
    const auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaProceduralRelease)([state](FRHICommandListImmediate&)
    {
        state->Rows.SafeRelease(); state->Output.SafeRelease();
        for (auto& texture : state->Textures)
        {
            texture.SafeRelease();
        }
    });
}
bool FLiberaProceduralGpu::Initialize(const LiberaProceduralPixelProgram& program, TConstArrayView<float> rows,
    TConstArrayView<UTexture*> textures, FString& error)
{
    const auto resolution = program.resolution;
    const auto rowCount = static_cast<uint32>(rows.Num() / 4);
    if (libera_procedural_pixel_validate(&program, rows.GetData(), rowCount, nullptr) != LIBERA_OK || textures.Num() != 4)
    {
        error = TEXT("Invalid procedural GPU resource limits.");
        return false;
    }
    if (const auto problem = liberafx::procedural_adapter::textureSizeProblem(resolution, GetMax2DTextureDimension()); !problem.empty())
    {
        error = UTF8_TO_TCHAR(problem.c_str());
        return false;
    }
    // The budget that the driver gives this program now, which is less than the card has. An RHI that does not know it leaves 0.
    auto memory = FRHIMemoryStats{};
    RHIGetMemoryStats(memory);
    if (const auto problem = liberafx::procedural_adapter::textureMemoryProblem(resolution, memory.BudgetLocal); !problem.empty())
    {
        error = UTF8_TO_TCHAR(problem.c_str());
        return false;
    }
    Output.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage()));
    Output->bCanCreateUAV = true; Output->bAutoGenerateMips = false;
    Output->AddressX = TA_Wrap; Output->AddressY = TA_Wrap;
    Output->InitCustomFormat(resolution, resolution, PF_FloatRGBA, true);
    Output->UpdateResourceImmediate(true);
    auto* outputResource = Output->GameThread_GetRenderTargetResource();
    if (!outputResource)
    {
        error = TEXT("Cannot create procedural render target.");
        return false;
    }
    State->Resolution = resolution; State->Steps = program.stepCount; State->Result = program.output;
    State->BandLines = libera_procedural_pixel_bake_lines(&program, rows.GetData(), rowCount);
    State->RowFloats = rows.Num();
    for (auto& upload : State->Uploads)
    {
        upload.Values.SetNumZeroed(FMath::Max(rows.Num(), 4));
    }
    auto inputs = TArray<FTextureResource*>{}; inputs.Reserve(4);
    for (auto* texture : textures)
    {
        inputs.Add(texture ? texture->GetResource() : nullptr);
    }
    const auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaProceduralInitialize)([state, outputResource, inputs = MoveTemp(inputs)](FRHICommandListImmediate&)
    {
        state->Output = outputResource->GetRenderTargetTexture();
        for (auto i = 0; i < 4; ++i)
        {
            state->Textures[i] = inputs[i] ? inputs[i]->TextureRHI : GWhiteTexture->TextureRHI;
        }
    });
    return true;
}
bool FLiberaProceduralGpu::Update(TConstArrayView<float> rows, double time)
{
    if (rows.Num() != State->RowFloats || !FMath::IsFinite(time) || FMath::Abs(time) > 1e9)
    {
        return false;
    }
    auto& upload = State->Uploads[State->NextUpload];
    // Several steps in one frame (a preview or a sequence that jumps, a long frame) can fill all three: wait, as the
    // instanced meshes and ribbons do. Giving up here would end the whole effect.
    if (!upload.Fence.IsFenceComplete())
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_ProceduralTexture_WaitUpload);
        upload.Fence.Wait();
    }
    FMemory::Memcpy(upload.Values.GetData(), rows.GetData(), rows.Num() * sizeof(float));
    const auto state = State; const auto slot = State->NextUpload;
    ENQUEUE_RENDER_COMMAND(LiberaProceduralDispatch)([state, slot, time](FRHICommandListImmediate& commandList)
    {
        if (!state->Output.IsValid())
        {
            return;
        }
        const auto& values = state->Uploads[slot].Values;
        // A long bake is several submissions, each a band of lines, so that none holds the GPU too long.
        for (auto line = 0u; line < state->Resolution; line += state->BandLines)
        {
            auto graph = FRDGBuilder(commandList);
            auto* buffer = state->Rows.IsValid() ? graph.RegisterExternalBuffer(state->Rows) :
                graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, values.Num() / 4), TEXT("LiberaProcedural.Rows"));
            if (line == 0) graph.QueueBufferUpload(buffer, values.GetData(), values.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy);
            auto* output = graph.RegisterExternalTexture(CreateRenderTarget(state->Output, TEXT("LiberaProcedural.Output")));
            auto* parameters = graph.AllocParameters<FLiberaProceduralCS::FParameters>();
            parameters->LiberaProceduralStepCount = state->Steps; parameters->LiberaProceduralResultInput = state->Result;
            parameters->LiberaProceduralResolution = state->Resolution; parameters->LiberaProceduralLocalTime = static_cast<float>(time);
            parameters->LiberaProceduralFirstLine = line;
            parameters->LiberaProceduralRows = graph.CreateSRV(buffer); parameters->LiberaProceduralOutput = graph.CreateUAV(output);
            parameters->LiberaProceduralTexture0 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[0], TEXT("LiberaProcedural.Texture0")));
            parameters->LiberaProceduralTexture1 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[1], TEXT("LiberaProcedural.Texture1")));
            parameters->LiberaProceduralTexture2 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[2], TEXT("LiberaProcedural.Texture2")));
            parameters->LiberaProceduralTexture3 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[3], TEXT("LiberaProcedural.Texture3")));
            parameters->sampler_linear_repeat = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
            TShaderMapRef<FLiberaProceduralCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaProcedural.Generate"), shader, parameters,
                FIntVector((state->Resolution + 7) / 8, (FMath::Min(state->BandLines, state->Resolution - line) + 7) / 8, 1));
            graph.QueueBufferExtraction(buffer, &state->Rows);
            graph.Execute();
            if (line + state->BandLines < state->Resolution) commandList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
        }
    });
    upload.Fence.BeginFence(); State->NextUpload = (State->NextUpload + 1) % 3;
    return true;
}
UTexture* FLiberaProceduralGpu::GetTexture() const { return Output.Get(); }
