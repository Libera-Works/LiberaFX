#include "LiberaProceduralMesh.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

namespace LiberaProceduralMesh
{
FVector Position(const liberafx::CoordinateBasis& basis, const float* value)
{
    const double source[3] = {value[0], value[1], value[2]};
    double host[3] = {};
    if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Position, true, source, 3, host) != liberafx::Result::Ok)
        return FVector::ZeroVector;
    return FVector(host[0], host[1], host[2]);
}

FVector3f Direction(const liberafx::CoordinateBasis& basis, const float* value)
{
    const double source[3] = {value[0], value[1], value[2]};
    double host[3] = {};
    if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Direction, true, source, 3, host) != liberafx::Result::Ok)
        return FVector3f::ZeroVector;
    return FVector3f(host[0], host[1], host[2]);
}

bool Mirrors(const liberafx::CoordinateBasis& basis)
{
    auto determinant = 1;
    for (auto i = 0; i < 3; ++i)
    {
        if (basis.axes[i] < 0) determinant = -determinant;
        for (auto j = i + 1; j < 3; ++j)
            if (FMath::Abs(basis.axes[i]) > FMath::Abs(basis.axes[j])) determinant = -determinant;
    }
    return determinant < 0;
}

UStaticMesh* Build(const LiberaProceduralModelView& view, const liberafx::CoordinateBasis& basis, const FVector3f& pivot, FString& error)
{
    const auto mirrors = Mirrors(basis);
    auto description = FMeshDescription{};
    auto attributes = FStaticMeshAttributes(description);
    attributes.Register();
    attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const auto group = description.CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = TEXT("Procedural");
    auto instances = TArray<FVertexInstanceID>{};
    instances.Reserve(view.vertexCount);
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto& v = view.vertices[i];
        const auto vertex = description.CreateVertex();
        attributes.GetVertexPositions()[vertex] = FVector3f(Position(basis, v.position)) - pivot;
        const auto instance = description.CreateVertexInstance(vertex);
        attributes.GetVertexInstanceUVs().Set(instance, 0, FVector2f(v.uv[0], v.uv[1]));
        attributes.GetVertexInstanceUVs().Set(instance, 1, FVector2f(v.uv2[0], v.uv2[1]));
        attributes.GetVertexInstanceNormals()[instance] = Direction(basis, v.normal);
        attributes.GetVertexInstanceTangents()[instance] = Direction(basis, v.tangent);
        attributes.GetVertexInstanceBinormalSigns()[instance] = mirrors ? -v.tangent[3] : v.tangent[3];
        attributes.GetVertexInstanceColors()[instance] = FVector4f(v.color[0], v.color[1], v.color[2], v.color[3]);
        instances.Add(instance);
    }
    for (auto i = 0u; i + 2 < view.indexCount; i += 3)
    {
        const auto a = view.indices[i], b = view.indices[mirrors ? i + 1 : i + 2], c = view.indices[mirrors ? i + 2 : i + 1];
        if (a >= view.vertexCount || b >= view.vertexCount || c >= view.vertexCount) continue;
        description.CreateTriangle(group, {instances[a], instances[b], instances[c]});
    }
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Procedural")));
    auto parameters = UStaticMesh::FBuildMeshDescriptionsParams{};
    parameters.bBuildSimpleCollision = false;
    parameters.bFastBuild = true;
    parameters.bAllowCpuAccess = false;
    if (!mesh->BuildFromMeshDescriptions({&description}, parameters))
    {
        error = TEXT("Cannot build a Model Renderer's Procedural Model mesh.");
        return nullptr;
    }
    return mesh;
}
}
