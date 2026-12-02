#include "LibraCpuRibbonImport.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraCpuRibbonMaterialContract.h"
#include "LibraSpawnableAsset.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/Archive.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
// Header-only v5 reference reader shared with the runtime render state.
#include "Assets/LibraSpawnableGpuRibbonManifestContract.h"
#include <algorithm>
#include <optional>

namespace
{
bool UniqueJson(const FString& text)
{
    struct FScope
    {
        bool Object = false;
        TSet<FString> Keys;
    };
    auto stack = TArray<FScope>{};
    auto reader = TJsonReaderFactory<>::Create(text);
    auto token = EJsonNotation::Error;
    auto root = false;
    while (reader->ReadNext(token))
    {
        if (token == EJsonNotation::Error)
        {
            return false;
        }
        if (token == EJsonNotation::ObjectEnd || token == EJsonNotation::ArrayEnd)
        {
            if (stack.IsEmpty())
            {
                return false;
            }
            stack.Pop();
            continue;
        }
        if (!stack.IsEmpty() && stack.Last().Object)
        {
            const auto& key = reader->GetIdentifier();
            if (key.IsEmpty() || stack.Last().Keys.Contains(key))
            {
                return false;
            }
            stack.Last().Keys.Add(key);
        }
        if (token == EJsonNotation::ObjectStart || token == EJsonNotation::ArrayStart)
        {
            if (stack.IsEmpty())
            {
                if (root || token != EJsonNotation::ObjectStart)
                {
                    return false;
                }
                root = true;
            }
            if (stack.Num() >= 8)
            {
                return false;
            }
            auto scope = FScope{};
            scope.Object = token == EJsonNotation::ObjectStart;
            stack.Add(MoveTemp(scope));
        }
    }
    return root && stack.IsEmpty() && reader->GetErrorMessage().IsEmpty();
}

bool Fields(const TSharedPtr<FJsonObject>& object, std::initializer_list<const TCHAR*> names)
{
    if (!object || object->Values.Num() != static_cast<int32>(names.size()))
    {
        return false;
    }
    for (const auto* name : names)
    {
        if (!object->HasField(name))
        {
            return false;
        }
    }
    return true;
}

bool GuidField(const TSharedPtr<FJsonObject>& object, const TCHAR* field, FGuid& id)
{
    auto text = FString{};
    return object->TryGetStringField(field, text) &&
        FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, id) && id.IsValid();
}

void GuidBytes(const FGuid& id, uint8 bytes[16])
{
    const uint32 words[] = {id.A, id.B, id.C, id.D};
    for (auto index = 0; index < 4; ++index)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            bytes[index * 4 + byte] = static_cast<uint8>(words[index] >> (24 - byte * 8));
        }
    }
}
}

// Template parent chain read from the Ribbon template up to the root must be
// exactly the material use's instance path (root first).
static bool LibraCpuRibbonTemplatePathMatches(const liberafx::SpawnablePackage& package,
    const std::array<std::uint8_t, 16>& templateId, const TArray<FGuid>& path)
{
    auto depth = path.Num();
    auto current = std::optional<std::array<std::uint8_t, 16>>{templateId};
    while (current)
    {
        const auto found = std::find_if(package.templates.begin(), package.templates.end(),
            [&](const auto& item) {
                return item.containerId == *current;
            });
        if (found == package.templates.end() || depth == 0)
        {
            return false;
        }
        --depth;
        uint8 expected[16]{};
        GuidBytes(path[depth], expected);
        if (FMemory::Memcmp(expected, current->data(), 16) != 0)
        {
            return false;
        }
        current = found->parentContainerId;
    }
    return depth == 0;
}

static bool LibraParseCpuRibbonMaterialUse(const TSharedPtr<FJsonObject>& use, FGuid& resourceId,
    FString& binding, TArray<FGuid>& path)
{
    auto kind = FString{};
    auto location = FString{};
    auto format = FString{};
    auto materialNode = FGuid{};
    const TSharedPtr<FJsonObject>* bindingObject = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* instancePath = nullptr;
    if (!Fields(use, {TEXT("nodeId"), TEXT("location"), TEXT("resourceId"), TEXT("kind"),
            TEXT("binding"), TEXT("instancePath")}) ||
        !GuidField(use, TEXT("nodeId"), materialNode) || !GuidField(use, TEXT("resourceId"), resourceId) ||
        !use->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("material") ||
        !use->TryGetStringField(TEXT("location"), location) || location != TEXT("material:0") ||
        !use->TryGetArrayField(TEXT("instancePath"), instancePath) || instancePath->Num() > 16 ||
        !use->TryGetObjectField(TEXT("binding"), bindingObject) ||
        !Fields(*bindingObject, {TEXT("format"), TEXT("value")}) ||
        !(*bindingObject)->TryGetStringField(TEXT("format"), format) || format != TEXT("unreal.object-path") ||
        !(*bindingObject)->TryGetStringField(TEXT("value"), binding))
    {
        return false;
    }
    path.Reset();
    for (const auto& item : *instancePath)
    {
        auto text = FString{};
        auto container = FGuid{};
        if (!item.IsValid() || item->Type != EJson::String || !item->TryGetString(text) ||
            !FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, container) ||
            !container.IsValid() || path.Contains(container))
        {
            return false;
        }
        path.Add(container);
    }
    return true;
}

