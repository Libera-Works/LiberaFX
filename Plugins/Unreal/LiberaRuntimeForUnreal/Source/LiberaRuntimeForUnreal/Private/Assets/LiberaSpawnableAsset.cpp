#include "LiberaSpawnableAsset.h"
#include "LiberaPackageDependencies.h"
#include "LiberaInstancedUsage.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaMadeTexture.h"
#include "Engine/Texture2D.h"
#include "Misc/SecureHash.h"
#include "Materials/Material.h"

#include "LiberaNativeState.h"
#include "Gpu/LiberaGpuEffectAsset.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif
#if WITH_EDITOR
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Package.h"
#endif
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#endif

namespace
{
// A scope's GPU work read by Core (liberafx::gpu_payload::readGpuPayload), as the runtime will read it at play.
liberafx::Result LiberaReadGpuScope(const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
    const std::vector<std::uint8_t>& renderConfiguration, liberafx::gpu_payload::ScopePayload& payload, FString& failure)
{
    auto error = liberafx::draw::DescribeError{};
    const auto scope = liberafx::gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(),
        renderConfiguration.data(), renderConfiguration.size()};
    const auto result = liberafx::gpu_payload::readGpuPayload(scope, payload, &error);
    if (result != liberafx::Result::Ok) failure = UTF8_TO_TCHAR(error.message.c_str());
    return result;
}
}

auto ULiberaSpawnableAsset::ValidatePackage() const -> ELiberaRuntimeResult
{
    return ValidatePackageBuffer(PackageBytes);
}

bool ULiberaSpawnableAsset::TellOnce(const FString& text)
{
    check(IsInGameThread());
    auto known = false;
    Told.Add(text, &known);
    return !known;
}

void ULiberaSpawnableAsset::HoldPlans(std::shared_ptr<const liberafx::host::EffectPlan> own,
    std::shared_ptr<const liberafx::host::EffectPlan> bound)
{
    check(IsInGameThread());
    OwnPlan = std::move(own);
    BoundPlan = std::move(bound);
}

auto ULiberaSpawnableAsset::SetPackageBytes(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    check(IsInGameThread());
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELiberaRuntimeResult::InvalidBinary;
    auto result = ValidatePackageBuffer(bytes);
    if (result != ELiberaRuntimeResult::Ok) return result;
    ++PackageRevision;
    HoldPlans(nullptr, nullptr);
    PackageBytes.Reset(bytes.Num());
    PackageBytes.Append(bytes.GetData(), bytes.Num());
    Told.Reset();
    (void)LiberaReportPackageDependencies(*this); // #203 stage C
#if WITH_EDITOR
    // #285: at import, the editor sets the instanced-static-mesh usage on the sprite and model materials; any it cannot
    // set would not be drawn and is reported.
    if (GIsEditor && !IsTemplate())
        for (const auto& problem : LiberaCheckInstancedMaterials(*this, true))
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *problem);
#endif
    return ELiberaRuntimeResult::Ok;
}

#if WITH_EDITOR
void ULiberaSpawnableAsset::PreEditChange(FProperty* propertyAboutToChange)
{
    ++PackageRevision;
    Super::PreEditChange(propertyAboutToChange);
}

void ULiberaSpawnableAsset::PreEditUndo()
{
    ++PackageRevision;
    Super::PreEditUndo();
}

void ULiberaSpawnableAsset::PostEditChangeProperty(FPropertyChangedEvent& event)
{
    Super::PostEditChangeProperty(event);
    if (event.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(ULiberaSpawnableAsset, SoftLibraries)) return;
    // #244: a library that does not fit its slot is refused, with the reason.
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok) return;
    for (auto slot = 0; slot < SoftLibraries.Num(); ++slot)
    {
        auto* library = SoftLibraries[slot].LoadSynchronous();
        if (!library) continue;
        const auto error = slot < static_cast<int32>(package.softLibraries.size())
            ? LiberaLibraryFitError(package.softLibraries[slot], *library)
            : FString::Printf(TEXT("%s has %d soft library slots; Soft Libraries[%d] is past them."), *GetName(),
                  static_cast<int32>(package.softLibraries.size()), slot);
        if (error.IsEmpty()) continue;
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s"), *error);
        SoftLibraries[slot].Reset();
    }
}
#endif

