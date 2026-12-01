#include "LibraGpuRibbonFactory.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Editor.h"

namespace LibraGpuRibbonImport
{
    static bool read(const FString& filename, int64 limit, FString& text, FString& error)
    {
        const auto size = IFileManager::Get().FileSize(*filename);
        auto bytes = TArray<uint8>{};
        if (size <= 0 || size > limit || !FFileHelper::LoadFileToArray(bytes, *filename) ||
            bytes.Num() != size)
        {
            error = TEXT("GPU Ribbon pair file is missing, changed during read, or exceeds its bound.");
            return false;
        }
        const auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.GetData()), bytes.Num());
        const auto encoded = FTCHARToUTF8(decoded.Get(), decoded.Length());
        if (encoded.Length() != bytes.Num() || FMemory::Memcmp(encoded.Get(), bytes.GetData(), bytes.Num()) != 0)
        {
            error = TEXT("GPU Ribbon pair must be exact UTF-8 bytes; no encoding substitution.");
            return false;
        }
        text = FString(decoded.Length(), decoded.Get());
        return true;
    }
    static void updateImport(ULibraGpuEffectAsset& asset, const FString& filename)
    {
        if (!asset.AssetImportData)
        {
            asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
        }
        asset.AssetImportData->Update(filename);
    }
}

ULibraGpuRibbonFactory::ULibraGpuRibbonFactory()
{
    SupportedClass = ULibraGpuEffectAsset::StaticClass();
    bEditorImport = false; // Internal LFGD fixtures only; use explicit diagnostic .lfxp menu.
    bCreateNew = false;
    Formats.Add(TEXT("lfgd;Private GPU Ribbon pair (NOT material approval)"));
}

bool ULibraGpuRibbonFactory::FactoryCanImport(const FString&)
{
    return false;
}

bool ULibraGpuRibbonFactory::ConfigureProperties()
{
    auto accepted = false;
    auto args = FDetailsViewArgs{};
    args.bAllowSearch = false;
    args.bHideSelectionTip = true;
    const auto details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(args);
    details->SetObject(this);
    const auto window = SNew(SWindow)
        .Title(NSLOCTEXT("LibraGpuRibbon", "ImportTitle", "Private GPU Ribbon import — not approval"))
        .ClientSize(FVector2D(560, 320)).SupportsMaximize(false).SupportsMinimize(false);
    window->SetContent(SNew(SVerticalBox)
        + SVerticalBox::Slot().FillHeight(1)[details]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "ImportPair", "Import pair using independent expectations"))
            .IsEnabled_Lambda([this]() { return IsValid(ProjectAuthority) && ProjectAuthority->ProjectId.IsValid() && ExpectedSystemId.IsValid(); })
            .OnClicked_Lambda([&accepted, weak = TWeakPtr<SWindow>(window)]()
            {
                accepted = true;
                if (const auto pinned = weak.Pin())
                {
                    pinned->RequestDestroyWindow();
                }
                return FReply::Handled();
            })
        ]);
    FSlateApplication::Get().AddModalWindow(window, nullptr);
    return accepted;
}

bool ULibraGpuRibbonFactory::ImportPairInto(ULibraGpuEffectAsset& asset, const FString& filename,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    check(IsInGameThread());
    RevokePrivateRibbonApprovalsFor(&asset);
    error.Reset();
    auto project = FGuid{};
    auto delivery = FString{}, manifest = FString{};
    if (!expectedProject.IsValid() || !expectedSystem.IsValid() ||
        !FPaths::GetExtension(filename).Equals(TEXT("lfgd"), ESearchCase::IgnoreCase) ||
        !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(project, error) ||
        project != expectedProject)
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU Ribbon import expectations do not match the ready owning project.");
        }
        return false;
    }
    if (!LibraGpuRibbonImport::read(filename, 16 * 1024 * 1024, delivery, error) ||
        !LibraGpuRibbonImport::read(FPaths::ChangeExtension(filename, TEXT("lfxribbon.json")), 65536, manifest, error))
    {
        return false;
    }
    return asset.ImportPrivateRibbonPair(delivery, manifest, expectedProject, expectedSystem, error);
}

