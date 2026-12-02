#include "LibraCpuRibbonMaterialDetails.h"

#include "LibraCpuRibbonImport.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraSpawnableAsset.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IDesktopPlatform.h"
#include "Materials/Material.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Serialization/Archive.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "LibraCpuRibbonMaterialDetails"

static bool IsEmptyAuthority(const ULibraRibbonMaterialAuthority& authority)
{
    return IsValid(&authority) && !authority.HasAnyFlags(RF_ClassDefaultObject) &&
        !(GEditor && GEditor->PlayWorld) && !authority.ProjectId.IsValid() &&
        !authority.MaterialResourceId.IsValid() && authority.ObjectPath.IsNull() &&
        !authority.Material && authority.Contract == ELibraRibbonMaterialContract::None;
}

static bool InspectCandidate(const FString& filename, bool effect, FLibraCpuRibbonImport& delivery, FString& error)
{
    auto file = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
    const auto size = file ? file->TotalSize() : 0;
    auto bytes = TArray<uint8>{};
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase) ||
        size <= 0 || size > ULibraSpawnableAsset::MaximumPackageBytes)
    {
        error = TEXT("The CPU direct .lfxp is missing or exceeds the package size limit.");
        return false;
    }
    bytes.SetNumUninitialized(static_cast<int32>(size));
    file->Serialize(bytes.GetData(), size);
    if (file->IsError() || file->TotalSize() != size ||
        !(effect ? FLibraCpuRibbonImport::InspectEffectMaterialCandidates(filename, bytes, delivery, error) :
            FLibraCpuRibbonImport::InspectDirectMaterialCandidate(filename, bytes, delivery, error)))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Cannot inspect the CPU direct .lfxp and its companion.");
        }
        return false;
    }
    return true;
}

static bool PrepareCandidate(ULibraRibbonMaterialAuthority& authority, const FGuid& projectId,
    const FGuid& resourceId, const FString& binding, FString& error,
    const TFunction<bool(FString&)>& revalidate = {})
{
    if (!IsEmptyAuthority(authority))
    {
        error = TEXT("Use a new empty material authority outside PIE. Existing mappings and approvals are never overwritten.");
        return false;
    }
    if (!FPackageName::IsValidObjectPath(binding))
    {
        error = TEXT("The delivery material binding is not an Unreal object path.");
        return false;
    }
    auto* material = LoadObject<UMaterial>(nullptr, *binding, nullptr, LOAD_NoWarn);
    if (!IsValid(material) || material->GetPathName() != binding)
    {
        error = TEXT("The exact bound base UMaterial could not be loaded. Material instances and substitutes are unsupported.");
        return false;
    }
    auto* candidate = NewObject<ULibraRibbonMaterialAuthority>(GetTransientPackage());
    candidate->ProjectId = projectId;
    candidate->MaterialResourceId = resourceId;
    candidate->ObjectPath = FSoftObjectPath(material);
    candidate->Material = material;
    candidate->Contract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    if (!candidate->Validate(error))
    {
        return false;
    }
    if (revalidate && !revalidate(error)) return false;
    if (!IsEmptyAuthority(authority))
    {
        error = TEXT("The authority or Editor state changed during inspection; no mapping was written.");
        return false;
    }
    auto transaction = FScopedTransaction(LOCTEXT("PrepareMappingTransaction", "Prepare CPU Ribbon material mapping"));
    authority.PreEditChange(nullptr);
    if (!IsEmptyAuthority(authority))
    {
        transaction.Cancel();
        error = TEXT("The authority or Editor state changed during preparation; no mapping was written.");
        return false;
    }
    authority.SetFlags(RF_Transactional);
    authority.Modify();
    authority.ProjectId = projectId;
    authority.MaterialResourceId = resourceId;
    authority.ObjectPath = FSoftObjectPath(material);
    authority.Material = material;
    // Leave None: the owner must review and explicitly select the CPU contract.
    authority.PostEditChange();
    authority.MarkPackageDirty();
    return true;
}

bool LibraCpuRibbonMaterialSetup::PrepareMapping(ULibraRibbonMaterialAuthority& authority,
    const FString& filename, FString& error)
{
    check(IsInGameThread());
    if (!IsEmptyAuthority(authority))
    {
        error = TEXT("Use a new empty material authority outside PIE. Existing mappings and approvals are never overwritten.");
        return false;
    }
    auto delivery = FLibraCpuRibbonImport{};
    return InspectCandidate(filename, false, delivery, error) &&
        PrepareCandidate(authority, delivery.ProjectId, delivery.ResourceId, delivery.Binding, error);
}

