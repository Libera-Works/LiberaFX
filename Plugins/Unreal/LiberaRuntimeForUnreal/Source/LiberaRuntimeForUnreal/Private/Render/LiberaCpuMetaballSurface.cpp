#include "LiberaCpuMetaballSurface.h"
#include "LocalVertexFactory.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResourceUtils.h"
#include "SceneManagement.h"

namespace
{
FBufferRHIRef MakeBuffer(FRHICommandListBase& commandList, const TCHAR* name, uint32 bytes, uint32 stride, EBufferUsageFlags usage)
{
    return commandList.CreateBuffer(FRHIBufferCreateDesc::Create(name, bytes, stride, usage | EBufferUsageFlags::Static)
        .DetermineInitialState());
}

void Write(FRHICommandListBase& commandList, FRHIBuffer* buffer, const void* source, uint32 bytes)
{
    void* target = commandList.LockBuffer(buffer, 0, bytes, RLM_WriteOnly);
    FMemory::Memcpy(target, source, bytes);
    commandList.UnlockBuffer(buffer);
}

struct FStream final : FVertexBuffer
{
    FShaderResourceViewRHIRef View;
    void Make(FRHICommandListBase& commandList, const TCHAR* name, uint32 bytes, EPixelFormat format)
    {
        if (!IsInitialized()) InitResource(commandList);
        VertexBufferRHI = MakeBuffer(commandList, name, bytes, 0, EBufferUsageFlags::VertexBuffer | EBufferUsageFlags::ShaderResource);
        View = commandList.CreateShaderResourceView(VertexBufferRHI,
            FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(format));
    }
    void ReleaseRHI() override
    {
        View.SafeRelease();
        FVertexBuffer::ReleaseRHI();
    }
};
}

void FLiberaCpuMetaballSurface::FVertices::Reset(int32 vertices, int32 indices)
{
    Positions.Reset(vertices);
    Tangents.Reset(vertices * 2);
    TexCoords.Reset(vertices);
    Colors.Reset(vertices);
    Indices.Reset(indices);
}

void FLiberaCpuMetaballSurface::FVertices::Add(const FVector3f& position, const FVector3f& tangent, const FVector3f& normal,
    const FVector2f& uv, const FLinearColor& color)
{
    Positions.Add(position);
    Tangents.Add(FPackedNormal(FVector4f(tangent, 1.0f)));
    Tangents.Add(FPackedNormal(FVector4f(normal, 1.0f)));
    TexCoords.Add(uv);
    const auto half = [](float value) { return FMath::Clamp(value, -65504.0f, 65504.0f); };
    Colors.Add(FFloat16Color(FLinearColor(half(color.R), half(color.G), half(color.B), half(color.A))));
}

uint64 FLiberaCpuMetaballSurface::FVertices::Bytes() const
{
    return uint64(Positions.Num()) * (sizeof(FVector3f) + 2 * sizeof(FPackedNormal) + sizeof(FVector2f) + sizeof(FFloat16Color)) +
        uint64(Indices.Num()) * sizeof(uint32);
}

struct FLiberaCpuMetaballSurface::FState
{
    explicit FState(ERHIFeatureLevel::Type featureLevel) : Factory(featureLevel, "LiberaCpuMetaball"), FeatureLevel(featureLevel) {}
    FStream Positions, Tangents, TexCoords, Colors;
    FIndexBuffer Indices;
    FLocalVertexFactory Factory;
    const ERHIFeatureLevel::Type FeatureLevel;
    uint32 VertexCapacity = 0, IndexCapacity = 0, VertexCount = 0, IndexCount = 0;

    void Grow(FRHICommandListBase& commandList, uint32 vertices, bool halfColors)
    {
        VertexCapacity = vertices + vertices / 2;
        Positions.Make(commandList, TEXT("LiberaMetaballPositions"), VertexCapacity * sizeof(FVector3f), PF_R32_FLOAT);
        Tangents.Make(commandList, TEXT("LiberaMetaballTangents"), VertexCapacity * 2 * sizeof(FPackedNormal), PF_R8G8B8A8_SNORM);
        TexCoords.Make(commandList, TEXT("LiberaMetaballTexCoords"), VertexCapacity * sizeof(FVector2f), PF_G32R32F);
        const auto colorBytes = static_cast<uint32>(halfColors ? sizeof(FFloat16Color) : sizeof(FColor));
        Colors.Make(commandList, TEXT("LiberaMetaballColors"), VertexCapacity * colorBytes, halfColors ? PF_FloatRGBA : PF_R8G8B8A8);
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
        // The factory takes no other type than VET_Color; with manual fetch only the view below is read.
        data.ColorComponent = FVertexStreamComponent(&Colors, 0, colorBytes, VET_Color, EVertexStreamUsage::ManualFetch);
        data.ColorComponentsSRV = Colors.View;
        data.ColorIndexMask = ~0u;
        Factory.ReleaseResource();
        Factory.SetData(commandList, data);
        Factory.InitResource(commandList);
    }

