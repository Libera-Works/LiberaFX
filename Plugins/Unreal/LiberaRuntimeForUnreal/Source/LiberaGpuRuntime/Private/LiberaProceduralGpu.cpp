#include "LiberaProceduralGpu.h"
#include "LiberaGpuWork.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderCommandFence.h"
#include "RHIGlobals.h"
#include "RHIStats.h"
#include "DynamicRHI.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"

struct FLiberaProceduralGpu::FState
{
    TRefCountPtr<FRDGPooledBuffer> Rows;
    FTextureRHIRef Output;
    FTextureRHIRef Textures[LIBERA_PIXEL_MAX_TEXTURES];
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
    if (libera_procedural_pixel_validate(&program, rows.GetData(), rowCount, nullptr) != LIBERA_OK || textures.Num() > LIBERA_PIXEL_MAX_TEXTURES)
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
    auto inputs = TArray<FTextureResource*>{}; inputs.Reserve(textures.Num());
    for (auto* texture : textures)
    {
        inputs.Add(texture ? texture->GetResource() : nullptr);
    }
    const auto state = State;
    ENQUEUE_RENDER_COMMAND(LiberaProceduralInitialize)([state, outputResource, inputs = MoveTemp(inputs)](FRHICommandListImmediate&)
    {
        state->Output = outputResource->GetRenderTargetTexture();
        for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
        {
            state->Textures[i] = inputs.IsValidIndex(i) && inputs[i] ? inputs[i]->TextureRHI : GWhiteTexture->TextureRHI;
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
        static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
        // A long bake is several submissions, each a band of lines, so that none holds the GPU too long.
        for (auto line = 0u; line < state->Resolution; line += state->BandLines)
        {
            auto graph = FRDGBuilder(commandList);
            auto* buffer = state->Rows.IsValid() ? graph.RegisterExternalBuffer(state->Rows) :
                graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, values.Num() / 4), TEXT("LiberaProcedural.Rows"));
            if (line == 0) graph.QueueBufferUpload(buffer, values.GetData(), values.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy);
            auto* output = graph.RegisterExternalTexture(CreateRenderTarget(state->Output, TEXT("LiberaProcedural.Output")));
            auto inputs = TArray<FLiberaGpuWorkInput, TInlineAllocator<2 + LIBERA_PIXEL_MAX_TEXTURES>>{};
            uint32 textures[LIBERA_PIXEL_MAX_TEXTURES];
            auto band = liberafx::gpu_work::ProceduralBandInput{};
            band.stepCount = state->Steps;
            band.result = state->Result;
            band.resolution = state->Resolution;
            band.localTime = static_cast<float>(time);
            band.firstLine = line;
            band.lines = state->BandLines;
            band.rows = uint32(inputs.Add({buffer}));
            band.output = uint32(inputs.Add({nullptr, nullptr, nullptr, graph.CreateUAV(output)}));
            band.textures = textures;
            for (auto texture = 0; texture < LIBERA_PIXEL_MAX_TEXTURES; ++texture)
                textures[texture] = uint32(inputs.Add({nullptr, nullptr, state->Textures[texture].GetReference()}));
            builder.reset();
            liberafx::gpu_work::addProceduralBand(builder, band);
            AddLiberaGpuWork(graph, builder.view(), inputs, nullptr);
            graph.QueueBufferExtraction(buffer, &state->Rows);
            graph.Execute();
            if (line + state->BandLines < state->Resolution) commandList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
        }
    });
    upload.Fence.BeginFence(); State->NextUpload = (State->NextUpload + 1) % 3;
    return true;
}
UTexture* FLiberaProceduralGpu::GetTexture() const { return Output.Get(); }
