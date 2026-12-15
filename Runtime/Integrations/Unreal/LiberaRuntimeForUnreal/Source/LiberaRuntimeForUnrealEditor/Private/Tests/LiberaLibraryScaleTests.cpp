#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/PlatformTime.h"
#include "LiberaBundleFactory.h"
#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableFactory.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

// #244 (docs/design/shared-libraries.md §5.4) scale: with 1000 unrelated .lfxpts library assets in the project (in the
// library folder itself, known to the asset registry), importing one .lfxbundle or one .lfxp takes about as long as with
// none, because nothing searches: the bundle names its files and the import checks one asset name per library.
// Bound: the median of 5 imports with the dummies is at most 2x the median without them plus 2 s.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLibraryScaleTest, "Libera.Runtime.LibraryScale",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaLibraryScaleTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        AddWarning(TEXT("Point Set fixtures not supplied; pass -LiberaPointSetFixtures=<dir> to execute this test."));
        return true;
    }
    TArray<uint8> bundle, sphere;
    const auto effectFile = FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxp"));
    if (!TestTrue(TEXT("Bundle"), FFileHelper::LoadFileToArray(bundle, *FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxbundle")))) ||
        !TestTrue(TEXT("Library"), FFileHelper::LoadFileToArray(sphere, *FPaths::Combine(directory, TEXT("gpu-point-set-library.lfxpts")))) ||
        !TestTrue(TEXT("Effect"), FPaths::FileExists(effectFile)))
        return false;
    const auto root = FString::Printf(TEXT("/Temp/LiberaScaleTest%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const auto effects = root / TEXT("Effects"), libraries = root / TEXT("Core");
    TArray<UObject*> created;
    auto counter = 0;
    // One import of each kind: the bundle into a new effect, and the .lfxp through the editor's factory.
    auto timeImports = [&]()
    {
        TArray<double> seconds;
        for (auto run = 0; run < 5; ++run)
        {
            const auto name = FString::Printf(TEXT("Effect%d"), counter++);
            auto* package = CreatePackage(*(effects / name));
            auto* asset = NewObject<ULiberaSpawnableAsset>(package, *name, RF_Public | RF_Standalone | RF_Transient);
            created.Add(asset);
            auto* factory = NewObject<ULiberaSpawnableFactory>();
            auto canceled = false;
            const auto start = FPlatformTime::Seconds();
            const auto imported = ULiberaBundleFactory::ImportBundle(*asset, bundle, name + TEXT(".lfxbundle"), effects, libraries);
            const auto plainName = name + TEXT("Plain");
            auto* plain = factory->FactoryCreateFile(ULiberaSpawnableAsset::StaticClass(), CreatePackage(*(effects / plainName)), *plainName,
                RF_Public | RF_Standalone | RF_Transient, effectFile, nullptr, GWarn, canceled);
            seconds.Add(FPlatformTime::Seconds() - start);
            TestTrue(TEXT("Import the bundle"), imported);
            if (TestNotNull(TEXT("Import the .lfxp"), plain)) created.Add(plain);
        }
        seconds.Sort();
        return seconds[seconds.Num() / 2];
    };
    const auto baseline = timeImports();
    // 1000 unrelated libraries: other ids and names, in the library folder, registered with the asset registry.
    constexpr auto dummyCount = 1000;
    for (auto index = 0; index < dummyCount; ++index)
    {
        auto bytes = sphere;
        // .lfxpts: "LFPT", u32 version, then the 16-byte library id.
        FMemory::Memcpy(bytes.GetData() + 8, &index, sizeof(index));
        bytes[23] = 0xd5;
        const auto name = FString::Printf(TEXT("Dummy_Sphere_%04d"), index);
        auto* package = CreatePackage(*(libraries / name));
        auto* library = NewObject<ULiberaLibraryAsset>(package, *name, RF_Public | RF_Standalone | RF_Transient);
        if (library->SetLibraryBytes(bytes) != ELiberaRuntimeResult::Ok) continue;
        FAssetRegistryModule::AssetCreated(library);
        created.Add(library);
    }
    TestTrue(TEXT("Dummy libraries"), created.Num() >= dummyCount);
    const auto crowded = timeImports();
    AddInfo(FString::Printf(TEXT("Import of one bundle and one .lfxp: %.4f s without, %.4f s with %d unrelated libraries."), baseline, crowded,
        dummyCount));
    TestTrue(FString::Printf(TEXT("Unrelated libraries do not slow the import (%.4f s vs %.4f s)"), crowded, baseline),
             crowded <= baseline * 2.0 + 2.0);
    for (auto* object : created)
    {
        object->ClearFlags(RF_Public | RF_Standalone);
        object->MarkAsGarbage();
    }
    return true;
}
#endif
