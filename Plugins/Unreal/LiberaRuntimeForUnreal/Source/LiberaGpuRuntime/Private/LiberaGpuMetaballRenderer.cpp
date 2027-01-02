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
#include "LiberaGpuWork.h"
#include "LocalVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RawIndexBuffer.h"
#include "SceneManagement.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballVertexWriterCS, "/LiberaGpu/Private/LiberaGpuMetaballVertexWriter.usf", "WriteVertices", SF_Compute);


FLiberaGpuMetaballSurface::FLiberaGpuMetaballSurface(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices, uint32 uvChannels, bool castsShadows)
    : State(MakeShared<FState, ESPMode::ThreadSafe>(featureLevel, FMath::Max(3u, maxVertices - maxVertices % 3u), uvChannels, castsShadows))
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

void FLiberaGpuMetaballSurface::Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material,
    int32 viewIndex, FMeshElementCollector& collector, bool turned, bool shadow) const
{
    if (!State->bReady || !State->Args.IsValid() || !material) return;
    auto& mesh = collector.AllocateMesh();
    auto& element = mesh.Elements[0];
    mesh.VertexFactory = &State->Factory;
    mesh.MaterialRenderProxy = material;
    element.IndexBuffer = &State->Indices;
    element.FirstIndex = 0;
    // No primitive count: the compute's FRHIDrawIndexedIndirectParameters give the index count.
    const auto whole = shadow && State->DrawsWholeShadow();
    element.NumPrimitives = whole ? State->MaxVertices / 3u : 0u;
    element.IndirectArgsBuffer = whole ? nullptr : State->Args->GetRHI();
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
    if (newArgs)
    {
        AddClearUAVPass(graph, graph.CreateUAV(args, PF_R32_UINT), 0u);
        if (target.bCastsShadows) AddClearUAVPass(graph, graph.CreateUAV(positions, PF_R32_FLOAT), 0.0f);
    }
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
        write->LiberaMetaballCastsShadows = target.DrawsWholeShadow() ? 1u : 0u;
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.%s.WriteVertices", name),
            TShaderMapRef<FLiberaGpuMetaballVertexWriterCS>(shaderMap), write,
            FIntVector(int32(FMath::DivideAndRoundUp(maxVertices, 64u)), 1, 1));
    }
    // The scene draws these outside the graph: leave them readable as vertices and indirect arguments.
    for (const auto buffer : {positions, tangents, texCoords, colors})
        graph.SetBufferAccessFinal(buffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
    graph.SetBufferAccessFinal(args, ERHIAccess::IndirectArgs | ERHIAccess::SRVMask);
}

TArray<FString> FLiberaGpuEffectRuntime::GetMetaballSteps() const
{
    auto steps = TArray<FString>{};
    if (State)
        for (const auto& step : State->Flow)
            if (step.Kind == TEXT("RenderSprite") && step.bMetaball) steps.Add(step.Id);
    return steps;
}

int32 FLiberaGpuEffectRuntime::GetMetaballMaxVertices(const FString& flowId) const
{
    const auto* step = State ? State->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId && item.bMetaball; }) : nullptr;
    return step ? int32(liberafx::metaball::GpuVertexBudget(step->MetaballMaxGridResolution)) : 0;
}

bool FLiberaGpuEffectRuntime::WriteMetaballSurface(const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& surface,
    const FString& flowId, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection)
{
    check(IsInGameThread());
    if (!State || !surface || !bIsPlaying ||
        !State->Flow.ContainsByPredicate([&](const auto& step) { return step.Id == flowId && step.bMetaball; }))
        return false;
    auto state = State.ToSharedRef();
    auto target = surface->State;
    LiberaGpuAfterSteps([state, target, flowId, cameraInverseView, cameraOrigin, cameraProjection](
        FRHICommandListImmediate& commandList)
    {
        const auto* step = state->Flow.FindByPredicate([&](const auto& item) { return item.Id == flowId; });
        const auto count = state->Capacity;
        if (target->bReleased || !step || count <= 0) return;
        // Build only from the particles of the current scope; otherwise the surface keeps last frame's mesh.
        const auto consumer = FLiberaGpuParticleConsumerLease::Acquire(state->ParticleResources);
        if (!consumer || !consumer->Owner->ParticleBuffer()) return;
        const auto featureLevel = GMaxRHIFeatureLevel;
        const auto maxVertices = target->MaxVertices;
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
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, *step, cameraProjection);
            const auto particleBase = consumer->Owner->DrawnBase(); // #278
            const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, count, render, featureLevel, *state->ProfileName,
                particleBase);
            if (outputs)
            {
                auto input = liberafx::gpu_work::MetaballInput{};
                input.count = uint32(count);
                input.particleBase = particleBase;
                input.particleLayout = step->ParticleLayout;
                input.outputStride = uint32(step->RenderStride);
                input.positionSlot = uint32(step->RenderPositionSlot);
                input.rightSlot = uint32(step->RenderRightSlot);
                input.upSlot = uint32(step->RenderUpSlot);
                input.colorSlot = uint32(step->RenderColorSlot);
                input.shapeSlot = uint32(step->RenderShapeSlot);
                input.maxGridResolution = uint32(FMath::Max(step->MetaballMaxGridResolution, 0));
                input.maxVertices = maxVertices;
                input.isoLevel = step->MetaballIsoLevel;
                input.voxelSize = step->MetaballVoxelSize;
                for (auto row = 0; row < 3; ++row)
                    for (auto lane = 0; lane < 4; ++lane) input.rows[row][lane] = render.EffectToHost.M[row][lane];
                static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
                builder.reset();
                const auto surface = liberafx::gpu_work::addMetaballs(builder, input, {0, 1, 2});
                const auto buffers = AddLiberaGpuWork(graph, builder.view(), {{nullptr, particles}, {outputs, nullptr}, {triTable, nullptr}}, nullptr,
                    nullptr, featureLevel);
                surfaceVertices = buffers[surface.vertices];
                surfaceArgs = buffers[surface.drawArgs];
            }
            AddLiberaGpuSurfaceWritePasses(graph, *target, surfaceVertices, surfaceArgs, shaderMap, TEXT("Metaball"));
        }
        graph.Execute();
        if (!target->bReady) target->InitFactory(commandList);
    });
    return true;
}
