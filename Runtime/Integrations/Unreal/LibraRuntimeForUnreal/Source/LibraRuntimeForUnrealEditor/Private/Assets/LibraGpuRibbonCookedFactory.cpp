#include "LibraGpuRibbonCookedFactory.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Assets/LibraRibbonMaterialAuthority.h"
#include "Assets/LibraRibbonProjectAuthority.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "Materials/Material.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StrongObjectPtr.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"

namespace LibraGpuCookedImport
{
    static bool readBounded(const FString& filename, int64 limit, TArray<uint8>& bytes, FString& error)
    {
        const auto reader = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
        if (!reader || reader->TotalSize() <= 0 || reader->TotalSize() > limit)
        {
            error = TEXT("Cooked GPU file is missing or exceeds its bound.");
            return false;
        }
        bytes.SetNumUninitialized(int32(reader->TotalSize()));
        reader->Serialize(bytes.GetData(), bytes.Num());
        if (reader->IsError() || reader->Tell() != bytes.Num() ||
            IFileManager::Get().FileSize(*filename) != bytes.Num())
        {
            error = TEXT("Cooked GPU file changed during bounded read.");
            return false;
        }
        return true;
    }

    static bool readPair(const FString& filename, const FGuid& project, ULibraGpuEffectAsset& snapshot, FString& error)
    {
        auto bytes = TArray<uint8>{}, companion = TArray<uint8>{};
        auto ready = FGuid{};
        if (!FPaths::GetExtension(filename).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase) ||
            !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) ||
            ready != project ||
            !readBounded(filename, 16 * 1024 * 1024, bytes, error) ||
            !readBounded(FPaths::ChangeExtension(filename, TEXT("lfxribbon.json")), 65536, companion, error))
        {
            if (error.IsEmpty())
            {
                error = TEXT("Choose a cooked GPU .lfxp v9/v11/v13/v15 plus companion belonging to the independent ready project.");
            }
            return false;
        }
        const auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(companion.GetData()), companion.Num());
        const auto encoded = FTCHARToUTF8(decoded.Get(), decoded.Length());
        if (encoded.Length() != companion.Num() || FMemory::Memcmp(encoded.Get(), companion.GetData(), companion.Num()) != 0)
        {
            error = TEXT("Cooked GPU companion must be exact UTF-8.");
            return false;
        }
        const auto manifest = FString(decoded.Length(), decoded.Get());
        auto depth = 0;
        auto quoted = false;
        auto escaped = false;
        for (const auto c : manifest)
        {
            if (!c)
            {
                error = TEXT("Cooked GPU companion contains raw NUL.");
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
                    error = TEXT("Cooked GPU companion exceeds depth 32.");
                    return false;
                }
            }
            else if (c == '}' || c == ']')
            {
                if (--depth < 0)
                {
                    error = TEXT("Cooked GPU companion has unbalanced containers.");
                    return false;
                }
            }
        }
        auto root = TSharedPtr<FJsonObject>{};
        auto id = FString{};
        auto system = FGuid{};
        if (quoted || depth || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest), root) ||
            !root || !root->TryGetStringField(TEXT("systemId"), id) ||
            !FGuid::ParseExact(id, EGuidFormats::DigitsWithHyphensLower, system) || !system.IsValid() ||
            id != system.ToString(EGuidFormats::DigitsWithHyphensLower))
        {
            error = TEXT("Cooked GPU companion needs a canonical system identity.");
            return false;
        }
        // Extraction above is only a bounded routing hint; native strict
        // v9/v11/v13/v15 full-container SHA/descriptor/program/companion validation follows.
        return snapshot.ImportRibbonCookedPackage(bytes, manifest, project, system, error);
    }

    static void updatePath(ULibraGpuRibbonCookedAsset& asset, const FString& filename)
    {
        if (!asset.AssetImportData)
        {
            asset.AssetImportData = NewObject<UAssetImportData>(&asset, TEXT("AssetImportData"));
        }
        asset.AssetImportData->UpdateFilenameOnly(filename); // No second file read.
    }
}

ULibraGpuRibbonCookedFactory::ULibraGpuRibbonCookedFactory()
{
    SupportedClass = ULibraGpuRibbonCookedAsset::StaticClass();
    bEditorImport = false;
    bCreateNew = false;
    Formats.Add(TEXT("lfxp;Experimental cooked GPU Ribbon actual material ONLY"));
}

bool ULibraGpuRibbonCookedFactory::FactoryCanImport(const FString&)
{
    return false;
}

