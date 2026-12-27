// #336 (docs/design/gpu-small-systems.md): the drawing work of several GPU systems, stage by stage. A system's Render Graph,
// sort passes and instances wait for each other. Recorded one system after the other, the GPU runs empty at each of those
// waits; here every system's dispatches of one stage share a graph pass, so there is one wait a stage for all of them.
#pragma once
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

void LiberaGpuCountStagePass(uint64 dispatches); // LiberaGpuParticleDispatch.cpp
void LiberaGpuCountInstanceWork(int64 made, int64 kept); // #388: pending instance writes that the pool made, and the change of what it keeps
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

// Collects the dispatches of a group of systems; Flush adds their passes. The buffers and parameters are made while collecting.
class FLiberaGpuStages
{
public:
    // A dispatch of a work list (#574). Every one of a stage and step has the same module. step: the pass number inside a stage whose passes
    // depend on each other (the sort). parameters live as long as the graph.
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
    struct FDispatch
    {
        TShaderRef<FShader> Shader;
        const uint8* Parameters = nullptr;
        FIntVector Groups;
    };
    struct FStage
    {
        const FLiberaGpuModule* Module = nullptr;
        TArray<FDispatch, FRDGArrayAllocator> Dispatches;
    };
    static void AddPasses(FRDGBuilder& graph, const FStage& stage, const TCHAR* name);

    // All in the memory of the graph (#388): use an object of this class for one graph only.
    TSortedMap<uint32, FStage, FRDGArrayAllocator> Stages;
    TArray<FRDGBufferRef, FRDGArrayAllocator> Results;
    int64 Instances = 0;
    int32 Systems = 0;
};
