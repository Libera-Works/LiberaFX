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
#include "LibraSpawnableFactory.h"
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
        propertyEditor.RegisterCustomClassLayout("LibraGpuRibbonComponent",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLibraGpuRibbonComponentDetails::MakeInstance));
        propertyEditor.NotifyCustomizationModuleChanged();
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
        GetMutableDefault<ULibraSpawnableFactory>()->BeginManagedReimport(object);
    }
    void OnPostDiagnosticReimport(UObject* object, bool succeeded)
    {
        GetMutableDefault<ULibraSpawnableFactory>()->EndManagedReimport(object, succeeded);
    }
    void RegisterDiagnosticMenu()
    {
        LibraGpuRibbonDiagnosticMenu::RegisterMenus();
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