bool ULibraGpuRibbonCookedFactory::ConfigureProperties()
{
    auto accepted = false;
    auto args = FDetailsViewArgs{};
    args.bAllowSearch = false;
    args.bHideSelectionTip = true;
    const auto details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).CreateDetailView(args);
    details->SetObject(this);
    const auto window = SNew(SWindow)
        .Title(NSLOCTEXT("LibraGpuRibbon", "CookedOwnerTitle", "Independent GPU cooked owner registration — NOT a signature"))
        .ClientSize(FVector2D(820, 560)).SupportsMaximize(false).SupportsMinimize(false);
    window->SetContent(SNew(SVerticalBox)
        + SVerticalBox::Slot().FillHeight(1)[details]
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "CookedOwnerConfirm", "I independently approve this exact cooked artifact and restricted material"))
            .IsEnabled_Lambda([this]()
            {
                return !IndependentlyTrustedPackage.FilePath.IsEmpty() && IsValid(Material) &&
                    bOwnerIndependentlyReviewedTrustedArtifact && bOwnerApprovesRestrictedMaterialContract &&
                    bTrustedImmutableCookedHostApproved && bNativeOwnerCodeLifetimeApproved;
            })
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

bool ULibraGpuRibbonCookedFactory::RegisterTrustedArtifact(ULibraGpuRibbonCookedAsset& asset, FString& error)
{
    check(IsInGameThread());
    asset.Modify();
    asset.WithdrawCookedAuthority(); // Even rejected replacement is fail-closed.
    asset.MarkPackageDirty();
    auto ready = FGuid{};
    const auto trusted = TStrongObjectPtr<ULibraGpuEffectAsset>(NewObject<ULibraGpuEffectAsset>());
    if (!bOwnerIndependentlyReviewedTrustedArtifact || !bOwnerApprovesRestrictedMaterialContract ||
        !bTrustedImmutableCookedHostApproved || !bNativeOwnerCodeLifetimeApproved || !IsValid(Material) ||
        !asset.ValidateCookedSource(error) ||
        !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) ||
        !LibraGpuCookedImport::readPair(IndependentlyTrustedPackage.FilePath, ready, *trusted.Get(), error) ||
        trusted->GetPrivateRibbonDeliverySha256() != asset.GetPrivateRibbonDeliverySha256() ||
        trusted->GetPrivateRibbonManifestSha256() != asset.GetPrivateRibbonManifestSha256())
    {
        if (error.IsEmpty())
        {
            error = TEXT("Explicit owner assertions and an independently trusted exact v9/v11/v13/v15 pair matching this saved source are required. Self hashes and diagnostic consent are not ownership.");
        }
        asset.LastRegistrationError = error;
        return false;
    }
    const auto descriptor = trusted->GetPrivateRibbonDelivery();
    auto materialChain = TArray<UMaterialInterface*>{};
    const auto baseMaterial = LibraGpuPrivate::resolveRibbonMaterialSource(Material.Get(), materialChain);
    if (!descriptor || !baseMaterial || descriptor->BindingValue != Material->GetPathName() ||
        !baseMaterial->StateId.IsValid() ||
        baseMaterial->MaterialDomain != MD_Surface || Material->GetBlendMode() != BLEND_Translucent ||
        !Material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit))
    {
        error = TEXT("Choose the exact artifact-bound unlit/surface/translucent base UMaterial or constant instance. Only scalar/vector/Texture2D uniform overrides are supported; no dynamic instance, static permutation, missing/cyclic parent or chain longer than 16 materials.");
        asset.LastRegistrationError = error;
        return false;
    }
    // GPU-owned subassets only. No shared CPU project/ledger mutation, no
    // imported self-approval; values come from the explicitly trusted file.
    const auto owner = NewObject<ULibraGpuRibbonAuthority>(&asset, NAME_None, RF_Transactional);
    const auto project = NewObject<ULibraRibbonProjectAuthority>(owner, TEXT("CookedGpuProject"), RF_Transactional);
    const auto material = NewObject<ULibraRibbonMaterialAuthority>(owner, TEXT("CookedGpuMaterial"), RF_Transactional);
    project->ProjectId = ready; // Independent local project identity, never incoming.
    material->ProjectId = ready;
    material->MaterialResourceId = descriptor->MaterialResourceId;
    material->Material = Material;
    material->ObjectPath = FSoftObjectPath(Material);
    material->Contract = ELibraRibbonMaterialContract::GpuUnlitTranslucentVertexRgbaUv0V1;
    project->Materials.Add(material);
    owner->Project = project;
    owner->bTrustedImmutableCookedHostApproved = true;
    owner->bNativeOwnerCodeLifetimeApproved = true;
    auto entry = FLibraGpuRibbonArtifactApproval{};
    entry.bCookedPackage = true;
    entry.Source = &asset;
    entry.SystemId = descriptor->SystemId;
    entry.RendererId = descriptor->RendererId;
    entry.MaterialResourceId = descriptor->MaterialResourceId;
    entry.MaterialAuthority = material;
    entry.ApprovedMaterialStateId = baseMaterial->StateId;
    entry.ApprovedMaterialUniformRevision = LibraGpuPrivate::ribbonMaterialUniformRevision(materialChain);
    entry.ApprovedDeliverySha256 = trusted->GetPrivateRibbonDeliverySha256();
    entry.ApprovedManifestSha256 = trusted->GetPrivateRibbonManifestSha256();
    owner->Artifacts.Add(entry);
    if (!material->Validate(error) || !asset.SetCookedAuthority(owner, error))
    {
        asset.LastRegistrationError = error;
        return false;
    }
    asset.PostEditChange();
    asset.MarkPackageDirty();
    return true; // Owner registration only. Editor/PIE play remains forbidden.
}