UObject* ULibraGpuRibbonFactory::FactoryCreateFile(UClass* inClass, UObject* inParent, FName inName,
    EObjectFlags flags, const FString& filename, const TCHAR*, FFeedbackContext* warn, bool& canceled)
{
    canceled = false;
    auto error = FString{};
    const auto existing = FindObject<UObject>(inParent, *inName.ToString());
    auto asset = Cast<ULibraGpuEffectAsset>(existing);
    if (asset)
    {
        RevokePrivateRibbonApprovalsFor(asset); // Failed replacement is blank too.
    }
    if (existing && !asset)
    {
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("GPU Ribbon import cannot replace a different asset type."));
        }
        return nullptr;
    }
    // Validate before creating/replacing the named asset; no successful import
    // is reported for a missing/mismatched companion.
    const auto candidate = NewObject<ULibraGpuEffectAsset>();
    if (inClass != SupportedClass || !IsValid(ProjectAuthority) ||
        !ImportPairInto(*candidate, filename, ProjectAuthority->ProjectId, ExpectedSystemId, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("GPU Ribbon import needs the supported source class and an independently selected project anchor.");
        }
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("GPU Ribbon import rejected: %s"), *error);
        }
        candidate->MarkAsGarbage();
        return nullptr;
    }
    if (!asset)
    {
        asset = NewObject<ULibraGpuEffectAsset>(inParent, inClass, inName, flags);
    }
    // Import again through the transactional destination boundary. No digest
    // is installed into an authority by either import.
    if (!asset->CopyPrivateRibbonPairFrom(*candidate, ProjectAuthority->ProjectId, ExpectedSystemId, error))
    {
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("GPU Ribbon destination import rejected: %s"), *error);
        }
        candidate->MarkAsGarbage();
        return nullptr;
    }
    candidate->MarkAsGarbage();
    LibraGpuRibbonImport::updateImport(*asset, filename);
    asset->MarkPackageDirty();
    return asset;
}

bool ULibraGpuRibbonFactory::CanReimport(UObject* object, TArray<FString>& filenames)
{
    const auto asset = Cast<ULibraGpuEffectAsset>(object);
    if (!asset || !asset->GetPrivateRibbonDelivery() || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(filenames);
    return !filenames.IsEmpty();
}
void ULibraGpuRibbonFactory::SetReimportPaths(UObject* object, const TArray<FString>& paths)
{
    const auto asset = Cast<ULibraGpuEffectAsset>(object);
    if (asset && paths.Num() == 1 && FactoryCanImport(paths[0]) && asset->AssetImportData)
    {
        RevokePrivateRibbonApprovalsFor(asset);
        asset->AssetImportData->UpdateFilenameOnly(paths[0]);
    }
}
EReimportResult::Type ULibraGpuRibbonFactory::Reimport(UObject* object)
{
    const auto asset = Cast<ULibraGpuEffectAsset>(object);
    if (asset)
    {
        RevokePrivateRibbonApprovalsFor(asset);
    }
    auto paths = TArray<FString>{};
    if (!asset || !CanReimport(asset, paths) || paths.Num() != 1)
    {
        return EReimportResult::Failed;
    }
    const auto expected = *asset->GetPrivateRibbonDelivery(); // Previously accepted expectations, not incoming JSON.
    auto error = FString{};
    if (!ImportPairInto(*asset, paths[0], expected.ProjectId, expected.SystemId, error))
    {
        UE_LOG(LogTemp, Error, TEXT("GPU Ribbon reimport rejected: %s"), *error);
        return EReimportResult::Failed;
    }
    LibraGpuRibbonImport::updateImport(*asset, paths[0]);
    asset->MarkPackageDirty();
    return EReimportResult::Succeeded;
}
