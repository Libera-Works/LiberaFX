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
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LibraCpuRibbonMaterialDetails"

bool LibraCpuRibbonMaterialSetup::PrepareMapping(ULibraRibbonMaterialAuthority& authority,
    const FString& filename, FString& error)
{
    check(IsInGameThread());
    if (!IsValid(&authority) || authority.HasAnyFlags(RF_ClassDefaultObject) ||
        (GEditor && GEditor->PlayWorld) || authority.ProjectId.IsValid() ||
        authority.MaterialResourceId.IsValid() || !authority.ObjectPath.IsNull() ||
        authority.Material || authority.Contract != ELibraRibbonMaterialContract::None)
    {
        error = TEXT("Use a new empty material authority outside PIE. Existing mappings and approvals are never overwritten.");
        return false;
    }
    auto file = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*filename));
    const auto size = file ? file->TotalSize() : 0;
    auto bytes = TArray<uint8>{};
    auto delivery = FLibraCpuRibbonImport{};
    if (!FPaths::GetExtension(filename).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase) ||
        size <= 0 || size > ULibraSpawnableAsset::MaximumPackageBytes)
    {
        error = TEXT("The CPU direct .lfxp is missing or exceeds the package size limit.");
        return false;
    }
    bytes.SetNumUninitialized(static_cast<int32>(size));
    file->Serialize(bytes.GetData(), size);
    if (file->IsError() || file->TotalSize() != size ||
        !FLibraCpuRibbonImport::InspectDirectMaterialCandidate(filename, bytes, delivery, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Cannot inspect the CPU direct .lfxp and its companion.");
        }
        return false;
    }
    if (!FPackageName::IsValidObjectPath(delivery.Binding))
    {
        error = TEXT("The delivery material binding is not an Unreal object path.");
        return false;
    }
    auto* material = LoadObject<UMaterial>(nullptr, *delivery.Binding, nullptr, LOAD_NoWarn);
    if (!IsValid(material) || material->GetPathName() != delivery.Binding)
    {
        error = TEXT("The exact bound base UMaterial could not be loaded. Material instances and substitutes are unsupported.");
        return false;
    }
    auto* candidate = NewObject<ULibraRibbonMaterialAuthority>(GetTransientPackage());
    candidate->ProjectId = delivery.ProjectId;
    candidate->MaterialResourceId = delivery.ResourceId;
    candidate->ObjectPath = FSoftObjectPath(material);
    candidate->Material = material;
    candidate->Contract = ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
    if (!candidate->Validate(error))
    {
        return false;
    }
    if (!IsValid(&authority) || (GEditor && GEditor->PlayWorld) || authority.ProjectId.IsValid() ||
        authority.MaterialResourceId.IsValid() || !authority.ObjectPath.IsNull() ||
        authority.Material || authority.Contract != ELibraRibbonMaterialContract::None)
    {
        error = TEXT("The authority or Editor state changed during inspection; no mapping was written.");
        return false;
    }
    auto transaction = FScopedTransaction(LOCTEXT("PrepareMappingTransaction", "Prepare CPU Ribbon material mapping"));
    authority.PreEditChange(nullptr);
    authority.SetFlags(RF_Transactional);
    authority.Modify();
    authority.ProjectId = delivery.ProjectId;
    authority.MaterialResourceId = delivery.ResourceId;
    authority.ObjectPath = FSoftObjectPath(material);
    authority.Material = material;
    // Leave None: the owner must review and explicitly select the CPU contract.
    authority.PostEditChange();
    authority.MarkPackageDirty();
    return true;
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
                "For a new empty authority, inspect the exported CPU material pair to prepare the project, resource and exact base material mapping. "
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
}

#undef LOCTEXT_NAMESPACE