bool LibraCpuRibbonMaterialSetup::PrepareEffectMapping(ULibraRibbonMaterialAuthority& authority,
    const FString& filename, const FGuid& projectId, const FString& expectedSha256,
    const FLibraCpuRibbonImportEntry& entry, FString& error)
{
    check(IsInGameThread());
    if (!IsEmptyAuthority(authority))
    {
        error = TEXT("Use a new empty material authority outside PIE. Existing mappings and approvals are never overwritten.");
        return false;
    }
    auto delivery = FLibraCpuRibbonImport{};
    if (!InspectCandidate(filename, true, delivery, error)) return false;
    auto matches = [&entry, &projectId](const FLibraCpuRibbonImport& value)
    {
        auto count = 0;
        for (const auto& current : value.EffectEntries)
        {
            if (value.ProjectId == projectId && current.TopologyId == entry.TopologyId &&
                current.SystemId == entry.SystemId && current.RendererId == entry.RendererId &&
                current.ResourceId == entry.ResourceId && current.Binding == entry.Binding &&
                current.ScopePath == entry.ScopePath)
                ++count;
        }
        return count == 1;
    };
    if (delivery.Sha256 != expectedSha256 || !matches(delivery))
    {
        error = TEXT("The selected effect entry changed during inspection; no mapping was written.");
        return false;
    }
    return PrepareCandidate(authority, projectId, entry.ResourceId, entry.Binding, error,
        [&filename, &delivery, &matches](FString& latestError)
        {
            auto latest = FLibraCpuRibbonImport{};
            if (InspectCandidate(filename, true, latest, latestError) &&
                latest.Sha256 == delivery.Sha256 && matches(latest))
                return true;
            if (latestError.IsEmpty())
                latestError = TEXT("The effect changed during inspection; no mapping was written.");
            return false;
        });
}

TSharedRef<IDetailCustomization> FLibraCpuRibbonMaterialDetails::MakeInstance()
{
    return MakeShared<FLibraCpuRibbonMaterialDetails>();
}

void FLibraCpuRibbonMaterialDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    auto selected = TWeakObjectPtr<ULibraRibbonMaterialAuthority>{};
    if (objects.Num() == 1)
    {
        selected = Cast<ULibraRibbonMaterialAuthority>(objects[0].Get());
    }
    auto& category = builder.EditCategory("LibraCpuRibbonMaterialSetup",
        LOCTEXT("Category", "Experimental CPU Ribbon material setup"), ECategoryPriority::Important);
    category.AddCustomRow(LOCTEXT("HelpSearch", "CPU Ribbon material setup"))
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("Help",
                "For a new empty authority, inspect the exported CPU material pair or select an entry from an effect to prepare the project, resource and exact base material mapping. "
                "This does not approve the material. The project owner must review its graph and dependencies and explicitly select the CPU direct contract. "
                "Cooked host only; Editor/PIE uses a separate color-only diagnostic. Standard translucent sorting is not supported. UE 5.8/DX12 is unverified."))
        ];
    category.AddCustomRow(LOCTEXT("PrepareSearch", "Prepare mapping from CPU Ribbon export"))
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("Prepare", "Prepare unapproved mapping from CPU Ribbon .lfxp..."))
            .IsEnabled_Lambda([selected] { return selected.IsValid(); })
            .OnClicked_Lambda([selected]
            {
                auto* desktop = FDesktopPlatformModule::Get();
                if (!desktop || !FSlateApplication::IsInitialized())
                {
                    FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NoDialog", "File selection is unavailable."));
                    return FReply::Handled();
                }
                auto paths = TArray<FString>{};
                if (!desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
                    TEXT("Select experimental CPU Ribbon material export"), FPaths::ProjectDir(), TEXT(""),
                    TEXT("LIBERA FX package (*.lfxp)|*.lfxp"), EFileDialogFlags::None, paths) || paths.Num() != 1)
                {
                    return FReply::Handled();
                }
                auto* authority = selected.Get();
                auto error = FString{};
                if (!authority || !LibraCpuRibbonMaterialSetup::PrepareMapping(*authority, paths[0], error))
                {
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error.IsEmpty()
                        ? TEXT("The selected authority is no longer available.") : error));
                    return FReply::Handled();
                }
                FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("Prepared",
                    "Mapping prepared but NOT approved. Review the selected material and dependencies, explicitly choose the CPU direct contract if acceptable, then save this authority before importing the .lfxp."));
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(LOCTEXT("PrepareEffectSearch", "Prepare mapping from CPU Ribbon effect"))
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("PrepareEffect", "Prepare unapproved mapping from CPU Ribbon effect..."))
            .IsEnabled_Lambda([selected] { return selected.IsValid(); })
            .OnClicked_Lambda([selected]
            {
                auto* desktop = FDesktopPlatformModule::Get();
                if (!desktop || !FSlateApplication::IsInitialized())
                {
                    FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("EffectNoDialog", "File selection is unavailable."));
                    return FReply::Handled();
                }
                auto paths = TArray<FString>{};
                if (!desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
                    TEXT("Select experimental CPU Ribbon effect"), FPaths::ProjectDir(), TEXT(""),
                    TEXT("LIBERA FX package (*.lfxp)|*.lfxp"), EFileDialogFlags::None, paths) || paths.Num() != 1)
                    return FReply::Handled();
                auto delivery = FLibraCpuRibbonImport{};
                auto error = FString{};
                if (!selected.IsValid() || !InspectCandidate(paths[0], true, delivery, error))
                {
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error.IsEmpty()
                        ? TEXT("The selected authority is no longer available.") : error));
                    return FReply::Handled();
                }
                auto window = SNew(SWindow)
                    .Title(LOCTEXT("SelectEffectEntry", "Select CPU Ribbon effect material"))
                    .ClientSize(FVector2D(720, 440))
                    .SupportsMaximize(false).SupportsMinimize(false);
                auto list = SNew(SVerticalBox);
                list->AddSlot().AutoHeight().Padding(8)
                    [
                        SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("EffectSelectHelp",
                            "Choose one Ribbon entry for this empty authority. Repeat for each distinct material resource ID. "
                            "This only prepares the mapping; it does not approve any material or artifact."))
                    ];
                for (const auto& entry : delivery.EffectEntries)
                {
                    auto scope = FString{};
                    for (const auto& id : entry.ScopePath)
                    {
                        if (!scope.IsEmpty()) scope += TEXT(" / ");
                        scope += id.ToString();
                    }
                    const auto scopeText = scope.IsEmpty() ? LOCTEXT("RootScope", "Root") : FText::FromString(scope);
                    const auto label = FText::Format(LOCTEXT("EffectEntryLabel",
                        "Scope {0}\nTopology {1}\nSystem {2}  |  Renderer {3}\nResource {4}\n{5}"),
                        scopeText, FText::FromString(entry.TopologyId.ToString()),
                        FText::FromString(entry.SystemId.ToString()), FText::FromString(entry.RendererId.ToString()),
                        FText::FromString(entry.ResourceId.ToString()), FText::FromString(entry.Binding));
                    list->AddSlot().AutoHeight().Padding(8, 3)
                        [
                            SNew(SButton)
                            .OnClicked_Lambda([selected, entry, projectId = delivery.ProjectId,
                                sha256 = delivery.Sha256, filename = paths[0], weakWindow = TWeakPtr<SWindow>(window)]
                            {
                                auto* authority = selected.Get();
                                auto error = FString{};
                                if (!authority || !LibraCpuRibbonMaterialSetup::PrepareEffectMapping(
                                    *authority, filename, projectId, sha256, entry, error))
                                {
                                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error.IsEmpty()
                                        ? TEXT("The selected authority is no longer available.") : error));
                                    return FReply::Handled();
                                }
                                if (auto window = weakWindow.Pin()) window->RequestDestroyWindow();
                                FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("EffectPrepared",
                                    "Mapping prepared but NOT approved. Review the material and dependencies, explicitly choose the CPU direct contract if acceptable, then save this authority. Repeat for each distinct Ribbon material resource ID."));
                                return FReply::Handled();
                            })
                            [
                                SNew(STextBlock).AutoWrapText(true).Text(label)
                            ]
                        ];
                }
                window->SetContent(SNew(SScrollBox) + SScrollBox::Slot()[list]);
                FSlateApplication::Get().AddModalWindow(window, FSlateApplication::Get().GetActiveTopLevelWindow());
                return FReply::Handled();
            })
        ];
}

#undef LOCTEXT_NAMESPACE
