#include "LibraCpuRibbonPreviewFactory.h"
#include "LibraCpuRibbonImport.h"
#include "LibraSpawnableAsset.h"
#include "LibraPrivateCpuRibbonScene.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

DEFINE_LOG_CATEGORY_STATIC(LogLibraCpuRibbonPreviewImport, Log, All);

namespace
{
bool ReadPreviewPair(const FString& filename, TArray<uint8>& bytes, FLibraCpuRibbonImport& delivery, FString& error)
{
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
    {
        error = TEXT("CPU Ribbon color-only preview requires a diagnostic .lfxp file.");
        return false;
    }
    auto input = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
    const auto size = input ? input->TotalSize() : 0;
    if (size <= 0 || size > ULibraSpawnableAsset::MaximumPackageBytes)
    {
        error = TEXT("CPU Ribbon color-only preview package is missing or too large.");
        return false;
    }
    bytes.SetNumUninitialized(static_cast<int32>(size));
    input->Serialize(bytes.GetData(), size);
    if (input->IsError())
    {
        error = TEXT("CPU Ribbon color-only preview package could not be read.");
        return false;
    }
    return FLibraCpuRibbonImport::InspectColorPreview(filename, bytes, delivery, error);
}

void UpdatePreviewImportData(ULibraSpawnableAsset& asset, const FString& filename)
{
    if (!asset.AssetImportData)
    {
        asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
    }
    asset.AssetImportData->Update(filename);
}
}

ULibraCpuRibbonPreviewFactory::ULibraCpuRibbonPreviewFactory()
{
    SupportedClass = ULibraSpawnableAsset::StaticClass();
    // Not an automatic file importer: ordinary .lfxp import must never
    // select the diagnostic lane merely because the format matches.
    bEditorImport = false;
    bCreateNew = false;
    Formats.Add(TEXT("lfxp;LIBERA FX CPU Ribbon PIE color-only diagnostic (not material)"));
}

bool ULibraCpuRibbonPreviewFactory::FactoryCanImport(const FString& filename)
{
    return false;
}

UObject* ULibraCpuRibbonPreviewFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
    EObjectFlags flags, const FString& filename, const TCHAR* parms, FFeedbackContext* warn,
    bool& outOperationCanceled)
{
    outOperationCanceled = false;
    auto bytes = TArray<uint8>{};
    auto delivery = FLibraCpuRibbonImport{};
    auto error = FString{};
    if (!inClass || !inParent || !inClass->IsChildOf(ULibraSpawnableAsset::StaticClass()))
    {
        UE_LOG(LogLibraCpuRibbonPreviewImport, Error, TEXT("Cannot import color-only preview: invalid destination."));
        return nullptr;
    }
    if (FindObject<UObject>(inParent, *inName.ToString()))
    {
        UE_LOG(LogLibraCpuRibbonPreviewImport, Error,
            TEXT("Cannot replace an existing asset with a preview import; reimport a preview asset instead."));
        return nullptr;
    }
    if (!ReadPreviewPair(filename, bytes, delivery, error))
    {
        UE_LOG(LogLibraCpuRibbonPreviewImport, Error, TEXT("Cannot import color-only preview: %s"), *error);
        return nullptr;
    }
    auto* asset = NewObject<ULibraSpawnableAsset>(inParent, inClass, inName, flags);
    if (!asset->SetPrivateCpuRibbonColorPreview(bytes, delivery.ProjectId, delivery.ResourceId,
        delivery.Binding, delivery.Sha256, error))
    {
        UE_LOG(LogLibraCpuRibbonPreviewImport, Error, TEXT("Cannot import color-only preview: %s"), *error);
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    UpdatePreviewImportData(*asset, filename);
    return asset;
}

bool ULibraCpuRibbonPreviewFactory::CanReimport(UObject* object, TArray<FString>& outFilenames)
{
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || !asset->IsPrivateRibbonColorPreviewOnly() || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1;
}

void ULibraCpuRibbonPreviewFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (asset && asset->IsPrivateRibbonColorPreviewOnly() && asset->AssetImportData && newPaths.Num() == 1)
    {
        RevokePrivateCpuRibbonApprovalsFor(asset);
        asset->Modify();
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

void ULibraCpuRibbonPreviewFactory::BeginManagedReimport(UObject* object)
{
    check(IsInGameThread());
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || !asset->IsPrivateRibbonColorPreviewOnly() || !asset->AssetImportData)
    {
        return;
    }
    for (auto it = managedPreviousPaths.CreateIterator(); it; ++it)
    {
        if (!it.Key().IsValid())
        {
            it.RemoveCurrent();
        }
    }
    managedPreviousPaths.Add(TWeakObjectPtr<UObject>(asset), asset->AssetImportData->GetFirstFilename());
    RevokePrivateCpuRibbonApprovalsFor(asset);
}

void ULibraCpuRibbonPreviewFactory::EndManagedReimport(UObject* object, bool succeeded)
{
    check(IsInGameThread());
    const auto key = TWeakObjectPtr<UObject>(object);
    auto previous = FString{};
    if (!managedPreviousPaths.RemoveAndCopyValue(key, previous) || succeeded)
    {
        return;
    }
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (IsValid(asset) && asset->IsPrivateRibbonColorPreviewOnly() && asset->AssetImportData)
    {
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(previous);
    }
}

EReimportResult::Type ULibraCpuRibbonPreviewFactory::Reimport(UObject* object)
{
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (!asset || !asset->IsPrivateRibbonColorPreviewOnly() || !asset->AssetImportData)
    {
        return EReimportResult::Failed;
    }
    const auto filename = asset->AssetImportData->GetFirstFilename();
    auto error = FString{};
    if (!ReimportFromFile(*asset, filename, error))
    {
        UE_LOG(LogLibraCpuRibbonPreviewImport, Error, TEXT("Cannot reimport color-only preview: %s"), *error);
        return EReimportResult::Failed;
    }
    return EReimportResult::Succeeded;
}

bool ULibraCpuRibbonPreviewFactory::ReimportFromFile(ULibraSpawnableAsset& asset,
    const FString& filename, FString& error)
{
    check(IsInGameThread());
    if (!asset.IsPrivateRibbonColorPreviewOnly() || !asset.AssetImportData)
    {
        error = TEXT("Only an existing diagnostic preview asset can be updated.");
        return false;
    }
    // An attempted update invalidates every scene using this source, even
    // when the candidate pair turns out to be invalid.
    RevokePrivateCpuRibbonApprovalsFor(&asset);
    auto bytes = TArray<uint8>{};
    auto delivery = FLibraCpuRibbonImport{};
    if (!ReadPreviewPair(filename, bytes, delivery, error))
    {
        return false;
    }
    asset.Modify();
    if (!asset.SetPrivateCpuRibbonColorPreview(bytes, delivery.ProjectId, delivery.ResourceId,
        delivery.Binding, delivery.Sha256, error))
    {
        return false;
    }
    asset.AssetImportData->Modify();
    UpdatePreviewImportData(asset, filename);
    asset.MarkPackageDirty();
    return true;
}
