// GPU Metaball Renderer (docs/design/metaball-renderer.md): a fused iso-surface of the live GPU
// particles, built and drawn without CPU readback. Per frame, in one render command after the simulation:
//   1. the step's Render Graph runs for the render camera (LiberaGpuRenderGraph.usf): position, radius,
//      weight and colour per particle;
//   2. the Shader SDK kernels of LiberaGpuMetaball.usf: Clear -> ReduceBounds -> FinalizeBounds ->
//      ClearGrid -> Splat -> March -> FinalizeDraw (host-space vertices and the clamped vertex count);
//   3. LiberaGpuMetaballVertexWriter.usf copies them into the local vertex factory's buffers and writes
//      the indexed indirect arguments, which FLiberaGpuMetaballSurface::Draw submits with the material.
#include "LiberaGpuState.h"
#include "LiberaGpuSurfaceState.h"
#include "LocalVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RawIndexBuffer.h"
#include "SceneManagement.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuMetaballParameters, )
    // Generated from Core/Shared/Shaders/GpuMetaball (gpu-metaball). Every kernel binds the whole set.
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaParticle>, LiberaGpuMetaballParticles)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuMetaballOutputs)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int>, LiberaGpuMetaballTriTable)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballGrid)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballDrawArgs)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaMetaballVertex>, LiberaGpuMetaballVertices)
    SHADER_PARAMETER(uint32, LiberaGpuMetaballCapacity)
    SHADER_PARAMETER(uint32, LiberaGpuMetaballParticleBase) // #278: the system's first particle in its pool
    SHADER_PARAMETER(uint32, LiberaGpuMetaballOutputStride)
    SHADER_PARAMETER(FUintVector4, LiberaGpuMetaballSlots)
    SHADER_PARAMETER(float, LiberaGpuMetaballIsoLevel)
    SHADER_PARAMETER(float, LiberaGpuMetaballVoxelSize)
    SHADER_PARAMETER(uint32, LiberaGpuMetaballMaxGridResolution)
    SHADER_PARAMETER(uint32, LiberaGpuMetaballMaxVertices)
    SHADER_PARAMETER_ARRAY(FVector4f, LiberaGpuMetaballRows, [3])
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_GPU_METABALL_KERNEL(ClassName, Entry) \
    class ClassName : public FGlobalShader \
    { \
    public: \
        using FParameters = FLiberaGpuMetaballParameters; \
        DECLARE_GLOBAL_SHADER(ClassName); \
        SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaGpuMetaball.usf", Entry, SF_Compute)

LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballClearCS, "Clear");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballReduceBoundsCS, "ReduceBounds");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballFinalizeBoundsCS, "FinalizeBounds");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballClearGridCS, "ClearGrid");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballSplatCS, "Splat");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballMarchCS, "March");
LIBERA_GPU_METABALL_KERNEL(FLiberaGpuMetaballFinalizeDrawCS, "FinalizeDraw");
#undef LIBERA_GPU_METABALL_KERNEL

IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballVertexWriterCS, "/LiberaGpu/Private/LiberaGpuMetaballVertexWriter.usf", "WriteVertices", SF_Compute);


FLiberaGpuMetaballSurface::FLiberaGpuMetaballSurface(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices, uint32 uvChannels)
    : State(MakeShared<FState, ESPMode::ThreadSafe>(featureLevel, FMath::Max(3u, maxVertices - maxVertices % 3u), uvChannels))
{
}

FLiberaGpuMetaballSurface::~FLiberaGpuMetaballSurface()
{
    const auto state = State;
    if (IsInRenderingThread())
    {
        state->Release();
    }
    else
    {
        ENQUEUE_RENDER_COMMAND(LiberaGpuMetaballSurfaceRelease)([state](FRHICommandListImmediate&) { state->Release(); });
    }
}

uint32 FLiberaGpuMetaballSurface::GetMaxVertices() const
{
    return State->MaxVertices;
}

