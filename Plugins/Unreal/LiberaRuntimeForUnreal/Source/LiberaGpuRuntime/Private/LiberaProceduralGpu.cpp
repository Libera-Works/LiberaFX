#include "LiberaProceduralGpu.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderCommandFence.h"
#include "ShaderParameterStruct.h"
#include "UObject/Package.h"

class FLiberaProceduralCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaProceduralCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaProceduralCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaProceduralOperationCount)
        SHADER_PARAMETER(uint32, LiberaProceduralOutputRegister)
        SHADER_PARAMETER(uint32, LiberaProceduralResolution)
        SHADER_PARAMETER(float, LiberaProceduralLocalTime)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<PixelOperation>, LiberaProceduralOperations)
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
    TRefCountPtr<FRDGPooledBuffer> Operations;
    FTextureRHIRef Output;
    FTextureRHIRef Textures[4];
    uint32 Resolution = 0, Count = 0, OutputRegister = 0;
    struct FUpload
    {
        TArray<LiberaProceduralPixelOperation> Values;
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
        state->Operations.SafeRelease(); state->Output.SafeRelease();
        for (auto& texture : state->Textures)
        {
            texture.SafeRelease();
        }
    });
}
bool FLiberaProceduralGpu::Initialize(uint32 resolution, uint32 count, uint32 outputRegister,
    TConstArrayView<UTexture*> textures, FString& error)
{
    if (resolution < 16 || resolution > 1024 || (resolution & (resolution - 1)) != 0 || count == 0 || count > 32 ||
        outputRegister == 0 || outputRegister > count || textures.Num() != 4)
    {
        error = TEXT("Invalid procedural GPU resource limits.");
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
    State->Resolution = resolution; State->Count = count; State->OutputRegister = outputRegister;
    for (auto& upload : State->Uploads)
    {
        upload.Values.SetNumUninitialized(count);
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
bool FLiberaProceduralGpu::Update(const LiberaProceduralPixelOperation* operations, uint32 count, double time)
{
    if (!operations || count != State->Count || !FMath::IsFinite(time) || FMath::Abs(time) > 1e9)
    {
        return false;
    }
    auto& upload = State->Uploads[State->NextUpload];
    if (!upload.Fence.IsFenceComplete())
    {
        return false;
    }
    FMemory::Memcpy(upload.Values.GetData(), operations, count * sizeof(LiberaProceduralPixelOperation));
    const auto state = State; const auto slot = State->NextUpload;
    ENQUEUE_RENDER_COMMAND(LiberaProceduralDispatch)([state, slot, time](FRHICommandListImmediate& commandList)
    {
        if (!state->Output.IsValid())
        {
            return;
        }
        auto graph = FRDGBuilder(commandList);
        auto* buffer = state->Operations.IsValid() ? graph.RegisterExternalBuffer(state->Operations) :
            graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(LiberaProceduralPixelOperation), state->Count), TEXT("LiberaProcedural.Operations"));
        graph.QueueBufferUpload(buffer, state->Uploads[slot].Values.GetData(), state->Count * sizeof(LiberaProceduralPixelOperation), ERDGInitialDataFlags::NoCopy);
        auto* output = graph.RegisterExternalTexture(CreateRenderTarget(state->Output, TEXT("LiberaProcedural.Output")));
        auto* parameters = graph.AllocParameters<FLiberaProceduralCS::FParameters>();
        parameters->LiberaProceduralOperationCount = state->Count; parameters->LiberaProceduralOutputRegister = state->OutputRegister;
        parameters->LiberaProceduralResolution = state->Resolution; parameters->LiberaProceduralLocalTime = static_cast<float>(time);
        parameters->LiberaProceduralOperations = graph.CreateSRV(buffer); parameters->LiberaProceduralOutput = graph.CreateUAV(output);
        parameters->LiberaProceduralTexture0 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[0], TEXT("LiberaProcedural.Texture0")));
        parameters->LiberaProceduralTexture1 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[1], TEXT("LiberaProcedural.Texture1")));
        parameters->LiberaProceduralTexture2 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[2], TEXT("LiberaProcedural.Texture2")));
        parameters->LiberaProceduralTexture3 = graph.RegisterExternalTexture(CreateRenderTarget(state->Textures[3], TEXT("LiberaProcedural.Texture3")));
        parameters->sampler_linear_repeat = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
        TShaderMapRef<FLiberaProceduralCS> shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaProcedural.Generate"), shader, parameters,
            FIntVector((state->Resolution + 7) / 8, (state->Resolution + 7) / 8, 1));
        graph.QueueBufferExtraction(buffer, &state->Operations);
        graph.Execute();
    });
    upload.Fence.BeginFence(); State->NextUpload = (State->NextUpload + 1) % 3;
    return true;
}
UTexture* FLiberaProceduralGpu::GetTexture() const { return Output.Get(); }