static bool LibraFindCpuRibbonAuthority(const FGuid& projectId, const FGuid& resourceId, const FString& binding,
    ELibraRibbonMaterialContract contract, ULibraRibbonMaterialAuthority*& output, FString& error)
{
    output = nullptr;
    auto& registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
    if (registry.IsLoadingAssets())
    {
        error = TEXT("Asset registry is still loading; retry the CPU Ribbon import.");
        return false;
    }
    auto assets = TArray<FAssetData>{};
    registry.GetAssetsByClass(ULibraRibbonMaterialAuthority::StaticClass()->GetClassPathName(), assets, true);
    for (const auto& asset : assets)
    {
        auto* authority = Cast<ULibraRibbonMaterialAuthority>(asset.GetAsset());
        if (!authority)
        {
            error = TEXT("A Ribbon authority asset could not be loaded; uniqueness cannot be verified.");
            return false;
        }
        if (authority->ProjectId != projectId || authority->MaterialResourceId != resourceId)
        {
            continue;
        }
        if (!authority->Validate(error) || authority->ObjectPath.ToString() != binding)
        {
            error = TEXT("CPU Ribbon material authority is ambiguous or invalid.");
            return false;
        }
        if (authority->Contract != contract)
        {
            continue;
        }
        if (output)
        {
            error = TEXT("CPU Ribbon material has duplicate CPU authority approvals.");
            return false;
        }
        output = authority;
    }
    if (!output)
    {
        error = TEXT("CPU Ribbon material has no approved project authority asset.");
        return false;
    }
    return true;
}

static bool LibraReadSmallFile(const FString& path, int64 limit, TArray<uint8>& bytes)
{
    auto file = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*path));
    const auto size = file ? file->TotalSize() : 0;
    if (size <= 0 || size > limit)
    {
        return false;
    }
    bytes.SetNumUninitialized(static_cast<int32>(size));
    file->Serialize(bytes.GetData(), size);
    return !file->IsError() && file->TotalSize() == size;
}

static FGuid LibraGuidFromBytes(const std::array<std::uint8_t, 16>& bytes)
{
    uint32 words[4]{};
    for (auto index = 0; index < 4; ++index)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            words[index] = (words[index] << 8) | bytes[static_cast<std::size_t>(index * 4 + byte)];
        }
    }
    return FGuid(words[0], words[1], words[2], words[3]);
}

