#include "LiberaPackageResources.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Gpu/LiberaGpuEffect.h"
#include "LiberaInstancedUsage.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

static liberafx::Result readScope(const std::vector<std::uint8_t>& gpu, const std::vector<std::uint8_t>& renderConfiguration, liberafx::gpu_payload::ScopePayload& payload)
{
    return liberafx::gpu_payload::readGpuPayload({gpu.data(), gpu.size(), renderConfiguration.data(), renderConfiguration.size()}, payload);
}

// #285: a sprite or model renderer's materials, drawn on an instanced primitive (they need the instanced-static-mesh
// usage): a sprite's material, or a model's mesh with the slots its renderer replaces.
struct FLiberaInstancedUse
{
    const TCHAR* What = TEXT("sprite");
    FString Mesh;
    TMap<int32, FString> Slots;
    TArray<FString> Materials;
};

static bool AddLiberaPackageResourceKey(TArray<FLiberaPackageResourceOverride>& keys, const FString& identity,
    ELiberaPackageResourceKind kind)
{
    if (identity.IsEmpty()) return true; // An unassigned source is not an identity.
    if (identity.Len() > 4096) return false;
    if (!keys.ContainsByPredicate([&](const auto& key) {
        return key.Kind == kind && key.Identity.Equals(identity, ESearchCase::CaseSensitive);
    }))
    {
        if (keys.Num() >= 4096) return false;
        auto& key = keys.AddDefaulted_GetRef();
        key.Identity = identity;
        key.Kind = kind;
    }
    return true;
}

// The engine resources of a scope's CPU draws, as Core describes them (liberafx::draw::describeRender): the models with the materials and
// textures they are drawn with, the texture and the Engine Material of a ribbon, and the Engine Materials of the others.
static bool ReadLiberaPackageResourceDrawKeys(const std::vector<std::uint8_t>& renderConfiguration,
    TArray<FLiberaPackageResourceOverride>& keys, TArray<FLiberaInstancedUse>* uses = nullptr)
{
    using EKind = ELiberaPackageResourceKind;
    if (renderConfiguration.empty()) return true;
    auto description = liberafx::draw::RenderDescription{};
    if (liberafx::draw::describeRender(renderConfiguration.data(), renderConfiguration.size(), description) != liberafx::Result::Ok) return false;
    const auto text = [](const std::string& identity) { return FString(UTF8_TO_TCHAR(identity.c_str())); };
    const auto outside = [](const FString& identity) { return !identity.IsEmpty() && !identity.StartsWith(TEXT("builtin:")); };
    for (const auto& draw : description.draws)
    {
        if (draw.model)
        {
            if (!AddLiberaPackageResourceKey(keys, text(draw.model->assetPath), EKind::Model)) return false;
            for (const auto& material : draw.model->materials)
                if (!AddLiberaPackageResourceKey(keys, text(material.path), EKind::Material)) return false;
            for (const auto& texture : draw.model->textures)
                if (!AddLiberaPackageResourceKey(keys, text(texture.path), EKind::Texture)) return false;
            if (!uses) continue;
            auto& use = uses->AddDefaulted_GetRef();
            use.What = TEXT("model");
            use.Mesh = text(draw.model->assetPath);
            for (const auto& material : draw.model->materials)
                use.Slots.Add(int32(material.slot), text(material.path));
            continue;
        }
        const auto ribbon = draw.kind == liberafx::draw::Kind::Ribbon; // #155
        const auto own = text(draw.material);
        if (ribbon && outside(own) && !AddLiberaPackageResourceKey(keys, own, EKind::Texture)) return false;
        // A sprite's built-in and procedural materials ship with the plugin.
        const auto sprite = draw.kind == liberafx::draw::Kind::Sprite;
        if (sprite && draw.material != "builtin:engine-material") continue;
        for (const auto& material : draw.materials)
        {
            const auto identity = text(material.path);
            if (!outside(identity)) continue;
            if (!AddLiberaPackageResourceKey(keys, identity, EKind::Material)) return false;
            if (uses && sprite) uses->AddDefaulted_GetRef().Materials.Add(identity);
        }
        for (const auto& texture : draw.textures)
            if (const auto identity = text(texture.path); outside(identity) && !AddLiberaPackageResourceKey(keys, identity, EKind::Texture)) return false;
    }
    return true;
}

