#include "Modules/ModuleManager.h"
#include "LibraSpawnableComponent.h"
#include "Misc/CoreDelegates.h"
#include "AssetToolsModule.h"
#include "LibraAssetTypeActions.h"
#include "LibraEditorPreviewSession.h"
#include "LibraEditorAssetAdapter.h"
#include "LibraSourceProjectDetails.h"
#include "LibraSpawnableAsset.h"
#include "LibraSpawnableAssetDetails.h"
#include "PropertyEditorModule.h"
#include "EditorReimportHandler.h"
#include "LibraCpuRibbonPreviewFactory.h"
#include "LibraSpawnableFactory.h"
#include "LibraCpuRibbonComponentDetails.h"
#include "LibraCpuRibbonMaterialDetails.h"
#include "LibraCpuRibbonProjectDetails.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraGpuRibbonComponentDetails.h"
#include "LibraGpuRibbonDiagnosticMenu.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ToolMenus.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "LibraRuntimeForUnrealEditor"

class FLibraRuntimeForUnrealEditorModule final : public IModuleInterface
{
public:
    void StartupModule() override
    {
        proceduralInit = FCoreDelegates::OnPostEngineInit.AddRaw(this,
            &FLibraRuntimeForUnrealEditorModule::InitializeProceduralMaterials);
        auto& assetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
        auto category = assetTools.RegisterAdvancedAssetCategory("LibraFX",
            LOCTEXT("AssetCategory", "LIBERA FX"));
        assetActions.Add(MakeShared<FLibraAssetTypeActions>(ULibraSpawnableAsset::StaticClass(),
            LOCTEXT("SpawnableAssetType", "LIBERA FX Spawnable Package"), category));
        for (const auto& actions : assetActions) assetTools.RegisterAssetTypeActions(actions);

        auto& propertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
        propertyEditor.RegisterCustomClassLayout("LibraSpawnableAsset",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraSpawnableAssetDetails::MakeInstance));
        propertyEditor.RegisterCustomClassLayout("LibraEffectComponent",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraCpuRibbonComponentDetails::MakeInstance));
        propertyEditor.RegisterCustomClassLayout("LibraRibbonMaterialAuthority",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraCpuRibbonMaterialDetails::MakeInstance));
        propertyEditor.RegisterCustomClassLayout("LibraRibbonProjectAuthority",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraCpuRibbonProjectDetails::MakeInstance));
        propertyEditor.RegisterCustomClassLayout("LibraGpuRibbonComponent",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraGpuRibbonComponentDetails::MakeInstance));
        propertyEditor.NotifyCustomizationModuleChanged();
        ULibraSpawnableAsset::SetPrivateCpuRibbonProjectValidator([](const FGuid& expected, FString& error)
        {
            auto ready = FGuid{};
            if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) || ready != expected)
            {
                if (error.IsEmpty())
                {
                    error = TEXT("CPU Ribbon diagnostic does not match the currently registered Unreal project.");
                }
                return false;
            }
            return true;
        });
        // Keep the diagnostic reimport handler registered after editor restart,
        // without exposing it as an automatic .lfxp importer.
        GetDefault<ULibraCpuRibbonPreviewFactory>();
        preDiagnosticReimport = FReimportManager::Instance()->OnPreReimport().AddRaw(
            this, &FLibraRuntimeForUnrealEditorModule::OnPreDiagnosticReimport);
        postDiagnosticReimport = FReimportManager::Instance()->OnPostReimport().AddRaw(
            this, &FLibraRuntimeForUnrealEditorModule::OnPostDiagnosticReimport);
        preview.Start();
        diagnosticMenuStartup = UToolMenus::RegisterStartupCallback(
            FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FLibraRuntimeForUnrealEditorModule::RegisterDiagnosticMenu));
    }
    void ShutdownModule() override
    {
        FCoreDelegates::OnPostEngineInit.Remove(proceduralInit);
        FReimportManager::Instance()->OnPreReimport().Remove(preDiagnosticReimport);
        FReimportManager::Instance()->OnPostReimport().Remove(postDiagnosticReimport);
        UToolMenus::UnRegisterStartupCallback(diagnosticMenuStartup);
        ULibraSpawnableAsset::SetPrivateCpuRibbonProjectValidator({});
        LibraGpuRibbonDiagnosticMenu::UnregisterMenus();
        UToolMenus::UnregisterOwner(this);
        preview.Stop();
        FLibraEditorAssetAdapter::Shutdown();
        if (auto* assetTools = FModuleManager::GetModulePtr<FAssetToolsModule>("AssetTools"))
            for (const auto& actions : assetActions) assetTools->Get().UnregisterAssetTypeActions(actions);
        assetActions.Reset();
        if (auto* propertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        {
            propertyEditor->UnregisterCustomClassLayout("LibraSpawnableAsset");
            propertyEditor->UnregisterCustomClassLayout("LibraEffectComponent");
            propertyEditor->UnregisterCustomClassLayout("LibraRibbonMaterialAuthority");
            propertyEditor->UnregisterCustomClassLayout("LibraRibbonProjectAuthority");
            propertyEditor->UnregisterCustomClassLayout("LibraGpuRibbonComponent");
            propertyEditor->NotifyCustomizationModuleChanged();
        }
    }
    bool SupportsDynamicReloading() override { return false; }
private:
    FDelegateHandle proceduralInit;
    FDelegateHandle preDiagnosticReimport;
    FDelegateHandle postDiagnosticReimport;
    FDelegateHandle diagnosticMenuStartup;
    void OnPreDiagnosticReimport(UObject* object)
    {
        GetMutableDefault<ULibraCpuRibbonPreviewFactory>()->BeginManagedReimport(object);
        GetMutableDefault<ULibraSpawnableFactory>()->BeginManagedReimport(object);
    }
    void OnPostDiagnosticReimport(UObject* object, bool succeeded)
    {
        GetMutableDefault<ULibraCpuRibbonPreviewFactory>()->EndManagedReimport(object, succeeded);
        GetMutableDefault<ULibraSpawnableFactory>()->EndManagedReimport(object, succeeded);
    }
    void RegisterDiagnosticMenu()
    {
        LibraGpuRibbonDiagnosticMenu::RegisterMenus();
        auto owner = FToolMenuOwnerScoped(this);
        auto* menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Window"));
        auto& section = menu->FindOrAddSection(TEXT("LibraFxPreview"));
        section.AddMenuEntry(TEXT("LibraCpuRibbonDiagnosticImport"),
            LOCTEXT("CpuRibbonDiagnosticImport", "Import experimental CPU Ribbon PIE color-only diagnostic..."),
            LOCTEXT("CpuRibbonDiagnosticImportTip", "Imports a diagnostic .lfxp, not an authored material or shipping effect."),
            FSlateIcon(), FUIAction(FExecuteAction::CreateRaw(this, &FLibraRuntimeForUnrealEditorModule::ImportDiagnostic)));
    }

    void ImportDiagnostic()
    {
        auto* desktop = FDesktopPlatformModule::Get();
        if (!desktop || !FSlateApplication::IsInitialized())
        {
            FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuRibbonNoDialog", "The diagnostic file dialog is unavailable."));
            return;
        }
        auto filenames = TArray<FString>{};
        if (!desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
            TEXT("Select CPU Ribbon PIE color-only diagnostic (not material)"),
            FPaths::ProjectDir(), TEXT(""), TEXT("LIBERA FX package (*.lfxp)|*.lfxp"),
            EFileDialogFlags::None, filenames) || filenames.Num() != 1)
        {
            return;
        }
        auto config = FSaveAssetDialogConfig{};
        config.DialogTitleOverride = LOCTEXT("CpuRibbonDiagnosticDestination", "Create PIE color-only diagnostic asset (not material)");
        config.DefaultPath = TEXT("/Game");
        config.DefaultAssetName = FPaths::GetBaseFilename(filenames[0]);
        config.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
        auto& contentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
        const auto objectPath = contentBrowser.CreateModalSaveAssetDialog(config);
        if (objectPath.IsEmpty())
        {
            return;
        }
        const auto packageName = FPackageName::ObjectPathToPackageName(objectPath);
        const auto assetName = FPaths::GetBaseFilename(packageName);
        if (FindPackage(nullptr, *packageName) || FPackageName::DoesPackageExist(packageName))
        {
            FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuRibbonDiagnosticExists", "The destination already exists. Choose a new asset or reimport an existing diagnostic."));
            return;
        }
        auto* outer = CreatePackage(*packageName);
        auto* factory = GetMutableDefault<ULibraCpuRibbonPreviewFactory>();
        auto cancelled = false;
        auto* asset = outer ? factory->FactoryCreateFile(ULibraSpawnableAsset::StaticClass(), outer,
            FName(*assetName), RF_Public | RF_Standalone | RF_Transactional, filenames[0],
            nullptr, nullptr, cancelled) : nullptr;
        if (!asset)
        {
            FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CpuRibbonDiagnosticFailed",
                "Diagnostic import failed. Check the Output Log for project, companion, descriptor or digest errors."));
            return;
        }
        FAssetRegistryModule::AssetCreated(asset);
        asset->MarkPackageDirty();
    }
    void InitializeProceduralMaterials()
    {
        auto error = FString{};
        if (!ULibraSpawnableComponent::EnsureProceduralMaterialMasters(error))
        {
            UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s"), *error);
        }
    }
    TArray<TSharedRef<IAssetTypeActions>> assetActions;
    FLibraEditorPreviewSession preview;
};

IMPLEMENT_MODULE(FLibraRuntimeForUnrealEditorModule, LibraRuntimeForUnrealEditor)

#undef LOCTEXT_NAMESPACE
