#include "LiberaGpuEffectFactory.h"

#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LiberaGpuEffectAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaGpuImport, Log, All);

namespace
{
bool ReadBundle(const FString& filename, TArray<uint8>& bundle)
{
    auto size = IFileManager::Get().FileSize(*filename);
    return size > 0 && size <= ULiberaGpuEffectAsset::MaximumBundleBytes &&
        FFileHelper::LoadFileToArray(bundle, *filename);
}

void UpdateImportData(ULiberaGpuEffectAsset& asset, const FString& filename)
{
    if (!asset.AssetImportData) asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
    asset.AssetImportData->Update(filename);
}
}

ULiberaGpuEffectFactory::ULiberaGpuEffectFactory()
{
    SupportedClass = ULiberaGpuEffectAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxgpu;LIBERA FX GPU source bundle"));
}

bool ULiberaGpuEffectFactory::FactoryCanImport(const FString& filename)
{
    return FPaths::GetExtension(filename).Equals(TEXT("lfxgpu"), ESearchCase::IgnoreCase);
}

UObject* ULiberaGpuEffectFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
    EObjectFlags flags, const FString& filename, const TCHAR* parms, FFeedbackContext* warn,
    bool& outOperationCanceled)
{
    outOperationCanceled = false;
    auto bundle = TArray<uint8>{};
    FString error;
    if (!inClass || !inClass->IsChildOf(ULiberaGpuEffectAsset::StaticClass()) ||
        !FactoryCanImport(filename) || !ReadBundle(filename, bundle))
    {
        UE_LOG(LogLiberaGpuImport, Error, TEXT("Cannot read GPU bundle: %s"), *filename);
        return nullptr;
    }
    auto asset = NewObject<ULiberaGpuEffectAsset>(inParent, inClass, inName, flags);
    if (!asset->ImportBundle(bundle, error))
    {
        UE_LOG(LogLiberaGpuImport, Error, TEXT("Invalid GPU bundle %s: %s"), *filename, *error);
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    UpdateImportData(*asset, filename);
    return asset;
}

bool ULiberaGpuEffectFactory::CanReimport(UObject* object, TArray<FString>& outFilenames)
{
    auto asset = Cast<ULiberaGpuEffectAsset>(object);
    if (!asset || !asset->AssetImportData) return false;
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1;
}

void ULiberaGpuEffectFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto asset = Cast<ULiberaGpuEffectAsset>(object);
    if (asset && asset->AssetImportData && newPaths.Num() == 1)
    {
        asset->Modify();
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

EReimportResult::Type ULiberaGpuEffectFactory::Reimport(UObject* object)
{
    auto asset = Cast<ULiberaGpuEffectAsset>(object);
    if (!asset || !asset->AssetImportData) return EReimportResult::Failed;
    auto filename = asset->AssetImportData->GetFirstFilename();
    auto bundle = TArray<uint8>{};
    FString error;
    if (!ReadBundle(filename, bundle)) return EReimportResult::Failed;
    auto candidate = NewObject<ULiberaGpuEffectAsset>();
    if (!candidate->ImportBundle(bundle, error))
    {
        UE_LOG(LogLiberaGpuImport, Error, TEXT("GPU reimport rejected: %s"), *error);
        return EReimportResult::Failed;
    }
    asset->Modify();
    if (!asset->ImportBundle(bundle, error))
    {
        UE_LOG(LogLiberaGpuImport, Error, TEXT("GPU reimport rejected: %s"), *error);
        return EReimportResult::Failed;
    }
    asset->AssetImportData->Modify();
    UpdateImportData(*asset, filename);
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}
