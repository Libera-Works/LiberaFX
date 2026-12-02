#include "LibraSpawnableAssetDetails.h"

#include "AssetRegistry/AssetData.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DesktopPlatformModule.h"
#include "EditorReimportHandler.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "IPropertyUtilities.h"
#include "LibraSourceProjectDetails.h"
#include "LibraSpawnableAsset.h"
#include "LibraCpuRibbonOwnerApproval.h"
#include "LibraRibbonProjectAuthority.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LibraSpawnableAssetDetails"

namespace {
struct FCpuOwnerApprovalInput
{
    TWeakObjectPtr<ULibraRibbonProjectAuthority> Project;
    FString TrustedFile;
};
FText KindLabel(ELibraPackageResourceKind kind)
{
    switch (kind)
    {
        case ELibraPackageResourceKind::Model: return LOCTEXT("Model", "Model");
        case ELibraPackageResourceKind::Texture: return LOCTEXT("Texture", "Texture");
        case ELibraPackageResourceKind::Material: return LOCTEXT("Material", "Material");
        default: return FText::GetEmpty();
    }
}

void AddResourceDetails(IDetailLayoutBuilder& builder, TWeakObjectPtr<ULibraSpawnableAsset> weakAsset,
    const TWeakPtr<IPropertyUtilities>& utilities)
{
    auto* asset = weakAsset.Get();
    if (!asset) return;
    auto& category = builder.EditCategory("LibraResourceOverrides",
        LOCTEXT("ResourceCategory", "LIBERA FX Resource Overrides"), ECategoryPriority::Important);
    auto keys = TArray<FLibraPackageResourceOverride>{};
    auto error = FString{};
    const auto read = asset->GetPackageResourceKeys(keys, error);
    auto message = !read ? FText::FromString(error) : keys.IsEmpty()
        ? LOCTEXT("NoResources", "This package has no external renderer resources.")
        : LOCTEXT("ResourceHelp", "Replace package resources for this Unreal asset. Clear a selection to use the original binding. Component bindings take precedence. Restart playback to apply changes.");
    category.AddCustomRow(LOCTEXT("ResourceHelpSearch", "LIBERA FX resources"))
        .WholeRowContent()[SNew(STextBlock).AutoWrapText(true).Text(message)];
    category.AddCustomRow(LOCTEXT("RefreshSearch", "Refresh resource list"))
        .WholeRowContent()[
            SNew(SButton).Text(LOCTEXT("Refresh", "Refresh resource list"))
            .OnClicked_Lambda([utilities] {
                if (auto pinned = utilities.Pin()) pinned->RequestForceRefresh();
                return FReply::Handled();
            })
        ];
    keys.Sort([](const auto& a, const auto& b) {
        if (a.Kind != b.Kind) return a.Kind < b.Kind;
        return a.Identity.Compare(b.Identity, ESearchCase::CaseSensitive) < 0;
    });
    for (const auto& key : keys)
    {
        auto label = FText::Format(LOCTEXT("ResourceKey", "{0}: {1}"),
            KindLabel(key.Kind), FText::FromString(key.Identity));
        category.AddCustomRow(label)
            .NameContent()[SNew(STextBlock).Text(label).ToolTipText(label).AutoWrapText(true)]
            .ValueContent().MinDesiredWidth(220)
            [
                SNew(SObjectPropertyEntryBox)
                .AllowedClass(ULibraSpawnableAsset::GetResourceClass(key.Kind))
                .AllowClear(true)
                .ObjectPath_Lambda([weakAsset, identity = key.Identity, kind = key.Kind] {
                    if (auto* package = weakAsset.Get())
                        if (auto* replacement = package->FindResourceOverride(identity, kind))
                            return replacement->GetPathName();
                    return FString{};
                })
                .OnObjectChanged_Lambda([weakAsset, identity = key.Identity, kind = key.Kind](const FAssetData& selected) {
                    auto* package = weakAsset.Get();
                    if (!package) return;
                    auto* replacement = selected.IsValid() ? selected.GetAsset() : nullptr;
                    if (selected.IsValid() && !replacement)
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("AssetMissing", "Could not load the selected asset. The previous override was kept."));
                        return;
                    }
                    auto transaction = FScopedTransaction(LOCTEXT("SetResource", "Change LIBERA FX resource override"));
                    auto detail = FString{};
                    if (!package->SetResourceOverride(identity, kind, replacement, detail))
                    {
                        transaction.Cancel();
                        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(detail));
                    }
                })
            ];
    }
    for (const auto& entry : asset->GetResourceOverrides())
    {
        if (keys.ContainsByPredicate([&](const auto& key) {
            return key.Kind == entry.Kind && key.Identity.Equals(entry.Identity, ESearchCase::CaseSensitive);
        })) continue;
        auto label = FText::Format(LOCTEXT("UnlistedKey", "Not in resource list: {0}: {1} → {2}"),
            KindLabel(entry.Kind), FText::FromString(entry.Identity),
            FText::FromString(GetPathNameSafe(entry.Asset.Get())));
        category.AddCustomRow(label)
            .NameContent()[SNew(STextBlock).Text(label).ToolTipText(label).AutoWrapText(true)]
            .ValueContent()[
                SNew(SButton).Text(LOCTEXT("ClearOverride", "Clear override"))
                .OnClicked_Lambda([weakAsset, utilities, identity = entry.Identity, kind = entry.Kind] {
                    if (auto* package = weakAsset.Get())
                    {
                        auto transaction = FScopedTransaction(LOCTEXT("RemoveResource", "Clear LIBERA FX resource override"));
                        auto detail = FString{};
                        if (!package->SetResourceOverride(identity, kind, nullptr, detail)) transaction.Cancel();
                    }
                    if (auto pinned = utilities.Pin()) pinned->RequestForceRefresh();
                    return FReply::Handled();
                })
            ];
    }
}
}

