#include "LiberaProceduralMesh.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "Misc/EngineVersionComparison.h"
#include "RayTracingGeometry.h"
#include "RenderUtils.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

namespace LiberaProceduralMesh
{
// Unreal shows the side of a triangle that Core's normal does not point to.
constexpr bool kLbFrontAlongNormal = false;

// A material reads the number that the buffer stores, so that is the colour itself.
static FColor VertexColor(const float* color)
{
    return FLinearColor(color[0], color[1], color[2], color[3]).ToFColor(false);
}

static FBoxSphereBounds HostBounds(const liberafx::procedural_adapter::ModelBounds& bounds)
{
    const auto box = FBox(FVector(bounds.low[0], bounds.low[1], bounds.low[2]), FVector(bounds.high[0], bounds.high[1], bounds.high[2]));
    return FBoxSphereBounds(box.GetCenter(), box.GetExtent(), bounds.radius);
}

static UStaticMesh* BuildMesh(TConstArrayView<LiberaProceduralModelVertex> vertices, TConstArrayView<uint32> indices, FString& error)
{
    auto description = FMeshDescription{};
    auto attributes = FStaticMeshAttributes(description);
    attributes.Register();
    attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const auto group = description.CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = TEXT("Procedural");
    auto instances = TArray<FVertexInstanceID>{};
    instances.Reserve(vertices.Num());
    for (const auto& v : vertices)
    {
        const auto vertex = description.CreateVertex();
        attributes.GetVertexPositions()[vertex] = FVector3f(v.position[0], v.position[1], v.position[2]);
        const auto instance = description.CreateVertexInstance(vertex);
        attributes.GetVertexInstanceUVs().Set(instance, 0, FVector2f(v.uv[0], v.uv[1]));
        attributes.GetVertexInstanceUVs().Set(instance, 1, FVector2f(v.uv2[0], v.uv2[1]));
        attributes.GetVertexInstanceNormals()[instance] = FVector3f(v.normal[0], v.normal[1], v.normal[2]);
        attributes.GetVertexInstanceTangents()[instance] = FVector3f(v.tangent[0], v.tangent[1], v.tangent[2]);
        attributes.GetVertexInstanceBinormalSigns()[instance] = v.tangent[3];
        attributes.GetVertexInstanceColors()[instance] = FVector4f(FLinearColor(VertexColor(v.color))); // the engine stores it as sRGB
        instances.Add(instance);
    }
    for (auto i = 0; i + 2 < indices.Num(); i += 3)
        description.CreateTriangle(group, {instances[indices[i]], instances[indices[i + 1]], instances[indices[i + 2]]});
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Procedural")));
    auto parameters = UStaticMesh::FBuildMeshDescriptionsParams{};
    parameters.bBuildSimpleCollision = false;
    parameters.bFastBuild = true;
    parameters.bAllowCpuAccess = false;
    parameters.bCommitMeshDescription = false; // the source of an asset, in the editor only: nothing reads it here
    if (!mesh->BuildFromMeshDescriptions({&description}, parameters))
    {
        error = TEXT("Cannot build a Model Renderer's Procedural Model mesh.");
        return nullptr;
    }
    return mesh;
}

UStaticMesh* Build(const LiberaProceduralModelView& view, const liberafx::CoordinateBasis& basis, FString& error)
{
    return FLiberaProceduralMesh(basis).Update(view, false, error);
}

static void WriteVertices(FRHICommandListBase& commandList, FStaticMeshVertexBuffers& buffers,
    TConstArrayView<LiberaProceduralModelVertex> vertices)
{
    auto& positions = buffers.PositionVertexBuffer;
    auto& surface = buffers.StaticMeshVertexBuffer;
    auto& colors = buffers.ColorVertexBuffer;
    for (auto i = 0; i < vertices.Num(); ++i)
    {
        const auto& v = vertices[i];
        const auto normal = FVector3f(v.normal[0], v.normal[1], v.normal[2]);
        const auto tangent = FVector3f(v.tangent[0], v.tangent[1], v.tangent[2]);
        positions.VertexPosition(i) = FVector3f(v.position[0], v.position[1], v.position[2]);
        surface.SetVertexTangents(i, tangent, FVector3f::CrossProduct(normal, tangent).GetSafeNormal() * v.tangent[3], normal);
        surface.SetVertexUV(i, 0, FVector2f(v.uv[0], v.uv[1]));
        surface.SetVertexUV(i, 1, FVector2f(v.uv2[0], v.uv2[1]));
        colors.VertexColor(i) = VertexColor(v.color);
    }
    const auto copy = [&commandList](FRHIBuffer* buffer, const void* source, uint32 bytes)
    {
        auto* target = commandList.LockBuffer(buffer, 0, bytes, RLM_WriteOnly);
        FMemory::Memcpy(target, source, bytes);
        commandList.UnlockBuffer(buffer);
    };
    copy(positions.VertexBufferRHI, positions.GetVertexData(), positions.GetStride() * vertices.Num());
    copy(surface.TangentsVertexBuffer.VertexBufferRHI, surface.GetTangentData(), surface.GetTangentSize());
    copy(surface.TexCoordVertexBuffer.VertexBufferRHI, surface.GetTexCoordData(), surface.GetTexCoordSize());
    copy(colors.VertexBufferRHI, colors.GetVertexData(), colors.GetStride() * vertices.Num());
}

static void WriteTriangles(FRHICommandListBase& commandList, const FRawStaticIndexBuffer& buffer, TConstArrayView<uint32> indices,
    bool reversed)
{
    if (!buffer.IndexBufferRHI) return;
    const auto wide = buffer.Is32Bit();
    const auto bytes = static_cast<uint32>(indices.Num()) * (wide ? 4u : 2u);
    auto* target = commandList.LockBuffer(buffer.IndexBufferRHI, 0, bytes, RLM_WriteOnly);
    for (auto i = 0; i < indices.Num(); ++i)
    {
        const auto index = indices[reversed ? i + 2 - 2 * (i % 3) : i];
        if (wide) static_cast<uint32*>(target)[i] = index;
        else static_cast<uint16*>(target)[i] = static_cast<uint16>(index);
    }
    commandList.UnlockBuffer(buffer.IndexBufferRHI);
}

#if RHI_RAYTRACING
// The engine makes the ray tracing geometry of a static mesh smaller after its first build. One that is built again in the same
// memory has to keep its size.
static void KeepRayTracingSize(FRHICommandListBase& commandList, FStaticMeshLODResources& lod)
{
    if (!lod.RayTracingGeometry || !lod.RayTracingGeometry->IsInitialized()) return;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    auto initializer = lod.RayTracingGeometry->Initializer;
#else
    auto initializer = lod.RayTracingGeometry->GetInitializer();
#endif
    initializer.bAllowCompaction = false;
    initializer.bFastBuild = true;
    lod.RayTracingGeometry->SetInitializer(initializer);
    lod.RayTracingGeometry->UpdateRHI(commandList);
}

static void BuildRayTracing(FRHICommandListImmediate& commandList, const FStaticMeshLODResources& lod)
{
    const auto* geometry = lod.RayTracingGeometry;
    // A build that still waits reads the new vertices, and so does the one of a geometry that ray tracing asks for later.
    if (!geometry || !geometry->GetRHI() || geometry->HasPendingBuildRequest() || geometry->GetRequiresBuild()) return;
    auto build = FRayTracingGeometryBuildParams{};
    build.Geometry = geometry->GetRHI();
    build.BuildMode = EAccelerationStructureBuildMode::Build;
    auto scratch = FRHIBufferRange{};
    scratch.Buffer = commandList.CreateBuffer(FRHIBufferCreateDesc::Create(TEXT("LiberaProceduralModelScratch"),
        static_cast<uint32>(geometry->GetRHI()->GetSizeInfo().BuildScratchSize), 0,
        EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::RayTracingScratch).SetInitialState(ERHIAccess::UAVCompute));
    commandList.BuildAccelerationStructures(MakeArrayView(&build, 1), scratch);
}
#endif
}

