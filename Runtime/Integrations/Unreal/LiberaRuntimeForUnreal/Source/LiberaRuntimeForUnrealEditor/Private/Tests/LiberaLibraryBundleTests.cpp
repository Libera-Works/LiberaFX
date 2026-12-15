#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaBundleFactory.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "liberafx/LbLibraries.h"
#include "liberafx/LbSpawnablePackage.h"

// #244 (docs/design/shared-libraries.md §5.3-5.4): soft Point Set library slots without a GPU.
// - Bundle: importing gpu-point-set-library-soft.lfxbundle gives the effect and its library in the library folder, bound;
//   a second effect importing the same bundle reuses that library asset (one asset, one registration), and a bundle with a
//   newer revision updates it in place.
// - Swap: a library of the same output from another library binds; a curve of the same output name is refused with why,
//   and frozen points (no Tangent) are refused for an effect that reads Tangent, naming the column.
// - Scale: 256 effects bound to one library asset all bind, and the library's content is registered once.
// Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLibraryBundleTest, "Libera.Runtime.LibraryBundle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaLibraryBundleTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        AddWarning(TEXT("Point Set fixtures not supplied; pass -LiberaPointSetFixtures=<dir> to execute this test."));
        return true;
    }
    auto load = [&](const TCHAR* file, TArray<uint8>& bytes) { return TestTrue(file, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))); };
    TArray<uint8> bundle, small, curve, sphere, tangentEffect, frozen;
    if (!load(TEXT("gpu-point-set-library-soft.lfxbundle"), bundle) || !load(TEXT("gpu-point-set-library-small.lfxpts"), small) ||
        !load(TEXT("gpu-point-set-library-curve.lfxpts"), curve) || !load(TEXT("gpu-point-set-library.lfxpts"), sphere) ||
        !load(TEXT("gpu-point-set-library-tangent.lfxp"), tangentEffect) || !load(TEXT("gpu-point-set-library-frozen.lfxpts"), frozen))
        return false;
    const auto root = FString::Printf(TEXT("/Temp/LiberaBundleTest%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const auto effects = root / TEXT("Effects"), libraries = root / TEXT("Core");
    auto makeEffect = [&](const TCHAR* name)
    {
        auto* package = CreatePackage(*(effects / name));
        return NewObject<ULiberaSpawnableAsset>(package, name, RF_Public | RF_Standalone | RF_Transient);
    };
    // Bundle: the effect in the drop folder, the library in the library folder, bound to slot 0.
    auto* first = makeEffect(TEXT("Fire"));
    if (!TestTrue(TEXT("Import the bundle"), ULiberaBundleFactory::ImportBundle(*first, bundle, TEXT("fire.lfxbundle"), effects, libraries)))
        return false;
    TArray<FString> slots;
    TestEqual(TEXT("One soft library slot"), first->GetSoftLibrarySlots(slots), 1);
    TestTrue(FString::Printf(TEXT("The slot names the library (%s)"), slots.IsEmpty() ? TEXT("") : *slots[0]),
             !slots.IsEmpty() && slots[0].StartsWith(TEXT("'Shapes' (")) && slots[0].EndsWith(TEXT("output 'Sphere'")));
    auto* library = first->SoftLibraries.IsEmpty() ? nullptr : first->SoftLibraries[0].Get();
    if (!TestNotNull(TEXT("The library is bound"), library)) return false;
    TestTrue(FString::Printf(TEXT("The library is in the library folder (%s)"), *library->GetPathName()),
             library->GetOutermost()->GetName().StartsWith(libraries + TEXT("/Shapes_Sphere_")));
    TestTrue(TEXT("The library is registered"), library->IsRegistered());
    TArray<uint8> bound;
    TArray<FSoftObjectPath> pending;
    FString error;
    auto package = liberafx::SpawnablePackage{};
    TestEqual(TEXT("Read package"), liberafx::loadSpawnablePackage(first->GetPackageBytes().GetData(), first->GetPackageBytes().Num(), package),
              liberafx::Result::Ok);
    TestEqual(TEXT("The bound package plays"), LiberaBindSoftLibraries(*first, first->GetPackageBytes(), package, bound, pending, error),
              ELiberaRuntimeResult::Ok);
    // A second effect from the same bundle reuses the library asset (one file is checked, nothing is searched).
    auto* second = makeEffect(TEXT("Smoke"));
    TestTrue(TEXT("Import the bundle again"), ULiberaBundleFactory::ImportBundle(*second, bundle, TEXT("smoke.lfxbundle"), effects, libraries));
    TestTrue(TEXT("The same library asset is reused"), !second->SoftLibraries.IsEmpty() && second->SoftLibraries[0].Get() == library);
    // A newer revision of the same library updates that asset in place.
    const auto revision = library->LibraryRevision;
    auto newer = bundle;
    {
        auto files = std::vector<liberafx::BundleFile>{};
        TestTrue(TEXT("Read bundle"), liberafx::readBundle(newer.GetData(), newer.Num(), files) && files.size() == 2);
        // .lfxpts: "LFPT", version, id, name, output, kind + 3, then the u64 revision.
        auto at = files[1].offset + 24;
        for (auto text = 0; text < 2; ++text)
        {
            uint32 length = 0;
            FMemory::Memcpy(&length, newer.GetData() + at, 4);
            at += 4 + length;
        }
        at += 4;
        int64 value = revision + 1;
        FMemory::Memcpy(newer.GetData() + at, &value, 8);
    }
    auto* third = makeEffect(TEXT("Spark"));
    TestTrue(TEXT("Import a newer bundle"), ULiberaBundleFactory::ImportBundle(*third, newer, TEXT("spark.lfxbundle"), effects, libraries));
    TestTrue(TEXT("The newer revision updates the same asset"), third->SoftLibraries[0].Get() == library && library->LibraryRevision == revision + 1);
    // Swap: another library of the same output fits; a curve does not, with the reason.
    auto* smallLibrary = NewObject<ULiberaLibraryAsset>();
    auto* curveLibrary = NewObject<ULiberaLibraryAsset>();
    TestEqual(TEXT("Small library"), smallLibrary->SetLibraryBytes(small), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Curve library"), curveLibrary->SetLibraryBytes(curve), ELiberaRuntimeResult::Ok);
    TestTrue(FString::Printf(TEXT("A library of the same output binds (%s)"), *error), second->SetSoftLibrary(0, smallLibrary, error));
    TestEqual(TEXT("Swapped, it plays"), LiberaBindSoftLibraries(*second, second->GetPackageBytes(), package, bound, pending, error),
              ELiberaRuntimeResult::Ok);
    auto rebound = liberafx::SpawnablePackage{};
    TestTrue(TEXT("Swapped, it reads the other library"), liberafx::loadSpawnablePackage(bound.GetData(), bound.Num(), rebound) == liberafx::Result::Ok &&
                                                          rebound.softLibraries[0].key != package.softLibraries[0].key && liberafx::missingLibraries(rebound) == 0);
    TestFalse(TEXT("A curve does not fit a points slot"), second->SetSoftLibrary(0, curveLibrary, error));
    TestTrue(FString::Printf(TEXT("The refusal says why (%s)"), *error), error.Contains(TEXT("a curve")) && error.Contains(TEXT("'Shapes' (")));
    TestTrue(TEXT("The refused library is not bound"), second->SoftLibraries[0].Get() == smallLibrary);
    TestFalse(TEXT("No slot 1"), second->SetSoftLibrary(1, smallLibrary, error));
    // Attribute layout: frozen points store no Tangent, so they fit an effect that reads Position and Normal but not one
    // that reads Tangent; the refusal names the column.
    auto* frozenLibrary = NewObject<ULiberaLibraryAsset>();
    TestEqual(TEXT("Frozen library"), frozenLibrary->SetLibraryBytes(frozen), ELiberaRuntimeResult::Ok);
    TestTrue(FString::Printf(TEXT("Frozen points fit a Position and Normal reader (%s)"), *error), second->SetSoftLibrary(0, frozenLibrary, error));
    auto* tangent = makeEffect(TEXT("Tangent"));
    TestEqual(TEXT("Tangent effect"), tangent->SetPackageBytes(tangentEffect), ELiberaRuntimeResult::Ok);
    TestTrue(FString::Printf(TEXT("A Procedural Model library fits the Tangent reader (%s)"), *error), tangent->SetSoftLibrary(0, smallLibrary, error));
    TestFalse(TEXT("Frozen points do not fit the Tangent reader"), tangent->SetSoftLibrary(0, frozenLibrary, error));
    TestTrue(FString::Printf(TEXT("The refusal names the column (%s)"), *error), error.Contains(TEXT("'Tangent' of type Float4")));
    TestTrue(TEXT("Rebind the small library"), second->SetSoftLibrary(0, smallLibrary, error));
    // Unbound: NotReady, the message names the library and its id.
    TestTrue(TEXT("Unbind"), second->SetSoftLibrary(0, nullptr, error));
    TestEqual(TEXT("Unbound, it waits"), LiberaBindSoftLibraries(*second, second->GetPackageBytes(), package, bound, pending, error),
              ELiberaRuntimeResult::NotReady);
    TestTrue(FString::Printf(TEXT("The wait names the library (%s)"), *error), error.Contains(TEXT("'Shapes' (")) && error.Contains(TEXT("Soft Libraries[0]")));
    // Scale: many effects bound to one library asset; one registration serves them all.
    constexpr auto effectCount = 256;
    auto played = 0;
    for (auto index = 0; index < effectCount; ++index)
    {
        auto* effect = NewObject<ULiberaSpawnableAsset>();
        if (effect->SetPackageBytes(first->GetPackageBytes()) != ELiberaRuntimeResult::Ok || !effect->SetSoftLibrary(0, library, error)) continue;
        played += LiberaBindSoftLibraries(*effect, effect->GetPackageBytes(), package, bound, pending, error) == ELiberaRuntimeResult::Ok &&
                  liberafx::loadSpawnablePackage(bound.GetData(), bound.Num(), rebound) == liberafx::Result::Ok &&
                  liberafx::missingLibraries(rebound) == 0 ? 1 : 0;
    }
    TestEqual(TEXT("Every effect binds the shared library"), played, effectCount);
    std::array<std::uint8_t, 16> key{};
    TestTrue(TEXT("Register once more"), liberafx::registerLibraryFile(library->GetLibraryBytes().GetData(), library->GetLibraryBytes().Num(), key));
    TestTrue(TEXT("Unregister that"), liberafx::unregisterLibrary(key));
    TestEqual(TEXT("Still registered by the asset alone"), liberafx::missingLibraries(rebound), 0u);
    for (auto* asset : {first, second, third, tangent})
    {
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
    }
    library->ClearFlags(RF_Public | RF_Standalone);
    library->MarkAsGarbage();
    return true;
}
#endif