    void Release()
    {
        Factory.ReleaseResource();
        Indices.ReleaseResource();
        for (auto* stream : {&Positions, &Tangents, &TexCoords, &Colors}) stream->ReleaseResource();
    }
};

FLiberaCpuMetaballSurface::FLiberaCpuMetaballSurface(ERHIFeatureLevel::Type featureLevel)
    : State(MakeShared<FState, ESPMode::ThreadSafe>(featureLevel)) {}

FLiberaCpuMetaballSurface::~FLiberaCpuMetaballSurface()
{
    const auto state = State;
    if (IsInRenderingThread())
    {
        state->Release();
    }
    else
    {
        ENQUEUE_RENDER_COMMAND(LiberaCpuMetaballRelease)([state](FRHICommandListImmediate&) { state->Release(); });
    }
}

void FLiberaCpuMetaballSurface::Upload(FRHICommandListBase& commandList, const FVertices& vertices, bool turned)
{
    auto& state = *State;
    const auto count = static_cast<uint32>(vertices.Positions.Num());
    const auto indexCount = static_cast<uint32>(vertices.Indices.Num());
    state.VertexCount = count;
    state.IndexCount = indexCount;
    if (count == 0 || indexCount == 0) return;
    const auto halfColors = state.Factory.GetType()->SupportsManualVertexFetch(state.FeatureLevel);
    if (count > state.VertexCapacity) state.Grow(commandList, count, halfColors);
    if (indexCount > state.IndexCapacity)
    {
        state.IndexCapacity = indexCount + indexCount / 2;
        if (!state.Indices.IsInitialized()) state.Indices.InitResource(commandList);
        state.Indices.IndexBufferRHI = MakeBuffer(commandList, TEXT("LiberaMetaballIndices"), state.IndexCapacity * sizeof(uint32),
            sizeof(uint32), EBufferUsageFlags::IndexBuffer);
    }
    Write(commandList, state.Positions.VertexBufferRHI, vertices.Positions.GetData(), count * sizeof(FVector3f));
    Write(commandList, state.Tangents.VertexBufferRHI, vertices.Tangents.GetData(), count * 2 * sizeof(FPackedNormal));
    Write(commandList, state.TexCoords.VertexBufferRHI, vertices.TexCoords.GetData(), count * sizeof(FVector2f));
    if (halfColors)
    {
        // The factory's shader swaps red and blue, as FColor needs it.
        auto* target = static_cast<FFloat16*>(commandList.LockBuffer(state.Colors.VertexBufferRHI, 0, count * sizeof(FFloat16Color), RLM_WriteOnly));
        for (const auto& color : vertices.Colors)
        {
            *target++ = color.B;
            *target++ = color.G;
            *target++ = color.R;
            *target++ = color.A;
        }
        commandList.UnlockBuffer(state.Colors.VertexBufferRHI);
    }
    else
    {
        auto* target = static_cast<FColor*>(commandList.LockBuffer(state.Colors.VertexBufferRHI, 0, count * sizeof(FColor), RLM_WriteOnly));
        for (const auto& color : vertices.Colors) *target++ = color.GetFloats().ToFColor(false);
        commandList.UnlockBuffer(state.Colors.VertexBufferRHI);
    }
    auto* indices = static_cast<uint32*>(commandList.LockBuffer(state.Indices.IndexBufferRHI, 0, indexCount * sizeof(uint32), RLM_WriteOnly));
    const auto* source = vertices.Indices.GetData();
    for (auto index = 0u; index + 2 < indexCount; index += 3)
    {
        indices[index] = source[index];
        indices[index + 1] = source[index + (turned ? 2 : 1)];
        indices[index + 2] = source[index + (turned ? 1 : 2)];
    }
    commandList.UnlockBuffer(state.Indices.IndexBufferRHI);
}

void FLiberaCpuMetaballSurface::Draw(const FPrimitiveSceneProxy& proxy, const FMaterialRenderProxy* material, int32 viewIndex,
    FMeshElementCollector& collector) const
{
    if (State->VertexCount == 0 || State->IndexCount == 0) return;
    auto& mesh = collector.AllocateMesh();
    auto& element = mesh.Elements[0];
    mesh.VertexFactory = &State->Factory;
    mesh.MaterialRenderProxy = material;
    element.IndexBuffer = &State->Indices;
    element.FirstIndex = 0;
    element.NumPrimitives = State->IndexCount / 3;
    element.MinVertexIndex = 0;
    element.MaxVertexIndex = State->VertexCount - 1;
    auto& uniform = collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
    auto parameters = FPrimitiveUniformShaderParametersBuilder{};
    proxy.BuildUniformShaderParameters(parameters);
    parameters.ReceivesDecals(false);
    uniform.Set(collector.GetRHICommandList(), parameters);
    element.PrimitiveUniformBufferResource = &uniform.UniformBuffer;
    mesh.ReverseCulling = proxy.IsLocalToWorldDeterminantNegative();
    mesh.Type = PT_TriangleList;
    mesh.DepthPriorityGroup = SDPG_World;
    mesh.bCanApplyViewModeOverrides = false;
    collector.AddMesh(viewIndex, mesh);
}