auto FLibraSpawnableAssetDetails::MakeInstance() -> TSharedRef<IDetailCustomization>
{
    return MakeShared<FLibraSpawnableAssetDetails>();
}

void FLibraSpawnableAssetDetails::CustomizeDetails(IDetailLayoutBuilder& detailBuilder)
{
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    detailBuilder.GetObjectsBeingCustomized(objects);
    const auto utilities = TWeakPtr<IPropertyUtilities>(detailBuilder.GetPropertyUtilities());
    const auto single = objects.Num() == 1 ? objects[0] : TWeakObjectPtr<UObject>{};
    LibraSourceProject::AddDetails(detailBuilder, single);
    auto* selectedAsset = Cast<ULibraSpawnableAsset>(single.Get());
    const auto directCpu = selectedAsset && selectedAsset->GetPrivateRibbonAuthority() &&
        selectedAsset->GetPrivateRibbonContract() == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    if (!selectedAsset || (!selectedAsset->IsPrivateRibbonColorPreviewOnly() && !directCpu))
    {
        AddResourceDetails(detailBuilder, selectedAsset, utilities);
    }
    // Experimental LFRD 18/19 effect: the same owner approval registers every
    // CPU entry of the effect at once (LibraCpuRibbonOwnerApproval).
    const auto effectCpu = selectedAsset && selectedAsset->IsPrivateCpuRibbonEffect() &&
        selectedAsset->GetPrivateRibbonContract() == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    auto& category = detailBuilder.EditCategory("LibraPackage",
        LOCTEXT("PackageCategory", "LIBERA FX Package"), ECategoryPriority::Important);
    if (selectedAsset && selectedAsset->IsPrivateRibbonColorPreviewOnly())
    {
        category.AddCustomRow(LOCTEXT("ColorPreviewSearch", "PIE color-only diagnostic"))
            .WholeRowContent()
            [
                SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("ColorPreviewNotice",
                    "Experimental PIE vertex-color diagnostic only. This does not display the authored material or textures and is not a shipping asset."))
            ];
    }
    else if (directCpu || effectCpu)
    {
        category.AddCustomRow(LOCTEXT("CpuDirectSearch", "CPU Ribbon direct material experimental"))
            .WholeRowContent()
            [
                SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("CpuDirectNotice",
                    "Experimental CPU Ribbon authored-material delivery: immutable cooked host only, not Editor/PIE. "
                    "A separate project owner must approve this exact artifact, material and host lifetime. "
                    "Import and approval do not prove a rendered result. Reimport needs fresh artifact approval."))
            ];
        if (effectCpu)
        {
            category.AddCustomRow(LOCTEXT("CpuEffectSearch", "Multi-system CPU Ribbon effect approval"))
                .WholeRowContent()
                [
                    SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("CpuEffectNotice",
                        "Multi-system effect: registration approves every CPU Ribbon system of this effect together "
                        "(one digest, every mapped material) and replaces earlier approvals of this asset. "
                        "GPU Ribbon systems of a mixed effect use their own GPU Ribbon sources. Experimental; unbuilt and unverified. / "
                        "複数システムeffect: 登録はこのeffectの全CPU Ribbonシステムを同時に承認し（同一digest・全マッピング済み素材）、"
                        "このアセットの以前の承認を置き換えます。混在effectのGPU RibbonシステムはGPU Ribbonソース側で扱います。実験的・未ビルド・未検証。"))
                ];
        }
        const auto input = MakeShared<FCpuOwnerApprovalInput>();
        category.AddCustomRow(LOCTEXT("CpuOwnerProjectSearch", "CPU Ribbon owner project authority"))
            .NameContent()[SNew(STextBlock).Text(LOCTEXT("CpuOwnerProject", "Owner project authority"))]
            .ValueContent()
            [
                SNew(SObjectPropertyEntryBox)
                .AllowedClass(ULibraRibbonProjectAuthority::StaticClass())
                .AllowClear(true)
                .ObjectPath_Lambda([input] { return input->Project.IsValid() ? input->Project->GetPathName() : FString{}; })
                .OnObjectChanged_Lambda([input](const FAssetData& selected)
                {
                    input->Project = selected.IsValid() ? Cast<ULibraRibbonProjectAuthority>(selected.GetAsset()) : nullptr;
                })
            ];
        category.AddCustomRow(LOCTEXT("CpuOwnerTrustedSearch", "Independently trusted CPU Ribbon package"))
            .NameContent()[SNew(STextBlock).Text(LOCTEXT("CpuOwnerTrusted", "Owner-trusted .lfxp"))]
            .ValueContent().MinDesiredWidth(300)
            [
                SNew(SButton)
                .Text_Lambda([input]
                {
                    return input->TrustedFile.IsEmpty()
                        ? LOCTEXT("CpuOwnerChooseTrusted", "Select separately trusted .lfxp...")
                        : FText::FromString(FPaths::GetCleanFilename(input->TrustedFile));
                })
                .ToolTipText(LOCTEXT("CpuOwnerChooseTrustedTip",
                    "Choose the owner's separately trusted release/build file, not the imported source or companion. Byte equality does not prove provenance."))
                .OnClicked_Lambda([input]
                {
                    auto* desktop = FDesktopPlatformModule::Get();
                    if (!desktop || !FSlateApplication::IsInitialized())
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuOwnerNoDialog", "File selection is unavailable."));
                        return FReply::Handled();
                    }
                    auto paths = TArray<FString>{};
                    if (desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
                        TEXT("Select separately trusted CPU Ribbon .lfxp"), FPaths::ProjectDir(), TEXT(""),
                        TEXT("LIBERA FX package (*.lfxp)|*.lfxp"), EFileDialogFlags::None, paths) && paths.Num() == 1)
                    {
                        input->TrustedFile = paths[0];
                    }
                    return FReply::Handled();
                })
            ];
        category.AddCustomRow(LOCTEXT("CpuOwnerApproveSearch", "Register independent CPU Ribbon approval"))
            .WholeRowContent()
            [
                SNew(SButton)
                .Text(LOCTEXT("CpuOwnerApprove", "Register owner-trusted CPU Ribbon artifact..."))
                .ToolTipText(LOCTEXT("CpuOwnerApproveTip",
                    "The owner must independently trust the selected build/release file. Byte equality is not provenance. Does not approve cooked host lifetime."))
                .OnClicked_Lambda([single, input]
                {
                    auto* source = Cast<ULibraSpawnableAsset>(single.Get());
                    auto* project = input->Project.Get();
                    if (!IsValid(source) || !IsValid(project))
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuOwnerMissing", "Select one CPU material asset and its separate project authority."));
                        return FReply::Handled();
                    }
                    const auto confirmed = FMessageDialog::Open(EAppMsgType::YesNo, LOCTEXT("CpuOwnerConfirm",
                        "Register this artifact and its existing material authority with the selected project authority?\n\n"
                        "The owner must independently trust the selected build/release file. Its bytes will be compared with the imported asset; equality is not provenance. "
                        "An imported source or its companion is not independent evidence. "
                        "This does not approve the immutable cooked host. Changing the project authority revokes existing CPU/GPU scopes that depend on it. "
                        "Editor/PIE material rendering and normal translucent sorting are not supported; UE 5.8/DX12 remains unverified."));
                    if (confirmed != EAppReturnType::Yes)
                    {
                        return FReply::Handled();
                    }
                    source = Cast<ULibraSpawnableAsset>(single.Get());
                    project = input->Project.Get();
                    auto error = FString{};
                    if (!IsValid(source) || !IsValid(project) ||
                        !LibraCpuRibbonOwnerApproval::RegisterTrustedFile(*source, *project, input->TrustedFile, error))
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error.IsEmpty()
                            ? TEXT("Source or project authority is no longer available.") : error));
                        return FReply::Handled();
                    }
                    FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuOwnerRegistered",
                        "Owner approval recorded. Save the project authority. The owner must separately approve immutable cooked host lifetime; no PIE material preview or pixel result is implied."));
                    return FReply::Handled();
                })
            ];
    }
    category.AddCustomRow(LOCTEXT("ReimportSearch", "Reimport from source"))
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("ReimportLabel", "Reimport from source"))
            .ToolTipText(LOCTEXT("ReimportTooltip",
                "Update the embedded package from its source .lfxp file. "
                "If the source has moved, select its new location. "
                "A failed import leaves the existing package unchanged. Save the asset afterwards."))
            .IsEnabled_Lambda([objects] {
                for (const auto& object : objects)
                    if (Cast<ULibraSpawnableAsset>(object.Get())) return true;
                return false;
            })
            .OnClicked_Lambda([objects, utilities] {
                for (const auto& object : objects)
                    if (auto* asset = Cast<ULibraSpawnableAsset>(object.Get()))
                        FReimportManager::Instance()->Reimport(asset, true, true);
                if (auto pinned = utilities.Pin()) pinned->RequestForceRefresh();
                return FReply::Handled();
            })
        ];
}

#undef LOCTEXT_NAMESPACE
