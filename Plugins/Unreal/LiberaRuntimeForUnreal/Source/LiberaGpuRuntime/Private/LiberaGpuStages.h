// #336 (docs/design/gpu-small-systems.md): the drawing work of several GPU systems, stage by stage. A system's Render Graph,
// sort passes and instances wait for each other. Recorded one system after the other, the GPU runs empty at each of those
// waits; here every system's dispatches of one stage share a graph pass, so there is one wait a stage for all of them.
#pragma once
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

void LiberaGpuCountStagePass(uint64 dispatches); // LiberaGpuParticleDispatch.cpp
void LiberaGpuCountLonePass(); // a dispatch that has a graph pass of its own, outside the shared stages
struct FLiberaGpuModule; // LiberaGpuWork.h

// In the order they run. Dispatches of one stage (and step) never read what another of them writes.
enum class ELiberaGpuStage : uint8 { RenderGraph, Sort, SpriteInstances, ModelInstances, InstanceParameters }; // names: LiberaGpuStages.cpp

// SetGpuStaged (tests compare with false: one system after the other).
extern bool GLiberaGpuStaged;

// At most this many instances (slots x sprite parts) share their stages: their buffers live side by side until the last of
// them is read (docs/design/gpu-small-systems.md). A larger system is a group of its own.
constexpr int32 kLbStageGroupInstances = 65536;

// Dispatches in one graph pass; a stage with more systems adds more passes.
constexpr int32 kLbStagePassDispatches = 16;

// The parameters of one stage pass. File scope; Parameters is the FParameters of the stage's shaders.
#define LIBERA_GPU_STAGE_PASS(Name, Parameters) \
    BEGIN_SHADER_PARAMETER_STRUCT(Name, ) \
        SHADER_PARAMETER_STRUCT_ARRAY(Parameters, Systems, [kLbStagePassDispatches]) \
    END_SHADER_PARAMETER_STRUCT()

struct FLiberaGpuStage
{
    virtual ~FLiberaGpuStage() = default;
    virtual void AddPasses(FRDGBuilder& graph, const TCHAR* name) = 0;
};

template<typename FPass, typename FParameters>
struct TLiberaGpuStage final : FLiberaGpuStage
{
    struct FDispatch
    {
        FParameters* Parameters = nullptr;
        TFunction<void(FRHIComputeCommandList&, const FParameters&)> Run;
    };
    TArray<FDispatch> Dispatches;

    void AddPasses(FRDGBuilder& graph, const TCHAR* name) override
    {
        for (auto first = 0; first < Dispatches.Num(); first += kLbStagePassDispatches)
        {
            auto* pass = graph.AllocParameters<FPass>();
            auto runs = TArray<decltype(FDispatch::Run), TInlineAllocator<kLbStagePassDispatches>>{};
            for (auto index = first; index < FMath::Min(first + kLbStagePassDispatches, Dispatches.Num()); ++index)
            {
                pass->Systems[index - first] = *Dispatches[index].Parameters;
                runs.Add(MoveTemp(Dispatches[index].Run));
            }
            graph.AddPass(RDG_EVENT_NAME("LiberaGpu.Stage.%s x%d", name, runs.Num()), pass, ERDGPassFlags::Compute,
                [pass, runs = MoveTemp(runs)](FRDGAsyncTask, FRHIComputeCommandList& commands)
                {
                    for (auto index = 0; index < runs.Num(); ++index) runs[index](commands, pass->Systems[index]);
                });
            LiberaGpuCountStagePass(uint64(FMath::Min(kLbStagePassDispatches, Dispatches.Num() - first)));
        }
        Dispatches.Reset();
    }
};

// Collects the dispatches of a group of systems; Flush adds their passes. The buffers and parameters are made while collecting.
class FLiberaGpuStages
{
public:
    // Every Add of one stage uses the same FPass. step: the pass number inside a stage whose passes depend on each other (the sort).
    template<typename FPass, typename FShader>
    void Add(ELiberaGpuStage stage, int32 step, const TShaderMapRef<FShader>& shader,
        typename FShader::FParameters* parameters, FIntVector groups)
    {
        using FStage = TLiberaGpuStage<FPass, typename FShader::FParameters>;
        auto& slot = Stages.FindOrAdd(uint32(stage) << 16 | uint32(step));
        if (!slot) slot = MakeUnique<FStage>();
        ClearUnusedGraphResources(shader, parameters);
        static_cast<FStage*>(slot.Get())->Dispatches.Add({parameters,
            [shader, groups](FRHIComputeCommandList& commands, const typename FShader::FParameters& values)
            {
                FComputeShaderUtils::Dispatch(commands, shader, values, groups);
            }});
    }

    // The same for a dispatch of a work list (#574). parameters live as long as the graph.
    void AddWork(ELiberaGpuStage stage, int32 step, const FLiberaGpuModule& module, const TShaderRef<FShader>& shader, const uint8* parameters,
        const FIntVector& groups);

    // A buffer read after the stages: all of them become readable at once, not one before each reader.
    void AddResult(FRDGBufferRef buffer)
    {
        if (buffer) Results.Add(buffer);
    }

    // Before the first dispatch of a system with this many instances: the passes of the systems so far, when the group is full.
    void Begin(FRDGBuilder& graph, int32 instances)
    {
        if (Systems > 0 && Instances + instances > kLbStageGroupInstances) Flush(graph);
        Instances += instances;
        ++Systems;
    }

    void Flush(FRDGBuilder& graph);

private:
    TSortedMap<uint32, TUniquePtr<FLiberaGpuStage>> Stages;
    TArray<FRDGBufferRef> Results;
    int64 Instances = 0;
    int32 Systems = 0;
};

// A dispatch of a system's chain: a graph pass of its own, or (stages) part of its stage's. event: RDG_EVENT_NAME of a literal,
// because a formatted name costs time in each of the many passes of a sort.
template<typename FPass, typename FShader>
void AddLiberaGpuStageDispatch(FRDGBuilder& graph, FLiberaGpuStages* stages, ELiberaGpuStage stage, int32 step, FRDGEventName&& event,
    const TShaderMapRef<FShader>& shader, typename FShader::FParameters* parameters, FIntVector groups)
{
    if (stages) stages->Add<FPass>(stage, step, shader, parameters, groups);
    else
    {
        FComputeShaderUtils::AddPass(graph, MoveTemp(event), shader, parameters, groups);
        LiberaGpuCountLonePass();
    }
}
