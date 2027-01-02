#include "LiberaGpuWork.h"
#include "LiberaGpuCopies.h"
#include "LiberaGpuStages.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"

namespace
{
const FLiberaGpuModule& ModuleOf(uint32 index)
{
    switch (liberafx::gpu_work::Module(index))
    {
    case liberafx::gpu_work::Module::InstanceParameters: return LiberaGpuParametersModule();
    case liberafx::gpu_work::Module::SpriteInstances: return LiberaGpuSpriteModule();
    case liberafx::gpu_work::Module::ModelInstances: return LiberaGpuModelModule();
    case liberafx::gpu_work::Module::RenderGraph: return LiberaGpuRenderModule();
    case liberafx::gpu_work::Module::RenderGraphBatch: return LiberaGpuRenderBatchModule();
    case liberafx::gpu_work::Module::PointSetParticles: return LiberaGpuPointSetParticlesModule();
    case liberafx::gpu_work::Module::PointSetTopology: return LiberaGpuPointSetTopologyModule();
    case liberafx::gpu_work::Module::PointSetInstall: return LiberaGpuPointSetInstallModule();
    case liberafx::gpu_work::Module::DrawBox: return LiberaGpuDrawBoxModule();
    case liberafx::gpu_work::Module::StripBox: return LiberaGpuStripBoxModule();
    case liberafx::gpu_work::Module::Constraint: return LiberaGpuConstraintModule();
    case liberafx::gpu_work::Module::FieldReduce: return LiberaGpuFieldReduceModule();
    case liberafx::gpu_work::Module::FieldGather: return LiberaGpuFieldGatherModule();
    case liberafx::gpu_work::Module::Topology: return LiberaGpuTopologyModule();
    case liberafx::gpu_work::Module::TopologyJoined: return LiberaGpuTopologyJoinedModule();
    case liberafx::gpu_work::Module::TopologyCustom: return LiberaGpuTopologyCustomModule();
    case liberafx::gpu_work::Module::TopologyInterpolate: return LiberaGpuTopologyInterpolateModule();
    case liberafx::gpu_work::Module::TopologyRender: return LiberaGpuTopologyRenderModule();
    case liberafx::gpu_work::Module::TopologySurface: return LiberaGpuTopologySurfaceModule();
    case liberafx::gpu_work::Module::Metaball: return LiberaGpuMetaballModule();
    case liberafx::gpu_work::Module::ParticleBlend: return LiberaGpuParticleBlendModule();
    case liberafx::gpu_work::Module::Reach: return LiberaGpuReachModule();
    case liberafx::gpu_work::Module::Particles: return LiberaGpuModule();
    case liberafx::gpu_work::Module::FakeLightRows: return LiberaFakeLightRowsModule();
    case liberafx::gpu_work::Module::ModelPlaces: return LiberaGpuModelPlacesModule();
    case liberafx::gpu_work::Module::Fluid2D: return LiberaFluidModule();
    case liberafx::gpu_work::Module::Fluid3D: return LiberaFluid3DModule();
    case liberafx::gpu_work::Module::Fluid3DSurfaceEvents: return LiberaFluid3DSurfaceEventsModule();
    case liberafx::gpu_work::Module::Fluid3DVolumeTexture: return LiberaFluid3DTextureModule();
    case liberafx::gpu_work::Module::Fluid3DLight: return LiberaFluid3DLightModule();
    case liberafx::gpu_work::Module::Fluid3DLightPoints: return LiberaFluid3DLightPointsModule();
    case liberafx::gpu_work::Module::Procedural: return LiberaProceduralModule();
    default: check(index == uint32(liberafx::gpu_work::Module::ParticleSort)); return LiberaGpuParticleSortModule();
    }
}

// The buffers and views of one list, each made when it is first used.
struct FLiberaGpuWorkBuffers
{
    FRDGBuilder& Graph;
    const liberafx::gpu_work::List& List;
    TConstArrayView<FLiberaGpuWorkInput> Inputs;
    TArrayView<FRDGBufferRef> Buffers; // these three in the memory of the graph (#388)
    TArrayView<FRDGBufferSRVRef> Reads;
    TArrayView<FRDGBufferUAVRef> Writes;

