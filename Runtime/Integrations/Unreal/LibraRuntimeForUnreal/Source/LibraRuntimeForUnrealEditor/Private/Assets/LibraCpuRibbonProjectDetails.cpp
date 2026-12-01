#include "LibraCpuRibbonProjectDetails.h"

#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraRibbonProjectAuthority.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Misc/MessageDialog.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LibraCpuRibbonProjectDetails"

bool LibraCpuRibbonOwnerApproval::InitializeEmptyProject(ULibraRibbonProjectAuthority& project, FString& error)
{
    check(IsInGameThread());
    if (!IsValid(&project) || project.HasAnyFlags(RF_ClassDefaultObject) ||
        (GEditor && GEditor->PlayWorld) || project.ProjectId.IsValid() ||
        !project.Materials.IsEmpty() || !project.CpuDirectArtifacts.IsEmpty() ||
        project.bCpuDirectImmutableCookedHostApproved)
    {
        error = TEXT("Only a new empty project authority can be initialized outside PIE. Existing approvals are not overwritten.");
        return false;
    }
    auto ready = FGuid{};
    if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error))
    {
        return false;
    }
    auto transaction = FScopedTransaction(LOCTEXT("ProjectTransaction", "Initialize Ribbon project identity"));
    project.PreEditChange(nullptr);
    project.SetFlags(RF_Transactional);
    project.Modify();
    project.ProjectId = ready;
    project.PostEditChange();
    project.MarkPackageDirty();
    return true;
}

TSharedRef<IDetailCustomization> FLibraCpuRibbonProjectDetails::MakeInstance()
{
    return MakeShared<FLibraCpuRibbonProjectDetails>();
}

void FLibraCpuRibbonProjectDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    auto selected = TWeakObjectPtr<ULibraRibbonProjectAuthority>{};
    if (objects.Num() == 1)
    {
        selected = Cast<ULibraRibbonProjectAuthority>(objects[0].Get());
    }
    auto& category = builder.EditCategory("LibraCpuRibbonProjectSetup",
        LOCTEXT("Category", "Experimental CPU Ribbon project setup"), ECategoryPriority::Important);
    category.AddCustomRow(LOCTEXT("ProjectHelpSearch", "Ribbon project identity"))
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("ProjectHelp",
                "A new empty authority can use the registered ready Unreal project identity without retyping it. "
                "This grants no material, artifact, GPU or immutable-cooked-host approval. "
                "The project owner must independently review those separately."))
        ];
    category.AddCustomRow(LOCTEXT("ProjectInitSearch", "Use registered project identity"))
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("ProjectInit", "Initialize empty authority from registered project"))
            .IsEnabled_Lambda([selected] { return selected.IsValid(); })
            .OnClicked_Lambda([selected]
            {
                auto* project = selected.Get();
                auto error = FString{};
                if (!project || !LibraCpuRibbonOwnerApproval::InitializeEmptyProject(*project, error))
                {
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error.IsEmpty()
                        ? TEXT("Project authority is no longer available.") : error));
                }
                else
                {
                    FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("ProjectReady",
                        "Project identity initialized. Save this asset. No material, artifact or cooked-host approval was granted."));
                }
                return FReply::Handled();
            })
        ];
}

#undef LOCTEXT_NAMESPACE
