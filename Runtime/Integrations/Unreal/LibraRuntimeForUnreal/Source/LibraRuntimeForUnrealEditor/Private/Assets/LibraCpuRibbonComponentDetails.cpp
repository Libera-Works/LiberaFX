#include "LibraCpuRibbonComponentDetails.h"
#include "LibraCpuRibbonPreviewFactory.h"
#include "LibraEffectComponent.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EditorReimportHandler.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "IDesktopPlatform.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyHandle.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include <vector>

#define LOCTEXT_NAMESPACE "LibraCpuRibbonComponentDetails"

namespace
{
FGuid RibbonGuid(const uint8* bytes)
{
    uint32 words[4]{};
    for (auto index = 0; index < 4; ++index)
    {
        words[index] = 0;
        for (auto byte = 0; byte < 4; ++byte)
        {
            words[index] = (words[index] << 8) | bytes[index * 4 + byte];
        }
    }
    return FGuid(words[0], words[1], words[2], words[3]);
}
}

bool LibraCpuRibbonComponentUI::HasAuthoredMaterial(const ULibraEffectComponent* component)
{
    return IsValid(component) && IsValid(component->Package) &&
        (component->Package->GetPrivateRibbonAuthority() || component->Package->IsPrivateCpuRibbonEffect()) &&
        component->Package->GetPrivateRibbonContract() == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1;
}

