#include "Components/LiberaEffectComponent.h"
#include "Components/LiberaEffectPlay.h"
#include "Assets/LiberaSpawnableAsset.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Animation/MorphTarget.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "StaticMeshResources.h"
#include "Engine/Texture.h"
#include "LiberaEditorServices.h"
#include "LiberaPointSetVertex.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <algorithm>

// #103 Engine Mesh Point Sets (docs/design/point-sets-attributes.md): the host lists the mesh identities its
// Point Sets need; each resolves like a Model Draw's mesh (Asset Bindings, then the identity as an asset path).
// In the editor the Static Mesh's MeshDescription is read and baked onto the component; cooked builds use
// that bake, or the render data when the mesh allows CPU access. Core converts mesh space to effect space.
namespace
{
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

// The project's asset that the package names by this path.
template<class T> T* FindNamed(const FLiberaEffectPlay& owner, const FString& identity)
{
    if (!identity.StartsWith(TEXT("/"))) return nullptr;
    auto* kept = owner.Package ? Cast<T>(owner.Package->FindNamedResource(identity)) : nullptr;
    return kept ? kept : LoadObject<T>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

// What is bound to the identity: as the play began, or, where the play has nothing, what the component was given since (#581).
const FLiberaSpawnableAssetBinding* FindBinding(const FLiberaEffectPlay& owner, const FString& identity)
{
    const FLiberaSpawnableAssetBinding* found = nullptr;
    for (const auto* bindings : {&owner.AssetBindings, &AsConst(owner.Effect().AssetBindings)})
        for (const auto& binding : *bindings)
        {
            if (binding.Identity != identity) continue;
            if (binding.Asset) return &binding;
            found = &binding;
        }
    return found;
}

UStaticMesh* FindPointSetMesh(const FLiberaEffectPlay& owner, const FString& identity)
{
    if (const auto* binding = FindBinding(owner, identity)) return Cast<UStaticMesh>(binding->Asset);
    return FindNamed<UStaticMesh>(owner, identity);
}

// #102 Point Texture: the texture an identity names (Asset Bindings, then the identity as an asset path).
UTexture* FindPointSetTexture(const FLiberaEffectPlay& owner, const FString& identity)
{
    if (const auto* binding = FindBinding(owner, identity)) return Cast<UTexture>(binding->Asset);
    return FindNamed<UTexture>(owner, identity);
}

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
                  hasColor ? VertexColorValue(buffers.ColorVertexBuffer.VertexColor(i)) : FLinearColor::White);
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
USkinnedMeshComponent* FindSkinnedComponent(const FLiberaEffectPlay& owner, const FString& identity)
{
    auto* actor = owner.GetOwner();
    if (!actor) return nullptr;
    const auto* binding = FindBinding(owner, identity);
    const UObject* bound = binding ? binding->Asset.Get() : nullptr;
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

// False: there is nothing to give, or Core cannot use it.
bool FLiberaEffectPlay::SupplySkeletalPointSet(liberafx::SpawnableHost& host, const FString& identity, const std::string& name)
{
    auto* component = FindSkinnedComponent(*this, identity);
    auto* asset = component ? component->GetSkinnedAsset() : nullptr;
    auto* mesh = Cast<USkeletalMesh>(asset);
    if (!component || !mesh) return false;
    auto fresh = FLiberaPointSetMeshBake{};
    fresh.Identity = identity;
    auto* editor = ILiberaEditorServices::Get();
    const auto read = editor && editor->ReadPointSetMesh(*mesh, fresh);
    if (read) editor->KeepBake(Effect(), fresh);
    const auto* baked = Effect().PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
    const auto* use = read ? &fresh : baked;
    if (!use || use->BoneCount <= 0) return false;
    const auto vertices = static_cast<uint32>(use->Vertices.Num() / FloatsPerVertex);
    auto result = PublishPointSetMesh(host, name, *use);
    if (result == liberafx::Result::Ok) result = PublishPointSetSections(host, name, *use);
    // Bone names, each ending in a zero byte (bone groups in Point Set Weight).
    auto names = std::string{};
    if (use->BoneNames.Num() == use->BoneCount)
        for (const auto& bone : use->BoneNames)
        {
            names += TCHAR_TO_UTF8(*bone);
            names.push_back('\0');
        }
    if (result == liberafx::Result::Ok)
        result = host.setPointSetMeshSkin(name.c_str(), use->Bones.GetData(), use->Weights.GetData(), vertices,
            static_cast<uint32>(use->BoneCount), names.empty() ? nullptr : names.data(), static_cast<uint32>(names.size()));
    const auto morphCount = use->Morphs.Num() == use->MorphCount * static_cast<int32>(vertices) * 6 ? use->MorphCount : 0;
    if (result == liberafx::Result::Ok && morphCount > 0)
        result = host.setPointSetMeshMorphs(name.c_str(), use->Morphs.GetData(), vertices, static_cast<uint32>(morphCount));
    if (result != liberafx::Result::Ok) return false;
    PointSetSkins.Add({liberafx::sharedName(name), component, use->BoneCount, morphCount});
    FollowBonePose(*component); // the pose of the same frame
    return true;
}

liberafx::Result FLiberaEffectPlay::PublishPointSetPoses(liberafx::SpawnableHost& host)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    if (host.takePointSetAssetsTurn()) SupplyPointSetAssets(host);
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
        if (skin.MorphCount > 0)
        {
            // The component's final morph target weights (anim curves and Set Morph Target), in the mesh's order.
            auto weights = TArray<float>{};
            weights.SetNumZeroed(skin.MorphCount);
            const auto& current = component->MorphTargetWeights;
            for (auto morph = 0; morph < skin.MorphCount && morph < current.Num(); ++morph) weights[morph] = current[morph];
            if (const auto result = host.setPointSetMeshMorphWeights(skin.Identity, weights.GetData(), static_cast<uint32>(skin.MorphCount));
                result != liberafx::Result::Ok)
                return result;
        }
        if (const auto result = host.setPointSetMeshPose(skin.Identity, matrices.GetData(), static_cast<uint32>(skin.BoneCount)); result != liberafx::Result::Ok)
            return result;
    }
    if (const auto result = PublishPointSetCurves(host); result != liberafx::Result::Ok) return result;
    return PublishBoneSlots(host);
}

