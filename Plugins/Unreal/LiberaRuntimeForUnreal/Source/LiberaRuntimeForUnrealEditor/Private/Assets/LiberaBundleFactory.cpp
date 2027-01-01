#include "LiberaBundleFactory.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaLibraryFactory.h"
#include "LiberaRendererCheck.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTextureAssets.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Package/LbLibraries.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaBundleImport, Log, All);

ULiberaBundleFactory::ULiberaBundleFactory()
{
    SupportedClass = ULiberaSpawnableAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxbundle;LIBERA FX effect bundle"));
}

bool ULiberaBundleFactory::ReadBundle(const FString& filename, TArray<uint8>& bytes)
{
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxbundle"), ESearchCase::IgnoreCase)) return false;
    const auto size = IFileManager::Get().FileSize(*filename);
    constexpr int64 maximum = static_cast<int64>(liberafx::host::kLbMaxPackageBytes) + 16ll * ULiberaLibraryAsset::MaximumLibraryBytes;
    return size > 0 && size <= maximum && FFileHelper::LoadFileToArray(bytes, *filename);
}

bool ULiberaBundleFactory::FactoryCanImport(const FString& filename)
{
    auto bytes = TArray<uint8>{};
    auto files = std::vector<liberafx::BundleFile>{};
    return ReadBundle(filename, bytes) && liberafx::readBundle(bytes.GetData(), bytes.Num(), files) &&
           ULiberaSpawnableAsset::ValidatePackageBuffer(TConstArrayView<uint8>(bytes.GetData() + files[0].offset,
               static_cast<int32>(files[0].size))) == ELiberaRuntimeResult::Ok;
}

