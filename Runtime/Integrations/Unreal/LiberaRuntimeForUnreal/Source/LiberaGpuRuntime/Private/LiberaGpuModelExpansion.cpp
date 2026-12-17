// #285 stage 2: the vertex-expansion route of a CPU Model Renderer (Render/LiberaGpuModelExpansion.h).
#include "LiberaGpuModelExpansion.h"
#include "LiberaGpuSurfaceState.h"
#include "LiberaGpuState.h"
#include "Engine/StaticMesh.h"
#include "GlobalShader.h"
#include "LocalVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "SceneManagement.h"
#include "ShaderParameterStruct.h"
#include "StaticMeshResources.h"

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaCpuModelExpandParameters, )
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaInstances)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaSource)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, LiberaSrcTexCoords)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaSrcColors)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaSrcIndices)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, LiberaPositions)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaTangents)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, LiberaTexCoords)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaColors)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, LiberaIndices)
    SHADER_PARAMETER(uint32, LiberaInstanceCount)
    SHADER_PARAMETER(uint32, LiberaVertexCount)
    SHADER_PARAMETER(uint32, LiberaSrcTexCoordCount)
    SHADER_PARAMETER(uint32, LiberaTexCoordCount)
    SHADER_PARAMETER(uint32, LiberaCustomChannel)
    SHADER_PARAMETER(uint32, LiberaHasColors)
    SHADER_PARAMETER(uint32, LiberaRowThreads)
    SHADER_PARAMETER(uint32, LiberaSourceFirst)
    SHADER_PARAMETER(uint32, LiberaTriangleCount)
    SHADER_PARAMETER(uint32, LiberaOutFirst)
END_SHADER_PARAMETER_STRUCT()

#define LIBERA_CPU_MODEL_EXPAND_KERNEL(ClassName, Entry) \
    class ClassName final : public FGlobalShader \
    { \
    public: \
        using FParameters = FLiberaCpuModelExpandParameters; \
        DECLARE_GLOBAL_SHADER(ClassName); \
        SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
        { \
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5); \
        } \
    }; \
    IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaCpuModelExpand.usf", Entry, SF_Compute)

LIBERA_CPU_MODEL_EXPAND_KERNEL(FLiberaCpuModelExpandVerticesCS, "WriteVertices");
LIBERA_CPU_MODEL_EXPAND_KERNEL(FLiberaCpuModelExpandIndicesCS, "WriteIndices");
#undef LIBERA_CPU_MODEL_EXPAND_KERNEL

// Unreal's local vertex factory reads at most 8 UV channels: the custom data takes the last two (UV6 = xy, UV7 = zw).
static constexpr int32 kLbExpandTexCoords = 8;
static constexpr int32 kLbExpandCustomChannel = kLbExpandTexCoords - 2;
// Copies a model may take in all (vertices): the vertex factory's buffers grow with it.
static constexpr int64 kLbExpandMaxVertices = 16 * 1024 * 1024;

struct FLiberaGpuModelExpansion::FState
{
    explicit FState(ERHIFeatureLevel::Type featureLevel) : Factory(featureLevel, "LiberaCpuModelExpansion") {}
    struct FSection
    {
        uint32 SourceFirst = 0;
        uint32 Triangles = 0;
        uint32 OutFirst = 0; // in indices, per instance: the section's copies start at OutFirst * Capacity
        int32 Material = 0;
    };
    FLiberaGpuMetaballVertexBuffer Positions, Tangents, TexCoords, Colors;
    // The 32-bit index buffer the WriteIndices kernel fills (drawn as an index buffer).
    class FExpandIndexBuffer final : public FIndexBuffer
    {
    public:
        TRefCountPtr<FRDGPooledBuffer> Pooled;
        void InitRHI(FRHICommandListBase&) override { IndexBufferRHI = Pooled.IsValid() ? Pooled->GetRHI() : nullptr; }
    } Indices;
    FLocalVertexFactory Factory;
    TArray<FVector4f> Source;
    TArray<FVector2f> SourceTexCoords;
    TArray<uint32> SourceColors;
    TArray<uint32> SourceIndices;
    TRefCountPtr<FRDGPooledBuffer> SourceBuffer, SourceTexCoordBuffer, SourceColorBuffer, SourceIndexBuffer;
    TArray<FSection> Sections;
    int32 Capacity = 0;
    uint32 VertexCount = 0;
    uint32 IndicesPerInstance = 0;
    uint32 SrcTexCoords = 0;
    uint32 TexCoordCount = 1;
    int32 CustomChannel = -1;
    bool bHasColors = false;
    // Render thread.
    int32 DrawnCount = 0;
    bool bReady = false;

