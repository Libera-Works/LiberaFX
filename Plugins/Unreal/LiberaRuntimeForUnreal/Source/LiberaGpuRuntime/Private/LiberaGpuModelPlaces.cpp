#include "Gpu/LiberaGpuModelPlaces.h"
#include "Gpu/LiberaGpuModelShare.h"
#include "GPUSceneWriter.h"
#include "GlobalShader.h"
#include "LiberaGpuShaders.h"
#include "LiberaGpuWork.h"
#include "Misc/EngineVersionComparison.h"
#include "PrimitiveSceneDesc.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneUtils.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"

class FLiberaGpuModelRestCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuModelRestCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuModelRestCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, LiberaPrimitiveId)
        SHADER_PARAMETER(uint32, LiberaInstanceCount)
        SHADER_PARAMETER(uint32, LiberaPayloadDataFlags)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, GPUSceneWriterParameters)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
#if UE_VERSION_OLDER_THAN(5, 9, 0)
        return UseGPUScene(parameters.Platform);
#else
        return true;
#endif
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& parameters,
        FShaderCompilerEnvironment& environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(parameters, environment);
        environment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
        environment.SetDefine(TEXT("USE_GPU_SCENE_DATA_RW"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuModelRestCS, "/LiberaGpu/Private/LiberaGpuModelRest.usf", "RestInstances", SF_Compute);

namespace LiberaModelVelocity
{
static std::atomic<bool> GLooked{false};
static int32 GDrawsWithTables = 0; // render thread

int32 DrawsWithTables() { return GDrawsWithTables; }

void Look(const FSceneView& view)
{
    // The uses of the velocity that a view tells in public (FDeferredShadingSceneRenderer::ShouldRenderVelocities).
    const auto& flags = view.Family->EngineShowFlags;
    const auto& settings = view.FinalPostProcessSettings;
    const auto blurs = flags.PostProcessing && flags.MotionBlur && view.Family->bRealtimeUpdate && settings.MotionBlurAmount > 0.001f && settings.MotionBlurMax > 0.001f;
    const auto light = settings.DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::Lumen ||
        settings.DynamicGlobalIlluminationMethod == EDynamicGlobalIlluminationMethod::ScreenSpace ||
        settings.ReflectionMethod == EReflectionMethod::Lumen;
    if (blurs || IsTemporalAccumulationBasedMethod(view.AntiAliasingMethod) || (light && flags.GlobalIllumination) || flags.VisualizeMotionBlur || flags.VisualizeTemporalUpscaler)
        GLooked.store(true, std::memory_order_relaxed);
}

bool IsAsked()
{
    check(IsInGameThread());
    static auto last = uint64(0);
    static auto any = false;
    if (GLooked.exchange(false, std::memory_order_relaxed))
    {
        last = GFrameCounter;
        any = true;
    }
    return any && GFrameCounter <= last + 3; // the render thread is a frame or two behind
}
}

struct FLiberaGpuModelPlaces::FTables
{
    // Game thread
    uint32 Number = 0;
    int32 Entries = 0; // 0: there are none
    // Render thread
    struct FKept
    {
        TRefCountPtr<FRDGPooledBuffer> Buffers[2];
        liberafx::gpu_work::ModelPlacesState State;
        uint32 Number = 0, Dropped = 0;
    };
    TSharedRef<FKept, ESPMode::ThreadSafe> Kept = MakeShared<FKept, ESPMode::ThreadSafe>();

    ~FTables() { Drop(); }
    void Drop()
    {
        if (Entries == 0) return;
        Entries = 0;
        ENQUEUE_RENDER_COMMAND(LiberaGpuForgetModelPlaces)([kept = Kept, number = Number](FRHICommandListImmediate&)
        {
            if (kept->Number != 0) --LiberaModelVelocity::GDrawsWithTables;
            *kept = {};
            kept->Dropped = number; // a write that is still on its way makes them no more
        });
    }
};

FLiberaGpuModelPlaces::FLiberaGpuModelPlaces() : Tables(MakeShared<FTables, ESPMode::ThreadSafe>()) {}

int32 FLiberaGpuModelPlaces::Entries() const { return Tables->Entries; }

uint32 FLiberaGpuModelPlaces::Reserve(int32 entries)
{
    if (!LiberaModelVelocity::IsAsked()) return 0;
    if (entries > Tables->Entries || Tables->Entries == 0)
    {
        static auto numbers = uint32(0); // of all draws: a batch that goes to another primitive meets other tables
        Tables->Entries = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(entries, 16))));
        Tables->Number = ++numbers;
    }
    return Tables->Number;
}