UTexture2D* ULiberaSpawnableAsset::FindTextureAsset(const FString& nodeId, const FString& content) const
{
    const auto* row = TextureAssets.FindByPredicate([&](const FLiberaTextureRow& item) { return item.NodeId == nodeId; });
    if (!row) return nullptr;
    if (row->Replacement) return row->Replacement;
    if (!row->Asset || TexturesAndMaterials == ELiberaAssetPlace::InsideEffect) return nullptr;
    if (row->bUserPicture) return row->Asset;
    const auto* made = Cast<ULiberaMadeTexture>(row->Asset->GetAssetUserDataOfClass(ULiberaMadeTexture::StaticClass()));
    return made && made->Content == content ? row->Asset.Get() : nullptr;
}

FString ULiberaSpawnableAsset::TextureContent(const uint8* identity, uint64 byteCount)
{
    return FSHA1::HashBuffer(identity, byteCount).ToString();
}

int32 ULiberaSpawnableAsset::GetSoftLibrarySlots(TArray<FString>& slots) const
{
    slots.Reset();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok) return 0;
    for (const auto& slot : package.softLibraries) slots.Add(LiberaLibrarySlotLabel(slot));
    return slots.Num();
}

bool ULiberaSpawnableAsset::SetSoftLibrary(int32 slot, ULiberaLibraryAsset* library, FString& error)
{
    error.Reset();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) != liberafx::Result::Ok ||
        slot < 0 || slot >= static_cast<int32>(package.softLibraries.size()))
    {
        error = FString::Printf(TEXT("%s has no soft library slot %d."), *GetName(), slot);
        return false;
    }
    if (library) error = LiberaLibraryFitError(package.softLibraries[slot], *library);
    if (!error.IsEmpty()) return false;
    Modify();
    if (SoftLibraries.Num() <= slot) SoftLibraries.SetNum(slot + 1);
    SoftLibraries[slot] = library;
    ++PackageRevision;
    return true;
}
#if WITH_EDITOR

#endif

auto ULiberaSpawnableAsset::ValidatePackageBuffer(TConstArrayView<uint8> bytes) -> ELiberaRuntimeResult
{
    if (bytes.Num() <= 0 || bytes.Num() > MaximumPackageBytes)
        return ELiberaRuntimeResult::InvalidBinary;
    auto package = liberafx::SpawnablePackage{};
    auto result = liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package);
    if (result != liberafx::Result::Ok) return ToLiberaResult(result);
    // #97: an exported package names the engine its asset references are for (Name.<engine>.lfxp).
    if (!package.targetEngine.empty() && package.targetEngine != "Unreal")
    {
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: this package was exported for '%s', not Unreal. Import the .unreal.lfxp file the editor wrote."),
            *FString(UTF8_TO_TCHAR(package.targetEngine.c_str())));
        return ELiberaRuntimeResult::UnsupportedBinary;
    }
    auto failure = FString{};
    auto payload = liberafx::gpu_payload::ScopePayload{};
    result = LiberaReadGpuScope(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration,
        payload, failure);
    if (result != liberafx::Result::Ok)
    {
        UE_LOG(LogTemp, Error, TEXT("Libera GPU root scope rejected: %s"), *failure);
        return ToLiberaResult(result);
    }
    for (const auto& entry : package.templates)
    {
        result = LiberaReadGpuScope(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, payload, failure);
        if (result != liberafx::Result::Ok)
        {
            UE_LOG(LogTemp, Error, TEXT("Libera GPU template scope rejected: %s"), *failure);
            return ToLiberaResult(result);
        }
    }
    return ELiberaRuntimeResult::Ok;
}

UObject* ULiberaSpawnableAsset::FindResourceOverride(const FString& identity, ELiberaPackageResourceKind kind) const
{
    check(IsInGameThread());
    const auto* binding = ResourceOverrides.FindByPredicate([&](const auto& entry) {
        return entry.Kind == kind && entry.Identity.Equals(identity, ESearchCase::CaseSensitive);
    });
    return binding ? binding->Asset.Get() : nullptr;
}

bool ULiberaSpawnableAsset::HasResourceOverride(const FString& identity) const
{
    return ResourceOverrides.ContainsByPredicate([&](const auto& entry) {
        return entry.Asset != nullptr && entry.Identity.Equals(identity, ESearchCase::CaseSensitive);
    });
}

int32 ULiberaSpawnableAsset::CheckDependencies(TArray<FString>& Problems) const
{
    Problems = LiberaCheckPackageDependencies(*this);
#if WITH_EDITOR
    Problems.Append(LiberaCheckInstancedMaterials(*this)); // #285
#endif
    return Problems.Num();
}

