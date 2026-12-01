#include "LibraGpuRibbonDiagnosticMenu.h"
#include "LibraGpuRibbonDiagnosticFactory.h"
#include "LibraGpuRibbonCookedFactory.h"
#include "LibraGpuRibbonCookedDetails.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "PropertyEditorModule.h"
#include "Assets/LibraGpuRibbonDiagnosticAsset.h"
#include "LibraEditorResourceIdentityAdapter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "ToolMenus.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/StrongObjectPtr.h"
#include "Editor.h"

namespace LibraGpuRibbonDiagnosticMenu
{
    static void importCooked()
    {
        const auto desktop = FDesktopPlatformModule::Get();
        auto filenames = TArray<FString>{};
        if (!desktop || !desktop->OpenFileDialog(
            FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
            TEXT("Import cooked GPU Ribbon actual-material candidate — NOT PIE"),
            FPaths::ProjectDir(), TEXT(""), TEXT("LIBERA FX cooked GPU package (*.lfxp)|*.lfxp"),
            EFileDialogFlags::None, filenames) || filenames.Num() != 1)
        {
            return;
        }
        const auto factory = TStrongObjectPtr<ULibraGpuRibbonCookedFactory>(NewObject<ULibraGpuRibbonCookedFactory>());
        auto packageName = FString{}, assetName = FString{};
        auto& assetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
        assetTools.CreateUniqueAssetName(
            TEXT("/Game/LibraFXCookedGpu/") + ObjectTools::SanitizeObjectName(FPaths::GetBaseFilename(filenames[0])),
            TEXT(""), packageName, assetName);
        const auto package = CreatePackage(*packageName);
        auto canceled = false;
        const auto asset = factory->FactoryCreateFile(ULibraGpuRibbonCookedAsset::StaticClass(),
            package, FName(*assetName), RF_Public | RF_Standalone | RF_Transactional,
            filenames[0], nullptr, GWarn, canceled);
        if (!asset)
        {
            FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("LibraGpuRibbon", "CookedImportFailed",
                "Cooked GPU import rejected. No owner approval was created. See Output Log for the bounded pair/project/profile error."));
            return;
        }
        FAssetRegistryModule::AssetCreated(asset);
        if (GEditor)
        {
            GEditor->SyncBrowserToObjects(TArray<UObject*>{asset});
        }
    }

    static void importDiagnostic()
    {
        const auto desktop = FDesktopPlatformModule::Get();
        auto filenames = TArray<FString>{};
        if (!desktop || !desktop->OpenFileDialog(
            FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
            TEXT("Import GPU PIE vertex-color diagnostic (artist material NOT displayed)"),
            FPaths::ProjectDir(), TEXT(""), TEXT("LIBERA FX diagnostic package (*.lfxp)|*.lfxp"),
            EFileDialogFlags::None, filenames) || filenames.Num() != 1)
        {
            return;
        }
        const auto factory = TStrongObjectPtr<ULibraGpuRibbonDiagnosticFactory>(
            NewObject<ULibraGpuRibbonDiagnosticFactory>());
        if (!factory->ConfigureProperties())
        {
            return;
        }
        auto packageName = FString{}, assetName = FString{};
        auto& assetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
        assetTools.CreateUniqueAssetName(
            TEXT("/Game/LibraFXDiagnostics/") + ObjectTools::SanitizeObjectName(FPaths::GetBaseFilename(filenames[0])),
            TEXT(""), packageName, assetName);
        const auto package = CreatePackage(*packageName);
        auto canceled = false;
        const auto asset = factory->FactoryCreateFile(ULibraGpuRibbonDiagnosticAsset::StaticClass(),
            package, FName(*assetName), RF_Public | RF_Standalone | RF_Transactional,
            filenames[0], nullptr, GWarn, canceled);
        if (!asset)
        {
            if (!canceled)
            {
                FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("LibraGpuRibbon", "DiagnosticImportFailed",
                    "GPU diagnostic import rejected. No material approval was created. See Output Log for the specific package/project/companion error."));
            }
            return;
        }
        FAssetRegistryModule::AssetCreated(asset);
        if (GEditor)
        {
            const auto objects = TArray<UObject*>{asset};
            GEditor->SyncBrowserToObjects(objects);
        }
    }

    void RegisterMenus()
    {
        FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"))
            .RegisterCustomClassLayout(ULibraGpuRibbonCookedAsset::StaticClass()->GetFName(),
                FOnGetDetailCustomizationInstance::CreateStatic(&FLibraGpuRibbonCookedDetails::MakeInstance));
        ULibraGpuRibbonDiagnosticAsset::SetProjectValidator([](const FGuid& expected, FString& error)
        {
            auto ready = FGuid{};
            if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(ready, error) || ready != expected)
            {
                if (error.IsEmpty())
                {
                    error = TEXT("GPU diagnostic project is not the active ready Unreal project.");
                }
                return false;
            }
            return true;
        });
        const auto owner = FToolMenuOwnerScoped(FName(TEXT("LibraGpuRibbonDiagnosticMenu")));
        const auto menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
        auto& section = menu->FindOrAddSection(TEXT("LibraFXDiagnostics"),
            NSLOCTEXT("LibraGpuRibbon", "DiagnosticSection", "LIBERA FX diagnostics"));
        section.AddMenuEntry(TEXT("LibraGpuRibbonDiagnosticImport"),
            NSLOCTEXT("LibraGpuRibbon", "DiagnosticImportMenu", "Import GPU PIE vertex-color diagnostic..."),
            NSLOCTEXT("LibraGpuRibbon", "DiagnosticImportMenuTip",
                "Explicit diagnostic .lfxp Single v8/Cross v10/profile-wave v12 plus companion. PIE vertex color ONLY; artist material/UV/textures are NOT displayed. Not ordinary export or material approval."),
            FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&importDiagnostic)));
        auto& cookedSection = menu->FindOrAddSection(TEXT("LibraFXCookedGpu"),
            NSLOCTEXT("LibraGpuRibbon", "CookedSection", "LIBERA FX experimental cooked GPU"));
        cookedSection.AddMenuEntry(TEXT("LibraGpuRibbonCookedImport"),
            NSLOCTEXT("LibraGpuRibbon", "CookedImportMenu", "Import cooked GPU Ribbon actual-material candidate..."),
            NSLOCTEXT("LibraGpuRibbon", "CookedImportMenuTip",
                "Explicit .lfxp Single v9/Cross v11/profile-wave v13 plus companion. Import is NOT ownership/provenance approval. Register the trusted pair/material on the asset, then use existing Libra Effect.GpuEffect. Never actual-material Editor/PIE."),
            FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&importCooked)));
    }

    void UnregisterMenus()
    {
        if (FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
        {
            FModuleManager::GetModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"))
                .UnregisterCustomClassLayout(ULibraGpuRibbonCookedAsset::StaticClass()->GetFName());
        }
        ULibraGpuRibbonDiagnosticAsset::SetProjectValidator({});
        if (UToolMenus::IsToolMenuUIEnabled())
        {
            UToolMenus::UnregisterOwner(FName(TEXT("LibraGpuRibbonDiagnosticMenu")));
        }
    }
}