    FLiberaGpuWorkBuffers(FRDGBuilder& graph, const liberafx::gpu_work::List& list, TConstArrayView<FLiberaGpuWorkInput> inputs)
        : Graph(graph), List(list), Inputs(inputs), Buffers(graph.AllocPODArrayView<FRDGBufferRef>(list.resourceCount)),
          Reads(graph.AllocPODArrayView<FRDGBufferSRVRef>(list.resourceCount)), Writes(graph.AllocPODArrayView<FRDGBufferUAVRef>(list.resourceCount))
    {
        for (auto& view : Reads) view = nullptr;
        for (auto& view : Writes) view = nullptr;
        for (auto index = 0u; index < list.resourceCount; ++index)
        {
            const auto& resource = list.resources[index];
            if (resource.external != liberafx::gpu_work::kLbUnbound)
            {
                const auto& input = inputs[int32(resource.external)];
                Buffers[int32(index)] = input.Buffer;
                Reads[int32(index)] = input.View;
                if (resource.clear) AddClearUAVPass(graph, static_cast<FRDGBufferUAVRef>(View(index, true)), 0u);
                continue;
            }
            const auto* name = ModuleOf(resource.module).Bindings[int32(resource.slot)].Name;
            Buffers[int32(index)] = resource.dataSize
                ? CreateStructuredBuffer(graph, name, resource.stride, resource.count, list.data + resource.dataOffset, resource.dataSize)
                : graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(resource.stride, resource.count), name);
            if (resource.clear) AddClearUAVPass(graph, static_cast<FRDGBufferUAVRef>(View(index, true)), 0u);
        }
    }

    void* View(uint32 index, bool write)
    {
        const auto at = int32(index);
        if (write)
        {
            if (!Writes[at]) Writes[at] = Graph.CreateUAV(Buffers[at]);
            return Writes[at];
        }
        // A buffer that a list makes for a binding it has nothing for: no dispatch writes it, and a graph refuses to read such a one.
        const auto& resource = List.resources[index];
        if (!Reads[at] && !Writes[at] && resource.external == liberafx::gpu_work::kLbUnbound && resource.dataSize == 0)
            return Graph.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(Graph, resource.stride));
        if (!Reads[at]) Reads[at] = Graph.CreateSRV(Buffers[at]);
        return Reads[at];
    }
};
}

void DispatchLiberaGpuWork(FRHIComputeCommandList& commands, const TShaderRef<FShader>& shader, const FShaderParametersMetadata* metadata,
    const void* parameters, const FIntVector& groups)
{
    auto* compute = shader.GetComputeShader();
    SetComputePipelineState(commands, {compute, shader.GetSpecializationConstants()});
    ValidateShaderParameters(shader, metadata, parameters);
    SetShaderParameters(commands, compute, shader->Bindings, metadata, parameters, GetSpecializationResourceExclusions(shader));
    commands.DispatchComputeShader(groups.X, groups.Y, groups.Z);
    UnsetShaderUAVs(commands, shader, compute);
}

void WarmLiberaGpuModule(FRHICommandListImmediate& commands, const FLiberaGpuModule& module)
{
    const auto* shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    for (const auto& kernel : module.Kernels)
    {
        const auto shader = shaders->GetShader(kernel.Type);
        if (shader.IsValid()) PipelineStateCache::GetAndOrCreateComputePipelineState(commands, shader.GetComputeShader(), false);
    }
}