UObject* ULibraGpuRibbonCookedFactory::FactoryCreateFile(UClass* inClass, UObject* inParent,
    FName inName, EObjectFlags flags, const FString& filename, const TCHAR*, FFeedbackContext* warn, bool& canceled)
{
    canceled = false;
    auto ready = FGuid{};
    auto error = FString{};
    const auto candidate = TStrongObjectPtr<ULibraGpuRibbonCookedAsset>(NewObject<ULibraGpuRibbonCookedAsset>());
    const auto existing = FindObject<UObject>(inParent, *inName.ToString());
    if (inClass != SupportedClass || existing ||
        !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) ||
        !LibraGpuCookedImport::readPair(filename, ready, *candidate.Get(), error) ||
        !candidate->ValidateCookedSource(error))
    {
        if (warn)
        {
            warn->Logf(ELogVerbosity::Error, TEXT("Cooked GPU import rejected (never replaces another asset): %s"), *error);
        }
        return nullptr;
    }
    const auto descriptor = candidate->GetPrivateRibbonDelivery();
    const auto destination = NewObject<ULibraGpuRibbonCookedAsset>(inParent, inClass, inName, flags);
    if (!destination->CopyPrivateRibbonPairFrom(*candidate.Get(), ready, descriptor->SystemId, error))
    {
        destination->MarkAsGarbage();
        return nullptr;
    }
    LibraGpuCookedImport::updatePath(*destination, filename);
    destination->LastRegistrationError = TEXT("Import only. Independently register this exact trusted cooked pair/material before shipping play.");
    destination->MarkPackageDirty();
    return destination;
}

bool ULibraGpuRibbonCookedFactory::CanReimport(UObject* object, TArray<FString>& filenames)
{
    const auto asset = Cast<ULibraGpuRibbonCookedAsset>(object);
    if (!asset || !asset->IsRibbonCookedPackage() || !asset->AssetImportData)
    {
        return false;
    }
    asset->AssetImportData->ExtractFilenames(filenames);
    return filenames.Num() == 1;
}

void ULibraGpuRibbonCookedFactory::SetReimportPaths(UObject* object, const TArray<FString>& paths)
{
    if (const auto asset = Cast<ULibraGpuRibbonCookedAsset>(object))
    {
        asset->Modify();
        asset->WithdrawCookedAuthority();
        asset->MarkPackageDirty();
        pendingPaths.Add(asset, FString{}); // Invalid pending path never falls back.
        if (paths.Num() == 1 && FPaths::GetExtension(paths[0]).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase))
        {
            pendingPaths.Add(asset, paths[0]);
        }
    }
}

bool ULibraGpuRibbonCookedFactory::ReimportFromFile(ULibraGpuRibbonCookedAsset& asset,
    const FString& filename, FString& error)
{
    asset.Modify();
    asset.WithdrawCookedAuthority();
    asset.MarkPackageDirty();
    const auto descriptor = asset.GetPrivateRibbonDelivery();
    const auto candidate = TStrongObjectPtr<ULibraGpuRibbonCookedAsset>(NewObject<ULibraGpuRibbonCookedAsset>());
    if (!descriptor || !asset.IsRibbonCookedPackage() ||
        !LibraGpuCookedImport::readPair(filename, descriptor->ProjectId, *candidate.Get(), error) ||
        candidate->GetPrivateRibbonDelivery()->SystemId != descriptor->SystemId ||
        !asset.CopyPrivateRibbonPairFrom(*candidate.Get(), descriptor->ProjectId, descriptor->SystemId, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Reimport must preserve cooked GPU project/system; old bytes/path kept but owner registration withdrawn.");
        }
        asset.LastRegistrationError = error;
        return false;
    }
    LibraGpuCookedImport::updatePath(asset, filename);
    asset.MarkPackageDirty();
    return true; // Explicit re-registration; never auto play.
}

EReimportResult::Type ULibraGpuRibbonCookedFactory::Reimport(UObject* object)
{
    const auto asset = Cast<ULibraGpuRibbonCookedAsset>(object);
    if (!asset)
    {
        return EReimportResult::Failed;
    }
    auto filename = FString{}, error = FString{};
    if (const auto pending = pendingPaths.Find(asset))
    {
        filename = *pending;
        pendingPaths.Remove(asset);
    }
    else if (asset->AssetImportData)
    {
        filename = asset->AssetImportData->GetFirstFilename();
    }
    return ReimportFromFile(*asset, filename, error) ? EReimportResult::Succeeded : EReimportResult::Failed;
}