void FLiberaGpuMetaballSurface::Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material,
    int32 viewIndex, FMeshElementCollector& collector, bool turned) const
{
    if (!State->bReady || !State->Args.IsValid() || !material) return;
    auto& mesh = collector.AllocateMesh();
    auto& element = mesh.Elements[0];
    mesh.VertexFactory = &State->Factory;
    mesh.MaterialRenderProxy = material;
    element.IndexBuffer = &State->Indices;
    element.FirstIndex = 0;
    // No primitive count: the compute's FRHIDrawIndexedIndirectParameters give the index count.
    element.NumPrimitives = 0;
    element.IndirectArgsBuffer = State->Args->GetRHI();
    element.IndirectArgsOffset = 0;
    element.MinVertexIndex = 0;
    element.MaxVertexIndex = State->MaxVertices - 1;
    auto& uniform = collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
    auto builder = FPrimitiveUniformShaderParametersBuilder{};
    proxy.BuildUniformShaderParameters(builder);
    uniform.Set(collector.GetRHICommandList(), builder);
    element.PrimitiveUniformBufferResource = &uniform.UniformBuffer;
    mesh.ReverseCulling = proxy.IsLocalToWorldDeterminantNegative() != turned;
    mesh.Type = PT_TriangleList;
    mesh.DepthPriorityGroup = SDPG_World;
    mesh.bCanApplyViewModeOverrides = false;
    collector.AddMesh(viewIndex, mesh);
}

void AddLiberaGpuSurfaceWritePasses(FRDGBuilder& graph, FLiberaGpuMetaballSurface::FState& target, FRDGBufferRef vertices,
    FRDGBufferRef drawArgs, FGlobalShaderMap* shaderMap, const TCHAR* name)
{
    const auto maxVertices = target.MaxVertices;
    // The surface's retained buffers: created by the first write, registered afterwards.
    const auto retained = [&graph](TRefCountPtr<FRDGPooledBuffer>& stored, const FRDGBufferDesc& desc,
        const TCHAR* debugName) -> FRDGBufferRef
    {
        if (stored.IsValid()) return graph.RegisterExternalBuffer(stored);
        const auto buffer = graph.CreateBuffer(desc, debugName);
        stored = graph.ConvertToExternalBuffer(buffer);
        return buffer;
    };
    const auto vertexDesc = [](uint32 elements)
    {
        auto desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), elements);
        desc.Usage |= EBufferUsageFlags::VertexBuffer | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::UnorderedAccess;
        return desc;
    };
    const auto positions = retained(target.Positions.Pooled, vertexDesc(maxVertices * 3u), TEXT("LiberaGpu.SurfacePositions"));
    const auto tangents = retained(target.Tangents.Pooled, vertexDesc(maxVertices * 2u), TEXT("LiberaGpu.SurfaceTangents"));
    const auto texCoords = retained(target.TexCoords.Pooled, vertexDesc(maxVertices * 2u * target.UvChannels), TEXT("LiberaGpu.SurfaceTexCoords"));
    const auto colors = retained(target.Colors.Pooled, vertexDesc(maxVertices * (target.bHalfColors ? 2u : 1u)), TEXT("LiberaGpu.SurfaceColors"));
    const auto newArgs = !target.Args.IsValid();
    const auto args = retained(target.Args,
        FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndexedIndirectParameters>(1), TEXT("LiberaGpu.SurfaceArgs"));
    // A new surface draws nothing until its first complete build.
    if (newArgs) AddClearUAVPass(graph, graph.CreateUAV(args, PF_R32_UINT), 0u);
    if (vertices && drawArgs)
    {
        auto* write = graph.AllocParameters<FLiberaGpuMetaballVertexWriterCS::FParameters>();
        write->LiberaMetaballVertices = graph.CreateSRV(vertices);
        write->LiberaMetaballDrawArgs = graph.CreateSRV(drawArgs);
        write->LiberaMetaballPositions = graph.CreateUAV(positions, PF_R32_FLOAT);
        write->LiberaMetaballTangents = graph.CreateUAV(tangents, PF_R32_UINT);
        write->LiberaMetaballTexCoords = graph.CreateUAV(texCoords, PF_R32_FLOAT);
        write->LiberaMetaballColors = graph.CreateUAV(colors, PF_R32_UINT);
        write->LiberaMetaballIndirectArgs = graph.CreateUAV(args, PF_R32_UINT);
        write->LiberaMetaballMaxVertices = maxVertices;
        write->LiberaMetaballUvChannels = target.UvChannels;
        write->LiberaMetaballHalfColors = target.bHalfColors ? 1u : 0u;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.%s.WriteVertices", name),
            TShaderMapRef<FLiberaGpuMetaballVertexWriterCS>(shaderMap), write,
            FIntVector(int32(FMath::DivideAndRoundUp(maxVertices, 64u)), 1, 1));
    }
    // The scene draws these outside the graph: leave them readable as vertices and indirect arguments.
    for (const auto buffer : {positions, tangents, texCoords, colors})
        graph.SetBufferAccessFinal(buffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
    graph.SetBufferAccessFinal(args, ERHIAccess::IndirectArgs | ERHIAccess::SRVMask);
}

