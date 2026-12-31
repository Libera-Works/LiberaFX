#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "LiberaBundleFactory.h"
#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "liberafx/engine/Package/LbLibraries.h"

// #381 (docs/design/shared-libraries.md §5.4): a reimport of a .lfxbundle never makes a second library, wherever the user
// has moved things. Saved assets in a content folder of their own, moved the way the Content Browser does it.
// - Moved: the library, moved by the asset tools (the effect is saved with its new place, no redirector is left).
// - Redirector: the library, moved with a redirector left at the old place.
// - Fixed up: the same, and Fix Up Redirectors has run before the reimport.
// - Effect moved: without a library folder a bundle's library lands beside the effect. The effect moves, the library stays.
// Each time a bundle with a newer revision is imported again: one library, updated where it is, bound to the slot.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLibraryMoveTest, "Libera.Runtime.LibraryMove",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FLiberaLibraryMoveProject
{
    FAutomationTestBase& Test;
    TArray<uint8> Bundle;
    FString Mount, Folder;

    FLiberaLibraryMoveProject(FAutomationTestBase& test, TArray<uint8> bundle) : Test(test), Bundle(MoveTemp(bundle))
    {
        const auto id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        Mount = FString::Printf(TEXT("/LiberaMove%s"), *id);
        Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LiberaMove") / id) + TEXT("/");
        FPackageName::RegisterMountPoint(Mount + TEXT("/"), Folder);
    }
    ~FLiberaLibraryMoveProject()
    {
        TArray<FAssetData> assets;
        Registry().GetAssetsByPath(FName(*Mount), assets, true);
        for (const auto& data : assets)
        {
            auto* asset = data.FastGetAsset(false);
            if (!asset) continue;
            asset->ClearFlags(RF_Public | RF_Standalone);
            ResetLoaders(asset->GetOutermost());
            asset->MarkAsGarbage();
        }
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        FPackageName::UnRegisterMountPoint(Mount + TEXT("/"), Folder);
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
    }

    static IAssetRegistry& Registry() { return FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get(); }
    static IAssetTools& Tools() { return FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get(); }

    /** The bundle with its library at the fixture's revision + add. */
    TArray<uint8> Newer(int64 add) const
    {
        auto newer = Bundle;
        auto files = std::vector<liberafx::BundleFile>{};
        if (!liberafx::readBundle(newer.GetData(), newer.Num(), files) || files.size() != 2) return {};
        // .lfxpts: "LFPT", version, id, name, output, kind + 3, then the u64 revision.
        auto at = files[1].offset + 24;
        for (auto text = 0; text < 2; ++text)
        {
            uint32 length = 0;
            FMemory::Memcpy(&length, newer.GetData() + at, 4);
            at += 4 + length;
        }
        at += 4;
        int64 value = 0;
        FMemory::Memcpy(&value, newer.GetData() + at, 8);
        value += add;
        FMemory::Memcpy(newer.GetData() + at, &value, 8);
        return newer;
    }

    bool Save(UObject* asset)
    {
        auto* package = asset->GetOutermost();
        FSavePackageArgs args;
        args.TopLevelFlags = RF_Public | RF_Standalone;
        args.SaveFlags = SAVE_NoError;
        const auto file = FPackageName::LongPackageNameToFilename(package->GetName(), FPackageName::GetAssetPackageExtension());
        const auto saved = UPackage::SavePackage(package, asset, *file, args);
        Registry().ScanPathsSynchronous({ Mount }, true); // who refers to whom is read from the saved files
        return Test.TestTrue(FString::Printf(TEXT("Save %s"), *package->GetName()), saved);
    }

    /** The first import: the effect in `effects`, its library in `libraries` (empty: beside the effect); both saved. */
    ULiberaSpawnableAsset* Import(const FString& effects, const FString& libraries)
    {
        auto* effect = NewObject<ULiberaSpawnableAsset>(CreatePackage(*(effects / TEXT("Fire"))), TEXT("Fire"), RF_Public | RF_Standalone);
        FAssetRegistryModule::AssetCreated(effect);
        const auto imported = ULiberaBundleFactory::ImportBundle(*effect, Bundle, TEXT("fire.lfxbundle"), effects, libraries);
        auto* library = Library(*effect);
        return Test.TestTrue(TEXT("Import the bundle"), imported && library) && Save(library) && Save(effect) ? effect : nullptr;
    }

    /** What "Fix Up Redirectors" of the Content Browser does, with "delete" as the answer to its report. */
    bool FixUp(UObjectRedirector* redirector, ULiberaSpawnableAsset& effect)
    {
#if UE_VERSION_OLDER_THAN(5, 9, 0)
        // Only the menu's own function is there, and it stops at a window that a test cannot answer. These are its steps.
        Tools().RenameReferencingSoftObjectPaths({ effect.GetOutermost() }, { { FSoftObjectPath(redirector), FSoftObjectPath(redirector->DestinationObject) } });
        return Save(&effect) && ObjectTools::DeleteObjects({ redirector, redirector->GetOutermost() }, false) > 0;
#else
        const auto left = Tools().FixupReferencersForScript({ redirector }, true);
        return left.IsSet() && left->IsEmpty();
#endif
    }

    static ULiberaLibraryAsset* Library(const ULiberaSpawnableAsset& effect)
    {
        return effect.SoftLibraries.IsEmpty() ? nullptr : effect.SoftLibraries[0].LoadSynchronous();
    }

    /** Imports a newer bundle again and checks: `library` is the only one below `root`, updated, and bound. */
    void Reimport(const TCHAR* what, ULiberaSpawnableAsset& effect, ULiberaLibraryAsset& library, const FString& root,
                  const FString& libraries, int64 add)
    {
        const auto before = library.LibraryRevision;
        Test.TestTrue(FString::Printf(TEXT("%s: import again"), what), ULiberaBundleFactory::ImportBundle(effect, Newer(add),
            TEXT("fire.lfxbundle"), FPackageName::GetLongPackagePath(effect.GetOutermost()->GetName()), libraries));
        TArray<FAssetData> assets;
        Registry().GetAssetsByPath(FName(*root), assets, true);
        TArray<FString> found;
        for (const auto& data : assets)
            if (data.AssetClassPath == ULiberaLibraryAsset::StaticClass()->GetClassPathName()) found.Add(data.PackageName.ToString());
        Test.TestTrue(FString::Printf(TEXT("%s: one library (%s)"), what, *FString::Join(found, TEXT(", "))),
                      found.Num() == 1 && found[0] == library.GetOutermost()->GetName());
        Test.TestTrue(FString::Printf(TEXT("%s: the library is updated where it is (revision %lld, was %lld)"), what,
            static_cast<long long>(library.LibraryRevision), static_cast<long long>(before)), library.LibraryRevision > before);
        Test.TestTrue(FString::Printf(TEXT("%s: the effect is bound to it (%s)"), what, *effect.SoftLibraries[0].ToString()),
                      Library(effect) == &library);
    }
};

bool FLiberaLibraryMoveTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    TArray<uint8> bundle;
    if (!TestTrue(TEXT("Read the bundle"), FFileHelper::LoadFileToArray(bundle, *FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxbundle")))))
        return false;
    FLiberaLibraryMoveProject project(*this, bundle);
    TGuardValue<bool> unattended(GIsRunningUnattendedScript, true); // no dialog of the asset tools

    // Moved in the editor.
    {
        const auto root = project.Mount / TEXT("Moved");
        auto* effect = project.Import(root / TEXT("Effects"), root / TEXT("Core"));
        if (!effect) return false;
        auto* library = project.Library(*effect);
        const auto oldName = library->GetOutermost()->GetName();
        TArray<FAssetRenameData> moves;
        moves.Add(FAssetRenameData(TWeakObjectPtr<UObject>(library), root / TEXT("Mine"), FString(TEXT("MyShapes"))));
        TestTrue(TEXT("Moved: the asset tools move it"), project.Tools().RenameAssets(moves));
        TestEqual(TEXT("Moved: its new place"), library->GetOutermost()->GetName(), root / TEXT("Mine/MyShapes"));
        TestFalse(TEXT("Moved: nothing is left at the old place"), FPackageName::DoesPackageExist(oldName));
        TestEqual(TEXT("Moved: the effect's slot follows"), effect->SoftLibraries[0].ToSoftObjectPath().GetLongPackageName(),
                  library->GetOutermost()->GetName());
        project.Reimport(TEXT("Moved"), *effect, *library, root, root / TEXT("Core"), 1);
    }
    // Moved with a redirector left behind; the second time it is fixed up before the reimport.
    for (const auto* what : { TEXT("Redirector"), TEXT("Fixed up") })
    {
        const auto fixUp = FCString::Strcmp(what, TEXT("Fixed up")) == 0;
        const auto name = [&](const TCHAR* text) { return FString::Printf(TEXT("%s: %s"), what, text); };
        const auto root = project.Mount / (fixUp ? TEXT("FixedUp") : TEXT("Redirected"));
        auto* effect = project.Import(root / TEXT("Effects"), root / TEXT("Core"));
        if (!effect) return false;
        auto* library = project.Library(*effect);
        const auto oldPath = library->GetPathName();
        auto* oldPackage = library->GetOutermost();
        ObjectTools::FPackageGroupName place;
        place.PackageName = root / TEXT("Mine/MyShapes");
        place.ObjectName = TEXT("MyShapes");
        TSet<UPackage*> refused;
        FText why;
        TestTrue(name(TEXT("move the library")), ObjectTools::RenameSingleObject(library, place, refused, why, nullptr, true));
        auto* redirector = FindObject<UObjectRedirector>(nullptr, *oldPath);
        if (!TestNotNull(name(TEXT("a redirector is left")), redirector)) return false;
        TestTrue(name(TEXT("it is in the old package")), redirector->GetOutermost() == oldPackage);
        if (!project.Save(library) || !project.Save(redirector)) return false;
        if (fixUp)
        {
            TestTrue(name(TEXT("nothing is left to fix")), project.FixUp(redirector, *effect));
            TestFalse(name(TEXT("the redirector is gone")), FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(oldPath)));
            TestEqual(name(TEXT("the effect's slot names the new place")), effect->SoftLibraries[0].ToSoftObjectPath().GetLongPackageName(),
                      library->GetOutermost()->GetName());
        }
        project.Reimport(what, *effect, *library, root, root / TEXT("Core"), 1);
    }
    // No library folder: the library lies beside the effect, and the effect moves away.
    {
        auto* settings = GetMutableDefault<ULiberaLibraryImportSettings>();
        TGuardValue<FString> noFolder(settings->LibraryFolder.Path, FString());
        const auto root = project.Mount / TEXT("EffectMoved");
        auto* effect = project.Import(root / TEXT("Drop"), FString());
        if (!effect) return false;
        auto* library = project.Library(*effect);
        TArray<FAssetRenameData> moves;
        moves.Add(FAssetRenameData(TWeakObjectPtr<UObject>(effect), root / TEXT("Effects"), FString(TEXT("Fire"))));
        TestTrue(TEXT("Effect moved: the asset tools move it"), project.Tools().RenameAssets(moves));
        project.Reimport(TEXT("Effect moved"), *effect, *library, root, FString(), 1);
    }
    return true;
}
#endif
