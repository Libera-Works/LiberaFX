#include "LibraSpawnableFactory.h"

#include "LibraCpuRibbonImport.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LibraSpawnableAsset.h"
#include "Misc/Paths.h"
#include "Render/LibraPrivateCpuRibbonScene.h"
#include "Serialization/Archive.h"

DEFINE_LOG_CATEGORY_STATIC(LogLibraSpawnableImport, Log, All);

namespace
{
bool IsPrivateCpuRibbon(TConstArrayView<uint8> bytes)
{
    return bytes.Num() >= 6 && FMemory::Memcmp(bytes.GetData(), "LFXP", 4) == 0 &&
        bytes[4] == 7 && bytes[5] == 0;
}
bool IsDiagnosticCpuRibbon(TConstArrayView<uint8> bytes)
{
    if (!IsPrivateCpuRibbon(bytes) || bytes.Num() < 38)
    {
        return false;
    }
    const auto baseSize = static_cast<uint32>(bytes[24]) |
        (static_cast<uint32>(bytes[25]) << 8) | (static_cast<uint32>(bytes[26]) << 16) |
        (static_cast<uint32>(bytes[27]) << 24);
    const auto sectionOffset = static_cast<int64>(32) + baseSize;
    return sectionOffset + 6 <= bytes.Num() &&
        FMemory::Memcmp(bytes.GetData() + sectionOffset, "LFRD", 4) == 0 &&
        (bytes[sectionOffset + 4] == 3 || bytes[sectionOffset + 4] == 5 ||
         bytes[sectionOffset + 4] == 7 || bytes[sectionOffset + 4] == 9) &&
        bytes[sectionOffset + 5] == 0;
}
// Single deliveries keep the v1 path; LFRD 18 effects store one approved
// authority per listed entry (experimental, cooked Game only).
bool SetPrivateDelivery(ULibraSpawnableAsset& asset, TConstArrayView<uint8> bytes,
    const FLibraCpuRibbonImport& delivery, FString& error)
{
    if (delivery.EffectEntries.IsEmpty())
    {
        return asset.SetPrivateCpuRibbon(bytes, delivery.ProjectId, delivery.Sha256, delivery.Contract,
            *delivery.Authority, error);
    }
    auto authorities = TArray<ULibraRibbonMaterialAuthority*>{};
    for (const auto& entry : delivery.EffectEntries)
    {
        if (!entry.Authority)
        {
            error = TEXT("A CPU Ribbon effect entry has no approved material authority.");
            return false;
        }
        authorities.Add(entry.Authority);
    }
    return asset.SetPrivateCpuRibbonEffect(bytes, delivery.ProjectId, delivery.Sha256, authorities, error);
}
bool IsDirectCpuRibbon(const ULibraSpawnableAsset& asset)
{
    return !asset.IsPrivateRibbonColorPreviewOnly() &&
        IsPrivateCpuRibbon(asset.GetPackageBytes()) &&
        asset.GetPrivateRibbonContract() == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
}
}

auto ULibraSpawnableFactory::ReadPackage(const FString& filename, TArray<uint8>& bytes) -> bool
{
    auto extension = FPaths::GetExtension(filename);
    if (!extension.Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
    {
        return false;
    }
    auto input = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
    if (!input)
    {
        return false;
    }
    auto size = input->TotalSize();
    if (size <= 0 || size > ULibraSpawnableAsset::MaximumPackageBytes)
    {
        return false;
    }
    bytes.SetNumUninitialized(static_cast<int32>(size));
    input->Serialize(bytes.GetData(), size);
    if (input->IsError())
    {
        return false;
    }
    return true;
}

void ULibraSpawnableFactory::UpdateImportData(ULibraSpawnableAsset& asset, const FString& filename)
{
    if (!asset.AssetImportData)
    {
        asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
    }
    asset.AssetImportData->Update(filename);
}

ULibraSpawnableFactory::ULibraSpawnableFactory()
{
    SupportedClass = ULibraSpawnableAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxp;LIBERA FX compiled effect package"));
}

auto ULibraSpawnableFactory::FactoryCanImport(const FString& filename) -> bool
{
    auto bytes = TArray<uint8>{};
    if (!ReadPackage(filename, bytes))
    {
        return false;
    }
    if (IsPrivateCpuRibbon(bytes))
    {
        if (IsDiagnosticCpuRibbon(bytes))
        {
            UE_LOG(LogLibraSpawnableImport, Error,
                TEXT("This .lfxp is a CPU Ribbon color-only diagnostic. Use the explicit diagnostic import menu; it is not a material package."));
            return false;
        }
        auto delivery = FLibraCpuRibbonImport{};
        auto error = FString{};
        if (!FLibraCpuRibbonImport::Inspect(filename, bytes, delivery, error))
        {
            UE_LOG(LogLibraSpawnableImport, Warning, TEXT("CPU Ribbon material package cannot be imported: %s"), *error);
            return false;
        }
        return true;
    }
    return ULibraSpawnableAsset::ValidatePackageBuffer(bytes) == ELibraRuntimeResult::Ok;
}

auto ULibraSpawnableFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
    EObjectFlags flags, const FString& filename, const TCHAR* parms, FFeedbackContext* warn,
    bool& outOperationCanceled) -> UObject*
{
    outOperationCanceled = false;
    auto bytes = TArray<uint8>{};
    if (!inClass || !inClass->IsChildOf(ULibraSpawnableAsset::StaticClass()) ||
        !ReadPackage(filename, bytes))
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot import invalid or unsupported LIBERA FX package: %s"), *filename);
        return nullptr;
    }
    auto privateDelivery = FLibraCpuRibbonImport{};
    auto error = FString{};
    const auto isPrivate = IsPrivateCpuRibbon(bytes);
    if (IsDiagnosticCpuRibbon(bytes))
    {
        UE_LOG(LogLibraSpawnableImport, Error,
            TEXT("This .lfxp is a CPU Ribbon color-only diagnostic. Use the explicit diagnostic import menu."));
        return nullptr;
    }
    if ((isPrivate && !FLibraCpuRibbonImport::Inspect(filename, bytes, privateDelivery, error)) ||
        (!isPrivate && ULibraSpawnableAsset::ValidatePackageBuffer(bytes) != ELibraRuntimeResult::Ok))
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot import LIBERA FX package: %s"), *error);
        return nullptr;
    }
    auto asset = NewObject<ULibraSpawnableAsset>(inParent, inClass, inName, flags);
    if (isPrivate ? !SetPrivateDelivery(*asset, bytes, privateDelivery, error) :
        asset->SetPackageBytes(bytes) != ELibraRuntimeResult::Ok)
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot import LIBERA FX package: %s"), *error);
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    UpdateImportData(*asset, filename);
    return asset;
}