FLiberaProceduralMesh::FLiberaProceduralMesh(const liberafx::CoordinateBasis& basis)
    : Writer(basis, LiberaProceduralMesh::kLbFrontAlongNormal)
{
}

FLiberaProceduralMesh::~FLiberaProceduralMesh()
{
    for (auto& upload : Uploads) upload.Fence.Wait();
}

UStaticMesh* FLiberaProceduralMesh::Update(const LiberaProceduralModelView& view, bool moves, FString& error)
{
    const auto change = Writer.changed(view);
    if (Mesh.IsValid() && !change) return Mesh.Get();
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_ProceduralModel_Mesh);
    auto& upload = Uploads[NextUpload];
    if (!upload.Fence.IsFenceComplete())
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(Libera_ProceduralModel_WaitUpload);
        upload.Fence.Wait();
    }
    const auto fresh = !Mesh.IsValid() || change.size;
    const auto triangles = fresh || change.triangles;
    upload.Vertices.SetNumUninitialized(view.vertexCount);
    if (triangles) upload.Indices.SetNumUninitialized(view.indexCount - view.indexCount % 3);
    const auto bounds = LiberaProceduralMesh::HostBounds(
        Writer.write(view, upload.Vertices.GetData(), triangles ? upload.Indices.GetData() : nullptr));
    // The first triangles choose how wide an index is.
    const auto narrow = Mesh.IsValid() && !Mesh->GetRenderData()->LODResources[0].IndexBuffer.Is32Bit() && view.vertexCount > 65536;
    if (!fresh && !(triangles && narrow))
    {
        Submit(upload, bounds, triangles);
        NextUpload = (NextUpload + 1) % UE_ARRAY_COUNT(Uploads);
        return Mesh.Get();
    }
    if (upload.Indices.IsEmpty()) upload.Indices.SetNumZeroed(3);
    Mesh.Reset(LiberaProceduralMesh::BuildMesh(upload.Vertices, upload.Indices, error));
    if (Mesh.IsValid() && moves)
    {
        auto& lod = Mesh->GetRenderData()->LODResources[0];
        for (auto& section : lod.Sections) // a later frame may use the others
        {
            section.MinVertexIndex = 0;
            section.MaxVertexIndex = view.vertexCount - 1;
        }
#if RHI_RAYTRACING
        if (IsRayTracingAllowed())
        {
            ENQUEUE_RENDER_COMMAND(LiberaKeepRayTracingSize)([&lod](FRHICommandListImmediate& commandList)
            {
                LiberaProceduralMesh::KeepRayTracingSize(commandList, lod);
            });
        }
#endif
    }
    return Mesh.Get();
}

