#include "LibraGpuRibbonDiagnosticFactory.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/FeedbackContext.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "IDetailsView.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"

namespace LibraGpuDiagnosticImport
{
    static bool readBounded(const FString& filename, int64 limit, TArray<uint8>& bytes, FString& error)
    {
        const auto reader = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
        if (!reader || reader->TotalSize() <= 0 || reader->TotalSize() > limit)
        {
            error = TEXT("GPU diagnostic file missing or over its size limit.");
            return false;
        }
        bytes.SetNumUninitialized(int32(reader->TotalSize()));
        reader->Serialize(bytes.GetData(), bytes.Num());
        if (reader->IsError() || reader->Tell() != bytes.Num() ||
            IFileManager::Get().FileSize(*filename) != bytes.Num())
        {
            error = TEXT("GPU diagnostic file changed during bounded read.");
            return false;
        }
        return true;
    }
    static bool readPair(const FString& filename, const FGuid& expectedProject,
        TArray<uint8>& bytes, FString& manifest, FGuid& system, FString& error)
    {
        auto ready = FGuid{};
        auto companion = TArray<uint8>{};
        if (!FPaths::GetExtension(filename).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase) ||
            !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) ||
            ready != expectedProject ||
            !readBounded(filename, ULibraGpuEffectAsset::MaximumBundleBytes, bytes, error) ||
            !readBounded(FPaths::ChangeExtension(filename, TEXT("lfxribbon.json")), 65536, companion, error))
        {
            if (error.IsEmpty())
            {
                error = TEXT("GPU diagnostic .lfxp must belong to the ready project; companion is required.");
            }
            return false;
        }
        const auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(companion.GetData()), companion.Num());
        const auto encoded = FTCHARToUTF8(decoded.Get(), decoded.Length());
        if (encoded.Length() != companion.Num() ||
            FMemory::Memcmp(encoded.Get(), companion.GetData(), companion.Num()) != 0)
        {
            error = TEXT("GPU diagnostic companion must be exact UTF-8.");
            return false;
        }
        manifest = FString(decoded.Length(), decoded.Get());
        // Bound nesting BEFORE the convenience identity extraction parser.
        auto depth = 0;
        auto quoted = false;
        auto escaped = false;
        for (const auto c : manifest)
        {
            if (!c)
            {
                error = TEXT("Raw NUL in GPU diagnostic companion.");
                return false;
            }
            if (quoted)
            {
                if (escaped)
                {
                    escaped = false;
                }
                else if (c == '\\')
                {
                    escaped = true;
                }
                else if (c == '"')
                {
                    quoted = false;
                }
            }
            else if (c == '"')
            {
                quoted = true;
            }
            else if (c == '{' || c == '[')
            {
                if (++depth > 32)
                {
                    error = TEXT("GPU diagnostic companion nesting exceeds its limit.");
                    return false;
                }
            }
            else if (c == '}' || c == ']')
            {
                if (--depth < 0)
                {
                    error = TEXT("Unbalanced GPU diagnostic companion.");
                    return false;
                }
            }
        }
        auto root = TSharedPtr<FJsonObject>{};
        auto id = FString{};
        if (quoted || depth || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest), root) ||
            !root || !root->TryGetStringField(TEXT("systemId"), id) ||
            !FGuid::ParseExact(id, EGuidFormats::DigitsWithHyphensLower, system) || !system.IsValid() ||
            id != system.ToString(EGuidFormats::DigitsWithHyphensLower))
        {
            error = TEXT("GPU diagnostic companion has no canonical system identity.");
            return false;
        }
        return true; // Full exact shape/hash/profile is checked by the native reader.
    }
    static void updatePath(ULibraGpuRibbonDiagnosticAsset& asset, const FString& filename)
    {
        if (!asset.AssetImportData)
        {
            asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
        }
        // Location metadata only; do not re-open/hash a possibly changed file
        // after validating the bounded captured pair. Raw snapshot SHA is ours.
        asset.AssetImportData->UpdateFilenameOnly(filename);
    }
}

ULibraGpuRibbonDiagnosticFactory::ULibraGpuRibbonDiagnosticFactory()
{
    SupportedClass = ULibraGpuRibbonDiagnosticAsset::StaticClass();
    bEditorImport = false;
    bCreateNew = false;
    Formats.Add(TEXT("lfxp;GPU PIE vertex-color diagnostic ONLY (not material)"));
}

bool ULibraGpuRibbonDiagnosticFactory::FactoryCanImport(const FString&)
{
    return false; // Must be reached through the explicit diagnostic menu.
}

bool ULibraGpuRibbonDiagnosticFactory::ConfigureProperties()
{
    auto accepted = false;
    auto args = FDetailsViewArgs{};
    args.bAllowSearch = false;
    args.bHideSelectionTip = true;
    const auto details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(args);
    details->SetObject(this);
    const auto window = SNew(SWindow)
        .Title(NSLOCTEXT("LibraGpuRibbon", "DiagnosticImportTitle", "GPU PIE vertex-color diagnostic — artist material NOT displayed"))
        .ClientSize(FVector2D(640, 280)).SupportsMaximize(false).SupportsMinimize(false);
    window->SetContent(SNew(SVerticalBox)
        + SVerticalBox::Slot().FillHeight(1)[details]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "DiagnosticImportConsent", "Import this diagnostic snapshot (NOT material approval)"))
            .IsEnabled_Lambda([this]() { return !ProjectAuthority || (IsValid(ProjectAuthority) && ProjectAuthority->ProjectId.IsValid()); })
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

