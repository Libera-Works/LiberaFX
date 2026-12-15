#include "LiberaLibraryFactory.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/LbSpawnablePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaLibraryImport, Log, All);

ULiberaLibraryFactory::ULiberaLibraryFactory()
{
    SupportedClass = ULiberaLibraryAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxlib;LIBERA FX Point Set library"));
}

bool ULiberaLibraryFactory::ReadLibrary(const FString& filename, TArray<uint8>& bytes)
{
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxlib"), ESearchCase::IgnoreCase)) return false;
    const auto size = IFileManager::Get().FileSize(*filename);
    return size > 0 && size <= ULiberaLibraryAsset::MaximumLibraryBytes && FFileHelper::LoadFileToArray(bytes, *filename);
}

bool ULiberaLibraryFactory::FactoryCanImport(const FString& filename)
{
    auto bytes = TArray<uint8>{};
    return ReadLibrary(filename, bytes) && ULiberaLibraryAsset::ValidateLibraryBuffer(bytes) == ELiberaRuntimeResult::Ok;
}

UObject* ULiberaLibraryFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName, EObjectFlags flags,
    const FString& filename, const TCHAR*, FFeedbackContext*, bool& outOperationCanceled)
{
    outOperationCanceled = false;
    auto bytes = TArray<uint8>{};
    if (!inClass || !inClass->IsChildOf(ULiberaLibraryAsset::StaticClass()) || !ReadLibrary(filename, bytes))
    {
        UE_LOG(LogLiberaLibraryImport, Error, TEXT("Cannot import LIBERA FX library: %s"), *filename);
        return nullptr;
    }
    auto* asset = NewObject<ULiberaLibraryAsset>(inParent, inClass, inName, flags);
    if (asset->SetLibraryBytes(bytes) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaLibraryImport, Error, TEXT("Cannot import LIBERA FX library: %s"), *filename);
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    asset->AssetImportData = NewObject<UAssetImportData>(asset, TEXT("AssetImportData"));
    asset->AssetImportData->Update(filename);
    return asset;
}

bool ULiberaLibraryFactory::CanReimport(UObject* object, TArray<FString>& outFilenames)
{
    auto* asset = Cast<ULiberaLibraryAsset>(object);
    if (!asset || !asset->AssetImportData) return false;
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1;
}

void ULiberaLibraryFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto* asset = Cast<ULiberaLibraryAsset>(object);
    if (asset && asset->AssetImportData && newPaths.Num() == 1)
    {
        asset->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

EReimportResult::Type ULiberaLibraryFactory::Reimport(UObject* object)
{
    auto* asset = Cast<ULiberaLibraryAsset>(object);
    auto bytes = TArray<uint8>{};
    if (!asset || !asset->AssetImportData || !ReadLibrary(asset->AssetImportData->GetFirstFilename(), bytes)) return EReimportResult::Failed;
    asset->Modify();
    if (asset->SetLibraryBytes(bytes) != ELiberaRuntimeResult::Ok) return EReimportResult::Failed;
    asset->AssetImportData->Update(asset->AssetImportData->GetFirstFilename());
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}

void ULiberaLibraryFactory::BindSoftLibraries(ULiberaSpawnableAsset& asset)
{
    const auto bytes = asset.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok) return;
    auto& registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    for (const auto& dependency : package.dependencies)
    {
        // Kind 5 library, soft, category 5 (Point Set).
        if (dependency.kind != 5 || dependency.strength != 1 || dependency.category != 5) continue;
        const auto& b = dependency.id;
        auto word = [&](int32 at)
        {
            return (static_cast<uint32>(b[at]) << 24) | (static_cast<uint32>(b[at + 1]) << 16) | (static_cast<uint32>(b[at + 2]) << 8) |
                   static_cast<uint32>(b[at + 3]);
        };
        const auto id = FGuid(word(0), word(4), word(8), word(12)).ToString(EGuidFormats::DigitsWithHyphens);
        TMultiMap<FName, FString> tags;
        tags.Add(TEXT("LiberaLibraryId"), id);
        TArray<FAssetData> found;
        registry.GetAssetsByTagValues(tags, found);
        if (found.IsEmpty())
        {
            UE_LOG(LogLiberaLibraryImport, Warning, TEXT("%s reads the soft Point Set library '%s' (%s); import its .lfxlib file."),
                   *asset.GetName(), UTF8_TO_TCHAR(dependency.name.c_str()), *id);
            continue;
        }
        const auto path = TSoftObjectPtr<ULiberaLibraryAsset>(found[0].GetSoftObjectPath());
        if (!asset.SoftLibraries.Contains(path))
        {
            asset.Modify();
            asset.SoftLibraries.Add(path);
        }
    }
}
