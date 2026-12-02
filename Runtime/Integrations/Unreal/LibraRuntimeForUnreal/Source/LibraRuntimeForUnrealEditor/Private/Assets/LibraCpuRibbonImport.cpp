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

bool FLibraCpuRibbonImport::InspectImpl(const FString& filename, TConstArrayView<uint8> bytes,
    FLibraCpuRibbonImport& output, FString& error, bool colorPreview, bool unapprovedCandidate)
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
    if (!FJsonSerializer::Deserialize(reader, root) ||
        !Fields(root, {TEXT("version"), TEXT("project"), TEXT("evidence"), TEXT("packageSha256"),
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
        !use->TryGetArrayField(TEXT("instancePath"), instancePath) || !instancePath->IsEmpty() ||
        !use->TryGetObjectField(TEXT("binding"), bindingObject) ||
        !Fields(*bindingObject, {TEXT("format"), TEXT("value")}) ||
        !(*bindingObject)->TryGetStringField(TEXT("format"), format) || format != TEXT("unreal.object-path") ||
        !(*bindingObject)->TryGetStringField(TEXT("value"), binding))
    {
        error = TEXT("CPU Ribbon companion resource mapping is invalid.");
        return false;
    }
    auto signature = FString{};
    if (bytes.IsEmpty() || candidate.Sha256.Len() != 64 ||
        !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(bytes, signature) ||
        signature != candidate.Sha256)
    {
        error = TEXT("CPU Ribbon companion digest mismatch.");
        return false;
    }
    uint8 projectBytes[16]{}, systemBytes[16]{}, rendererBytes[16]{}, resourceBytes[16]{};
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
        // white Sprite). Its Sprite scene is validated by SetPrivateCpuRibbon and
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
        FString(decoded.Length(), decoded.Get()) != binding)
    {
        error = TEXT("CPU Ribbon package and companion do not agree.");
        return false;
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