void FLiberaProceduralMesh::Submit(FUpload& upload, const FBoxSphereBounds& bounds, bool triangles)
{
    Mesh->SetExtendedBounds(bounds); // the game thread's; each primitive takes it with its next update
    auto* data = Mesh->GetRenderData();
    ENQUEUE_RENDER_COMMAND(LiberaProceduralMeshWrite)([data, &upload, bounds, triangles](FRHICommandListImmediate& commandList)
    {
        auto& lod = data->LODResources[0];
        data->Bounds = bounds;
        LiberaProceduralMesh::WriteVertices(commandList, lod.VertexBuffers, upload.Vertices);
        if (triangles)
        {
            LiberaProceduralMesh::WriteTriangles(commandList, lod.IndexBuffer, upload.Indices, false);
            if (lod.bHasDepthOnlyIndices)
                LiberaProceduralMesh::WriteTriangles(commandList, lod.DepthOnlyIndexBuffer, upload.Indices, false);
            if (lod.AdditionalIndexBuffers && lod.bHasReversedIndices)
                LiberaProceduralMesh::WriteTriangles(commandList, lod.AdditionalIndexBuffers->ReversedIndexBuffer, upload.Indices, true);
            if (lod.AdditionalIndexBuffers && lod.bHasReversedDepthOnlyIndices)
                LiberaProceduralMesh::WriteTriangles(commandList, lod.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer, upload.Indices, true);
        }
#if RHI_RAYTRACING
        LiberaProceduralMesh::BuildRayTracing(commandList, lod);
#endif
    });
    upload.Fence.BeginFence();
}