bool ULiberaSpawnableAsset::HasUniqueResourceOverride(const FString& identity,
    ELiberaPackageResourceKind kind) const
{
    check(IsInGameThread());
    auto found = false;
    for (const auto& entry : ResourceOverrides)
    {
        if (entry.Kind != kind || !entry.Identity.Equals(identity, ESearchCase::CaseSensitive))
        {
            continue;
        }
        if (found || !entry.Asset)
        {
            return false;
        }
        found = true;
    }
    return true;
}

#if WITH_EDITOR
namespace {
using FLiberaPackageResourceJsonArray = TArray<TSharedPtr<FJsonValue>>;

TSharedPtr<FJsonObject> ReadLiberaPackageResourceObject(const std::vector<std::uint8_t>& bytes)
{
    auto text = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
    auto root = TSharedPtr<FJsonObject>{};
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(text.Length(), text.Get())), root)
        ? root : nullptr;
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

int32 LiberaJsonSlot(const TSharedPtr<FJsonObject>& object)
{
    auto slot = 0.0;
    return object && object->TryGetNumberField(TEXT("slot"), slot) ? int32(slot) : -1;
}

bool AddLiberaPackageResourceKey(TArray<FLiberaPackageResourceOverride>& keys, const FString& identity,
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

bool ReadLiberaPackageResourceDrawKeys(const std::vector<std::uint8_t>& bytes,
    TArray<FLiberaPackageResourceOverride>& keys, TArray<FLiberaInstancedUse>* uses = nullptr)
{
    if (bytes.empty()) return true;
    const auto root = ReadLiberaPackageResourceObject(bytes);
    const FLiberaPackageResourceJsonArray* nodes = nullptr;
    auto type = FString{};
    if (!root || !root->TryGetStringField(TEXT("type"), type) || type != TEXT("render_config") ||
        !root->TryGetArrayField(TEXT("nodes"), nodes) || nodes->Num() > 128) return false;
    for (const auto& value : *nodes)
    {
        auto node = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto kind = FString{}, identity = FString{};
        if (!node || !node->TryGetStringField(TEXT("kind"), kind) ||
            kind != TEXT("model") ||
            !node->TryGetStringField(TEXT("assetPath"), identity) ||
            !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Model))
            return false;
        for (auto field : { TEXT("materials"), TEXT("textures") })
        {
            const FLiberaPackageResourceJsonArray* entries = nullptr;
            if (!node->TryGetArrayField(field, entries) || entries->Num() > 256) return false;
            const auto isMaterial = FCString::Strcmp(field, TEXT("materials")) == 0;
            for (const auto& entry : *entries)
            {
                auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                if (!object || !object->TryGetStringField(TEXT("path"), identity) ||
                    !AddLiberaPackageResourceKey(keys, identity, isMaterial
                        ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                    return false;
            }
        }
    }
    const FLiberaPackageResourceJsonArray* cpuParticles = nullptr;
    if (root->HasField(TEXT("cpuParticles")) &&
        !root->TryGetArrayField(TEXT("cpuParticles"), cpuParticles))
        return false;
    if (cpuParticles)
    {
        auto cpuVersion = double{};
        if (cpuParticles->Num() > 128 ||
            (!cpuParticles->IsEmpty() && (!root->TryGetNumberField(TEXT("cpuParticleVersion"), cpuVersion) ||
                cpuVersion != 1)))
        {
            return false;
        }
        for (const auto& value : *cpuParticles)
        {
            auto particle = value && value->Type == EJson::Object ? value->AsObject() : nullptr;
            auto identity = FString{}, particleKind = FString{};
            if (particle && particle->TryGetStringField(TEXT("kind"), particleKind) && particleKind == TEXT("ribbon"))
            {
                // #155 a Ribbon Renderer: its texture and its material's materials and textures.
                if (particle->TryGetStringField(TEXT("assetPath"), identity) && !identity.IsEmpty() &&
                    !identity.StartsWith(TEXT("builtin:")) &&
                    !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Texture))
                    return false;
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!particle->TryGetArrayField(field, entries)) continue;
                    for (const auto& entry : *entries)
                    {
                        auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!object || !object->TryGetStringField(TEXT("path"), identity)) return false;
                        if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) continue;
                        if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                    }
                }
                continue;
            }
            if (particle && particleKind == TEXT("model"))
            {
                // A CPU Model Renderer: its model and the materials and textures of its model draw.
                const TSharedPtr<FJsonObject>* model = nullptr;
                if (!particle->TryGetObjectField(TEXT("model"), model) || !(*model)->TryGetStringField(TEXT("assetPath"), identity) ||
                    !AddLiberaPackageResourceKey(keys, identity, ELiberaPackageResourceKind::Model))
                    return false;
                auto* use = uses ? &uses->AddDefaulted_GetRef() : nullptr;
                if (use)
                {
                    use->What = TEXT("model");
                    use->Mesh = identity;
                }
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!(*model)->TryGetArrayField(field, entries)) return false;
                    for (const auto& entry : *entries)
                    {
                        auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!object || !object->TryGetStringField(TEXT("path"), identity) ||
                            !AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                        if (use && FCString::Strcmp(field, TEXT("materials")) == 0) use->Slots.Add(LiberaJsonSlot(object), identity);
                    }
                }
                // The renderer's Material pin (an Engine Material replacing the model's slots).
                for (auto field : { TEXT("materials"), TEXT("textures") })
                {
                    const FLiberaPackageResourceJsonArray* entries = nullptr;
                    if (!particle->TryGetArrayField(field, entries)) continue;
                    for (const auto& entry : *entries)
                    {
                        auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                        if (!object || !object->TryGetStringField(TEXT("path"), identity)) return false;
                        if (identity.IsEmpty()) continue;
                        if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                                ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                            return false;
                        if (use && FCString::Strcmp(field, TEXT("materials")) == 0) use->Slots.Add(LiberaJsonSlot(object), identity);
                    }
                }
                continue;
            }
            // A CPU Sprite Renderer: its material (an Engine Material's slot and textures; the built-in
            // and procedural materials ship with the plugin).
            auto material = FString{};
            if (!particle || !particle->TryGetStringField(TEXT("material"), material))
                return false;
            if (material != TEXT("builtin:engine-material")) continue;
            for (auto field : { TEXT("materials"), TEXT("textures") })
            {
                const FLiberaPackageResourceJsonArray* entries = nullptr;
                if (!particle->TryGetArrayField(field, entries)) continue;
                for (const auto& entry : *entries)
                {
                    auto object = entry && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                    if (!object || !object->TryGetStringField(TEXT("path"), identity)) return false;
                    if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) continue;
                    if (!AddLiberaPackageResourceKey(keys, identity, FCString::Strcmp(field, TEXT("materials")) == 0
                            ? ELiberaPackageResourceKind::Material : ELiberaPackageResourceKind::Texture))
                        return false;
                    if (uses && FCString::Strcmp(field, TEXT("materials")) == 0) uses->AddDefaulted_GetRef().Materials.Add(identity);
                }
            }
        }
    }
    return true;
}