TArrayView<FRDGBufferRef> AddLiberaGpuWork(FRDGBuilder& graph, const liberafx::gpu_work::List& list,
    TConstArrayView<FLiberaGpuWorkInput> inputs, FLiberaGpuStages* stages, const TCHAR* profile, ERHIFeatureLevel::Type featureLevel)
{
    auto clears = false; // they count without a dispatch, too
    for (auto index = 0u; index < list.resourceCount; ++index) clears |= list.resources[index].clear != 0;
    if (list.dispatchCount == 0 && !clears) return {};
    // Core and this executor are built together, so a list it cannot record is a mistake in the code.
    checkf(!stages || (list.repeatCount == 0 && list.readbackCount == 0), TEXT("LIBERA FX: a GPU work list whose dispatches run in stages has repeats or read-backs."));
    for (auto index = 0u; index < list.resourceCount; ++index)
    {
        const auto& resource = list.resources[index];
        const auto* input = resource.external != liberafx::gpu_work::kLbUnbound ? &inputs[int32(resource.external)] : nullptr;
        checkf(resource.kind == 0 ? resource.clear == 0 || !input || input->Buffer : resource.kind == liberafx::gpu_work::kLbTexture && resource.clear == 0 && input && (input->Texture || input->Image || input->GraphTexture),
            TEXT("LIBERA FX: a GPU work list has a resource that this executor does not know, or clears a buffer that was given as a view."));
    }
    const auto* shaders = GetGlobalShaderMap(featureLevel);
    auto buffers = FLiberaGpuWorkBuffers(graph, list, inputs);
    // further: of a Repeat's later rounds, where their constants lie behind those of the first.
    const auto record = [&](uint32 index, uint32 further)
    {
        const auto& dispatch = list.dispatches[index];
        checkf(dispatch.indirect == liberafx::gpu_work::kLbUnbound, TEXT("LIBERA FX: this executor of GPU work lists has no indirect dispatch."));
        const auto& module = ModuleOf(dispatch.module);
        check(dispatch.constantsSize == module.ConstantsSize);
        auto* parameters = static_cast<uint8*>(graph.Alloc(module.Stride, SHADER_PARAMETER_STRUCT_ALIGNMENT));
        FMemory::Memzero(parameters, module.Stride);
        for (auto slot = 0; slot < module.Bindings.Num(); ++slot)
        {
            const auto resource = list.bindings[dispatch.bindings + uint32(slot)];
            const auto& binding = module.Bindings[slot];
            auto& parameter = *reinterpret_cast<void**>(parameters + binding.Offset);
            if (binding.Kind == FLiberaGpuModule::EKind::Sampler) parameter = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
            else if (binding.Kind == FLiberaGpuModule::EKind::SamplerRepeat) parameter = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
            else if (resource == liberafx::gpu_work::kLbUnbound) continue;
            else if (binding.Kind == FLiberaGpuModule::EKind::Texture) parameter = inputs[int32(list.resources[resource].external)].Texture;
            else if (binding.Kind == FLiberaGpuModule::EKind::GraphTexture) parameter = inputs[int32(list.resources[resource].external)].GraphTexture;
            else if (binding.Kind == FLiberaGpuModule::EKind::Image) parameter = inputs[int32(list.resources[resource].external)].Image;
            else parameter = buffers.View(resource, binding.bWrite);
        }
        const auto* constants = list.data + dispatch.constants + further;
        for (const auto& copy : module.Copies) FMemory::Memcpy(parameters + copy.To, constants + copy.From, copy.Size);
        const auto shader = shaders->GetShader(module.Kernels[int32(dispatch.kernel)].Type);
        const auto groups = FIntVector(int32(dispatch.groups[0]), int32(dispatch.groups[1]), int32(dispatch.groups[2]));
        ClearUnusedGraphResourcesImpl(shader->Bindings, module.Parameters, parameters, {});
        if (stages)
        {
            stages->AddWork(ELiberaGpuStage(dispatch.stage), int32(dispatch.step), module, shader, parameters, groups);
            return;
        }
        const auto* name = module.Kernels[int32(dispatch.kernel)].Name;
        graph.AddPass(profile ? RDG_EVENT_NAME("%s.%s", profile, name) : FRDGEventName(1, name), module.Parameters, parameters, ERDGPassFlags::Compute,
            [shader, metadata = module.Parameters, parameters, groups](FRDGAsyncTask, FRHIComputeCommandList& commands)
            {
                DispatchLiberaGpuWork(commands, shader, metadata, parameters, groups);
            });
        LiberaGpuCountLonePass();
    };
    auto copied = 0u, repeated = 0u; // both arrays are in the order of the dispatches
    const auto copy = [&](uint32 done)
    {
        for (; copied < list.readbackCount && list.readbacks[copied].after == done; ++copied)
        {
            const auto& item = list.readbacks[copied];
            const auto buffer = buffers.Buffers[int32(item.resource)];
            LiberaGpuCopies::Enqueue(graph, buffer, item.bytes ? item.bytes : uint32(buffer->Desc.GetSize()), item.tag);
        }
    };
    for (auto index = 0u; index < list.dispatchCount;)
    {
        copy(index);
        auto once = liberafx::gpu_work::Repeat{index, 1, 1, 0};
        if (repeated < list.repeatCount && list.repeats[repeated].first == index) once = list.repeats[repeated++];
        for (auto round = 0u; round < once.rounds; ++round)
            for (auto at = 0u; at < once.count; ++at) record(index + at, round * once.constantsStride);
        index += once.count;
    }
    copy(list.dispatchCount);
    checkf(copied == list.readbackCount && repeated == list.repeatCount, TEXT("LIBERA FX: a repeat or a read-back of a GPU work list has no place in its order."));
    return buffers.Buffers;
}

