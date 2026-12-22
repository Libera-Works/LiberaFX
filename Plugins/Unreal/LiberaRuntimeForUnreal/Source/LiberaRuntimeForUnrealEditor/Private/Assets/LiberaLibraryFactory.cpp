#include "LiberaLibraryFactory.h"

#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaLibraryImport, Log, All);

ULiberaLibraryFactory::ULiberaLibraryFactory()
{
    SupportedClass = ULiberaLibraryAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxpts;LIBERA FX Point Set library"));
}

bool ULiberaLibraryFactory::ReadLibrary(const FString& filename, TArray<uint8>& bytes)
{
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxpts"), ESearchCase::IgnoreCase)) return false;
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

int32 ULiberaLibraryFactory::ReportSoftLibraries(const ULiberaSpawnableAsset& asset)
{
    const auto bytes = asset.GetPackageBytes();
    auto package = liberafx::SpawnablePackage{};
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok) return 0;
    auto problems = 0;
    for (auto slot = 0; slot < static_cast<int32>(package.softLibraries.size()); ++slot)
    {
        const auto* library = asset.SoftLibraries.IsValidIndex(slot) ? asset.SoftLibraries[slot].LoadSynchronous() : nullptr;
        const auto error = library ? LiberaLibraryFitError(package.softLibraries[slot], *library) : FString();
        if (library && error.IsEmpty()) continue;
        ++problems;
        if (library)
        {
            UE_LOG(LogLiberaLibraryImport, Error, TEXT("%s"), *error);
        }
        else
        {
            UE_LOG(LogLiberaLibraryImport, Warning, TEXT("%s reads the soft Point Set library %s: import the effect's .lfxbundle, or "
                "import the library's .lfxpts file and set Soft Libraries[%d]. It waits (NotReady) until then."),
                *asset.GetName(), *LiberaLibrarySlotLabel(package.softLibraries[slot]), slot);
        }
    }
    return problems;
}
