// GPU Metaball Renderer (docs/design/metaball-renderer.md): a fused iso-surface of the live GPU
// particles, built and drawn without CPU readback. Per frame, in one render command after the simulation:
//   1. the step's Render Graph runs for the render camera (LiberaGpuRenderGraph.usf): position, radius,
//      weight and colour per particle;
//   2. the Shader SDK kernels of LiberaGpuMetaball.usf: Clear -> ReduceBounds -> FinalizeBounds ->
//      ClearGrid -> Splat -> March -> FinalizeDraw (host-space vertices and the clamped vertex count);
//   3. LiberaGpuMetaballVertexWriter.usf copies them into the local vertex factory's buffers and writes
//      the indexed indirect arguments, which FLiberaGpuMetaballSurface::Draw submits with the material.
#include "LiberaGpuState.h"
#include "LiberaGpuMetaballSurface.h"
#include "LocalVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RawIndexBuffer.h"
#include "SceneManagement.h"
#include "liberafx/LbMetaballMesher.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaGpuMetaballParameters, )
    // Generated from Runtime/Shared/Shaders/GpuMetaball (gpu-metaball). Every kernel binds the whole set.
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaMetaballParticle>, LiberaGpuMetaballParticles)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaGpuMetaballOutputs)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int>, LiberaGpuMetaballTriTable)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballBounds)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballGrid)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuMetaballDrawArgs)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaMetaballVertex>, LiberaGpuMetaballVertices)
    SHADER_PARAMETER(uint32, LiberaGpuMetaballCapacity)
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

class FLiberaGpuMetaballVertexWriterCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FLiberaGpuMetaballVertexWriterCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuMetaballVertexWriterCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<LiberaMetaballVertex>, LiberaMetaballVertices)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaMetaballDrawArgs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, LiberaMetaballPositions)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaMetaballTangents)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, LiberaMetaballTexCoords)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaMetaballColors)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaMetaballIndirectArgs)
        SHADER_PARAMETER(uint32, LiberaMetaballMaxVertices)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuMetaballVertexWriterCS, "/LiberaGpu/Private/LiberaGpuMetaballVertexWriter.usf", "WriteVertices", SF_Compute);

namespace
{
// A vertex stream whose buffer the metaball compute writes (an RDG pooled buffer with vertex usage).
class FLiberaGpuMetaballVertexBuffer final : public FVertexBuffer
{
public:
    TRefCountPtr<FRDGPooledBuffer> Pooled;
    FShaderResourceViewRHIRef View;
    EPixelFormat ViewFormat = PF_R32_FLOAT;
    void InitRHI(FRHICommandListBase& commandList) override
    {
        VertexBufferRHI = Pooled.IsValid() ? Pooled->GetRHI() : nullptr;
        if (VertexBufferRHI.IsValid())
            View = commandList.CreateShaderResourceView(VertexBufferRHI,
                FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(ViewFormat));
    }
    void ReleaseRHI() override
    {
        View.SafeRelease();
        FVertexBuffer::ReleaseRHI();
    }
};
}

struct FLiberaGpuMetaballSurface::FState
{
    explicit FState(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices)
        : Factory(featureLevel, "LiberaGpuMetaball"), MaxVertices(maxVertices) {}
    FLiberaGpuMetaballVertexBuffer Positions, Tangents, TexCoords, Colors;
    TRefCountPtr<FRDGPooledBuffer> Args;
    TRefCountPtr<FRDGPooledBuffer> TriTable;
    FRawStaticIndexBuffer Indices;
    FLocalVertexFactory Factory;
    const uint32 MaxVertices;
    // Render thread: set once the factory and its buffers are initialized (after the first write).
    bool bReady = false;

