#include "Components/LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Animation/MorphTarget.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "StaticMeshResources.h"
#include "Engine/Texture.h"
#if WITH_EDITOR
#include "ImageCore.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "StaticMeshAttributes.h"
#endif
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <algorithm>

// #103 Engine Mesh Point Sets (docs/design/point-sets-attributes.md): the host lists the mesh identities its
// Point Sets need; each resolves like a Model Draw's mesh (Asset Bindings, then the identity as an asset path).
// In the editor the Static Mesh's MeshDescription is read and baked onto the component; cooked builds use
// that bake, or the render data when the mesh allows CPU access. Core converts mesh space to effect space.
namespace
{
constexpr int32 FloatsPerVertex = 18;

// The bake as a Point Set mesh. Faces in Core point along (b - a) x (c - a); Unreal's, in a space of the same hand, the other
// way. So each triangle is turned here (#192); the bake keeps the engine's order. Unity and Godot give theirs as they are.
liberafx::Result PublishPointSetMesh(liberafx::SpawnableHost& host, const std::string& name, const FLiberaPointSetMeshBake& bake)
{
    auto indices = bake.Indices;
    for (auto i = 0; i + 2 < indices.Num(); i += 3) Swap(indices[i + 1], indices[i + 2]);
    return host.setPointSetMesh(name.c_str(), reinterpret_cast<const LiberaProceduralModelVertex*>(bake.Vertices.GetData()),
        static_cast<uint32>(bake.Vertices.Num() / FloatsPerVertex), indices.GetData(), static_cast<uint32>(indices.Num()));
}

// Sections (#101): each section's first triangle and its slot name, each name ending in a zero byte.
liberafx::Result PublishPointSetSections(liberafx::SpawnableHost& host, const std::string& name, const FLiberaPointSetMeshBake& bake)
{
    if (bake.SectionFirst.Num() == 0) return liberafx::Result::Ok;
    auto names = std::string{};
    if (bake.SectionNames.Num() == bake.SectionFirst.Num())
        for (const auto& section : bake.SectionNames)
        {
            names += TCHAR_TO_UTF8(*section);
            names.push_back('\0');
        }
    return host.setPointSetMeshSections(name.c_str(), bake.SectionFirst.GetData(), static_cast<uint32>(bake.SectionFirst.Num()),
        names.empty() ? nullptr : names.data(), static_cast<uint32>(names.size()));
}

UStaticMesh* FindPointSetMesh(const ULiberaSpawnableComponent& owner, const FString& identity)
{
    for (const auto& binding : owner.AssetBindings)
        if (binding.Identity == identity) return Cast<UStaticMesh>(binding.Asset);
    return identity.StartsWith(TEXT("/")) ? LoadObject<UStaticMesh>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
}

// #102 Point Texture: the texture an identity names (Asset Bindings, then the identity as an asset path).
UTexture* FindPointSetTexture(const ULiberaSpawnableComponent& owner, const FString& identity)
{
    for (const auto& binding : owner.AssetBindings)
        if (binding.Identity == identity) return Cast<UTexture>(binding.Asset);
    return identity.StartsWith(TEXT("/")) ? LoadObject<UTexture>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
}

#if WITH_EDITOR
// The source's largest mip at most 2048 a side, as RGBA8 (rows top first, as Unreal's UVs).
bool ReadTextureSource(UTexture& texture, FLiberaPointSetTextureBake& out)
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
#endif

void AddVertex(TArray<float>& out, const FVector3f& position, const FVector3f& normal, const FVector3f& tangent, float sign,
               const FVector2f& uv0, const FVector2f& uv1, const FLinearColor& color)
{
    const float values[FloatsPerVertex] = {position.X, position.Y, position.Z, normal.X, normal.Y, normal.Z,
        tangent.X, tangent.Y, tangent.Z, sign, uv0.X, uv0.Y, uv1.X, uv1.Y, color.R, color.G, color.B, color.A};
    out.Append(values, FloatsPerVertex);
}

#if WITH_EDITOR
bool ReadMeshDescription(UStaticMesh& mesh, FLiberaPointSetMeshBake& out)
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
                const auto color = colors.IsValid() ? FLinearColor(colors[instance]) : FLinearColor::White;
                AddVertex(out.Vertices, positions[description->GetVertexInstanceVertex(instance)], normals[instance], tangents[instance],
                          signs[instance], channels > 0 ? uvs.Get(instance, 0) : FVector2f::ZeroVector,
                          channels > 1 ? uvs.Get(instance, 1) : FVector2f::ZeroVector, color);
                out.Indices.Add(index);
            }
        }
    }
    return true;
}
#endif