// LFRD 19 companion v3 binds <stem>.gpu-ribbons.json by SHA-256. The index is
// untrusted metadata: it must list exactly the package's scoped GPU Ribbon
// references (manifest v5 ribbonPrograms), each once, with same-directory
// carrier names whose carrier and prototype companion bytes match the
// digests. Assigning the imported CookedAssets to GpuRibbonSources stays an
// explicit author step and is re-checked by the render state at Prepare.
static bool LibraVerifyCpuRibbonGpuIndex(const FString& filename, const FString& indexSha256,
    const liberafx::SpawnablePackage& package, FString& error)
{
    error = TEXT("Mixed Ribbon effect GPU index is missing, changed or does not match the package.");
    const auto directory = FPaths::GetPath(filename);
    const auto stem = FPaths::GetBaseFilename(filename);
    auto indexBytes = TArray<uint8>{};
    auto signature = FString{};
    if (!LibraSpawnableGpuRibbon::IsDigest(indexSha256) ||
        !LibraReadSmallFile(FPaths::Combine(directory, stem + TEXT(".gpu-ribbons.json")), 1024 * 1024, indexBytes) ||
        !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(indexBytes, signature) || signature != indexSha256)
    {
        return false;
    }
    const auto utf16 = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(indexBytes.GetData()), indexBytes.Num());
    const auto text = FString(utf16.Length(), utf16.Get());
    auto root = TSharedPtr<FJsonObject>{};
    auto reader = TJsonReaderFactory<>::Create(text);
    auto version = double{};
    auto engine = FString{};
    auto verified = true;
    auto approval = true;
    auto instructions = FString{};
    const TArray<TSharedPtr<FJsonValue>>* prototypes = nullptr;
    if (!UniqueJson(text) || !FJsonSerializer::Deserialize(reader, root) || !root.IsValid() ||
        !Fields(root, {TEXT("version"), TEXT("engine"), TEXT("verified"), TEXT("approvalGrantedByExport"),
            TEXT("instructions"), TEXT("prototypes")}) ||
        !root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
        !root->TryGetStringField(TEXT("engine"), engine) || engine != TEXT("Unreal") ||
        !root->TryGetBoolField(TEXT("verified"), verified) || verified ||
        !root->TryGetBoolField(TEXT("approvalGrantedByExport"), approval) || approval ||
        !root->TryGetStringField(TEXT("instructions"), instructions) ||
        !root->TryGetArrayField(TEXT("prototypes"), prototypes) || prototypes->Num() > 64)
    {
        return false;
    }
    // Expected: every scope's v5 ribbonPrograms, keyed by (scope, system).
    struct FExpected
    {
        FGuid Scope;
        LibraSpawnableGpuRibbon::FReference Reference;
        bool Listed = false;
    };
    auto expected = TArray<FExpected>{};
    const auto collect = [&](const FGuid& scope, const std::vector<std::uint8_t>& json) -> bool {
        if (json.empty())
        {
            return true;
        }
        const auto programs = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(json.data()),
            static_cast<int32>(json.size()));
        auto object = TSharedPtr<FJsonObject>{};
        auto programReader = TJsonReaderFactory<>::Create(FString(programs.Length(), programs.Get()));
        auto programVersion = double{};
        auto references = TArray<LibraSpawnableGpuRibbon::FReference>{};
        auto failure = FString{};
        if (!FJsonSerializer::Deserialize(programReader, object) || !object.IsValid() ||
            !object->TryGetNumberField(TEXT("version"), programVersion) ||
            !LibraSpawnableGpuRibbon::Read(object, static_cast<int32>(programVersion), references, failure))
        {
            return false;
        }
        for (auto& reference : references)
        {
            auto& item = expected.AddDefaulted_GetRef();
            item.Scope = scope;
            item.Reference = MoveTemp(reference);
        }
        return true;
    };
    if (!collect(FGuid{}, package.rootGpuProgramsJson))
    {
        return false;
    }
    for (const auto& child : package.templates)
    {
        if (!collect(LibraGuidFromBytes(child.containerId), child.gpuProgramsJson))
        {
            return false;
        }
    }
    if (prototypes->Num() != expected.Num())
    {
        return false;
    }
    for (const auto& value : *prototypes)
    {
        const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto containerText = FString{};
        auto container = FGuid{};
        auto system = FGuid{};
        auto renderer = FGuid{};
        auto names = FString{};
        auto carrier = FString{};
        auto carrierSha256 = FString{};
        auto manifestSha256 = FString{};
        if (!Fields(object, {TEXT("containerId"), TEXT("systemId"), TEXT("containerName"), TEXT("systemName"),
                TEXT("rendererId"), TEXT("rendererName"), TEXT("carrier"), TEXT("carrierSha256"),
                TEXT("manifestSha256")}) ||
            !object->TryGetStringField(TEXT("containerId"), containerText) ||
            !FGuid::ParseExact(containerText, EGuidFormats::DigitsWithHyphens, container) ||
            !GuidField(object, TEXT("systemId"), system) || !GuidField(object, TEXT("rendererId"), renderer) ||
            !object->TryGetStringField(TEXT("containerName"), names) ||
            !object->TryGetStringField(TEXT("systemName"), names) ||
            !object->TryGetStringField(TEXT("rendererName"), names) ||
            !object->TryGetStringField(TEXT("carrier"), carrier) ||
            !object->TryGetStringField(TEXT("carrierSha256"), carrierSha256) ||
            !object->TryGetStringField(TEXT("manifestSha256"), manifestSha256))
        {
            return false;
        }
        // Same-directory file name only; the exact name is derived, not trusted.
        const auto expectedCarrier = FString::Printf(TEXT("%s.%s.%s.gpu-ribbon.lfxp"), *stem,
            *container.ToString(EGuidFormats::Digits).ToLower(), *system.ToString(EGuidFormats::Digits).ToLower());
        if (carrier != expectedCarrier)
        {
            return false;
        }
        auto* match = expected.FindByPredicate([&](const FExpected& item) {
            return item.Scope == container && item.Reference.SystemId == system;
        });
        if (!match || match->Listed || match->Reference.CarrierSha256 != carrierSha256 ||
            match->Reference.ManifestSha256 != manifestSha256)
        {
            return false;
        }
        match->Listed = true;
        const auto carrierPath = FPaths::Combine(directory, carrier);
        auto carrierBytes = TArray<uint8>{};
        auto manifestBytes = TArray<uint8>{};
        auto carrierSignature = FString{};
        auto manifestSignature = FString{};
        if (!LibraReadSmallFile(carrierPath, 64 * 1024 * 1024, carrierBytes) ||
            !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(carrierBytes, carrierSignature) ||
            carrierSignature != carrierSha256 ||
            !LibraReadSmallFile(FPaths::ChangeExtension(carrierPath, TEXT("lfxribbon.json")), 1024 * 1024,
                manifestBytes) ||
            !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(manifestBytes, manifestSignature) ||
            manifestSignature != manifestSha256)
        {
            error = FString::Printf(TEXT("GPU Ribbon prototype %s or its companion is missing or changed."), *carrier);
            return false;
        }
    }
    error.Reset();
    return true;
}