auto ULibraSpawnableFactory::CanReimport(UObject* object, TArray<FString>& outFilenames) -> bool
{
    auto asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || asset->IsPrivateRibbonColorPreviewOnly() || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1 && FPaths::GetExtension(outFilenames[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase);
}

void ULibraSpawnableFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto asset = Cast<ULibraSpawnableAsset>(object);
    if (asset && !asset->IsPrivateRibbonColorPreviewOnly() && asset->AssetImportData && newPaths.Num() == 1 &&
        FPaths::GetExtension(newPaths[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
    {
        if (IsDirectCpuRibbon(*asset))
        {
            RevokePrivateCpuRibbonApprovalsFor(asset);
        }
        asset->Modify();
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

void ULibraSpawnableFactory::BeginManagedReimport(UObject* object)
{
    check(IsInGameThread());
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || !asset->AssetImportData || !IsDirectCpuRibbon(*asset))
    {
        return;
    }
    for (auto it = managedCpuDirectPreviousPaths.CreateIterator(); it; ++it)
    {
        if (!it.Key().IsValid())
        {
            it.RemoveCurrent();
        }
    }
    managedCpuDirectPreviousPaths.Add(TWeakObjectPtr<UObject>(asset), asset->AssetImportData->GetFirstFilename());
    RevokePrivateCpuRibbonApprovalsFor(asset);
}

void ULibraSpawnableFactory::EndManagedReimport(UObject* object, bool succeeded)
{
    check(IsInGameThread());
    auto previous = FString{};
    if (!managedCpuDirectPreviousPaths.RemoveAndCopyValue(TWeakObjectPtr<UObject>(object), previous) || succeeded)
    {
        return;
    }
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (IsValid(asset) && asset->AssetImportData)
    {
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(previous);
    }
}

auto ULibraSpawnableFactory::Reimport(UObject* object) -> EReimportResult::Type
{
    auto asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || asset->IsPrivateRibbonColorPreviewOnly() || !asset->AssetImportData)
    {
        return EReimportResult::Failed;
    }
    const auto wasDirect = IsDirectCpuRibbon(*asset);
    if (wasDirect)
    {
        RevokePrivateCpuRibbonApprovalsFor(asset);
    }
    auto filename = asset->AssetImportData->GetFirstFilename();
    auto bytes = TArray<uint8>{};
    if (!ReadPackage(filename, bytes))
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: source file is missing or invalid."));
        return EReimportResult::Failed;
    }
    auto privateDelivery = FLibraCpuRibbonImport{};
    auto error = FString{};
    const auto isPrivate = IsPrivateCpuRibbon(bytes);
    if ((isPrivate && !FLibraCpuRibbonImport::Inspect(filename, bytes, privateDelivery, error)) ||
        (!isPrivate && ULibraSpawnableAsset::ValidatePackageBuffer(bytes) != ELibraRuntimeResult::Ok))
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: %s"), *error);
        return EReimportResult::Failed;
    }
    if (wasDirect && (!isPrivate || privateDelivery.Contract !=
        ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1))
    {
        UE_LOG(LogLibraSpawnableImport, Error,
            TEXT("Cannot replace a CPU direct material asset with a different package contract; import a separate asset."));
        return EReimportResult::Failed;
    }
    if (wasDirect && isPrivate && asset->IsPrivateCpuRibbonEffect() != !privateDelivery.EffectEntries.IsEmpty())
    {
        UE_LOG(LogLibraSpawnableImport, Error,
            TEXT("Cannot replace a single CPU Ribbon with a multi-system effect (or the reverse); import a separate asset."));
        return EReimportResult::Failed;
    }
    asset->Modify();
    if (isPrivate ? !SetPrivateDelivery(*asset, bytes, privateDelivery, error) :
        asset->SetPackageBytes(bytes) != ELibraRuntimeResult::Ok)
    {
        UE_LOG(LogLibraSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: %s"), *error);
        return EReimportResult::Failed;
    }
    asset->AssetImportData->Modify();
    UpdateImportData(*asset, filename);
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}