bool ReadRenderData(UStaticMesh& mesh, FLiberaPointSetMeshBake& out)
{
    const auto* render = mesh.GetRenderData();
    if (!mesh.bAllowCPUAccess || !render || render->LODResources.Num() == 0) return false;
    const auto& lod = render->LODResources[0];
    const auto& buffers = lod.VertexBuffers;
    const auto count = buffers.PositionVertexBuffer.GetNumVertices();
    if (count == 0 || buffers.StaticMeshVertexBuffer.GetNumVertices() != count) return false;
    const auto uvChannels = buffers.StaticMeshVertexBuffer.GetNumTexCoords();
    const auto hasColor = buffers.ColorVertexBuffer.GetNumVertices() == count;
    for (uint32 i = 0; i < count; ++i)
    {
        const auto tangentZ = buffers.StaticMeshVertexBuffer.VertexTangentZ(i);
        AddVertex(out.Vertices, buffers.PositionVertexBuffer.VertexPosition(i), FVector3f(tangentZ),
                  FVector3f(buffers.StaticMeshVertexBuffer.VertexTangentX(i)), tangentZ.W < 0 ? -1.0f : 1.0f,
                  uvChannels > 0 ? buffers.StaticMeshVertexBuffer.GetVertexUV(i, 0) : FVector2f::ZeroVector,
                  uvChannels > 1 ? buffers.StaticMeshVertexBuffer.GetVertexUV(i, 1) : FVector2f::ZeroVector,
                  hasColor ? FLinearColor(buffers.ColorVertexBuffer.VertexColor(i)) : FLinearColor::White);
    }
    lod.IndexBuffer.GetCopy(out.Indices);
    // Sections (#101) in index order, named by their material slots.
    auto sections = lod.Sections;
    sections.Sort([](const FStaticMeshSection& a, const FStaticMeshSection& b) { return a.FirstIndex < b.FirstIndex; });
    const auto& materials = mesh.GetStaticMaterials();
    for (const auto& section : sections)
    {
        out.SectionFirst.Add(section.FirstIndex / 3);
        out.SectionNames.Add(materials.IsValidIndex(section.MaterialIndex) ? materials[section.MaterialIndex].MaterialSlotName.ToString() : FString());
    }
    if (out.SectionFirst.Num() > 0 && out.SectionFirst[0] != 0) { out.SectionFirst.Reset(); out.SectionNames.Reset(); }
    return out.Indices.Num() > 0;
}
}