UObject* ULibraGpuRibbonDiagnosticFactory::FactoryCreateFile(UClass* inClass, UObject* inParent,
    FName inName, EObjectFlags flags, const FString& filename, const TCHAR*, FFeedbackContext* warn, bool& canceled)
{
    canceled = false;
    const auto existing = FindObject<UObject>(inParent, *inName.ToString());
    auto destination = Cast<ULibraGpuRibbonDiagnosticAsset>(existing);
    if (destination)
    {
        destination->RevokeDiagnosticApprovals();
    }
    auto error = FString{};
    auto bytes = TArray<uint8>{};
    auto manifest = FString{};
    auto system = FGuid{};
    auto ready = FGuid{};
    const auto candidate = NewObject<ULibraGpuRibbonDiagnosticAsset>();
    auto project = ProjectAuthority.Get();
    if (!project && FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error))
    {
        project = NewObject<ULibraRibbonProjectAuthority>(candidate, TEXT("DiagnosticProjectAnchor"));
        project->ProjectId = ready; // Independent local identity, never incoming bytes.
    }
    if (inClass != SupportedClass || (existing && !destination) || !IsValid(project) ||
        !LibraGpuDiagnosticImport::readPair(filename, project->ProjectId, bytes, manifest, system, error) ||
        !candidate->ImportSnapshot(bytes, manifest, project, system, error))
    {
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("GPU diagnostic import rejected: %s"),
                error.IsEmpty() ? TEXT("Choose a diagnostic class and independent project anchor; no other asset type can be replaced.") : *error);
        }
        candidate->MarkAsGarbage();
        return nullptr;
    }
    if (!destination)
    {
        destination = NewObject<ULibraGpuRibbonDiagnosticAsset>(inParent, inClass, inName, flags);
    }
    if (!destination->CopySnapshotFrom(*candidate, error))
    {
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("GPU diagnostic destination rejected: %s"), *error);
        }
        candidate->MarkAsGarbage();
        return nullptr;
    }
    candidate->MarkAsGarbage();
    LibraGpuDiagnosticImport::updatePath(*destination, filename);
    destination->MarkPackageDirty();
    return destination;
}

bool ULibraGpuRibbonDiagnosticFactory::CanReimport(UObject* object, TArray<FString>& filenames)
{
    const auto asset = Cast<ULibraGpuRibbonDiagnosticAsset>(object);
    if (!asset || !IsValid(asset->GetSource()) || !asset->GetSource()->IsRibbonDiagnostic() || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(filenames);
    return filenames.Num() == 1;
}

void ULibraGpuRibbonDiagnosticFactory::SetReimportPaths(UObject* object, const TArray<FString>& paths)
{
    if (const auto asset = Cast<ULibraGpuRibbonDiagnosticAsset>(object))
    {
        asset->RevokeDiagnosticApprovals();
        pendingPaths.Add(asset, FString{}); // Invalid replacement must not retry the old path.
        if (paths.Num() == 1 && FPaths::GetExtension(paths[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
        {
            pendingPaths.Add(asset, paths[0]);
        }
        else
        {
            asset->LastImportError = TEXT("GPU diagnostic reimport requires exactly one .lfxp; saved source path unchanged.");
        }
    }
}

bool ULibraGpuRibbonDiagnosticFactory::ReimportFromFile(ULibraGpuRibbonDiagnosticAsset& asset,
    const FString& filename, FString& error)
{
    asset.RevokeDiagnosticApprovals();
    error.Reset();
    auto bytes = TArray<uint8>{};
    auto manifest = FString{};
    auto system = FGuid{};
    const auto descriptor = IsValid(asset.GetSource()) ? asset.GetSource()->GetPrivateRibbonDelivery() : nullptr;
    if (!IsValid(asset.Project) || !descriptor || !descriptor->bDiagnosticOnly ||
        descriptor->ProjectId != asset.Project->ProjectId ||
        !LibraGpuDiagnosticImport::readPair(filename, asset.Project->ProjectId, bytes, manifest, system, error) ||
        system != descriptor->SystemId || !asset.ImportSnapshot(bytes, manifest, asset.Project, system, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Reimport must match the previously accepted GPU diagnostic project/system. Playback remains stopped; saved bytes/path unchanged.");
        }
        asset.LastImportError = error;
        return false;
    }
    LibraGpuDiagnosticImport::updatePath(asset, filename);
    asset.MarkPackageDirty();
    return true;
}

EReimportResult::Type ULibraGpuRibbonDiagnosticFactory::Reimport(UObject* object)
{
    const auto asset = Cast<ULibraGpuRibbonDiagnosticAsset>(object);
    if (!asset)
    {
        return EReimportResult::Failed;
    }
    asset->RevokeDiagnosticApprovals();
    auto paths = TArray<FString>{};
    auto filename = FString{};
    if (const auto pending = pendingPaths.Find(asset))
    {
        filename = *pending;
        pendingPaths.Remove(asset);
    }
    else if (CanReimport(asset, paths))
    {
        filename = paths[0];
    }
    auto error = FString{};
    if (filename.IsEmpty() || !ReimportFromFile(*asset, filename, error))
    {
        UE_LOG(LogTemp, Error, TEXT("GPU diagnostic reimport rejected: %s"), *error);
        return EReimportResult::Failed;
    }
    return EReimportResult::Succeeded;
}
