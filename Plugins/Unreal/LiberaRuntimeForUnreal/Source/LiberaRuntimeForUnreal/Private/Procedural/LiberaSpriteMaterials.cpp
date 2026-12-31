#include "LiberaSpriteMaterials.h"
#include "LiberaShippedAsset.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace LiberaSpriteMaterials
{
UStaticMesh* Quad(FString& error)
{
    static TStrongObjectPtr<UStaticMesh> quad;
    if (quad.IsValid()) return quad.Get();
    auto description = FMeshDescription{};
    auto attributes = FStaticMeshAttributes(description);
    attributes.Register();
    const auto group = description.CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = TEXT("Sprite");
    const FVector3f corners[4]{{-0.5f, 0.5f, 0}, {0.5f, 0.5f, 0}, {0.5f, -0.5f, 0}, {-0.5f, -0.5f, 0}};
    const FVector2f uvs[4]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    auto instances = TArray<FVertexInstanceID>{};
    for (auto corner = 0; corner < 4; ++corner)
    {
        const auto vertex = description.CreateVertex();
        attributes.GetVertexPositions()[vertex] = corners[corner];
        const auto instance = description.CreateVertexInstance(vertex);
        attributes.GetVertexInstanceUVs().Set(instance, 0, uvs[corner]);
        // #344: an instance's third axis is right x up, which points away from the viewer in Unreal's left-handed space.
        attributes.GetVertexInstanceNormals()[instance] = -FVector3f::UnitZ();
        attributes.GetVertexInstanceTangents()[instance] = FVector3f::UnitX();
        attributes.GetVertexInstanceBinormalSigns()[instance] = 1;
        attributes.GetVertexInstanceColors()[instance] = FVector4f::One();
        instances.Add(instance);
    }
    description.CreateTriangle(group, {instances[0], instances[2], instances[1]});
    description.CreateTriangle(group, {instances[0], instances[3], instances[2]});
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), TEXT("LiberaSpriteQuad"), RF_Transient);
    // Slot name only: the imported slot name argument exists in editor builds alone.
    mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Sprite")));
    auto parameters = UStaticMesh::FBuildMeshDescriptionsParams{};
    parameters.bBuildSimpleCollision = false;
    parameters.bFastBuild = true;
    parameters.bAllowCpuAccess = false;
    if (!mesh->BuildFromMeshDescriptions({&description}, parameters))
    {
        error = TEXT("Cannot build the sprite quad mesh.");
        return nullptr;
    }
    quad.Reset(mesh);
    return mesh;
}

UMaterialInterface* Default(bool additive, FString& error)
{
    static TStrongObjectPtr<UMaterialInterface> kept[2];
    return LiberaShippedMaster(kept[additive ? 1 : 0], additive ? TEXT("M_LiberaSprite_Additive") : TEXT("M_LiberaSprite_Alpha"), error);
}

UMaterialInterface* DefaultRibbon(FString& error)
{
    static TStrongObjectPtr<UMaterialInterface> kept;
    return LiberaShippedMaster(kept, TEXT("M_LiberaRibbon"), error);
}

UMaterialInterface* DefaultDecal(FString& error)
{
    static TStrongObjectPtr<UMaterialInterface> kept;
    return LiberaShippedMaster(kept, TEXT("M_LiberaDecal"), error);
}

bool IsDefault(const FString& identity, bool& additive)
{
    additive = identity == TEXT("builtin:default-sprite-additive");
    return additive || identity == TEXT("builtin:default-sprite-alpha");
}
}