    // Render thread, after the graph that created the pooled buffers executed.
    void InitFactory(FRHICommandListBase& commandList)
    {
        Positions.ViewFormat = PF_R32_FLOAT;
        Tangents.ViewFormat = PF_R8G8B8A8_SNORM;
        TexCoords.ViewFormat = PF_G32R32F;
        Colors.ViewFormat = PF_R8G8B8A8;
        for (auto* buffer : {&Positions, &Tangents, &TexCoords, &Colors}) buffer->InitResource(commandList);
        auto data = FLocalVertexFactory::FDataType{};
        data.PositionComponent = FVertexStreamComponent(&Positions, 0, sizeof(FVector3f), VET_Float3);
        data.PositionComponentSRV = Positions.View;
        data.TangentBasisComponents[0] = FVertexStreamComponent(&Tangents, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentBasisComponents[1] = FVertexStreamComponent(&Tangents, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentsSRV = Tangents.View;
        data.TextureCoordinates.Add(FVertexStreamComponent(&TexCoords, 0, sizeof(FVector2f), VET_Float2, EVertexStreamUsage::ManualFetch));
        data.TextureCoordinatesSRV = TexCoords.View;
        data.NumTexCoords = 1;
        data.LightMapCoordinateIndex = 0;
        data.ColorComponent = FVertexStreamComponent(&Colors, 0, sizeof(FColor), VET_Color, EVertexStreamUsage::ManualFetch);
        data.ColorComponentsSRV = Colors.View;
        data.ColorIndexMask = ~0u;
        Factory.SetData(commandList, data);
        Factory.InitResource(commandList);
        // Three vertices a triangle, in order: the identity index list of the indexed indirect draw.
        auto indices = TArray<uint32>{};
        indices.SetNumUninitialized(int32(MaxVertices));
        for (uint32 index = 0; index < MaxVertices; ++index) indices[int32(index)] = index;
        Indices.SetIndices(indices, EIndexBufferStride::Force32Bit);
        Indices.InitResource(commandList);
        bReady = true;
    }

    void Release()
    {
        if (!bReady) return;
        Factory.ReleaseResource();
        Indices.ReleaseResource();
        for (auto* buffer : {&Positions, &Tangents, &TexCoords, &Colors}) buffer->ReleaseResource();
        bReady = false;
    }
};

FLiberaGpuMetaballSurface::FLiberaGpuMetaballSurface(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices)
    : State(MakeShared<FState, ESPMode::ThreadSafe>(featureLevel, FMath::Max(3u, maxVertices - maxVertices % 3u)))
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
    int32 viewIndex, FMeshElementCollector& collector) const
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
    mesh.ReverseCulling = proxy.IsLocalToWorldDeterminantNegative();
    mesh.Type = PT_TriangleList;
    mesh.DepthPriorityGroup = SDPG_World;
    mesh.bCanApplyViewModeOverrides = false;
    collector.AddMesh(viewIndex, mesh);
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
        if (!consumer || !consumer->Owner->Particles) return;
        const auto featureLevel = GMaxRHIFeatureLevel;
        const auto maxVertices = target->MaxVertices;
        const auto resolution = uint32(FMath::Clamp(step->MetaballMaxGridResolution, 8, 96));
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.Metaball");
            // The surface's retained buffers: created by the first write, registered afterwards.
            const auto retained = [&graph](TRefCountPtr<FRDGPooledBuffer>& stored, const FRDGBufferDesc& desc,
                const TCHAR* name) -> FRDGBufferRef
            {
                if (stored.IsValid()) return graph.RegisterExternalBuffer(stored);
                const auto buffer = graph.CreateBuffer(desc, name);
                stored = graph.ConvertToExternalBuffer(buffer);
                return buffer;
            };
            const auto vertexDesc = [](uint32 elements)
            {
                auto desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), elements);
                desc.Usage |= EBufferUsageFlags::VertexBuffer | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::UnorderedAccess;
                return desc;
            };
            const auto positions = retained(target->Positions.Pooled, vertexDesc(maxVertices * 3u), TEXT("LiberaGpu.MetaballPositions"));
            const auto tangents = retained(target->Tangents.Pooled, vertexDesc(maxVertices * 2u), TEXT("LiberaGpu.MetaballTangents"));
            const auto texCoords = retained(target->TexCoords.Pooled, vertexDesc(maxVertices * 2u), TEXT("LiberaGpu.MetaballTexCoords"));
            const auto colors = retained(target->Colors.Pooled, vertexDesc(maxVertices), TEXT("LiberaGpu.MetaballColors"));
            const auto newArgs = !target->Args.IsValid();
            const auto args = retained(target->Args,
                FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndexedIndirectParameters>(1), TEXT("LiberaGpu.MetaballArgs"));
            // A new surface draws nothing until its first complete build.
            if (newArgs) AddClearUAVPass(graph, graph.CreateUAV(args, PF_R32_UINT), 0u);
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

            const auto particles = graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->Particles));
            const auto customData = consumer->Owner->CustomData ? graph.CreateSRV(graph.RegisterExternalBuffer(consumer->Owner->CustomData)) : nullptr;
            const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, *step, cameraProjection);
            const auto outputs = AddLiberaGpuRenderGraphPass(graph, particles, customData, count, render, featureLevel, *state->ProfileName);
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
                auto* shaderMap = GetGlobalShaderMap(featureLevel);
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

                auto* write = graph.AllocParameters<FLiberaGpuMetaballVertexWriterCS::FParameters>();
                write->LiberaMetaballVertices = graph.CreateSRV(vertices);
                write->LiberaMetaballDrawArgs = graph.CreateSRV(drawArgs);
                write->LiberaMetaballPositions = graph.CreateUAV(positions, PF_R32_FLOAT);
                write->LiberaMetaballTangents = graph.CreateUAV(tangents, PF_R32_UINT);
                write->LiberaMetaballTexCoords = graph.CreateUAV(texCoords, PF_R32_FLOAT);
                write->LiberaMetaballColors = graph.CreateUAV(colors, PF_R32_UINT);
                write->LiberaMetaballIndirectArgs = graph.CreateUAV(args, PF_R32_UINT);
                write->LiberaMetaballMaxVertices = maxVertices;
                FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.Metaball.WriteVertices"),
                    TShaderMapRef<FLiberaGpuMetaballVertexWriterCS>(shaderMap), write,
                    FIntVector(int32(FMath::DivideAndRoundUp(maxVertices, 64u)), 1, 1));
            }
            // The scene draws these outside the graph: leave them readable as vertices and indirect arguments.
            for (const auto buffer : {positions, tangents, texCoords, colors})
                graph.SetBufferAccessFinal(buffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
            graph.SetBufferAccessFinal(args, ERHIAccess::IndirectArgs | ERHIAccess::SRVMask);
        }
        graph.Execute();
        if (!target->bReady) target->InitFactory(commandList);
    });
    return true;
}