// The engine resources of a scope's GPU work: textures of its Flow Maps, programs and Ribbon renderers, the Engine Materials of its
// sprites and metaballs, and its models with their materials and textures (built-in identities ship with the plugin).
static bool ReadLiberaPackageResourceGpuKeys(const std::vector<std::uint8_t>& gpu, const std::vector<std::uint8_t>& renderConfiguration,
    TArray<FLiberaPackageResourceOverride>& keys, TArray<FLiberaInstancedUse>* uses = nullptr)
{
    using EKind = ELiberaPackageResourceKind;
    auto payload = liberafx::gpu_payload::ScopePayload{};
    if (readScope(gpu, renderConfiguration, payload) != liberafx::Result::Ok) return false;
    const auto add = [&](const std::string& identity, EKind kind)
    {
        const auto text = FString(UTF8_TO_TCHAR(identity.c_str()));
        return text.StartsWith(TEXT("builtin:")) || AddLiberaPackageResourceKey(keys, text, kind);
    };
    const auto addMaterials = [&](const std::vector<liberafx::draw::MaterialSlot>& materials,
        const std::vector<liberafx::draw::Texture>& textures)
    {
        for (const auto& material : materials)
            if (!add(material.path, EKind::Material)) return false;
        for (const auto& texture : textures)
            if (!add(texture.path, EKind::Texture)) return false;
        return true;
    };
    for (const auto& fluid : payload.fluids2D)
        if (!fluid.texture.empty() && !add(fluid.texture, EKind::Texture)) return false; // a Flow Map
    for (const auto& program : payload.programs)
    {
        for (const auto& resource : program.resources)
            if (!add(resource.path, EKind::Texture)) return false;
        // #181: a ribbon's Engine Material (its texture comes only through its material).
        for (const auto& draw : program.topologyDraws)
            if (!addMaterials(draw.materials, draw.textures)) return false;
        for (const auto& renderer : program.renderers)
        {
            if (!addMaterials(renderer.materials, renderer.textures)) return false;
            if (renderer.model && (!add(renderer.model->assetPath, EKind::Model) ||
                    !addMaterials(renderer.model->materials, renderer.model->textures)))
                return false;
            if (!uses) continue;
            if (renderer.model)
            {
                auto& use = uses->AddDefaulted_GetRef();
                use.What = TEXT("model");
                use.Mesh = UTF8_TO_TCHAR(renderer.model->assetPath.c_str());
                for (const auto& material : renderer.model->materials)
                    use.Slots.Add(int32(material.slot), UTF8_TO_TCHAR(material.path.c_str()));
            }
            else if (renderer.kind == liberafx::gpu_payload::RendererKind::Sprite)
                for (const auto& material : renderer.materials)
                    if (!material.path.empty() && material.path.rfind("builtin:", 0) != 0)
                        uses->AddDefaulted_GetRef().Materials.Add(UTF8_TO_TCHAR(material.path.c_str()));
        }
    }
    return true;
}

bool FLiberaPackageResources::GetKeys(const ULiberaSpawnableAsset& asset, TArray<FLiberaPackageResourceOverride>& keys, FString& error)
{
    check(IsInGameThread());
    error.Reset();
    const auto bytes = asset.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    auto candidate = TArray<FLiberaPackageResourceOverride>{};
    auto valid = !bytes.IsEmpty() &&
        liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) == liberafx::Result::Ok &&
        ReadLiberaPackageResourceDrawKeys(package.rootRenderConfiguration, candidate) &&
        ReadLiberaPackageResourceGpuKeys(package.rootGpuBlock, package.rootRenderConfiguration, candidate);
    if (valid)
        for (const auto& entry : package.templates)
            if (!ReadLiberaPackageResourceDrawKeys(entry.renderConfiguration, candidate) ||
                !ReadLiberaPackageResourceGpuKeys(entry.gpuBlock, entry.renderConfiguration, candidate))
            {
                valid = false;
                break;
            }
    if (!valid)
    {
        error = TEXT("Cannot read the embedded renderer resource list. Export a valid .lfxp and reimport it.");
        return false;
    }
    keys = MoveTemp(candidate);
    return true;
}

