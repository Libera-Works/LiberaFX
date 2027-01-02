// #574 (docs/design/shared-plugin-code.md §2.1): the one executor of Core's GPU work lists (liberafx/engine/Gpu/LbGpuWork.h). It makes the
// buffers of a list and records its dispatches, each as a graph pass of its own or with those of other systems (LiberaGpuStages.h).
// It knows no feature: the parameters, shaders and constants of a module come from tables that the shader SDK writes.
#pragma once
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

class FLiberaGpuStages;

// One shader module as the executor needs it.
struct FLiberaGpuModule
{
    struct FCopy { uint16 To, From, Size; };    // constants of a list -> the parameter struct
    // A sampler is linear; it clamps or repeats, and a list has kLbUnbound for it. GraphTexture: read, and passes of the graph may have written it.
    // Image: written.
    enum class EKind : uint8 { Buffer, Texture, Sampler, Image, GraphTexture, SamplerRepeat };
    struct FBinding { uint16 Offset; bool bWrite; const TCHAR* Name; EKind Kind = EKind::Buffer; };
    struct FKernel { FShaderType* Type; const TCHAR* Name; }; // Name: a literal, graph passes keep the pointer
    const FShaderParametersMetadata* Parameters = nullptr;
    const FShaderParametersMetadata* Stage = nullptr; // kLbStagePassDispatches of them, first member of the struct
    uint32 Stride = 0;                                // of one of them in Stage
    TArray<FBinding> Bindings;
    TArray<FCopy> Copies;
    uint32 ConstantsSize = 0;
    TArray<FKernel> Kernels;
};

// A kernel of a module, for the generated files in Modules/ (SDK/LiberaFx.Shaders.Backends/UnrealShaderModule.cs).
#define LIBERA_GPU_WORK_KERNEL(Module, Kernel, Path) \
    class F##Module##Kernel##WorkCS : public FGlobalShader \
    { \
        DECLARE_GLOBAL_SHADER(F##Module##Kernel##WorkCS); \
        SHADER_USE_PARAMETER_STRUCT(F##Module##Kernel##WorkCS, FGlobalShader); \
        using FParameters = F##Module##Parameters; \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(F##Module##Kernel##WorkCS, Path, #Kernel, SF_Compute);

// Modules/*.generated.cpp
const FLiberaGpuModule& LiberaGpuParticleSortModule();
const FLiberaGpuModule& LiberaGpuParametersModule();
const FLiberaGpuModule& LiberaGpuSpriteModule();
const FLiberaGpuModule& LiberaGpuModelModule();
const FLiberaGpuModule& LiberaGpuRenderModule();
const FLiberaGpuModule& LiberaGpuRenderBatchModule();
const FLiberaGpuModule& LiberaGpuPointSetParticlesModule();
const FLiberaGpuModule& LiberaGpuPointSetTopologyModule();
const FLiberaGpuModule& LiberaGpuPointSetInstallModule();
const FLiberaGpuModule& LiberaGpuDrawBoxModule();
const FLiberaGpuModule& LiberaGpuStripBoxModule();
const FLiberaGpuModule& LiberaGpuConstraintModule();
const FLiberaGpuModule& LiberaGpuFieldReduceModule();
const FLiberaGpuModule& LiberaGpuFieldGatherModule();
const FLiberaGpuModule& LiberaGpuTopologyModule();
const FLiberaGpuModule& LiberaGpuTopologyJoinedModule();
const FLiberaGpuModule& LiberaGpuTopologyCustomModule();
const FLiberaGpuModule& LiberaGpuTopologyInterpolateModule();
const FLiberaGpuModule& LiberaGpuTopologyRenderModule();
const FLiberaGpuModule& LiberaGpuTopologySurfaceModule();
const FLiberaGpuModule& LiberaGpuMetaballModule();
const FLiberaGpuModule& LiberaGpuParticleBlendModule();
const FLiberaGpuModule& LiberaGpuReachModule();
LIBERAGPURUNTIME_API const FLiberaGpuModule& LiberaGpuModule();
const FLiberaGpuModule& LiberaFakeLightRowsModule();
const FLiberaGpuModule& LiberaGpuModelPlacesModule();
const FLiberaGpuModule& LiberaFluidModule(); // Fluid 2D
const FLiberaGpuModule& LiberaFluid3DModule();
const FLiberaGpuModule& LiberaFluid3DSurfaceEventsModule();
const FLiberaGpuModule& LiberaFluid3DTextureModule();
const FLiberaGpuModule& LiberaFluid3DLightModule();
const FLiberaGpuModule& LiberaFluid3DLightPointsModule();
const FLiberaGpuModule& LiberaProceduralModule();

// A buffer that the caller gives, in the order of Resource::external. View: a view it has already, else null. Texture: for a texture to read.
// Image: for a texture to write. GraphTexture: for a volume to read; one that the list writes and then reads has both.
struct FLiberaGpuWorkInput
{
    FRDGBufferRef Buffer = nullptr;
    FRDGBufferSRVRef View = nullptr;
    FRHITexture* Texture = nullptr;
    FRDGTextureUAVRef Image = nullptr;
    FRDGTextureRef GraphTexture = nullptr;
};

// Records the list and returns its buffers by resource index, in the memory of the graph. Render thread. profile: goes before the names of its passes.
// Its read-backs go to Core with their tags (LiberaGpuCopies.h). A list with stages has neither read-backs nor repeats.
TArrayView<FRDGBufferRef> AddLiberaGpuWork(FRDGBuilder& graph, const liberafx::gpu_work::List& list,
    TConstArrayView<FLiberaGpuWorkInput> inputs, FLiberaGpuStages* stages, const TCHAR* profile = nullptr,
    ERHIFeatureLevel::Type featureLevel = GMaxRHIFeatureLevel);

// Makes the pipelines of all kernels of a module before the first list needs them.
void WarmLiberaGpuModule(FRHICommandListImmediate& commands, const FLiberaGpuModule& module);

// Records a dispatch whose parameters the caller has filled. Used by the stages too.
void DispatchLiberaGpuWork(FRHIComputeCommandList& commands, const TShaderRef<FShader>& shader, const FShaderParametersMetadata* metadata,
    const void* parameters, const FIntVector& groups);