// ---- Stages of several systems (LiberaGpuStages.h) ----

void FLiberaGpuStages::AddPasses(FRDGBuilder& graph, const FStage& stage, const TCHAR* name)
{
    const auto& module = *stage.Module;
    const auto size = module.Stage->GetSize();
    for (auto first = 0; first < stage.Dispatches.Num(); first += kLbStagePassDispatches)
    {
        const auto count = FMath::Min(kLbStagePassDispatches, stage.Dispatches.Num() - first);
        auto* pass = static_cast<uint8*>(graph.Alloc(size, SHADER_PARAMETER_STRUCT_ALIGNMENT));
        FMemory::Memzero(pass, size);
        auto runs = TArray<FDispatch, TInlineAllocator<kLbStagePassDispatches>>{};
        for (auto index = 0; index < count; ++index)
        {
            const auto& run = stage.Dispatches[first + index];
            FMemory::Memcpy(pass + index * int32(module.Stride), run.Parameters, module.Stride);
            runs.Add(run);
        }
        graph.AddPass(RDG_EVENT_NAME("LiberaGpu.Stage.%s x%d", name, count), module.Stage, pass, ERDGPassFlags::Compute,
            [&module, pass, runs = MoveTemp(runs)](FRDGAsyncTask, FRHIComputeCommandList& commands)
            {
                for (auto index = 0; index < runs.Num(); ++index)
                    DispatchLiberaGpuWork(commands, runs[index].Shader, module.Parameters, pass + index * int32(module.Stride), runs[index].Groups);
            });
        LiberaGpuCountStagePass(uint64(count));
    }
}

void FLiberaGpuStages::AddWork(ELiberaGpuStage stage, int32 step, const FLiberaGpuModule& module, const TShaderRef<FShader>& shader,
    const uint8* parameters, const FIntVector& groups)
{
    auto& work = Stages.FindOrAdd(uint32(stage) << 16 | uint32(step));
    if (!work.Module) work.Module = &module;
    check(work.Module == &module); // one kind of parameters for a stage
    work.Dispatches.Add({shader, parameters, groups});
}