// #285: the sprite and model materials that lack "Used with Instanced Static Meshes": those renderers are not drawn.
// Editor import and validation only (it loads the materials and meshes). setFlag (import): set the flag where the editor
// allows it first (EnsureUsedWithInstances); validation only reads.
TArray<FString> FLiberaPackageResources::CheckInstancedMaterials(const ULiberaSpawnableAsset& asset, bool setFlag)
{
    using EKind = ELiberaPackageResourceKind;
    auto problems = TArray<FString>{};
    const auto bytes = asset.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (bytes.IsEmpty() || liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok)
        return problems;
    auto keys = TArray<FLiberaPackageResourceOverride>{};
    auto uses = TArray<FLiberaInstancedUse>{};
    ReadLiberaPackageResourceDrawKeys(package.rootRenderConfiguration, keys, &uses);
    ReadLiberaPackageResourceGpuKeys(package.rootGpuBlock, package.rootRenderConfiguration, keys, &uses);
    for (const auto& entry : package.templates)
    {
        ReadLiberaPackageResourceDrawKeys(entry.renderConfiguration, keys, &uses);
        ReadLiberaPackageResourceGpuKeys(entry.gpuBlock, entry.renderConfiguration, keys, &uses);
    }
    const auto resolve = [&](const FString& identity, EKind kind) -> UObject*
    {
        if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) return nullptr;
        if (auto* bound = asset.FindResourceOverride(identity, kind)) return bound;
        if (auto* kept = asset.FindNamedResource(identity)) return kept->IsA(FLiberaPackageResources::GetClass(kind)) ? kept : nullptr;
        return FPackageName::IsValidObjectPath(identity)
            ? StaticLoadObject(FLiberaPackageResources::GetClass(kind), nullptr, *identity, nullptr, LOAD_NoWarn) : nullptr;
    };
    auto reported = TSet<const UMaterialInterface*>{};
    const auto report = [&](const UMaterialInterface* material, const TCHAR* what)
    {
        if (!material || reported.Contains(material)) return;
        if (setFlag ? LiberaCpuGpuFrames::EnsureUsedWithInstances(material) : LiberaCpuGpuFrames::UsedWithInstances(material))
            return;
        reported.Add(material);
        problems.Add(FString::Printf(TEXT("%s: %s"), *asset.GetPathName(), *LiberaCpuGpuFrames::InstancedUsageFix(material, what)));
    };
    for (const auto& use : uses)
    {
        for (const auto& identity : use.Materials) report(Cast<UMaterialInterface>(resolve(identity, EKind::Material)), use.What);
        const auto* mesh = use.Mesh.IsEmpty() ? nullptr : Cast<UStaticMesh>(resolve(use.Mesh, EKind::Model));
        if (!mesh) continue;
        const auto& slots = mesh->GetStaticMaterials();
        for (auto slot = 0; slot < slots.Num(); ++slot)
        {
            const auto* replaced = use.Slots.Find(slot);
            report(replaced ? Cast<UMaterialInterface>(resolve(*replaced, EKind::Material)) : slots[slot].MaterialInterface.Get(),
                use.What);
        }
    }
    return problems;
}

UClass* FLiberaPackageResources::GetClass(ELiberaPackageResourceKind kind)
{
    switch (kind)
    {
        case ELiberaPackageResourceKind::Model: return UStaticMesh::StaticClass();
        case ELiberaPackageResourceKind::Texture: return UTexture2D::StaticClass();
        case ELiberaPackageResourceKind::Material: return UMaterialInterface::StaticClass();
        default: return nullptr;
    }
}

bool FLiberaPackageResources::SetOverride(ULiberaSpawnableAsset& asset, const FString& identity, ELiberaPackageResourceKind kind,
    UObject* replacement, FString& error)
{
    check(IsInGameThread());
    ++asset.PackageRevision;
    error.Reset();
    auto matches = [&](const auto& key) {
        return key.Kind == kind && key.Identity.Equals(identity, ESearchCase::CaseSensitive);
    };
    auto index = asset.ResourceOverrides.IndexOfByPredicate(matches);
    if (replacement)
    {
        auto* expectedClass = GetClass(kind);
        if (!IsValid(replacement) || !expectedClass || !replacement->IsA(expectedClass) || !replacement->IsAsset() ||
            replacement->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly) ||
            !FPackageName::IsValidObjectPath(replacement->GetPathName()))
        {
            error = TEXT("Select a persistent Unreal asset of the required type (Static Mesh, Texture2D or Material).");
            return false;
        }
        auto keys = TArray<FLiberaPackageResourceOverride>{};
        if (!GetKeys(asset, keys, error)) return false;
        if (!keys.ContainsByPredicate(matches))
        {
            error = TEXT("This resource is no longer in the package. Clear the override or refresh the inspector after reimport.");
            return false;
        }
        if (index != INDEX_NONE && asset.ResourceOverrides[index].Asset == replacement) return true;
        asset.SetFlags(RF_Transactional);
        asset.Modify();
        if (index == INDEX_NONE)
        {
            index = asset.ResourceOverrides.AddDefaulted();
            asset.ResourceOverrides[index].Identity = identity;
            asset.ResourceOverrides[index].Kind = kind;
        }
        asset.ResourceOverrides[index].Asset = replacement;
    }
    else if (index != INDEX_NONE)
    {
        asset.SetFlags(RF_Transactional);
        asset.Modify();
        asset.ResourceOverrides.RemoveAt(index);
    }
    return true;
}