    void InitFactory(FRHICommandListBase& commandList)
    {
        Positions.ViewFormat = PF_R32_FLOAT;
        Tangents.ViewFormat = PF_R8G8B8A8_SNORM;
        TexCoords.ViewFormat = PF_G32R32F;
        Colors.ViewFormat = PF_R8G8B8A8;
        for (auto* buffer : {&Positions, &Tangents, &TexCoords, &Colors}) buffer->InitResource(commandList);
        Indices.InitResource(commandList);
        auto data = FLocalVertexFactory::FDataType{};
        data.PositionComponent = FVertexStreamComponent(&Positions, 0, sizeof(FVector3f), VET_Float3);
        data.PositionComponentSRV = Positions.View;
        data.TangentBasisComponents[0] = FVertexStreamComponent(&Tangents, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentBasisComponents[1] = FVertexStreamComponent(&Tangents, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentsSRV = Tangents.View;
        // One interleaved stream of TexCoords float2 a vertex, as FStaticMeshVertexBuffer lays out full-precision UVs.
        const auto stride = uint32(sizeof(FVector2f)) * TexCoordCount;
        for (auto channel = 0u; channel < (TexCoordCount + 1u) / 2u; ++channel)
        {
            const auto pair = channel * 2u + 1u < TexCoordCount;
            data.TextureCoordinates.Add(FVertexStreamComponent(&TexCoords, sizeof(FVector2f) * channel * 2u, stride,
                pair ? VET_Float4 : VET_Float2, EVertexStreamUsage::ManualFetch));
        }
        data.TextureCoordinatesSRV = TexCoords.View;
        data.NumTexCoords = TexCoordCount;
        data.LightMapCoordinateIndex = 0;
        data.ColorComponent = FVertexStreamComponent(&Colors, 0, sizeof(FColor), VET_Color, EVertexStreamUsage::ManualFetch);
        data.ColorComponentsSRV = Colors.View;
        data.ColorIndexMask = ~0u;
        Factory.SetData(commandList, data);
        Factory.InitResource(commandList);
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

TSharedPtr<FLiberaGpuModelExpansion, ESPMode::ThreadSafe> FLiberaGpuModelExpansion::Create(UStaticMesh* mesh, int32 capacity,
    FString& reason)
{
    check(IsInGameThread());
    const auto* renderData = mesh ? mesh->GetRenderData() : nullptr;
    if (!renderData || renderData->LODResources.IsEmpty())
    {
        reason = TEXT("the model has no render data");
        return nullptr;
    }
    const auto& lod = renderData->LODResources[0];
    const auto& positions = lod.VertexBuffers.PositionVertexBuffer;
    const auto& vertices = lod.VertexBuffers.StaticMeshVertexBuffer;
    const auto& colors = lod.VertexBuffers.ColorVertexBuffer;
    const auto vertexCount = positions.GetNumVertices();
    auto indices = TArray<uint32>{};
    lod.IndexBuffer.GetCopy(indices);
    if (vertexCount == 0 || indices.IsEmpty() || !positions.GetVertexData() || !vertices.GetTangentData() ||
        !vertices.GetTexCoordData())
    {
        // Cooked builds keep a mesh's CPU copy only with Allow CPU Access.
        reason = TEXT("the model keeps no CPU copy of its vertices (Allow CPU Access)");
        return nullptr;
    }
    capacity = FMath::Max(capacity, 1);
    if (int64(vertexCount) * capacity > kLbExpandMaxVertices)
    {
        reason = FString::Printf(TEXT("%d copies of %u vertices exceed %lld"), capacity, vertexCount, kLbExpandMaxVertices);
        return nullptr;
    }
    auto expansion = TSharedPtr<FLiberaGpuModelExpansion, ESPMode::ThreadSafe>(new FLiberaGpuModelExpansion());
    auto state = MakeShared<FState, ESPMode::ThreadSafe>(GMaxRHIFeatureLevel);
    state->Capacity = capacity;
    state->VertexCount = vertexCount;
    state->SrcTexCoords = vertices.GetNumTexCoords();
    state->bHasColors = colors.GetNumVertices() == vertexCount && colors.GetVertexData() != nullptr;
    state->CustomChannel = int32(state->SrcTexCoords) <= kLbExpandCustomChannel ? kLbExpandCustomChannel : -1;
    state->TexCoordCount = state->CustomChannel >= 0 ? uint32(kLbExpandTexCoords) : FMath::Max(1u, state->SrcTexCoords);
    state->Source.SetNumUninitialized(int32(vertexCount) * 3);
    state->SourceTexCoords.SetNumZeroed(int32(vertexCount * FMath::Max(1u, state->SrcTexCoords)));
    if (state->bHasColors) state->SourceColors.SetNumUninitialized(int32(vertexCount));
    for (auto vertex = 0u; vertex < vertexCount; ++vertex)
    {
        const auto i = int32(vertex);
        state->Source[i * 3] = FVector4f(positions.VertexPosition(vertex), 1.0f);
        state->Source[i * 3 + 1] = vertices.VertexTangentX(vertex);
        state->Source[i * 3 + 2] = vertices.VertexTangentZ(vertex);
        for (auto channel = 0u; channel < state->SrcTexCoords; ++channel)
            state->SourceTexCoords[int32(vertex * state->SrcTexCoords + channel)] = vertices.GetVertexUV(vertex, channel);
        if (state->bHasColors) state->SourceColors[i] = colors.VertexColor(vertex).DWColor();
    }
    state->SourceIndices = MoveTemp(indices);
    for (const auto& section : lod.Sections)
    {
        auto& out = state->Sections.AddDefaulted_GetRef();
        out.SourceFirst = section.FirstIndex;
        out.Triangles = section.NumTriangles;
        out.OutFirst = state->IndicesPerInstance;
        out.Material = section.MaterialIndex;
        state->IndicesPerInstance += section.NumTriangles * 3u;
    }
    expansion->State = state;
    return expansion;
}

FLiberaGpuModelExpansion::~FLiberaGpuModelExpansion()
{
    const auto state = State;
    if (!state) return;
    if (IsInRenderingThread())
    {
        state->Release();
        return;
    }
    ENQUEUE_RENDER_COMMAND(LiberaCpuModelExpansionRelease)([state](FRHICommandListImmediate&) { state->Release(); });
}

int32 FLiberaGpuModelExpansion::GetCapacity() const { return State->Capacity; }
int32 FLiberaGpuModelExpansion::NumSections() const { return State->Sections.Num(); }
int32 FLiberaGpuModelExpansion::SectionMaterial(int32 section) const
{
    return State->Sections.IsValidIndex(section) ? State->Sections[section].Material : 0;
}
int32 FLiberaGpuModelExpansion::CustomChannel() const { return State->CustomChannel; }

uint64 FLiberaGpuModelExpansion::Bytes() const
{
    const auto vertices = uint64(State->VertexCount) * uint64(State->Capacity);
    return vertices * (12u + 8u + 4u + 8u * State->TexCoordCount) + uint64(State->IndicesPerInstance) * State->Capacity * 4u;
}

void FLiberaGpuModelExpansion::AddWritePasses(FRDGBuilder& graph, FRDGBuffer* instances, int32 count)
{
    auto& state = *State;
    const auto capacity = uint32(state.Capacity);
    const auto drawn = uint32(FMath::Clamp(count, 0, state.Capacity));
    const auto retained = [&graph](TRefCountPtr<FRDGPooledBuffer>& stored, const FRDGBufferDesc& desc, const TCHAR* name)
    {
        if (stored.IsValid()) return graph.RegisterExternalBuffer(stored);
        const auto buffer = graph.CreateBuffer(desc, name);
        stored = graph.ConvertToExternalBuffer(buffer);
        return buffer;
    };
    const auto uploaded = [&graph](TRefCountPtr<FRDGPooledBuffer>& stored, uint32 bytesPerElement, const void* data,
        uint32 elements, const TCHAR* name)
    {
        if (stored.IsValid()) return graph.RegisterExternalBuffer(stored);
        const auto buffer = CreateStructuredBuffer(graph, name, bytesPerElement, FMath::Max(elements, 1u), data,
            bytesPerElement * elements);
        stored = graph.ConvertToExternalBuffer(buffer);
        return buffer;
    };
    const auto vertexDesc = [](uint32 elements, EBufferUsageFlags kind)
    {
        auto desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), elements);
        desc.Usage |= kind | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::UnorderedAccess;
        return desc;
    };
    const auto vertices = state.VertexCount * capacity;
    const auto positions = retained(state.Positions.Pooled, vertexDesc(vertices * 3u, EBufferUsageFlags::VertexBuffer), TEXT("LiberaGpu.ExpandPositions"));
    const auto tangents = retained(state.Tangents.Pooled, vertexDesc(vertices * 2u, EBufferUsageFlags::VertexBuffer), TEXT("LiberaGpu.ExpandTangents"));
    const auto texCoords = retained(state.TexCoords.Pooled, vertexDesc(vertices * 2u * state.TexCoordCount, EBufferUsageFlags::VertexBuffer), TEXT("LiberaGpu.ExpandTexCoords"));
    const auto colors = retained(state.Colors.Pooled, vertexDesc(vertices, EBufferUsageFlags::VertexBuffer), TEXT("LiberaGpu.ExpandColors"));
    const auto indices = retained(state.Indices.Pooled, vertexDesc(FMath::Max(1u, state.IndicesPerInstance * capacity), EBufferUsageFlags::IndexBuffer), TEXT("LiberaGpu.ExpandIndices"));
    const auto source = uploaded(state.SourceBuffer, sizeof(FVector4f), state.Source.GetData(), uint32(state.Source.Num()), TEXT("LiberaGpu.ExpandSource"));
    const auto sourceTexCoords = uploaded(state.SourceTexCoordBuffer, sizeof(FVector2f), state.SourceTexCoords.GetData(), uint32(state.SourceTexCoords.Num()), TEXT("LiberaGpu.ExpandSourceUVs"));
    const auto sourceColors = uploaded(state.SourceColorBuffer, sizeof(uint32), state.SourceColors.GetData(), uint32(state.SourceColors.Num()), TEXT("LiberaGpu.ExpandSourceColors"));
    const auto sourceIndices = uploaded(state.SourceIndexBuffer, sizeof(uint32), state.SourceIndices.GetData(), uint32(state.SourceIndices.Num()), TEXT("LiberaGpu.ExpandSourceIndices"));
    auto* shaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    const auto make = [&](uint32 threads, FIntVector& groups)
    {
        auto* parameters = graph.AllocParameters<FLiberaCpuModelExpandParameters>();
        parameters->LiberaInstances = graph.CreateSRV(instances);
        parameters->LiberaSource = graph.CreateSRV(source);
        parameters->LiberaSrcTexCoords = graph.CreateSRV(sourceTexCoords);
        parameters->LiberaSrcColors = graph.CreateSRV(sourceColors);
        parameters->LiberaSrcIndices = graph.CreateSRV(sourceIndices);
        parameters->LiberaPositions = graph.CreateUAV(positions, PF_R32_FLOAT);
        parameters->LiberaTangents = graph.CreateUAV(tangents, PF_R32_UINT);
        parameters->LiberaTexCoords = graph.CreateUAV(texCoords, PF_R32_FLOAT);
        parameters->LiberaColors = graph.CreateUAV(colors, PF_R32_UINT);
        parameters->LiberaIndices = graph.CreateUAV(indices, PF_R32_UINT);
        parameters->LiberaInstanceCount = drawn;
        parameters->LiberaVertexCount = state.VertexCount;
        parameters->LiberaSrcTexCoordCount = state.SrcTexCoords;
        parameters->LiberaTexCoordCount = state.TexCoordCount;
        parameters->LiberaCustomChannel = state.CustomChannel >= 0 ? uint32(state.CustomChannel) : 0xFFFFFFFFu;
        parameters->LiberaHasColors = state.bHasColors ? 1u : 0u;
        // 2D dispatches past 65535 groups a row.
        const auto total = FMath::DivideAndRoundUp(FMath::Max(threads, 1u), 64u);
        const auto columns = FMath::Min(total, 65535u);
        groups = FIntVector(int32(columns), int32(FMath::DivideAndRoundUp(total, columns)), 1);
        parameters->LiberaRowThreads = columns * 64u;
        return parameters;
    };
    if (drawn > 0)
    {
        auto groups = FIntVector::ZeroValue;
        auto* write = make(drawn * state.VertexCount, groups);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.CpuModel.ExpandVertices"),
            TShaderMapRef<FLiberaCpuModelExpandVerticesCS>(shaderMap), write, groups);
        for (const auto& section : state.Sections)
        {
            if (section.Triangles == 0) continue;
            auto* indexWrite = make(drawn * section.Triangles, groups);
            indexWrite->LiberaSourceFirst = section.SourceFirst;
            indexWrite->LiberaTriangleCount = section.Triangles;
            indexWrite->LiberaOutFirst = section.OutFirst * capacity;
            FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.CpuModel.ExpandIndices"),
                TShaderMapRef<FLiberaCpuModelExpandIndicesCS>(shaderMap), indexWrite, groups);
        }
    }
    for (const auto buffer : {positions, tangents, texCoords, colors, indices})
        graph.SetBufferAccessFinal(buffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask);
    state.DrawnCount = int32(drawn);
}