namespace
{
#if WITH_EDITOR
// A skeletal mesh's LOD 0 as imported: soft vertices of every section in order (their indices match the index
// buffer), bones remapped from section-local to the reference skeleton, the four strongest influences.
bool ReadSkeletalModel(USkeletalMesh& mesh, FLiberaPointSetMeshBake& out)
{
    const auto* model = mesh.GetImportedModel();
    if (!model || model->LODModels.IsEmpty()) return false;
    const auto& lod = model->LODModels[0];
    for (const auto& section : lod.Sections)
    {
        for (const auto& vertex : section.SoftVertices)
        {
            AddVertex(out.Vertices, vertex.Position, FVector3f(vertex.TangentZ), FVector3f(vertex.TangentX), vertex.TangentZ.W < 0 ? -1.0f : 1.0f,
                      vertex.UVs[0], vertex.UVs[1], FLinearColor(vertex.Color));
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
#endif

USkinnedMeshComponent* FindSkinnedComponent(const ULiberaSpawnableComponent& owner, const FString& identity)
{
    auto* actor = owner.GetOwner();
    if (!actor) return nullptr;
    UObject* bound = nullptr;
    for (const auto& binding : owner.AssetBindings)
        if (binding.Identity == identity) bound = binding.Asset;
    // Any skinned mesh component (Skeletal Mesh, Poseable Mesh) with the mesh, or the only one there is.
    TArray<USkinnedMeshComponent*> components;
    actor->GetComponents(components);
    for (auto* component : components)
    {
        const auto* asset = component->GetSkinnedAsset();
        if (asset && (asset == bound || asset->GetPathName() == identity)) return component;
    }
    return components.Num() == 1 ? components[0] : nullptr;
}
}

bool ULiberaSpawnableComponent::SupplySkeletalPointSet(const FString& identity, const std::string& name)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto* component = FindSkinnedComponent(*this, identity);
    auto* asset = component ? component->GetSkinnedAsset() : nullptr;
    auto* mesh = Cast<USkeletalMesh>(asset);
    if (!component || !mesh)
    {
        LastError = FString::Printf(TEXT("Skeletal Mesh '%s': the effect's owner needs a Skeletal Mesh Component with that mesh."), *identity);
        return false;
    }
    auto fresh = FLiberaPointSetMeshBake{};
    fresh.Identity = identity;
    auto read = false;
#if WITH_EDITOR
    read = ReadSkeletalModel(*mesh, fresh);
#endif
    auto* baked = PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
#if WITH_EDITOR
    if (read && (!baked || baked->Vertices != fresh.Vertices || baked->Bones != fresh.Bones || baked->Weights != fresh.Weights || baked->BoneNames != fresh.BoneNames || baked->Morphs != fresh.Morphs ||
                 baked->SectionFirst != fresh.SectionFirst || baked->SectionNames != fresh.SectionNames))
    {
        Modify();
        if (baked) *baked = fresh;
        else PointSetMeshBakes.Add(fresh);
        baked = PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
    }
#endif
    const auto* use = read ? &fresh : baked;
    if (!use || use->BoneCount <= 0)
    {
        LastError = FString::Printf(TEXT("Skeletal Mesh '%s' has no baked skin: play the effect once in the editor (or Bake Point Set Meshes)."), *identity);
        return false;
    }
    const auto vertices = static_cast<uint32>(use->Vertices.Num() / FloatsPerVertex);
    auto result = PublishPointSetMesh(*NativeHost, name, *use);
    if (result == liberafx::Result::Ok) result = PublishPointSetSections(*NativeHost, name, *use);
    // Bone names, each ending in a zero byte (bone groups in Point Set Weight).
    auto names = std::string{};
    if (use->BoneNames.Num() == use->BoneCount)
        for (const auto& bone : use->BoneNames)
        {
            names += TCHAR_TO_UTF8(*bone);
            names.push_back('\0');
        }
    if (result == liberafx::Result::Ok)
        result = NativeHost->setPointSetMeshSkin(name.c_str(), use->Bones.GetData(), use->Weights.GetData(), vertices,
            static_cast<uint32>(use->BoneCount), names.empty() ? nullptr : names.data(), static_cast<uint32>(names.size()));
    const auto morphCount = use->Morphs.Num() == use->MorphCount * static_cast<int32>(vertices) * 6 ? use->MorphCount : 0;
    if (result == liberafx::Result::Ok && morphCount > 0)
        result = NativeHost->setPointSetMeshMorphs(name.c_str(), use->Morphs.GetData(), vertices, static_cast<uint32>(morphCount));
    if (result != liberafx::Result::Ok)
    {
        LastError = FString::Printf(TEXT("Skeletal Mesh '%s' could not be used as a Point Set (%d)."), *identity, static_cast<int32>(result));
        return false;
    }
    PointSetSkins.Add({identity, component, use->BoneCount, morphCount});
    FollowBonePose(*component); // the pose of the same frame
    return PublishPointSetPoses(*NativeHost) == liberafx::Result::Ok;
}

liberafx::Result ULiberaSpawnableComponent::PublishPointSetPoses(liberafx::SpawnableHost& host) const
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    for (const auto& skin : PointSetSkins)
    {
        const auto* component = skin.Mesh.Get();
        const auto* mesh = component ? Cast<USkeletalMesh>(component->GetSkinnedAsset()) : nullptr;
        if (!mesh) continue; // the component went away: keep the last pose
        const auto* poseSource = component->LeaderPoseComponent.IsValid() ? component->LeaderPoseComponent.Get() : component;
        const auto& transforms = poseSource->GetComponentSpaceTransforms();
        const auto& inverseReference = mesh->GetRefBasesInvMatrix();
        if (transforms.Num() < skin.BoneCount || inverseReference.Num() < skin.BoneCount) continue;
        auto matrices = TArray<float>{};
        matrices.SetNumUninitialized(skin.BoneCount * 12);
        for (auto bone = 0; bone < skin.BoneCount; ++bone)
        {
            // Row-vector UE matrices: v * inverse reference * current. Libera wants row-major column-vector 3x4.
            const auto matrix = FMatrix44f(inverseReference[bone]) * FMatrix44f(transforms[bone].ToMatrixWithScale());
            for (auto row = 0; row < 3; ++row)
                for (auto column = 0; column < 4; ++column)
                    matrices[bone * 12 + row * 4 + column] = matrix.M[column][row];
        }
        const auto name = std::string(TCHAR_TO_UTF8(*skin.Identity));
        if (skin.MorphCount > 0)
        {
            // The component's final morph target weights (anim curves and Set Morph Target), in the mesh's order.
            auto weights = TArray<float>{};
            weights.SetNumZeroed(skin.MorphCount);
            const auto& current = component->MorphTargetWeights;
            for (auto morph = 0; morph < skin.MorphCount && morph < current.Num(); ++morph) weights[morph] = current[morph];
            if (const auto result = host.setPointSetMeshMorphWeights(name.c_str(), weights.GetData(), static_cast<uint32>(skin.MorphCount));
                result != liberafx::Result::Ok)
                return result;
        }
        if (const auto result = host.setPointSetMeshPose(name.c_str(), matrices.GetData(), static_cast<uint32>(skin.BoneCount)); result != liberafx::Result::Ok)
            return result;
    }
    if (const auto result = PublishPointSetCurves(host); result != liberafx::Result::Ok) return result;
    return PublishBoneSlots(host);
}

bool ULiberaSpawnableComponent::SupplyPointSetMeshes()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (!NativeHost) return false;
    PointSetSkins.Reset();
    // A new host has no splines or points yet: send them all at the first step.
    SentSplineKnots.Reset();
    for (auto& points : PointSetPoints) points.bDirty = true;
    ReleaseBoneSlots(); // #165
    const auto skinned = NativeHost->pointSetSkinnedMeshIdentities();
    for (const auto& name : NativeHost->pointSetMeshIdentities())
    {
        const auto identity = FString(UTF8_TO_TCHAR(name.c_str()));
        if (std::find(skinned.begin(), skinned.end(), name) != skinned.end())
        {
            if (!SupplySkeletalPointSet(identity, name)) return false;
            continue;
        }
        auto fresh = FLiberaPointSetMeshBake{};
        fresh.Identity = identity;
        auto read = false;
        if (auto* mesh = FindPointSetMesh(*this, identity))
        {
#if WITH_EDITOR
            read = ReadMeshDescription(*mesh, fresh);
#endif
            if (!read)
            {
                fresh.Vertices.Reset();
                fresh.Indices.Reset();
                fresh.SectionFirst.Reset();
                fresh.SectionNames.Reset();
                read = ReadRenderData(*mesh, fresh);
            }
        }
        auto* baked = PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
#if WITH_EDITOR
        // Keep the bake current so a cooked build reads the same mesh (only editor-world components are saved).
        if (read && (!baked || baked->Vertices != fresh.Vertices || baked->Indices != fresh.Indices ||
                     baked->SectionFirst != fresh.SectionFirst || baked->SectionNames != fresh.SectionNames))
        {
            Modify();
            if (baked) *baked = fresh;
            else PointSetMeshBakes.Add(fresh);
            baked = PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
        }
#endif
        const auto* use = read ? &fresh : baked;
        if (!use)
        {
            LastError = FString::Printf(TEXT("Engine Mesh '%s': bind it to a Static Mesh in Asset Bindings (or use the mesh's asset path). ")
                                        TEXT("In a cooked build, play the effect once in the editor (or Bake Point Set Meshes) first."), *identity);
            return false;
        }
        auto result = PublishPointSetMesh(*NativeHost, name, *use);
        if (result == liberafx::Result::Ok) result = PublishPointSetSections(*NativeHost, name, *use);
        if (result != liberafx::Result::Ok)
        {
            LastError = FString::Printf(TEXT("Engine Mesh '%s' could not be used as a Point Set (%d)."), *identity, static_cast<int32>(result));
            return false;
        }
    }
    return SupplyPointSetTextures();
}