void FLiberaGpuModelPlaces::Rest(FSceneInterface* scene, FPrimitiveSceneDesc* primitive, int32 instances, uint64 frame)
{
    check(IsInGameThread());
    if (Tables->Entries > 0 && !LiberaModelVelocity::IsAsked()) Tables->Drop();
    if (bAtRest || LastWrite >= frame || LastRun.load(std::memory_order_acquire) != LastWrite) return;
    if (!scene || !primitive || !primitive->GetSceneProxy() || instances <= 0) return;
    bAtRest = true;
    PRAGMA_DISABLE_DEPRECATION_WARNINGS // Experimental since 5.6; Engine/Plugins/PCG uses it the same way.
    scene->UpdatePrimitiveInstancesFromCompute(primitive, FGPUSceneWriteDelegate::CreateLambda(
        [instances](FRDGBuilder& graph, const FGPUSceneWriteDelegateParams& params)
    {
        if (params.PersistentPrimitiveId == uint32(INDEX_NONE) || params.InstanceSceneDataOffset == uint32(INDEX_NONE)) return;
        auto* rest = graph.AllocParameters<FLiberaGpuModelRestCS::FParameters>();
        rest->LiberaPrimitiveId = params.PersistentPrimitiveId;
        rest->LiberaInstanceCount = uint32(instances);
        rest->LiberaPayloadDataFlags = params.PackedInstanceSceneDataFlags;
        rest->GPUSceneWriterParameters = params.GPUWriteParams;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.ModelInstances.Rest"),
            ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, TShaderMapRef<FLiberaGpuModelRestCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)),
            rest, FComputeShaderUtils::GetGroupCountWrapped(FMath::DivideAndRoundUp(instances, 64)));
    }));
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

FRDGBufferRef FLiberaGpuModelPlaces::Add(FRDGBuilder& graph, const FLiberaGpuInstancePlaces& places, FRDGBufferRef instances, int32 instanceCount,
    const FVector& origin, const FLiberaGpuModelShare& share)
{
    check(IsInRenderingThread());
    auto& kept = *Tables->Kept;
    if (share.Tables == 0 || share.TableEntries <= 0 || places.Count <= 0 || share.Tables == kept.Dropped) return nullptr;
    if (kept.Number != share.Tables)
    {
        if (kept.Number == 0) ++LiberaModelVelocity::GDrawsWithTables;
        kept = {};
        kept.Number = share.Tables;
        for (auto& buffer : kept.Buffers)
            buffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(share.TableEntries) * (liberafx::gpu_work::kLbPlaceEntryBytes / 16)), TEXT("LiberaGpu.ModelPlaceTable"));
    }
    auto input = liberafx::gpu_work::ModelPlacesInput{};
    input.count = uint32(places.Count);
    input.particleBase = places.ParticleBase;
    input.particleLayout = places.ParticleLayout;
    input.entries = uint32(share.TableEntries);
    input.discontinuity = share.bPutElsewhere ? 1u : 0u;
    input.frame = share.Frame;
    for (auto axis = 0; axis < 3; ++axis) input.origin[axis] = origin[axis];
    const auto rows = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16, uint32(instanceCount) * (liberafx::gpu_work::kLbInstancePlaceBytes / 16)), TEXT("LiberaGpu.ModelPlacesBefore"));
    const FLiberaGpuWorkInput given[]{{places.Particles->GetParent(), places.Particles}, {instances, nullptr}, {places.Order->GetParent(), places.Order},
        {graph.RegisterExternalBuffer(kept.Buffers[0]), nullptr}, {graph.RegisterExternalBuffer(kept.Buffers[1]), nullptr}, {rows, nullptr}, {places.Of, nullptr}};
    auto buffers = liberafx::gpu_work::ModelPlacesBuffers{};
    buffers.instances = 1;
    buffers.order = places.bSorted ? 2u : liberafx::gpu_work::kLbUnbound;
    buffers.tables[0] = 3;
    buffers.tables[1] = 4;
    buffers.places = 5;
    buffers.placeEntries = places.Of ? 6u : liberafx::gpu_work::kLbUnbound;
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    liberafx::gpu_work::addModelPlaces(builder, input, buffers, kept.State);
    AddLiberaGpuWork(graph, builder.view(), given, nullptr);
    return rows;
}