TArray<FString> ULiberaGpuEffectRuntime::GetMetaballSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bMetaball) steps.Add(step.Id);
    return steps;
}

int32 ULiberaGpuEffectRuntime::GetMetaballMaxVertices(const FString& flowId) const
{
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId && item.bMetaball; }) : nullptr;
    return step ? int32(liberafx::metaball::GpuVertexBudget(step->MetaballMaxGridResolution)) : 0;
}

bool ULiberaGpuEffectRuntime::WriteMetaballSurface(const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& surface,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection,
    float time)
{
    check(IsInGameThread());
    if (!State || !surface || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.bMetaball; }))
        return false;
    auto state = State.ToSharedRef();
    auto target = surface->State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuMetaballSurface)([state, target, flowId, cameraInverseView, cameraOrigin, cameraProjection, time](
        FRHICommandListImmediate& commandList)
    {
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; });
        const auto count = state->Capacity;
        if (!step || count <= 0) return;
        // Build only from the particles of the current scope; otherwise the surface keeps last frame's mesh.
        const auto consumer = FLiberaGpuParticleConsumerLease::AcquireLegacy(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        const auto featureLevel = GMaxRHIFeatureLevel;
        const auto maxVertices = target->MaxVertices;
        const auto resolution = uint32(FMath::Clamp(step->MetaballMaxGridResolution, 8, 96));
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.Metaball");
            FRDGBufferRef surfaceVertices = nullptr, surfaceArgs = nullptr;
            auto* shaderMap = GetGlobalShaderMap(featureLevel);
            FRDGBufferRef triTable = nullptr;
            if (target->TriTable.IsValid())
            {
                triTable = graph.RegisterExternalBuffer(target->TriTable);
            }
            else
            {
                triTable = CreateStructuredBuffer(graph, TEXT("LiberaGpu.MetaballTriTable"), sizeof(int32),
                    uint32(liberafx::metaball::kLbTriTableSize), liberafx::metaball::TriTable(),
                    uint32(liberafx::metaball::kLbTriTableSize * sizeof(int32)), ERDGInitialDataFlags::NoCopy);
                target->TriTable = graph.ConvertToExternalBuffer(triTable);
            }

            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnParticles())); // #250
            const auto customData = consumer->Owner->DrawnCustom() ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->DrawnCustom())) : nullptr;
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step, cameraProjection);
            const auto particleBase = consumer->Owner->DrawnBase(); // #278
            const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, featureLevel, *state->ProfileName,
                particleBase);
            if (outputs)
            {
                const auto bounds = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 16), TEXT("LiberaGpu.MetaballBounds"));
                const auto grid = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32),
                    resolution * resolution * resolution * 5u), TEXT("LiberaGpu.MetaballGrid"));
                const auto drawArgs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 4), TEXT("LiberaGpu.MetaballDrawArgs"));
                const auto vertices = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(64, maxVertices), TEXT("LiberaGpu.MetaballVertices"));
                const auto outputsView = graph.CreateSRV(outputs);
                const auto triTableView = graph.CreateSRV(triTable);
                const auto boundsView = graph.CreateUAV(bounds);
                const auto gridView = graph.CreateUAV(grid);
                const auto drawArgsView = graph.CreateUAV(drawArgs);
                const auto verticesView = graph.CreateUAV(vertices);
                const auto& host = render.EffectToHost;
                const auto addKernel = [&](auto shader, FRDGEventName&& name, FIntVector groups)
                {
                    auto* parameters = graph.AllocParameters<FLiberaGpuMetaballParameters>();
                    parameters->LiberaGpuMetaballParticles = particles;
                    parameters->LiberaGpuMetaballOutputs = outputsView;
                    parameters->LiberaGpuMetaballTriTable = triTableView;
                    parameters->LiberaGpuMetaballBounds = boundsView;
                    parameters->LiberaGpuMetaballGrid = gridView;
                    parameters->LiberaGpuMetaballDrawArgs = drawArgsView;
                    parameters->LiberaGpuMetaballVertices = verticesView;
                    parameters->LiberaGpuMetaballCapacity = uint32(count);
                    parameters->LiberaGpuMetaballParticleBase = particleBase;
                    parameters->LiberaGpuMetaballOutputStride = uint32(step->RenderStride);
                    parameters->LiberaGpuMetaballSlots = FUintVector4(step->RenderPositionSlot, step->RenderRightSlot,
                        step->RenderUpSlot, step->RenderColorSlot);
                    parameters->LiberaGpuMetaballIsoLevel = step->MetaballIsoLevel;
                    parameters->LiberaGpuMetaballVoxelSize = step->MetaballVoxelSize;
                    parameters->LiberaGpuMetaballMaxGridResolution = resolution;
                    parameters->LiberaGpuMetaballMaxVertices = maxVertices;
                    for (auto row = 0; row < 3; ++row)
                        parameters->LiberaGpuMetaballRows[row] = FVector4f(host.M[row][0], host.M[row][1], host.M[row][2], host.M[row][3]);
                    FComputeShaderUtils::AddPass(graph, MoveTemp(name), shader, parameters, groups);
                };
                const auto particleGroups = FIntVector(FMath::DivideAndRoundUp(count, 64), 1, 1);
                const auto cells = int32(FMath::DivideAndRoundUp(resolution - 1u, 4u));
                addKernel(TShaderMapRef<FLiberaGpuMetaballClearCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.Clear"), FIntVector(1, 1, 1));
                addKernel(TShaderMapRef<FLiberaGpuMetaballReduceBoundsCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.ReduceBounds"), particleGroups);
                addKernel(TShaderMapRef<FLiberaGpuMetaballFinalizeBoundsCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.FinalizeBounds"), FIntVector(1, 1, 1));
                addKernel(TShaderMapRef<FLiberaGpuMetaballClearGridCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.ClearGrid"),
                    FIntVector(int32(FMath::DivideAndRoundUp(resolution * resolution * resolution, 64u)), 1, 1)); // one thread a cell
                addKernel(TShaderMapRef<FLiberaGpuMetaballSplatCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.Splat"), particleGroups);
                addKernel(TShaderMapRef<FLiberaGpuMetaballMarchCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.March"), FIntVector(cells, cells, cells));
                addKernel(TShaderMapRef<FLiberaGpuMetaballFinalizeDrawCS>(shaderMap), RDG_EVENT_NAME("LiberaGpu.Metaball.FinalizeDraw"), FIntVector(1, 1, 1));
                surfaceVertices = vertices;
                surfaceArgs = drawArgs;
            }
            AddLiberaGpuSurfaceWritePasses(graph, *target, surfaceVertices, surfaceArgs, shaderMap, TEXT("Metaball"));
        }
        graph.Execute();
        if (!target->bReady) target->InitFactory(commandList);
    });
    return true;
}