void FLiberaGpuModelExpansion::WriteRows(TArray<FVector4f> rows, int32 count)
{
    check(IsInGameThread());
    auto self = State;
    count = FMath::Clamp(count, 0, FMath::Min(self->Capacity, rows.Num() / 4));
    if (rows.Num() < 4) rows.SetNumZeroed(4);
    // The expansion object itself is not shared with the render command: a stand-in over the same state writes.
    ENQUEUE_RENDER_COMMAND(LiberaCpuModelExpandRows)([self, rows = MoveTemp(rows), count](FRHICommandListImmediate& commandList)
    {
        FLiberaGpuModelExpansion writer;
        writer.State = self;
        FRDGBuilder graph(commandList);
        const auto instances = CreateStructuredBuffer(graph, TEXT("LiberaGpu.CpuModelRows"), sizeof(FVector4f),
            uint32(rows.Num()), rows.GetData(), uint32(rows.Num() * sizeof(FVector4f)));
        writer.AddWritePasses(graph, instances, count);
        graph.Execute();
        writer.InitAfterWrite(commandList);
        writer.State.Reset(); // the stand-in releases nothing (its destructor sees no state)
    });
}

void FLiberaGpuModelExpansion::Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material, int32 section,
    int32 viewIndex, FMeshElementCollector& collector) const
{
    const auto& state = *State;
    if (!state.bReady || !material || state.DrawnCount <= 0 || !state.Sections.IsValidIndex(section)) return;
    const auto& part = state.Sections[section];
    if (part.Triangles == 0) return;
    auto& mesh = collector.AllocateMesh();
    auto& element = mesh.Elements[0];
    mesh.VertexFactory = &state.Factory;
    mesh.MaterialRenderProxy = material;
    element.IndexBuffer = &state.Indices;
    element.FirstIndex = part.OutFirst * uint32(state.Capacity);
    element.NumPrimitives = part.Triangles * uint32(state.DrawnCount);
    element.MinVertexIndex = 0;
    element.MaxVertexIndex = state.VertexCount * uint32(state.Capacity) - 1u;
    auto& uniform = collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
    auto builder = FPrimitiveUniformShaderParametersBuilder{};
    proxy.BuildUniformShaderParameters(builder);
    uniform.Set(collector.GetRHICommandList(), builder);
    element.PrimitiveUniformBufferResource = &uniform.UniformBuffer;
    // Mirrored instances already wind the other way (WriteIndices); the primitive itself is a translation.
    mesh.ReverseCulling = proxy.IsLocalToWorldDeterminantNegative();
    mesh.Type = PT_TriangleList;
    mesh.DepthPriorityGroup = SDPG_World;
    mesh.bCanApplyViewModeOverrides = false;
    collector.AddMesh(viewIndex, mesh);
}