// The engine resources of a scope's GPU work: textures of its Flow Maps, programs and Ribbon renderers, the Engine Materials of its
// sprites and metaballs, and its models with their materials and textures (built-in identities ship with the plugin).
bool ReadLiberaPackageResourceGpuKeys(const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
    const std::vector<std::uint8_t>& renderConfiguration, TArray<FLiberaPackageResourceOverride>& keys,
    TArray<FLiberaInstancedUse>* uses = nullptr)
{
    using EKind = ELiberaPackageResourceKind;
    auto payload = liberafx::gpu_payload::ScopePayload{};
    auto failure = FString{};
    if (LiberaReadGpuScope(containers, programs, renderConfiguration, payload, failure) != liberafx::Result::Ok) return false;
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
}

bool ULiberaSpawnableAsset::GetPackageResourceKeys(TArray<FLiberaPackageResourceOverride>& keys, FString& error) const
{
    check(IsInGameThread());
    error.Reset();
    auto package = liberafx::SpawnablePackage{};
    auto candidate = TArray<FLiberaPackageResourceOverride>{};
    auto valid = !PackageBytes.IsEmpty() &&
        liberafx::loadSpawnablePackage(PackageBytes.GetData(), PackageBytes.Num(), package) == liberafx::Result::Ok &&
        ReadLiberaPackageResourceDrawKeys(package.rootRenderConfiguration, candidate) &&
        ReadLiberaPackageResourceGpuKeys(package.rootGpuContainersJson, package.rootGpuProgramsJson,
            package.rootRenderConfiguration, candidate);
    if (valid)
        for (const auto& entry : package.templates)
            if (!ReadLiberaPackageResourceDrawKeys(entry.renderConfiguration, candidate) ||
                !ReadLiberaPackageResourceGpuKeys(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration,
                    candidate))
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
TArray<FString> LiberaCheckInstancedMaterials(const ULiberaSpawnableAsset& asset, bool setFlag)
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
    ReadLiberaPackageResourceGpuKeys(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration,
        keys, &uses);
    for (const auto& entry : package.templates)
    {
        ReadLiberaPackageResourceDrawKeys(entry.renderConfiguration, keys, &uses);
        ReadLiberaPackageResourceGpuKeys(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, keys, &uses);
    }
    const auto resolve = [&](const FString& identity, EKind kind) -> UObject*
    {
        if (identity.IsEmpty() || identity.StartsWith(TEXT("builtin:"))) return nullptr;
        if (auto* bound = asset.FindResourceOverride(identity, kind)) return bound;
        return FPackageName::IsValidObjectPath(identity)
            ? StaticLoadObject(ULiberaSpawnableAsset::GetResourceClass(kind), nullptr, *identity, nullptr, LOAD_NoWarn) : nullptr;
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

UClass* ULiberaSpawnableAsset::GetResourceClass(ELiberaPackageResourceKind kind)
{
    switch (kind)
    {
        case ELiberaPackageResourceKind::Model: return UStaticMesh::StaticClass();
        case ELiberaPackageResourceKind::Texture: return UTexture2D::StaticClass();
        case ELiberaPackageResourceKind::Material: return UMaterialInterface::StaticClass();
        default: return nullptr;
    }
}

bool ULiberaSpawnableAsset::SetResourceOverride(const FString& identity, ELiberaPackageResourceKind kind,
    UObject* asset, FString& error)
{
    check(IsInGameThread());
    ++PackageRevision;
    error.Reset();
    auto matches = [&](const auto& key) {
        return key.Kind == kind && key.Identity.Equals(identity, ESearchCase::CaseSensitive);
    };
    auto index = ResourceOverrides.IndexOfByPredicate(matches);
    if (asset)
    {
        auto* expectedClass = GetResourceClass(kind);
        if (!IsValid(asset) || !expectedClass || !asset->IsA(expectedClass) || !asset->IsAsset() ||
            asset->GetOutermost()->HasAnyPackageFlags(PKG_EditorOnly) ||
            !FPackageName::IsValidObjectPath(asset->GetPathName()))
        {
            error = TEXT("Select a persistent Unreal asset of the required type (Static Mesh, Texture2D or Material).");
            return false;
        }
        auto keys = TArray<FLiberaPackageResourceOverride>{};
        if (!GetPackageResourceKeys(keys, error)) return false;
        if (!keys.ContainsByPredicate(matches))
        {
            error = TEXT("This resource is no longer in the package. Clear the override or refresh the inspector after reimport.");
            return false;
        }
        if (index != INDEX_NONE && ResourceOverrides[index].Asset == asset) return true;
        SetFlags(RF_Transactional);
        Modify();
        if (index == INDEX_NONE)
        {
            index = ResourceOverrides.AddDefaulted();
            ResourceOverrides[index].Identity = identity;
            ResourceOverrides[index].Kind = kind;
        }
        ResourceOverrides[index].Asset = asset;
    }
    else if (index != INDEX_NONE)
    {
        SetFlags(RF_Transactional);
        Modify();
        ResourceOverrides.RemoveAt(index);
    }
    return true;
}

void ULiberaSpawnableAsset::GetAssetRegistryTags(FAssetRegistryTagsContext context) const
{
    Super::GetAssetRegistryTags(context);
#if WITH_EDITORONLY_DATA
    if (AssetImportData)
        context.AddTag(FAssetRegistryTag(SourceFileTagName(), AssetImportData->GetSourceData().ToJson(),
            FAssetRegistryTag::TT_Hidden));
#endif
}
#endif

void ULiberaSpawnableAsset::PostLoad()
{
    Super::PostLoad();
#if WITH_EDITORONLY_DATA
    if (!AssetImportData) AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
#endif
    // #203 stage C: the dependency table at load (resource overrides load with the asset, so they count).
    if (!PackageBytes.IsEmpty() && !IsTemplate() && IsInGameThread()) (void)LiberaReportPackageDependencies(*this);
}