bool LibraCpuRibbonComponentUI::FindUniqueApprovedProject(const ULibraSpawnableAsset& source,
    const FGuid& readyProject, TConstArrayView<ULibraRibbonProjectAuthority*> candidates,
    ULibraRibbonProjectAuthority*& result, FString& error)
{
    result = nullptr;
    error.Reset();
    if (!IsValid(&source) || !readyProject.IsValid() ||
        source.GetPrivateRibbonContract() != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        error = TEXT("Select an imported CPU Ribbon material package and a ready Unreal project. / "
            "CPU Ribbon素材パッケージと登録済みUnrealプロジェクトを選択してください。");
        return false;
    }
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    // Experimental LFRD 18/19 effect: a candidate must approve every CPU entry
    // (AuthorizesCpuDirectEffectArtifact), never only one of them.
    const auto effect = source.IsPrivateCpuRibbonEffect();
    auto effectKeys = TArray<FLibraCpuRibbonEffectArtifactKey>{};
    if (effect)
    {
        auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
        auto materials = TArray<UMaterialInterface*>{};
        if (!source.LoadPrivateCpuRibbonEffect(package, entries, materials, error) || entries.empty())
        {
            if (error.IsEmpty())
            {
                error = TEXT("The effect package could not be read. / effectパッケージを読み込めません。");
            }
            return false;
        }
        for (const auto& entry : entries)
        {
            if (RibbonGuid(entry.projectId.data()) != readyProject)
            {
                error = TEXT("The package does not match the ready Unreal project. / パッケージが登録済みプロジェクトと一致しません。");
                return false;
            }
            effectKeys.Add({RibbonGuid(entry.systemId.data()), RibbonGuid(entry.rendererId.data()),
                RibbonGuid(entry.materialResourceId.data())});
        }
    }
    else if (!source.LoadPrivateCpuRibbon(package, descriptor, material, error) ||
        RibbonGuid(descriptor.projectId.data()) != readyProject)
    {
        if (error.IsEmpty())
        {
            error = TEXT("The package does not match the ready Unreal project. / パッケージが登録済みプロジェクトと一致しません。");
        }
        return false;
    }
    for (auto* candidate : candidates)
    {
        if (!IsValid(candidate))
        {
            result = nullptr;
            error = TEXT("A project authority could not be loaded; uniqueness cannot be verified. / "
                "承認アセットを読み込めず、一意性を確認できません。");
            return false;
        }
        auto ignored = FString{};
        auto digest = FString{};
        const auto artifactApproved = effect
            ? candidate->AuthorizesCpuDirectEffectArtifact(readyProject, &source, effectKeys,
                source.GetPrivateRibbonSha256(), digest, ignored)
            : candidate->AuthorizesCpuDirectArtifact(readyProject,
                RibbonGuid(descriptor.systemId.data()), RibbonGuid(descriptor.rendererId.data()),
                RibbonGuid(descriptor.materialResourceId.data()), &source,
                source.GetPrivateRibbonSha256(), digest, ignored);
        if (!source.IsPrivateRibbonAuthorizedBy(candidate, ignored) || !artifactApproved)
        {
            continue;
        }
        if (result)
        {
            result = nullptr;
            error = TEXT("More than one project authority approves this package. Select one manually. / "
                "一致する承認が複数あるため、手動で選択してください。");
            return false;
        }
        result = candidate;
    }
    if (!result)
    {
        error = TEXT("No authority approves this material, artifact and immutable cooked host. Complete the existing owner setup first. / "
            "素材・出力・不変cookedホストを承認した設定がありません。先に所有者の設定を完了してください。");
        return false;
    }
    return true;
}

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
        return LibraCpuRibbonComponentUI::HasAuthoredMaterial(selected.Get())
            ? EVisibility::Visible : EVisibility::Collapsed;
    });
    auto& category = builder.EditCategory("Libra Runtime|Private Ribbon",
        LOCTEXT("RibbonCategory", "Experimental CPU Ribbon"), ECategoryPriority::Important);
    auto projectProperty = builder.GetProperty(GET_MEMBER_NAME_CHECKED(ULibraEffectComponent, PrivateRibbonProjectAuthority));
    category.AddCustomRow(LOCTEXT("DirectMaterialSearch", "CPU Ribbon cooked material"))
        .Visibility(directVisibility)
        .WholeRowContent()
        [
            SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("DirectMaterialHelp",
                "Assign the independently configured project authority below. The package already references its approved material; a duplicate component binding is not needed. "
                "Play/restart and Stop use this same Libra Effect Component in the immutable cooked host. "
                "Single-system and CPU-only multi-system (schema 18) packages can also preview authored materials in PIE when Experimental PIE Authored Material Ribbon is enabled; mixed CPU/GPU effects (schema 19) are cooked Game only. "
                "Standard translucent sorting is unsupported; UE 5.8/DX12 and actual pixels remain unverified."))
        ];
    category.AddCustomRow(LOCTEXT("FindApprovedSearch", "Find approved CPU Ribbon project"))
        .Visibility(directVisibility)
        .WholeRowContent()
        [
            SNew(SButton)
            .Text(LOCTEXT("FindApproved", "Use matching approved project / 承認済みプロジェクトを設定"))
            .ToolTipText(LOCTEXT("FindApprovedTip",
                "Only selects a uniquely matching existing approval. It creates no approval and does not replace an assigned project. / "
                "一致する既存承認が一つの場合のみ設定します。承認の作成や既存設定の上書きはしません。"))
            .OnClicked_Lambda([selected, projectProperty]
            {
                auto* component = selected.Get();
                auto error = FString{};
                UObject* current = nullptr;
                if (!IsValid(component) || !LibraCpuRibbonComponentUI::HasAuthoredMaterial(component) ||
                    !projectProperty->IsValidHandle() || projectProperty->GetValue(current) != FPropertyAccess::Success ||
                    current || (GEditor && GEditor->PlayWorld))
                {
                    ShowDiagnosticError(TEXT("Select one material package and an empty project field outside PIE. Existing settings are not replaced. / "
                        "PIE外で素材パッケージを選び、プロジェクト欄を空にしてください。既存設定は上書きしません。"));
                    return FReply::Handled();
                }
                auto* source = component->Package.Get();
                auto retainedSource = TStrongObjectPtr<ULibraSpawnableAsset>(source);
                auto readyProject = FGuid{};
                if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(readyProject, error))
                {
                    ShowDiagnosticError(TEXT("Cannot read the registered project. / 登録済みプロジェクトを確認できません。\n") + error);
                    return FReply::Handled();
                }
                auto& registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
                if (registry.IsLoadingAssets())
                {
                    ShowDiagnosticError(TEXT("Asset registry is still loading; retry. / アセット一覧の読み込み後に再試行してください。"));
                    return FReply::Handled();
                }
                auto assets = TArray<FAssetData>{};
                if (!registry.GetAssetsByClass(ULibraRibbonProjectAuthority::StaticClass()->GetClassPathName(), assets, true) ||
                    assets.Num() > 1024)
                {
                    ShowDiagnosticError(TEXT("Cannot enumerate project authorities; select one manually. / 候補を確認できないため手動で選択してください。"));
                    return FReply::Handled();
                }
                auto paths = TSet<FSoftObjectPath>{};
                auto retained = TArray<TStrongObjectPtr<ULibraRibbonProjectAuthority>>{};
                auto candidates = TArray<ULibraRibbonProjectAuthority*>{};
                retained.Reserve(assets.Num());
                candidates.Reserve(assets.Num());
                for (const auto& asset : assets)
                {
                    paths.Add(asset.GetSoftObjectPath());
                    auto* project = Cast<ULibraRibbonProjectAuthority>(asset.GetAsset());
                    retained.Emplace(project);
                    candidates.Add(project);
                }
                auto* match = static_cast<ULibraRibbonProjectAuthority*>(nullptr);
                if (!LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*source, readyProject, candidates, match, error))
                {
                    ShowDiagnosticError(TEXT("Project selection failed. / プロジェクトを設定できません。\n") + error);
                    return FReply::Handled();
                }
                auto* initialMatch = match;
                auto currentAssets = TArray<FAssetData>{};
                auto sameRegistry = !registry.IsLoadingAssets() &&
                    registry.GetAssetsByClass(ULibraRibbonProjectAuthority::StaticClass()->GetClassPathName(), currentAssets, true) &&
                    currentAssets.Num() == assets.Num() && paths.Num() == assets.Num();
                auto currentPaths = TSet<FSoftObjectPath>{};
                for (const auto& asset : currentAssets)
                {
                    currentPaths.Add(asset.GetSoftObjectPath());
                    sameRegistry = sameRegistry && paths.Contains(asset.GetSoftObjectPath());
                }
                sameRegistry = sameRegistry && currentPaths.Num() == currentAssets.Num();
                auto readyAgain = FGuid{};
                current = nullptr;
                component = selected.Get();
                if (!sameRegistry || !IsValid(component) || component->Package != source || (GEditor && GEditor->PlayWorld) ||
                    !FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(readyAgain, error) ||
                    readyAgain != readyProject || projectProperty->GetValue(current) != FPropertyAccess::Success || current ||
                    !LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*source, readyAgain, candidates, match, error) ||
                    match != initialMatch ||
                    projectProperty->SetValue(static_cast<UObject*>(match)) != FPropertyAccess::Success)
                {
                    ShowDiagnosticError(TEXT("Source, project or selection changed; no automatic assignment was completed. / "
                        "素材・プロジェクト・選択が変更されたため自動設定できませんでした。"));
                    return FReply::Handled();
                }
                FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("FindApprovedDone",
                    "Existing project assigned. Save the actor or Blueprint; cooking and rendered pixels are not verified. / "
                    "既存プロジェクトを設定しました。アクターまたはBlueprintを保存してください。cooked実行・描画は未確認です。"));
                return FReply::Handled();
            })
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
