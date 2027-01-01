#include "Modules/ModuleManager.h"
#include "LiberaShippedMaterials.h"
#include "LiberaEffectComponent.h"
#include "Misc/CoreDelegates.h"
#include "AssetToolsModule.h"
#include "LiberaAssetTypeActions.h"
#include "LiberaEditorPreviewSession.h"
#include "LiberaEditorAssetAdapter.h"
#include "LiberaEffectComponentDetails.h"
#include "LiberaGlobalPicker.h"
#include "LiberaNameDetails.h"
#include "LiberaProjectFactory.h"
#include "LiberaRendererCheck.h"
#include "LiberaSourceProjectDetails.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableAssetDetails.h"
#include "PropertyEditorModule.h"
#include "EditorReimportHandler.h"
#include "LiberaSpawnableFactory.h"
#include "LiberaTextureAssets.h"
#include "LiberaEditorResourceIdentityAdapter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "ISequencerModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sequencer/LiberaEffectTrackEditor.h"
#include "ToolMenus.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "LiberaRuntimeForUnrealEditor"

class FLiberaRuntimeForUnrealEditorModule final : public IModuleInterface
{
public:
    void StartupModule() override
    {
        proceduralInit = FCoreDelegates::GetOnPostEngineInit().AddRaw(this,
            &FLiberaRuntimeForUnrealEditorModule::InitializeProceduralMaterials);
        auto& assetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
        auto category = assetTools.RegisterAdvancedAssetCategory("LiberaFX",
            LOCTEXT("AssetCategory", "LIBERA FX"));
        assetActions.Add(MakeShared<FLiberaAssetTypeActions>(ULiberaSpawnableAsset::StaticClass(),
            LOCTEXT("SpawnableAssetType", "LIBERA FX Spawnable Package"), category));
        for (const auto& actions : assetActions) assetTools.RegisterAssetTypeActions(actions);

        auto& propertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
        propertyEditor.RegisterCustomClassLayout("LiberaSpawnableAsset",
            FOnGetDetailCustomizationInstance::CreateStatic(&FLiberaSpawnableAssetDetails::MakeInstance));
        propertyEditor.RegisterCustomClassLayout("LiberaEffectComponent", // #424
            FOnGetDetailCustomizationInstance::CreateStatic(&FLiberaEffectComponentDetails::MakeInstance));
        propertyEditor.RegisterCustomPropertyTypeLayout("LiberaGlobalId", // #290
            FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FLiberaGlobalIdDetails::MakeInstance));
        propertyEditor.RegisterCustomPropertyTypeLayout("LiberaName", // #593
            FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FLiberaNameDetails::MakeInstance));
        globalPins = MakeShared<FLiberaGlobalPinFactory>();
        FEdGraphUtilities::RegisterVisualPinFactory(globalPins);
        propertyEditor.NotifyCustomizationModuleChanged();
        preDiagnosticReimport = FReimportManager::Instance()->OnPreReimport().AddRaw(
            this, &FLiberaRuntimeForUnrealEditorModule::OnPreDiagnosticReimport);
        postDiagnosticReimport = FReimportManager::Instance()->OnPostReimport().AddRaw(
            this, &FLiberaRuntimeForUnrealEditorModule::OnPostDiagnosticReimport);
        effectTrack = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer").RegisterTrackEditor( // #370
            FOnCreateTrackEditor::CreateStatic(&FLiberaEffectTrackEditor::Create));
        modifyCook = UE::Cook::FDelegates::ModifyCook.AddLambda([](UE::Cook::ICookInfo&, TArray<UE::Cook::FPackageCookRule>& rules) // #589
        {
            CookLiberaProjectAsset(rules);
        });
        // #391: the project's settings can have changed since the import, so the cook says it too.
        beforeSave = UPackage::PreSavePackageWithContextEvent.AddLambda([](UPackage* package, FObjectPreSaveContext context)
        {
            if (!context.IsCooking()) return;
            if (const auto* effect = Cast<ULiberaSpawnableAsset>(package->FindAssetInPackage())) LiberaRendererCheck::Report(*effect);
        });
        LiberaTextureAssets::Startup();
        preview.Start();
    }
    void ShutdownModule() override
    {
        FCoreDelegates::GetOnPostEngineInit().Remove(proceduralInit);
        UE::Cook::FDelegates::ModifyCook.Remove(modifyCook);
        UPackage::PreSavePackageWithContextEvent.Remove(beforeSave);
        FReimportManager::Instance()->OnPreReimport().Remove(preDiagnosticReimport);
        FReimportManager::Instance()->OnPostReimport().Remove(postDiagnosticReimport);
        UToolMenus::UnregisterOwner(this);
        if (auto* sequencer = FModuleManager::GetModulePtr<ISequencerModule>("Sequencer")) sequencer->UnRegisterTrackEditor(effectTrack);
        FEdGraphUtilities::UnregisterVisualPinFactory(globalPins);
        preview.Stop();
        LiberaTextureAssets::Shutdown();
        FLiberaEditorAssetAdapter::Shutdown();
        if (auto* assetTools = FModuleManager::GetModulePtr<FAssetToolsModule>("AssetTools"))
            for (const auto& actions : assetActions) assetTools->Get().UnregisterAssetTypeActions(actions);
        assetActions.Reset();
        if (auto* propertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        {
            propertyEditor->UnregisterCustomClassLayout("LiberaSpawnableAsset");
            propertyEditor->UnregisterCustomClassLayout("LiberaEffectComponent");
            propertyEditor->UnregisterCustomPropertyTypeLayout("LiberaGlobalId");
            propertyEditor->UnregisterCustomPropertyTypeLayout("LiberaName");
            propertyEditor->NotifyCustomizationModuleChanged();
        }
    }
    bool SupportsDynamicReloading() override { return false; }
private:
    FDelegateHandle effectTrack;
    FDelegateHandle modifyCook;
    FDelegateHandle beforeSave;
    FDelegateHandle proceduralInit;
    FDelegateHandle preDiagnosticReimport;
    FDelegateHandle postDiagnosticReimport;
    void OnPreDiagnosticReimport(UObject* object)
    {
        GetMutableDefault<ULiberaSpawnableFactory>()->BeginManagedReimport(object);
    }
    void OnPostDiagnosticReimport(UObject* object, bool succeeded)
    {
        GetMutableDefault<ULiberaSpawnableFactory>()->EndManagedReimport(object, succeeded);
    }
    void InitializeProceduralMaterials()
    {
        auto error = FString{};
        if (!FLiberaShippedMasters::LoadAll(error))
        {
            UE_LOG(LogTemp, Error, TEXT("LIBERA FX: %s"), *error);
        }
    }
    TArray<TSharedRef<IAssetTypeActions>> assetActions;
    TSharedPtr<FLiberaGlobalPinFactory> globalPins;
    FLiberaEditorPreviewSession preview;
};

IMPLEMENT_MODULE(FLiberaRuntimeForUnrealEditorModule, LiberaRuntimeForUnrealEditor)

#undef LOCTEXT_NAMESPACE