bool FLiberaGpuModelExpansion::Read(int32 count, TArray<float>& positions, TArray<float>& texCoords, int32& texCoordCount) const
{
    check(IsInGameThread());
    auto state = State;
    count = FMath::Clamp(count, 0, state->Capacity);
    texCoordCount = int32(state->TexCoordCount);
    auto ok = false;
    ENQUEUE_RENDER_COMMAND(LiberaCpuModelExpansionRead)([state, count, &positions, &texCoords, &ok](FRHICommandListImmediate& commandList)
    {
        if (!state->Positions.Pooled.IsValid() || !state->TexCoords.Pooled.IsValid() || count <= 0) return;
        const auto vertices = uint32(count) * state->VertexCount;
        FRHIGPUBufferReadback positionReadback(TEXT("LiberaGpu.ExpandPositionsRead"));
        FRHIGPUBufferReadback uvReadback(TEXT("LiberaGpu.ExpandUVsRead"));
        FRDGBuilder graph(commandList);
        AddEnqueueCopyPass(graph, &positionReadback, graph.RegisterExternalBuffer(state->Positions.Pooled), vertices * 12u);
        AddEnqueueCopyPass(graph, &uvReadback, graph.RegisterExternalBuffer(state->TexCoords.Pooled), vertices * 8u * state->TexCoordCount);
        graph.Execute();
        if (!WaitForLiberaGpuReadback(commandList, positionReadback) || !WaitForLiberaGpuReadback(commandList, uvReadback)) return;
        if (const auto* data = static_cast<const float*>(positionReadback.Lock(vertices * 12u)))
        {
            positions.Append(data, int32(vertices * 3u));
            positionReadback.Unlock();
        }
        if (const auto* data = static_cast<const float*>(uvReadback.Lock(vertices * 8u * state->TexCoordCount)))
        {
            texCoords.Append(data, int32(vertices * 2u * state->TexCoordCount));
            uvReadback.Unlock();
        }
        ok = positions.Num() == int32(vertices * 3u);
    });
    FlushRenderingCommands();
    return ok;
}

void FLiberaGpuModelExpansion::InitAfterWrite(FRHICommandListBase& commandList)
{
    if (!State->bReady && State->Positions.Pooled.IsValid()) State->InitFactory(commandList);
}