// Companion version 2 for LFRD 18 (experimental multi-system effect) and
// version 3 for LFRD 19 (same fields + gpu.indexSha256). Every entry must
// agree with the package entry at the same index; each resolves its own
// unique CPU direct material authority. Nothing is approved here.
static bool LibraInspectCpuRibbonEffect(const FString& filename, const TSharedPtr<FJsonObject>& root,
    TConstArrayView<uint8> bytes, FLibraCpuRibbonImport& candidate, bool unapprovedCandidate, FString& error)
{
    const auto mixed = root.IsValid() && root->HasField(TEXT("gpu"));
    auto indexSha256 = FString{};
    if (mixed)
    {
        const TSharedPtr<FJsonObject>* gpu = nullptr;
        if (!root->TryGetObjectField(TEXT("gpu"), gpu) || !Fields(*gpu, {TEXT("indexSha256")}) ||
            !(*gpu)->TryGetStringField(TEXT("indexSha256"), indexSha256))
        {
            error = TEXT("Mixed Ribbon effect companion GPU index field is invalid.");
            return false;
        }
    }
    auto version = double{};
    auto evidence = FString{};
    auto contract = FString{};
    auto engine = FString{};
    auto projectId = FGuid{};
    const TSharedPtr<FJsonObject>* project = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* resources = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
    if (!(mixed
            ? Fields(root, {TEXT("version"), TEXT("project"), TEXT("evidence"), TEXT("packageSha256"),
                TEXT("materialContract"), TEXT("resources"), TEXT("entries"), TEXT("gpu")})
            : Fields(root, {TEXT("version"), TEXT("project"), TEXT("evidence"), TEXT("packageSha256"),
                TEXT("materialContract"), TEXT("resources"), TEXT("entries")})) ||
        !root->TryGetNumberField(TEXT("version"), version) || version != (mixed ? 3 : 2) ||
        !root->TryGetStringField(TEXT("evidence"), evidence) || evidence != TEXT("caller-supplied-snapshot-not-live") ||
        !root->TryGetStringField(TEXT("materialContract"), contract) ||
        contract != TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1") ||
        !root->TryGetStringField(TEXT("packageSha256"), candidate.Sha256) ||
        !root->TryGetObjectField(TEXT("project"), project) ||
        !Fields(*project, {TEXT("engine"), TEXT("projectId")}) ||
        !(*project)->TryGetStringField(TEXT("engine"), engine) || engine != TEXT("Unreal") ||
        !GuidField(*project, TEXT("projectId"), projectId) || projectId != candidate.ProjectId ||
        !root->TryGetArrayField(TEXT("resources"), resources) || resources->IsEmpty() || resources->Num() > 8 ||
        !root->TryGetArrayField(TEXT("entries"), entries) || entries->IsEmpty() ||
        entries->Num() > static_cast<int32>(liberafx::topology::internal::cpuRibbonEffectMaxEntries))
    {
        error = TEXT("CPU Ribbon effect companion project or delivery is unsupported.");
        return false;
    }
    candidate.Contract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    auto declaredResources = TArray<FGuid>{};
    for (const auto& value : *resources)
    {
        auto resource = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto kind = FString{};
        auto id = FGuid{};
        if (!Fields(resource, {TEXT("id"), TEXT("kind")}) || !GuidField(resource, TEXT("id"), id) ||
            !resource->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("material") ||
            declaredResources.Contains(id))
        {
            error = TEXT("CPU Ribbon effect companion resources are invalid.");
            return false;
        }
        declaredResources.Add(id);
    }
    auto signature = FString{};
    if (bytes.IsEmpty() || candidate.Sha256.Len() != 64 ||
        !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(bytes, signature) || signature != candidate.Sha256)
    {
        error = TEXT("CPU Ribbon effect companion digest mismatch.");
        return false;
    }
    uint8 projectBytes[16]{};
    GuidBytes(projectId, projectBytes);
    auto package = liberafx::SpawnablePackage{};
    auto descriptors = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    const auto status = liberafx::topology::internal::loadCpuRibbonUnrealEffectPackage(bytes.GetData(), bytes.Num(),
        "Unreal", "unreal.object-path", projectBytes, package, descriptors);
    if (status != liberafx::Result::Ok || descriptors.size() != static_cast<std::size_t>(entries->Num()) ||
        descriptors.front().schemaVersion != (mixed ? 19 : 18))
    {
        error = TEXT("CPU Ribbon effect package was rejected or its entry count/schema differs from the companion.");
        return false;
    }
    if (mixed && !LibraVerifyCpuRibbonGpuIndex(filename, indexSha256, package, error))
    {
        return false;
    }
    auto usedResources = TArray<FGuid>{};
    for (auto index = 0; index < entries->Num(); ++index)
    {
        const auto& descriptor = descriptors[static_cast<std::size_t>(index)];
        auto object = (*entries)[index].IsValid() && (*entries)[index]->Type == EJson::Object
            ? (*entries)[index]->AsObject() : nullptr;
        const TSharedPtr<FJsonObject>* use = nullptr;
        auto& entry = candidate.EffectEntries.AddDefaulted_GetRef();
        auto path = TArray<FGuid>{};
        if (!Fields(object, {TEXT("topologyId"), TEXT("systemId"), TEXT("rendererId"), TEXT("use")}) ||
            !GuidField(object, TEXT("topologyId"), entry.TopologyId) ||
            !GuidField(object, TEXT("systemId"), entry.SystemId) ||
            !GuidField(object, TEXT("rendererId"), entry.RendererId) ||
            !object->TryGetObjectField(TEXT("use"), use) ||
            !LibraParseCpuRibbonMaterialUse(*use, entry.ResourceId, entry.Binding, path) ||
            !declaredResources.Contains(entry.ResourceId))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect companion entry %d is invalid."), index);
            return false;
        }
        usedResources.AddUnique(entry.ResourceId);
        uint8 topologyBytes[16]{}, systemBytes[16]{}, rendererBytes[16]{}, resourceBytes[16]{};
        GuidBytes(entry.TopologyId, topologyBytes);
        GuidBytes(entry.SystemId, systemBytes);
        GuidBytes(entry.RendererId, rendererBytes);
        GuidBytes(entry.ResourceId, resourceBytes);
        const auto decoded = FUTF8ToTCHAR(descriptor.materialBinding.data(),
            static_cast<int32>(descriptor.materialBinding.size()));
        if ((descriptor.schemaVersion != 18 && descriptor.schemaVersion != 19) ||
            !LibraCpuRibbonContractMatches(descriptor, candidate.Contract) ||
            FMemory::Memcmp(descriptor.topologyId.data(), topologyBytes, 16) != 0 ||
            FMemory::Memcmp(descriptor.systemId.data(), systemBytes, 16) != 0 ||
            FMemory::Memcmp(descriptor.rendererId.data(), rendererBytes, 16) != 0 ||
            FMemory::Memcmp(descriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
            descriptor.childScope == path.IsEmpty() ||
            FString(decoded.Length(), decoded.Get()) != entry.Binding ||
            (descriptor.childScope && !LibraCpuRibbonTemplatePathMatches(package, descriptor.templateContainerId, path)))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect package entry %d and its companion do not agree."), index);
            return false;
        }
        entry.ScopePath = MoveTemp(path);
        if (!unapprovedCandidate &&
            !LibraFindCpuRibbonAuthority(projectId, entry.ResourceId, entry.Binding, candidate.Contract,
                entry.Authority, error))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d: %s"), index, *error);
            return false;
        }
    }
    if (usedResources.Num() != declaredResources.Num())
    {
        error = TEXT("CPU Ribbon effect companion declares unused material resources.");
        return false;
    }
    return true;
}

