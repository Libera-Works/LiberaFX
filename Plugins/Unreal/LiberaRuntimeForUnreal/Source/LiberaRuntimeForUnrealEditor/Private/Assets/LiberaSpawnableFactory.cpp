#include "LiberaSpawnableFactory.h"

#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaLibraryFactory.h"
#include "LiberaRendererCheck.h"
#include "LiberaTextureAssets.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaSpawnableImport, Log, All);

auto ULiberaSpawnableFactory::ReadPackage(const FString& filename, TArray<uint8>& bytes) -> bool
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
    if (size <= 0) return false;
    if (size > static_cast<int64>(liberafx::host::kLbMaxPackageBytes))
    {
        auto error = std::string{};
        (void)liberafx::host::packageMayBeImported(nullptr, static_cast<std::size_t>(size), "Unreal", error); // the size goes first
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("LIBERA FX: %s: %s"), *filename, UTF8_TO_TCHAR(error.c_str()));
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

void ULiberaSpawnableFactory::UpdateImportData(ULiberaSpawnableAsset& asset, const FString& filename)
{
    if (!asset.AssetImportData)
    {
        asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
    }
    asset.AssetImportData->Update(filename);
}

ULiberaSpawnableFactory::ULiberaSpawnableFactory()
{
    SupportedClass = ULiberaSpawnableAsset::StaticClass();
    bEditorImport = true;
    bCreateNew = false;
    Formats.Add(TEXT("lfxp;LIBERA FX compiled effect package"));
}

auto ULiberaSpawnableFactory::FactoryCanImport(const FString& filename) -> bool
{
    auto bytes = TArray<uint8>{};
    if (!ReadPackage(filename, bytes))
    {
        return false;
    }
    return ULiberaSpawnableAsset::ValidatePackageBuffer(bytes) == ELiberaRuntimeResult::Ok;
}

auto ULiberaSpawnableFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
    EObjectFlags flags, const FString& filename, const TCHAR* parms, FFeedbackContext* warn,
    bool& outOperationCanceled) -> UObject*
{
    outOperationCanceled = false;
    auto bytes = TArray<uint8>{};
    if (!inClass || !inClass->IsChildOf(ULiberaSpawnableAsset::StaticClass()) ||
        !ReadPackage(filename, bytes))
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot import invalid or unsupported LIBERA FX package: %s"), *filename);
        return nullptr;
    }
    if (ULiberaSpawnableAsset::ValidatePackageBuffer(bytes) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot import LIBERA FX package: %s"), *filename);
        return nullptr;
    }
    auto asset = NewObject<ULiberaSpawnableAsset>(inParent, inClass, inName, flags);
    if (asset->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot import LIBERA FX package: %s"), *filename);
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
        return nullptr;
    }
    UpdateImportData(*asset, filename);
    asset->KeepNamedResources();
    ULiberaLibraryFactory::ReportSoftLibraries(*asset); // #244
    LiberaTextureAssets::Update(*asset); // #357
    LiberaRendererCheck::Report(*asset); // #391
    return asset;
}

auto ULiberaSpawnableFactory::CanReimport(UObject* object, TArray<FString>& outFilenames) -> bool
{
    auto asset = Cast<ULiberaSpawnableAsset>(object);
    if (!asset || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(outFilenames);
    return outFilenames.Num() == 1 && FPaths::GetExtension(outFilenames[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase);
}

void ULiberaSpawnableFactory::SetReimportPaths(UObject* object, const TArray<FString>& newPaths)
{
    auto asset = Cast<ULiberaSpawnableAsset>(object);
    if (asset && asset->AssetImportData && newPaths.Num() == 1 &&
        FPaths::GetExtension(newPaths[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
    {
        asset->Modify();
        asset->AssetImportData->Modify();
        asset->AssetImportData->UpdateFilenameOnly(newPaths[0]);
    }
}

void ULiberaSpawnableFactory::BeginManagedReimport(UObject*)
{
}

void ULiberaSpawnableFactory::EndManagedReimport(UObject*, bool)
{
}

auto ULiberaSpawnableFactory::Reimport(UObject* object) -> EReimportResult::Type
{
    auto asset = Cast<ULiberaSpawnableAsset>(object);
    if (!asset || !asset->AssetImportData)
    {
        return EReimportResult::Failed;
    }
    auto filename = asset->AssetImportData->GetFirstFilename();
    auto bytes = TArray<uint8>{};
    if (!ReadPackage(filename, bytes))
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: source file is missing or invalid."));
        return EReimportResult::Failed;
    }
    if (ULiberaSpawnableAsset::ValidatePackageBuffer(bytes) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: %s"), *filename);
        return EReimportResult::Failed;
    }
    asset->Modify();
    if (asset->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok)
    {
        UE_LOG(LogLiberaSpawnableImport, Error, TEXT("Cannot reimport LIBERA FX package: %s"), *filename);
        return EReimportResult::Failed;
    }
    asset->AssetImportData->Modify();
    UpdateImportData(*asset, filename);
    asset->KeepNamedResources();
    ULiberaLibraryFactory::ReportSoftLibraries(*asset); // #244
    LiberaTextureAssets::Update(*asset); // #357
    LiberaRendererCheck::Report(*asset); // #391
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}
