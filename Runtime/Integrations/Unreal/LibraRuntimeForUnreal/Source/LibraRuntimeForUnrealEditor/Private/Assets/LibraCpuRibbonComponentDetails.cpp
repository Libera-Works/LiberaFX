#include "LibraCpuRibbonComponentDetails.h"
#include "LibraCpuRibbonPreviewFactory.h"
#include "LibraEffectComponent.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EditorReimportHandler.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"

#define LOCTEXT_NAMESPACE "LibraCpuRibbonComponentDetails"

bool LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(ULibraEffectComponent* component, FString& error)
{
    if (!IsValid(component) || !component->IsRegistered() || !component->GetWorld() ||
        component->GetWorld()->WorldType != EWorldType::PIE)
    {
        error = TEXT("Select one registered Libra Effect component in the running PIE world. In PIE, eject and select the PIE actor and its component; an editor-world component or Blueprint template is not the playback instance.");
        return false;
    }
    if (!IsValid(component->Package) || !component->Package->IsPrivateRibbonColorPreviewOnly() ||
        component->GpuEffect)
    {
        error = TEXT("Assign a diagnostic preview-only package and no GPU effect to this PIE component.");
        return false;
    }
    return true;
}

namespace
{
void ShowDiagnosticError(const FString& message)
{
    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(message));
}
}

TSharedRef<IDetailCustomization> FLibraCpuRibbonComponentDetails::MakeInstance()
{
    return MakeShared<FLibraCpuRibbonComponentDetails>();
}

void FLibraCpuRibbonComponentDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    auto selected = TWeakObjectPtr<ULibraEffectComponent>{};
    if (objects.Num() == 1)
    {
        selected = Cast<ULibraEffectComponent>(objects[0].Get());
    }
    const auto visibility = TAttribute<EVisibility>::CreateLambda([selected]
    {
        const auto* component = selected.Get();
        return IsValid(component) && IsValid(component->Package) && component->Package->IsPrivateRibbonColorPreviewOnly()
            ? EVisibility::Visible : EVisibility::Collapsed;
    });
    const auto directVisibility = TAttribute<EVisibility>::CreateLambda([selected]
    {
        const auto* component = selected.Get();
        return IsValid(component) && IsValid(component->Package) && component->Package->GetPrivateRibbonAuthority() &&
            component->Package->GetPrivateRibbonContract() == ELiberaRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1
            ? EVisibility::Visible : EVisibility::Collapsed;
    });
    auto& category = builder.EditCategory("Libra Runtime|Private Ribbon",
        LOCTEXT("RibbonCategory", "Experimental CPU Ribbon"), ECategoryPriority::Important);
    category.AddCustomRow(LOCTEXT("DirectMaterialSearch", "CPU Ribbon cooked material"))
        .Visibility(directVisibility)
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("DirectMaterialHelp",
                "Assign the independently configured project authority below. The package already references its approved material; a duplicate component binding is not needed. "
                "Play/restart and Stop use this same Libra Effect Component in the immutable cooked host. "
                "PIE is diagnostic color only; standard translucent sorting is unsupported. UE 5.8/DX12 and actual pixels remain unverified."))
        ];
    category.AddCustomRow(LOCTEXT("DiagnosticStatusSearch", "PIE color-only diagnostic status"))
        .Visibility(visibility)
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text_Lambda([selected]
            {
                auto* component = selected.Get();
                auto error = FString{};
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error))
                {
                    return FText::FromString(error);
                }
                if (!component->bExperimentalCpuRibbonColorPreview)
                {
                    return LOCTEXT("EnablePreview", "Enable Experimental PIE Color-Only Ribbon Preview on this PIE component. This diagnostic never displays the authored material or textures.");
                }
                auto status = component->bIsPlaying
                    ? FString(TEXT("Diagnostic play requested; shader and visible pixels are not confirmed."))
                    : FString(TEXT("Diagnostic stopped, paused, or failed. Play explicitly after reimport."));
                status += FString::Printf(TEXT(" Last result: %s."),
                    *StaticEnum<ELibraRuntimeResult>()->GetNameStringByValue(static_cast<int64>(component->LastResult)));
                if (!component->LastError.IsEmpty())
                {
                    status += TEXT(" Detail: ") + component->LastError;
                }
                return FText::FromString(status);
            })
        ];
    category.AddCustomRow(LOCTEXT("DiagnosticPlaySearch", "Play PIE diagnostic"))
        .Visibility(visibility)
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("DiagnosticPlay", "Play / restart PIE vertex-color diagnostic"))
            .ToolTipText(LOCTEXT("DiagnosticPlayTip", "Only the selected PIE instance; no artist material, textures or shipping playback."))
            .OnClicked_Lambda([selected]
            {
                auto* component = selected.Get();
                auto error = FString{};
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error))
                {
                    ShowDiagnosticError(error);
                }
                else
                {
                    const auto source = TWeakObjectPtr<ULibraSpawnableAsset>(component->Package.Get());
                    component->Stop();
                    component = selected.Get();
                    if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error) ||
                        component->Package != source.Get() || component->LastResult != ELibraRuntimeResult::Ok)
                    {
                        ShowDiagnosticError(TEXT("Could not stop the old PIE diagnostic; no restart was attempted."));
                        return FReply::Handled();
                    }
                    if (!component->bExperimentalCpuRibbonColorPreview)
                    {
                        component->LastResult = ELibraRuntimeResult::NotReady;
                        component->LastError = TEXT("Enable Experimental PIE Color-Only Ribbon Preview first.");
                        ShowDiagnosticError(component->LastError);
                        return FReply::Handled();
                    }
                    auto projectId = FGuid{};
                    if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(projectId, error) ||
                        !IsValid(component->PrivateRibbonProjectAuthority) ||
                        component->PrivateRibbonProjectAuthority->ProjectId != projectId)
                    {
                        component->LastResult = ELibraRuntimeResult::NotReady;
                        component->LastError = error.IsEmpty()
                            ? TEXT("Set the registered project identity on this PIE component before starting the diagnostic.")
                            : error;
                        ShowDiagnosticError(component->LastError);
                        return FReply::Handled();
                    }
                    const auto result = component->Play(true);
                    component = selected.Get();
                    if (result != ELibraRuntimeResult::Ok)
                    {
                        ShowDiagnosticError(!IsValid(component) || component->LastError.IsEmpty()
                            ? TEXT("Diagnostic playback could not start; inspect Last Result.") : component->LastError);
                    }
                }
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(LOCTEXT("DiagnosticProjectSearch", "Use registered project identity"))
        .Visibility(visibility)
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("DiagnosticProject", "Use registered project identity for this PIE instance"))
            .ToolTipText(LOCTEXT("DiagnosticProjectTip", "Creates a transient project-ID holder for this PIE instance only. It does not approve any material or cooked playback. Existing diagnostic playback stops first."))
            .OnClicked_Lambda([selected]
            {
                auto* component = selected.Get();
                auto error = FString{};
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error))
                {
                    ShowDiagnosticError(error);
                    return FReply::Handled();
                }
                auto projectId = FGuid{};
                if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(projectId, error))
                {
                    ShowDiagnosticError(error);
                    return FReply::Handled();
                }
                auto package = liberafx::SpawnablePackage{};
                auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
                if (!component->Package->LoadPrivateCpuRibbonColorPreview(projectId, package, descriptor, error))
                {
                    ShowDiagnosticError(error);
                    return FReply::Handled();
                }
                const auto source = TWeakObjectPtr<ULibraSpawnableAsset>(component->Package.Get());
                component->Stop();
                component = selected.Get();
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error) || component->Package != source.Get() ||
                    component->LastResult != ELibraRuntimeResult::Ok)
                {
                    ShowDiagnosticError(TEXT("Could not stop the selected PIE diagnostic; project identity was not changed."));
                    return FReply::Handled();
                }
                auto* project = NewObject<ULibraRibbonProjectAuthority>(component, NAME_None, RF_Transient);
                project->ProjectId = projectId;
                component->PrivateRibbonProjectAuthority = project;
                component->LastError.Reset();
                FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("DiagnosticProjectReady",
                    "The registered project ID is set only on this PIE instance. No material or cooked playback is approved. Play explicitly."));
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(LOCTEXT("DiagnosticStopSearch", "Stop PIE diagnostic"))
        .Visibility(visibility)
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("DiagnosticStop", "Stop PIE vertex-color diagnostic"))
            .OnClicked_Lambda([selected]
            {
                auto* component = selected.Get();
                auto error = FString{};
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error))
                {
                    ShowDiagnosticError(error);
                }
                else
                {
                    component->Stop();
                    component = selected.Get();
                    if (!IsValid(component) || component->LastResult != ELibraRuntimeResult::Ok)
                    {
                        ShowDiagnosticError(!IsValid(component) || component->LastError.IsEmpty()
                            ? TEXT("Diagnostic stop failed; inspect Last Result.") : component->LastError);
                    }
                }
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(LOCTEXT("DiagnosticReimportSearch", "Reimport PIE diagnostic"))
        .Visibility(visibility)
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("DiagnosticReimport", "Reimport diagnostic .lfxp from file..."))
            .ToolTipText(LOCTEXT("DiagnosticReimportTip", "Stops this PIE diagnostic and invalidates other plays using this source. An invalid pair keeps the old asset bytes and source path; it does not resume playback."))
            .OnClicked_Lambda([selected]
            {
                auto* component = selected.Get();
                auto error = FString{};
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error))
                {
                    ShowDiagnosticError(error);
                    return FReply::Handled();
                }
                auto* desktop = FDesktopPlatformModule::Get();
                if (!desktop || !FSlateApplication::IsInitialized())
                {
                    ShowDiagnosticError(TEXT("The diagnostic file dialog is unavailable."));
                    return FReply::Handled();
                }
                auto source = TWeakObjectPtr<ULibraSpawnableAsset>(component->Package.Get());
                auto filenames = TArray<FString>{};
                if (!desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
                    TEXT("Select updated CPU Ribbon PIE color-only diagnostic"), FPaths::ProjectDir(), TEXT(""),
                    TEXT("LIBERA FX package (*.lfxp)|*.lfxp"), EFileDialogFlags::None, filenames) ||
                    filenames.Num() != 1)
                {
                    return FReply::Handled();
                }
                component = selected.Get();
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error) || component->Package != source.Get())
                {
                    ShowDiagnosticError(TEXT("The selected PIE component or diagnostic source changed; reimport was cancelled."));
                    return FReply::Handled();
                }
                component->Stop();
                component = selected.Get();
                if (!LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error) || component->Package != source.Get() ||
                    component->LastResult != ELibraRuntimeResult::Ok)
                {
                    ShowDiagnosticError(TEXT("Could not stop the PIE diagnostic; no reimport was attempted."));
                    return FReply::Handled();
                }
                auto* factory = GetMutableDefault<ULibraCpuRibbonPreviewFactory>();
                const auto imported = FReimportManager::Instance()->Reimport(source.Get(), false, true, filenames[0], factory);
                component = selected.Get();
                if (!imported)
                {
                    if (IsValid(component))
                    {
                        component->LastResult = ELibraRuntimeResult::InvalidBinary;
                        component->LastError = TEXT("Diagnostic reimport failed. See Output Log for project, companion, descriptor or digest details.");
                    }
                    ShowDiagnosticError(TEXT("Diagnostic reimport failed; playback remains stopped and the old package and source path are unchanged. See Output Log for details."));
                    return FReply::Handled();
                }
                if (IsValid(component) && component->Package == source.Get())
                {
                    component->LastError.Reset();
                    component->LastResult = ELibraRuntimeResult::Ok;
                }
                FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("DiagnosticReimported",
                    "Diagnostic updated. Save the asset and explicitly play again. This is vertex color only, not the authored material."));
                return FReply::Handled();
            })
        ];
}

#undef LOCTEXT_NAMESPACE
