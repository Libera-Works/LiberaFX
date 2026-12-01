#include "LibraGpuRibbonComponentDetails.h"
#include "LibraGpuRibbonDiagnosticFactory.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "Components/LibraGpuRibbonComponent.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/World.h"

TSharedRef<IDetailCustomization> FLibraGpuRibbonComponentDetails::MakeInstance()
{
    return MakeShared<FLibraGpuRibbonComponentDetails>();
}

void FLibraGpuRibbonComponentDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    builder.HideProperty(GET_MEMBER_NAME_CHECKED(ULibraGpuRibbonComponent, PreviewSource));
    builder.HideProperty(GET_MEMBER_NAME_CHECKED(ULibraGpuRibbonComponent, PreviewOwner));
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    auto& category = builder.EditCategory(TEXT("Limited PIE Preview"));
    if (objects.Num() != 1 || !Cast<ULibraGpuRibbonComponent>(objects[0].Get()))
    {
        category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "SingleDiagnostic", "GPU diagnostic"))
            .WholeRowContent()[SNew(STextBlock).AutoWrapText(true).Text(
                NSLOCTEXT("LibraGpuRibbon", "SelectOneDiagnostic", "Select one GPU Ribbon component for diagnostic controls."))];
        return;
    }
    const auto weak = TWeakObjectPtr<ULibraGpuRibbonComponent>(Cast<ULibraGpuRibbonComponent>(objects[0].Get()));
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "DiagnosticStatus", "Diagnostic status"))
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text_Lambda([weak]()
            {
                const auto component = weak.Get();
                return FText::FromString(component ? component->GetPreviewStatus() : TEXT("Component unavailable."));
            })
        ];
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "DiagnosticPlaySearch", "Play diagnostic"))
        .WholeRowContent()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "DiagnosticPlay", "Play / restart PIE vertex-color diagnostic"))
            .ToolTipText(NSLOCTEXT("LibraGpuRibbon", "DiagnosticPlayTip",
                "Select the component in the PIE world, choose an imported diagnostic, enable limited preview and accept host restrictions. Actor must be visible at identity transform. Not artist material."))
            .IsEnabled_Lambda([weak]()
            {
                const auto component = weak.Get();
                return component && component->GetWorld() && component->GetWorld()->WorldType == EWorldType::PIE &&
                    component->bEnableLimitedPIEPreview && component->bAcceptRestrictedDiagnosticHost && IsValid(component->Diagnostic);
            })
            .OnClicked_Lambda([weak]()
            {
                if (const auto component = weak.Get())
                {
                    auto error = FString{};
                    if (!component->StartDiagnosticPreview(error))
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error));
                    }
                }
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "DiagnosticStopSearch", "Stop diagnostic"))
        .WholeRowContent()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "DiagnosticStop", "Stop PIE vertex-color diagnostic"))
            .OnClicked_Lambda([weak]()
            {
                if (const auto component = weak.Get())
                {
                    component->StopApprovedRibbon();
                }
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "DiagnosticReimportSearch", "Reimport diagnostic"))
        .WholeRowContent()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "DiagnosticReimport", "Reimport diagnostic .lfxp from file..."))
            .ToolTipText(NSLOCTEXT("LibraGpuRibbon", "DiagnosticReimportTip",
                "Stops this diagnostic and invalidates every play using its source. Failed validation keeps saved bytes/path, never resumes playback. Successful reimport also requires explicit Play."))
            .IsEnabled_Lambda([weak]() { return weak.IsValid() && IsValid(weak->Diagnostic); })
            .OnClicked_Lambda([weak]()
            {
                const auto component = weak.Get();
                const auto selected = component ? TWeakObjectPtr<ULibraGpuRibbonDiagnosticAsset>(component->Diagnostic.Get()) :
                    TWeakObjectPtr<ULibraGpuRibbonDiagnosticAsset>{};
                const auto desktop = FDesktopPlatformModule::Get();
                auto filenames = TArray<FString>{};
                if (!selected.IsValid() || !desktop || !desktop->OpenFileDialog(
                    FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
                    TEXT("Reimport GPU PIE vertex-color diagnostic"), FPaths::ProjectDir(), TEXT(""),
                    TEXT("LIBERA FX diagnostic package (*.lfxp)|*.lfxp"), EFileDialogFlags::None, filenames) ||
                    filenames.Num() != 1)
                {
                    return FReply::Handled();
                }
                // Modal dialogs pump messages. Never act on stale selection.
                if (!weak.IsValid() || !selected.IsValid() || weak->Diagnostic != selected.Get())
                {
                    FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("LibraGpuRibbon", "DiagnosticSelectionChanged",
                        "Component or diagnostic source changed; reimport cancelled."));
                    return FReply::Handled();
                }
                weak->StopApprovedRibbon();
                const auto factory = TStrongObjectPtr<ULibraGpuRibbonDiagnosticFactory>(
                    NewObject<ULibraGpuRibbonDiagnosticFactory>());
                auto error = FString{};
                if (!factory->ReimportFromFile(*selected.Get(), filenames[0], error))
                {
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error));
                }
                return FReply::Handled();
            })
        ];
}