bool FLibraCpuRibbonImport::Inspect(const FString& filename, TConstArrayView<uint8> bytes,
    FLibraCpuRibbonImport& output, FString& error)
{
    return InspectImpl(filename, bytes, output, error, false, false);
}

bool FLibraCpuRibbonImport::InspectColorPreview(const FString& filename, TConstArrayView<uint8> bytes,
    FLibraCpuRibbonImport& output, FString& error)
{
    return InspectImpl(filename, bytes, output, error, true, false);
}

bool FLibraCpuRibbonImport::InspectDirectMaterialCandidate(const FString& filename,
    TConstArrayView<uint8> bytes, FLibraCpuRibbonImport& output, FString& error)
{
    return InspectImpl(filename, bytes, output, error, false, true);
}

bool FLibraCpuRibbonImport::InspectEffectMaterialCandidates(const FString& filename,
    TConstArrayView<uint8> bytes, FLibraCpuRibbonImport& output, FString& error)
{
    return InspectImpl(filename, bytes, output, error, false, true, true);
}

bool FLibraCpuRibbonImport::InspectImpl(const FString& filename, TConstArrayView<uint8> bytes,
    FLibraCpuRibbonImport& output, FString& error, bool colorPreview, bool unapprovedCandidate,
    bool effectCandidate)
{
    auto candidate = FLibraCpuRibbonImport{};
    if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(candidate.ProjectId, error))
    {
        return false;
    }
    const auto manifestPath = FPaths::ChangeExtension(filename, TEXT("lfxribbon.json"));
    auto manifestFile = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*manifestPath));
    const auto manifestSize = manifestFile ? manifestFile->TotalSize() : 0;
    auto manifestBytes = TArray<uint8>{};
    if (manifestSize <= 0 || manifestSize > 65536)
    {
        error = TEXT("CPU Ribbon companion manifest is missing or malformed.");
        return false;
    }
    manifestBytes.SetNumUninitialized(static_cast<int32>(manifestSize));
    manifestFile->Serialize(manifestBytes.GetData(), manifestSize);
    if (manifestFile->IsError() || manifestFile->TotalSize() != manifestSize)
    {
        error = TEXT("CPU Ribbon companion changed or could not be read.");
        return false;
    }
    const auto utf16 = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(manifestBytes.GetData()),
        manifestBytes.Num());
    const auto utf8 = FTCHARToUTF8(utf16.Get(), utf16.Length());
    if (utf8.Length() != manifestBytes.Num() ||
        FMemory::Memcmp(utf8.Get(), manifestBytes.GetData(), manifestBytes.Num()) != 0)
    {
        error = TEXT("CPU Ribbon companion is not canonical UTF-8.");
        return false;
    }
    const auto manifest = FString(utf16.Length(), utf16.Get());
    if (!UniqueJson(manifest))
    {
        error = TEXT("CPU Ribbon companion manifest is malformed or contains duplicate fields.");
        return false;
    }
    auto root = TSharedPtr<FJsonObject>{};
    auto reader = TJsonReaderFactory<>::Create(manifest);
    if (!FJsonSerializer::Deserialize(reader, root) || !root.IsValid())
    {
        error = TEXT("CPU Ribbon companion fields are invalid.");
        return false;
    }
    if (!colorPreview && root->HasField(TEXT("entries")))
    {
        if (unapprovedCandidate && !effectCandidate)
        {
            // The single mapping API returns one material; effects use
            // InspectEffectMaterialCandidates so no entry is silently dropped.
            error = TEXT("This .lfxp is a multi-system CPU Ribbon effect; use the effect material mapping.");
            return false;
        }
        if (!LibraInspectCpuRibbonEffect(filename, root, bytes, candidate, unapprovedCandidate, error))
        {
            return false;
        }
        output = MoveTemp(candidate);
        return true;
    }
    if (effectCandidate)
    {
        error = TEXT("This .lfxp is a single CPU Ribbon; use the single material mapping.");
        return false;
    }
    if (!Fields(root, {TEXT("version"), TEXT("project"), TEXT("evidence"), TEXT("packageSha256"),
            TEXT("materialContract"), TEXT("systemId"), TEXT("rendererId"), TEXT("resources"), TEXT("uses")}))
    {
        error = TEXT("CPU Ribbon companion fields are invalid.");
        return false;
    }
    auto version = double{};
    auto evidence = FString{}, contract = FString{}, engine = FString{};
    auto systemId = FGuid{}, rendererId = FGuid{}, resourceId = FGuid{}, materialNode = FGuid{}, projectId = FGuid{};
    const TSharedPtr<FJsonObject>* project = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* resources = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* uses = nullptr;
    if (!root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
        !root->TryGetStringField(TEXT("evidence"), evidence) || evidence != TEXT("caller-supplied-snapshot-not-live") ||
        !root->TryGetStringField(TEXT("materialContract"), contract) ||
        (colorPreview ? contract != TEXT("unreal.cpu-pie-vertex-color-diagnostic-v1") :
            (contract != TEXT("cpu-ribbon-translucent-vertex-rgba-uv-v1") &&
             contract != TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1"))) ||
        !root->TryGetStringField(TEXT("packageSha256"), candidate.Sha256) ||
        !GuidField(root, TEXT("systemId"), systemId) || !GuidField(root, TEXT("rendererId"), rendererId) ||
        !root->TryGetObjectField(TEXT("project"), project) ||
        !Fields(*project, {TEXT("engine"), TEXT("projectId")}) ||
        !(*project)->TryGetStringField(TEXT("engine"), engine) || engine != TEXT("Unreal") ||
        !GuidField(*project, TEXT("projectId"), projectId) || projectId != candidate.ProjectId ||
        !root->TryGetArrayField(TEXT("resources"), resources) || resources->Num() != 1 ||
        !root->TryGetArrayField(TEXT("uses"), uses) || uses->Num() != 1)
    {
        error = TEXT("CPU Ribbon companion project or delivery is unsupported.");
        return false;
    }
    candidate.Contract = colorPreview ? ELibraRibbonMaterialContract::None :
        (contract == TEXT("cpu-ribbon-translucent-vertex-rgba-uv-v1")
            ? ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1
            : ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1);
    auto resource = (*resources)[0].IsValid() && (*resources)[0]->Type == EJson::Object
        ? (*resources)[0]->AsObject() : nullptr;
    auto use = (*uses)[0].IsValid() && (*uses)[0]->Type == EJson::Object
        ? (*uses)[0]->AsObject() : nullptr;
    auto kind = FString{}, location = FString{}, format = FString{}, binding = FString{};
    auto usedResource = FGuid{};
    const TSharedPtr<FJsonObject>* bindingObject = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* instancePath = nullptr;
    if (!Fields(resource, {TEXT("id"), TEXT("kind")}) || !GuidField(resource, TEXT("id"), resourceId) ||
        !resource->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("material") ||
        !Fields(use, {TEXT("nodeId"), TEXT("location"), TEXT("resourceId"), TEXT("kind"),
            TEXT("binding"), TEXT("instancePath")}) ||
        !GuidField(use, TEXT("nodeId"), materialNode) || !GuidField(use, TEXT("resourceId"), usedResource) ||
        usedResource != resourceId || !use->TryGetStringField(TEXT("kind"), kind) || kind != TEXT("material") ||
        !use->TryGetStringField(TEXT("location"), location) || location != TEXT("material:0") ||
        !use->TryGetArrayField(TEXT("instancePath"), instancePath) || instancePath->Num() > 16 ||
        !use->TryGetObjectField(TEXT("binding"), bindingObject) ||
        !Fields(*bindingObject, {TEXT("format"), TEXT("value")}) ||
        !(*bindingObject)->TryGetStringField(TEXT("format"), format) || format != TEXT("unreal.object-path") ||
        !(*bindingObject)->TryGetStringField(TEXT("value"), binding))
    {
        error = TEXT("CPU Ribbon companion resource mapping is invalid.");
        return false;
    }
    // Root packages use an empty instance path. LFRD 17 names the Spawnable
    // container chain from the root down to the Ribbon template; the chain is
    // checked against the package's template parents after load.
    auto scopedTemplate = FGuid{};
    auto scopedPath = TArray<FGuid>{};
    for (const auto& item : *instancePath)
    {
        auto text = FString{};
        auto container = FGuid{};
        if (!item.IsValid() || item->Type != EJson::String || !item->TryGetString(text) ||
            !FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphens, container) ||
            !container.IsValid() || scopedPath.Contains(container))
        {
            error = TEXT("CPU Ribbon companion instance path is invalid.");
            return false;
        }
        scopedPath.Add(container);
    }
    if (!scopedPath.IsEmpty())
    {
        scopedTemplate = scopedPath.Last();
    }
    auto signature = FString{};
    if (bytes.IsEmpty() || candidate.Sha256.Len() != 64 ||
        !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(bytes, signature) ||
        signature != candidate.Sha256)
    {
        error = TEXT("CPU Ribbon companion digest mismatch.");
        return false;
    }
    uint8 projectBytes[16]{}, systemBytes[16]{}, rendererBytes[16]{}, resourceBytes[16]{}, templateBytes[16]{};
    GuidBytes(scopedTemplate, templateBytes);
    GuidBytes(projectId, projectBytes);
    GuidBytes(systemId, systemBytes);
    GuidBytes(rendererId, rendererBytes);
    GuidBytes(resourceId, resourceBytes);
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto status = colorPreview
        ? liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, package, descriptor)
        // The artifact reader also accepts LFRD 16 (Ribbon + explicitly selected
        // white Sprite) and LFRD 17 flag bit 3 (the same pair inside one
        // Spawnable). The Sprite scene is validated by SetPrivateCpuRibbon and
        // again at every load; nothing here approves it.
        : liberafx::topology::internal::loadCpuRibbonUnrealArtifactPackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, package, descriptor);
    const auto decoded = FUTF8ToTCHAR(descriptor.materialBinding.data(),
        static_cast<int32>(descriptor.materialBinding.size()));
    if (status != liberafx::Result::Ok ||
        (colorPreview ? (descriptor.schemaVersion != 3 && descriptor.schemaVersion != 5 &&
            descriptor.schemaVersion != 7 && descriptor.schemaVersion != 9 && descriptor.schemaVersion != 11) ||
            descriptor.materialContract != "unreal.cpu-pie-vertex-color-diagnostic-v1" :
            !LibraCpuRibbonContractMatches(descriptor, candidate.Contract)) ||
        FMemory::Memcmp(descriptor.systemId.data(), systemBytes, 16) != 0 ||
        FMemory::Memcmp(descriptor.rendererId.data(), rendererBytes, 16) != 0 ||
        FMemory::Memcmp(descriptor.materialResourceId.data(), resourceBytes, 16) != 0 ||
        descriptor.childScope != scopedTemplate.IsValid() ||
        (descriptor.childScope && FMemory::Memcmp(descriptor.templateContainerId.data(), templateBytes, 16) != 0) ||
        FString(decoded.Length(), decoded.Get()) != binding)
    {
        error = TEXT("CPU Ribbon package and companion do not agree.");
        return false;
    }
    if (descriptor.childScope)
    {
        // Walk the Ribbon template's parents up to the root; the chain read
        // backwards must be exactly the scoped material's instance path.
        auto matches = true;
        auto depth = scopedPath.Num();
        auto current = std::optional<std::array<std::uint8_t, 16>>{descriptor.templateContainerId};
        while (matches && current)
        {
            const auto found = std::find_if(package.templates.begin(), package.templates.end(),
                [&](const auto& item) {
                    return item.containerId == *current;
                });
            if (found == package.templates.end() || depth == 0)
            {
                matches = false;
                break;
            }
            --depth;
            uint8 expected[16]{};
            GuidBytes(scopedPath[depth], expected);
            if (FMemory::Memcmp(expected, current->data(), 16) != 0)
            {
                matches = false;
                break;
            }
            current = found->parentContainerId;
        }
        if (!matches || depth != 0)
        {
            error = TEXT("CPU Ribbon companion instance path does not match the Spawnable nesting.");
            return false;
        }
    }
    candidate.ResourceId = resourceId;
    candidate.SystemId = systemId;
    candidate.RendererId = rendererId;
    candidate.Binding = binding;
    if (colorPreview)
    {
        output = MoveTemp(candidate);
        return true;
    }
    if (unapprovedCandidate)
    {
        if (candidate.Contract != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
        {
            error = TEXT("Material mapping assistance accepts only an experimental CPU direct-material contract.");
            return false;
        }
        output = MoveTemp(candidate);
        return true;
    }
    auto& registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
    if (registry.IsLoadingAssets())
    {
        error = TEXT("Asset registry is still loading; retry the CPU Ribbon import.");
        return false;
    }
    auto assets = TArray<FAssetData>{};
    registry.GetAssetsByClass(ULibraRibbonMaterialAuthority::StaticClass()->GetClassPathName(), assets, true);
    for (const auto& asset : assets)
    {
        auto* authority = Cast<ULibraRibbonMaterialAuthority>(asset.GetAsset());
        if (!authority)
        {
            error = TEXT("A Ribbon authority asset could not be loaded; uniqueness cannot be verified.");
            return false;
        }
        if (authority->ProjectId != projectId || authority->MaterialResourceId != resourceId)
        {
            continue;
        }
        if (!authority->Validate(error) || authority->ObjectPath.ToString() != binding)
        {
            error = TEXT("CPU Ribbon material authority is ambiguous or invalid.");
            return false;
        }
        if (authority->Contract != candidate.Contract)
        {
            continue;
        }
        if (candidate.Authority)
        {
            error = TEXT("CPU Ribbon material has duplicate CPU authority approvals.");
            return false;
        }
        candidate.Authority = authority;
    }
    if (!candidate.Authority)
    {
        error = TEXT("CPU Ribbon material has no approved project authority asset.");
        return false;
    }
    output = MoveTemp(candidate);
    return true;
}
