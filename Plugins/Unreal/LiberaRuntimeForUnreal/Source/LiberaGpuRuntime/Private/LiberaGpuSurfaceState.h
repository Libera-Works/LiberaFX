// The retained geometry of a GPU surface (FLiberaGpuMetaballSurface): the local vertex factory's buffers and the indexed
// indirect arguments that the metaball compute (LiberaGpuMetaballRenderer.cpp) and, #181, a GPU Ribbon Renderer with an
// Engine Material (LiberaGpuTopologySurface.cpp) write each frame. Both build vertices in one layout (position, normal,
// colour, uv0; three per triangle) and a vertex count, which AddLiberaGpuSurfaceWritePasses copies into the buffers.
#pragma once
#include "LiberaGpuMetaballSurface.h"
#include "GlobalShader.h"
#include "LocalVertexFactory.h"
#include "RawIndexBuffer.h"
#include "RenderGraphBuilder.h"
#include "RenderUtils.h"
#include "ShaderParameterStruct.h"

class FLiberaGpuMetaballVertexWriterCS final : public FGlobalShader
{
public:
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
        SHADER_PARAMETER(uint32, LiberaMetaballUvChannels)
        SHADER_PARAMETER(uint32, LiberaMetaballHalfColors)
        SHADER_PARAMETER(uint32, LiberaMetaballCastsShadows)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};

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

struct FLiberaGpuMetaballSurface::FState
{
    FState(ERHIFeatureLevel::Type featureLevel, uint32 maxVertices, uint32 uvChannels, bool castsShadows)
        : Factory(featureLevel, "LiberaGpuMetaball"), MaxVertices(maxVertices), UvChannels(uvChannels), bCastsShadows(castsShadows),
          bHalfColors(Factory.GetType()->SupportsManualVertexFetch(featureLevel)) {}
    FLiberaGpuMetaballVertexBuffer Positions, Tangents, TexCoords, Colors;
    TRefCountPtr<FRDGPooledBuffer> Args;
    TRefCountPtr<FRDGPooledBuffer> TriTable;
    FRawStaticIndexBuffer Indices;
    FLocalVertexFactory Factory;
    const uint32 MaxVertices;
    const uint32 UvChannels; // 1 or 4
    const bool bCastsShadows;
    // #647: virtual shadow maps leave out draws with indirect arguments of their own, so there a shadow draws all triangles.
    bool DrawsWholeShadow() const { return bCastsShadows && UseVirtualShadowMaps(GetFeatureLevelShaderPlatform(GMaxRHIFeatureLevel)); }
    // #567: linear colours in half floats, above 1 and below 0 too. A platform without manual vertex fetch takes 8 bits only.
    const bool bHalfColors;
    // Render thread: set once the factory and its buffers are initialized (after the first write).
    bool bReady = false;
    // Render thread: its surface is gone (#553). A write that waited for the steps of its frame must not make it again.
    bool bReleased = false;

    // Render thread, after the graph that created the pooled buffers executed.
    void InitFactory(FRHICommandListBase& commandList)
    {
        Positions.ViewFormat = PF_R32_FLOAT;
        Tangents.ViewFormat = PF_R8G8B8A8_SNORM;
        TexCoords.ViewFormat = PF_G32R32F;
        Colors.ViewFormat = bHalfColors ? PF_FloatRGBA : PF_R8G8B8A8;
        for (auto* buffer : {&Positions, &Tangents, &TexCoords, &Colors}) buffer->InitResource(commandList);
        auto data = FLocalVertexFactory::FDataType{};
        data.PositionComponent = FVertexStreamComponent(&Positions, 0, sizeof(FVector3f), VET_Float3);
        data.PositionComponentSRV = Positions.View;
        data.TangentBasisComponents[0] = FVertexStreamComponent(&Tangents, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentBasisComponents[1] = FVertexStreamComponent(&Tangents, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
        data.TangentsSRV = Tangents.View;
        const auto uvStride = UvChannels * static_cast<uint32>(sizeof(FVector2f));
        if (UvChannels == 1)
            data.TextureCoordinates.Add(FVertexStreamComponent(&TexCoords, 0, uvStride, VET_Float2, EVertexStreamUsage::ManualFetch));
        else // two channels a stream, as FStaticMeshVertexBuffer binds them
            for (auto channel = 0u; channel < UvChannels; channel += 2)
                data.TextureCoordinates.Add(FVertexStreamComponent(&TexCoords, channel * sizeof(FVector2f), uvStride, VET_Float4,
                    EVertexStreamUsage::ManualFetch));
        data.TextureCoordinatesSRV = TexCoords.View;
        data.NumTexCoords = static_cast<int32>(UvChannels);
        data.LightMapCoordinateIndex = 0;
        // The factory takes no other type than VET_Color; with manual fetch only the view is read.
        data.ColorComponent = FVertexStreamComponent(&Colors, 0, bHalfColors ? 8 : 4, VET_Color, EVertexStreamUsage::ManualFetch);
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
        bReleased = true;
        if (!bReady) return;
        Factory.ReleaseResource();
        Indices.ReleaseResource();
        for (auto* buffer : {&Positions, &Tangents, &TexCoords, &Colors}) buffer->ReleaseResource();
        bReady = false;
    }
};

// After the kernels wrote `vertices` (64-byte vertices, three per triangle) and `drawArgs[0]` (the vertex count): creates
// the surface's retained buffers on its first write, copies the vertices into them with the indexed indirect arguments
// (or only creates them when vertices is null) and leaves them readable by the scene's draw.
void AddLiberaGpuSurfaceWritePasses(FRDGBuilder& graph, FLiberaGpuMetaballSurface::FState& target, FRDGBufferRef vertices,
    FRDGBufferRef drawArgs, FGlobalShaderMap* shaderMap, const TCHAR* name);