bool ULiberaBundleFactory::ImportBundle(ULiberaSpawnableAsset& asset, TConstArrayView<uint8> bundle, const FString& filename,
    const FString& dropFolder, const FString& libraryFolder)
{
    auto files = std::vector<liberafx::BundleFile>{};
    if (!liberafx::readBundle(bundle.GetData(), bundle.Num(), files))
    {
        UE_LOG(LogLiberaBundleImport, Error, TEXT("Not a LIBERA FX effect bundle: %s"), *filename);
        return false;
    }
    const auto view = [&](const liberafx::BundleFile& file) { return TConstArrayView<uint8>(bundle.GetData() + file.offset, static_cast<int32>(file.size)); };
    if (asset.SetPackageBytes(view(files[0])) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaBundleImport, Error, TEXT("The effect in %s is not a valid LIBERA FX package."), *filename);
        return false;
    }
    asset.KeepNamedResources();
    LiberaRendererCheck::Report(asset); // #391
    auto folder = libraryFolder;
    if (folder.IsEmpty()) folder = GetDefault<ULiberaLibraryImportSettings>()->LibraryFolder.Path;
    if (folder.IsEmpty() || !FPackageName::IsValidTextForLongPackageName(folder / TEXT("X"))) folder = dropFolder;
    // #381: what the effect uses already, before the loop binds anything. The references follow a move, a name in a folder does not.
    auto bound = TArray<ULiberaLibraryAsset*>{};
    for (const auto& reference : asset.SoftLibraries)
    {
        if (auto* library = reference.LoadSynchronous()) bound.Add(library);
    }
    for (const auto& file : files)
    {
        if (file.kind != 2) continue;
        const auto bytes = view(file);
        auto info = liberafx::LibraryFileInfo{};
        if (!liberafx::readLibraryFile(bytes.GetData(), bytes.Num(), info))
        {
            UE_LOG(LogLiberaBundleImport, Error, TEXT("%s: %s is not a valid .lfxpts library."), *filename, UTF8_TO_TCHAR(file.name.c_str()));
            continue;
        }
        // One asset per library file, named by library, output and id: the same library from any bundle is this asset.
        const auto name = ObjectTools::SanitizeObjectName(FPaths::GetBaseFilename(UTF8_TO_TCHAR(file.name.c_str())));
        const auto packageName = folder / name;
        const auto id = LiberaLibraryGuid(info.id);
        // By id and output, not by the slot's number: a changed effect can order its slots anew.
        auto** used = bound.FindByPredicate([&](const ULiberaLibraryAsset* item) { return item->LibraryId == id && item->LibraryOutput == UTF8_TO_TCHAR(info.output.c_str()); });
        auto* library = used ? *used : nullptr;
        if (!library && (FPackageName::DoesPackageExist(packageName) || FindPackage(nullptr, *packageName)))
        {
            library = LoadObject<ULiberaLibraryAsset>(nullptr, *(packageName + TEXT(".") + name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        }
        if (library && library->LibraryId != id)
        {
            UE_LOG(LogLiberaBundleImport, Error, TEXT("%s: %s holds another library (%s); the library '%s' (%s) is not imported."), *filename,
                *packageName, *library->LibraryId.ToString(EGuidFormats::DigitsWithHyphens), UTF8_TO_TCHAR(info.name.c_str()),
                *id.ToString(EGuidFormats::DigitsWithHyphens));
            continue;
        }
        if (!library)
        {
            auto* package = CreatePackage(*packageName);
            library = NewObject<ULiberaLibraryAsset>(package, *name, RF_Public | RF_Standalone | RF_Transactional);
            (void)library->SetLibraryBytes(bytes);
            library->AssetImportData = NewObject<UAssetImportData>(library, TEXT("AssetImportData"));
            library->AssetImportData->Update(filename);
            FAssetRegistryModule::AssetCreated(library);
            package->MarkPackageDirty();
            UE_LOG(LogLiberaBundleImport, Log, TEXT("Imported the library '%s' (%s) as %s."), UTF8_TO_TCHAR(info.name.c_str()),
                *id.ToString(EGuidFormats::DigitsWithHyphens), *packageName);
        }
        else if (library->LibraryRevision < static_cast<int64>(info.revision))
        {
            library->Modify();
            (void)library->SetLibraryBytes(bytes);
            if (library->AssetImportData) library->AssetImportData->Update(filename);
            library->MarkPackageDirty();
            UE_LOG(LogLiberaBundleImport, Log, TEXT("Updated the library '%s' (%s) in %s to revision %lld."), UTF8_TO_TCHAR(info.name.c_str()),
                *id.ToString(EGuidFormats::DigitsWithHyphens), *library->GetOutermost()->GetName(), static_cast<long long>(info.revision));
        }
        auto error = FString{};
        if (!asset.SetSoftLibrary(static_cast<int32>(file.slot), library, error))
        {
            UE_LOG(LogLiberaBundleImport, Error, TEXT("%s: %s"), *filename, *error);
        }
    }
    ULiberaLibraryFactory::ReportSoftLibraries(asset);
    LiberaTextureAssets::Update(asset); // #357
    return true;
}

UObject* ULiberaBundleFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName, EObjectFlags flags,
    const FString& filename, const TCHAR*, FFeedbackContext*, bool& outOperationCanceled)
{
    outOperationCanceled = false;
    auto bytes = TArray<uint8>{};
    if (!inClass || !inClass->IsChildOf(ULiberaSpawnableAsset::StaticClass()) || !inParent || !ReadBundle(filename, bytes))
    {
        UE_LOG(LogLiberaBundleImport, Error, TEXT("Cannot import LIBERA FX effect bundle: %s"), *filename);
        return nullptr;
    }
    auto* asset = NewObject<ULiberaSpawnableAsset>(inParent, inClass, inName, flags);
    if (!ImportBundle(*asset, bytes, filename, FPackageName::GetLongPackagePath(inParent->GetOutermost()->GetName())))
    {
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    asset->AssetImportData = NewObject<UAssetImportData>(asset, TEXT("AssetImportData"));
    asset->AssetImportData->Update(filename);
    return asset;
}

bool ULiberaBundleFactory::CanReimport(UObject* object, TArray<FString>& outFilenames)
{
    auto* asset = Cast<ULiberaSpawnableAsset>(object);
    if (!asset || !asset->AssetImportData) return false;
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1 && FPaths::GetExtension(outFilenames[0]).Equals(TEXT("lfxbundle"), ESearchCase::IgnoreCase);
}

void ULiberaBundleFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto* asset = Cast<ULiberaSpawnableAsset>(object);
    if (asset && asset->AssetImportData && newPaths.Num() == 1 &&
        FPaths::GetExtension(newPaths[0]).Equals(TEXT("lfxbundle"), ESearchCase::IgnoreCase))
    {
        asset->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

EReimportResult::Type ULiberaBundleFactory::Reimport(UObject* object)
{
    auto* asset = Cast<ULiberaSpawnableAsset>(object);
    auto bytes = TArray<uint8>{};
    if (!asset || !asset->AssetImportData) return EReimportResult::Failed;
    const auto filename = asset->AssetImportData->GetFirstFilename();
    if (!ReadBundle(filename, bytes)) return EReimportResult::Failed;
    asset->Modify();
    if (!ImportBundle(*asset, bytes, filename, FPackageName::GetLongPackagePath(asset->GetOutermost()->GetName())))
        return EReimportResult::Failed;
    asset->AssetImportData->Update(filename);
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}