void FLiberaEffectPlay::SupplyPointSetMeshes(liberafx::SpawnableHost& host)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    PointSetSkins.Reset();
    // A new host has no splines or points yet: send them all at the first step.
    SentSplineKnots.Reset();
    for (auto& points : PointSetPoints) points.bDirty = true;
    ReleaseBoneSlots(); // #165
    SupplyPointSetAssets(host);
}

// Gives Core the meshes and textures that its Point Sets still need. What is not there, or cannot be read, is left out: Core names it
// once, the effect plays without it, and this runs again while something is missing (#581).
void FLiberaEffectPlay::SupplyPointSetAssets(liberafx::SpawnableHost& host)
{
    const auto skinned = host.pointSetSkinnedMeshIdentities();
    for (const auto& name : host.pointSetMeshIdentities())
    {
        const auto identity = FString(UTF8_TO_TCHAR(name.c_str()));
        const auto given = std::find(skinned.begin(), skinned.end(), name) != skinned.end() ? SupplySkeletalPointSet(host, identity, name)
                                                                                          : SupplyStaticPointSet(host, identity, name);
        if (!given) (void)host.setPointSetMesh(name.c_str(), nullptr, 0, nullptr, 0);
    }
    SupplyPointSetTextures(host);
}

bool FLiberaEffectPlay::SupplyStaticPointSet(liberafx::SpawnableHost& host, const FString& identity, const std::string& name)
{
    auto fresh = FLiberaPointSetMeshBake{};
    fresh.Identity = identity;
    auto* editor = ILiberaEditorServices::Get();
    auto read = false;
    if (auto* mesh = FindPointSetMesh(*this, identity))
    {
        read = editor && editor->ReadPointSetMesh(*mesh, fresh);
        if (!read)
        {
            fresh.Vertices.Reset();
            fresh.Indices.Reset();
            fresh.SectionFirst.Reset();
            fresh.SectionNames.Reset();
            read = ReadRenderData(*mesh, fresh);
        }
    }
    if (read && editor) editor->KeepBake(Effect(), fresh); // so that a cooked build reads the same mesh
    const auto* baked = Effect().PointSetMeshBakes.FindByPredicate([&](const FLiberaPointSetMeshBake& entry) { return entry.Identity == identity; });
    const auto* use = read ? &fresh : baked;
    return use && PublishPointSetMesh(host, name, *use) == liberafx::Result::Ok && PublishPointSetSections(host, name, *use) == liberafx::Result::Ok;
}

void FLiberaEffectPlay::SupplyPointSetTextures(liberafx::SpawnableHost& host)
{
    for (const auto& name : host.pointSetTextureIdentities())
    {
        const auto identity = FString(UTF8_TO_TCHAR(name.c_str()));
        auto fresh = FLiberaPointSetTextureBake{};
        fresh.Identity = identity;
        auto* editor = ILiberaEditorServices::Get();
        auto* texture = editor ? FindPointSetTexture(*this, identity) : nullptr;
        const auto read = texture && editor->ReadPointSetTexture(*texture, fresh);
        if (read) editor->KeepBake(Effect(), fresh);
        const auto* baked = Effect().PointSetTextureBakes.FindByPredicate([&](const FLiberaPointSetTextureBake& entry) { return entry.Identity == identity; });
        const auto* use = read ? &fresh : baked;
        if (use)
            (void)host.setPointSetTexture(name.c_str(), static_cast<uint32>(use->Width), static_cast<uint32>(use->Height), use->Pixels.GetData(), use->bSRGB);
    }
}