bool ULiberaSpawnableComponent::SupplyPointSetTextures()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    for (const auto& name : NativeHost->pointSetTextureIdentities())
    {
        const auto identity = FString(UTF8_TO_TCHAR(name.c_str()));
        auto fresh = FLiberaPointSetTextureBake{};
        fresh.Identity = identity;
        auto read = false;
#if WITH_EDITOR
        if (auto* texture = FindPointSetTexture(*this, identity)) read = ReadTextureSource(*texture, fresh);
#endif
        auto* baked = PointSetTextureBakes.FindByPredicate([&](const FLiberaPointSetTextureBake& entry) { return entry.Identity == identity; });
#if WITH_EDITOR
        if (read && (!baked || baked->Width != fresh.Width || baked->Height != fresh.Height || baked->bSRGB != fresh.bSRGB ||
                     baked->Pixels != fresh.Pixels))
        {
            Modify();
            if (baked) *baked = fresh;
            else PointSetTextureBakes.Add(fresh);
            baked = PointSetTextureBakes.FindByPredicate([&](const FLiberaPointSetTextureBake& entry) { return entry.Identity == identity; });
        }
#endif
        const auto* use = read ? &fresh : baked;
        if (!use)
        {
            LastError = FString::Printf(TEXT("Engine Texture '%s' (Point Texture): bind it to a texture in Asset Bindings (or use the ")
                                        TEXT("texture's asset path). In a cooked build, play the effect once in the editor (or Bake Point Set Meshes) first."), *identity);
            return false;
        }
        if (const auto result = NativeHost->setPointSetTexture(name.c_str(), static_cast<uint32>(use->Width), static_cast<uint32>(use->Height),
                use->Pixels.GetData(), use->bSRGB);
            result != liberafx::Result::Ok)
        {
            LastError = FString::Printf(TEXT("Engine Texture '%s' could not be read by Point Texture (%d)."), *identity, static_cast<int32>(result));
            return false;
        }
    }
    return true;
}

#if WITH_EDITOR
void ULiberaSpawnableComponent::BakePointSetMeshes()
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    const auto idle = GetState() == ELiberaEffectState::Idle;
    if (Restart() == ELiberaRuntimeResult::Ok && idle) Stop();
}
#endif
