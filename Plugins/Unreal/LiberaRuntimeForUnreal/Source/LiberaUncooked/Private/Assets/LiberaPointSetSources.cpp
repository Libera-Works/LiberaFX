#include "LiberaPointSetSources.h"

#include "Animation/MorphTarget.h"
#include "Components/LiberaEffectComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "ImageCore.h"
#include "LiberaPointSetVertex.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "StaticMeshAttributes.h"

namespace LiberaPointSetSources
{
bool ReadMesh(UStaticMesh& mesh, FLiberaPointSetMeshBake& out)
{
    const auto* description = mesh.GetMeshDescription(0);
    if (!description || description->Triangles().Num() == 0) return false;
    const auto attributes = FStaticMeshConstAttributes(*description);
    const auto positions = attributes.GetVertexPositions();
    const auto normals = attributes.GetVertexInstanceNormals();
    const auto tangents = attributes.GetVertexInstanceTangents();
    const auto signs = attributes.GetVertexInstanceBinormalSigns();
    const auto uvs = attributes.GetVertexInstanceUVs();
    const auto colors = attributes.GetVertexInstanceColors();
    const auto slotNames = attributes.GetPolygonGroupMaterialSlotNames();
    auto indexOf = TMap<FVertexInstanceID, uint32>{};
    // Section by section (polygon groups, #101), so each section's triangles are contiguous.
    for (const auto group : description->PolygonGroups().GetElementIDs())
    {
        out.SectionFirst.Add(static_cast<uint32>(out.Indices.Num() / 3));
        out.SectionNames.Add(slotNames.IsValid() ? slotNames[group].ToString() : FString());
        for (const auto triangle : description->GetPolygonGroupTriangles(group))
        {
            for (const auto instance : description->GetTriangleVertexInstances(triangle))
            {
                if (const auto* found = indexOf.Find(instance))
                {
                    out.Indices.Add(*found);
                    continue;
                }
                const auto index = static_cast<uint32>(out.Vertices.Num() / FloatsPerVertex);
                indexOf.Add(instance, index);
                const auto channels = uvs.GetNumChannels();
                const auto color = colors.IsValid() ? VertexColorValue(FLinearColor(colors[instance]).ToFColor(true)) : FLinearColor::White;
                AddVertex(out.Vertices, positions[description->GetVertexInstanceVertex(instance)], normals[instance], tangents[instance],
                          signs[instance], channels > 0 ? uvs.Get(instance, 0) : FVector2f::ZeroVector,
                          channels > 1 ? uvs.Get(instance, 1) : FVector2f::ZeroVector, color);
                out.Indices.Add(index);
            }
        }
    }
    return true;
}

// A skeletal mesh's LOD 0 as imported: soft vertices of every section in order (their indices match the index
// buffer), bones remapped from section-local to the reference skeleton, the four strongest influences.
bool ReadMesh(USkeletalMesh& mesh, FLiberaPointSetMeshBake& out)
{
    const auto* model = mesh.GetImportedModel();
    if (!model || model->LODModels.IsEmpty()) return false;
    const auto& lod = model->LODModels[0];
    for (const auto& section : lod.Sections)
    {
        for (const auto& vertex : section.SoftVertices)
        {
            AddVertex(out.Vertices, vertex.Position, FVector3f(vertex.TangentZ), FVector3f(vertex.TangentX), vertex.TangentZ.W < 0 ? -1.0f : 1.0f,
                      vertex.UVs[0], vertex.UVs[1], VertexColorValue(vertex.Color));
            for (auto k = 0; k < 4; ++k)
            {
                const auto local = vertex.InfluenceBones[k];
                const auto weight = vertex.InfluenceWeights[k];
                out.Bones.Add(weight > 0 && section.BoneMap.IsValidIndex(local) ? section.BoneMap[local] : 0);
                out.Weights.Add(weight / 65535.0f);
            }
        }
    }
    out.Indices = lod.IndexBuffer;
    // Sections (#101) in index order, named by their material slots.
    const auto& materials = mesh.GetMaterials();
    for (const auto& section : lod.Sections)
    {
        out.SectionFirst.Add(section.BaseIndex / 3);
        out.SectionNames.Add(materials.IsValidIndex(section.MaterialIndex) ? materials[section.MaterialIndex].MaterialSlotName.ToString() : FString());
    }
    out.BoneCount = mesh.GetRefSkeleton().GetRawBoneNum();
    for (auto bone = 0; bone < out.BoneCount; ++bone) out.BoneNames.Add(mesh.GetRefSkeleton().GetBoneName(bone).ToString());
    // Morph targets: LOD 0 deltas, whose SourceIdx counts the soft vertices above.
    const auto vertices = out.Vertices.Num() / FloatsPerVertex;
    const auto& morphs = mesh.GetMorphTargets();
    out.MorphCount = FMath::Min(morphs.Num(), 256);
    out.Morphs.SetNumZeroed(out.MorphCount * vertices * 6);
    for (auto morph = 0; morph < out.MorphCount; ++morph)
    {
        if (!morphs[morph]) continue;
        for (const auto& delta : morphs[morph]->GetMorphTargetDeltas(0))
        {
            if (delta.SourceIdx >= static_cast<uint32>(vertices)) continue;
            auto* to = out.Morphs.GetData() + (static_cast<int64>(morph) * vertices + delta.SourceIdx) * 6;
            to[0] = delta.PositionDelta.X; to[1] = delta.PositionDelta.Y; to[2] = delta.PositionDelta.Z;
            to[3] = delta.TangentZDelta.X; to[4] = delta.TangentZDelta.Y; to[5] = delta.TangentZDelta.Z;
        }
    }
    return out.Indices.Num() > 0 && out.Vertices.Num() / FloatsPerVertex * 4 == out.Bones.Num();
}

// The source's largest mip at most 2048 a side, as RGBA8 (rows top first, as Unreal's UVs).
bool ReadTexture(UTexture& texture, FLiberaPointSetTextureBake& out)
{
    auto& source = texture.Source;
    if (!source.IsValid() || source.GetNumMips() == 0) return false;
    auto mip = 0;
    while (mip + 1 < source.GetNumMips() && FMath::Max(source.GetSizeX() >> mip, source.GetSizeY() >> mip) > 2048) ++mip;
    FImage image;
    if (!source.GetMipImage(image, mip) || image.SizeX > 2048 || image.SizeY > 2048 || image.SizeX <= 0 || image.SizeY <= 0) return false;
    FImage bgra;
    // Encoded as the texture says (sRGB colour textures stay sRGB; Core decodes them).
    image.CopyTo(bgra, ERawImageFormat::BGRA8, texture.SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
    const auto pixels = bgra.AsBGRA8();
    out.Width = bgra.SizeX;
    out.Height = bgra.SizeY;
    out.bSRGB = texture.SRGB;
    out.Pixels.SetNumUninitialized(pixels.Num() * 4);
    for (auto i = 0; i < pixels.Num(); ++i)
    {
        out.Pixels[i * 4] = pixels[i].R;
        out.Pixels[i * 4 + 1] = pixels[i].G;
        out.Pixels[i * 4 + 2] = pixels[i].B;
        out.Pixels[i * 4 + 3] = pixels[i].A;
    }
    return true;
}

template<class T> static void keep(ULiberaEffectComponent& owner, TArray<T>& bakes, const T& fresh, TFunctionRef<bool(const T&)> isSame)
{
    auto* baked = bakes.FindByPredicate([&](const T& entry) { return entry.Identity == fresh.Identity; });
    if (baked && isSame(*baked)) return;
    owner.Modify();
    if (baked) *baked = fresh;
    else bakes.Add(fresh);
}

void Keep(ULiberaEffectComponent& owner, const FLiberaPointSetMeshBake& fresh)
{
    keep<FLiberaPointSetMeshBake>(owner, owner.PointSetMeshBakes, fresh, [&](const FLiberaPointSetMeshBake& baked)
    {
        return baked.Vertices == fresh.Vertices && baked.Indices == fresh.Indices && baked.SectionFirst == fresh.SectionFirst &&
            baked.SectionNames == fresh.SectionNames && baked.Bones == fresh.Bones && baked.Weights == fresh.Weights &&
            baked.BoneNames == fresh.BoneNames && baked.Morphs == fresh.Morphs;
    });
}

void Keep(ULiberaEffectComponent& owner, const FLiberaPointSetTextureBake& fresh)
{
    keep<FLiberaPointSetTextureBake>(owner, owner.PointSetTextureBakes, fresh, [&](const FLiberaPointSetTextureBake& baked)
    {
        return baked.Width == fresh.Width && baked.Height == fresh.Height && baked.bSRGB == fresh.bSRGB && baked.Pixels == fresh.Pixels;
    });
}
}
