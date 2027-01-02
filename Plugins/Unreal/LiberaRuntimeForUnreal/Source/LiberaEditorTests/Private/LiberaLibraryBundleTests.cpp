#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "LiberaBundleFactory.h"
#include "LiberaEffectComponent.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaLibraryAsset.h"
#include "LiberaLibraryBinding.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "RHIGlobals.h"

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
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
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
    auto own = std::shared_ptr<const liberafx::host::EffectPlan>{}, bound = own, again = own;
    TArray<FSoftObjectPath> pending;
    FString error;
    if (!TestEqual(TEXT("Read package"), liberafx::host::processEffectPlans().getImported(first->GetPackageBytes().GetData(), first->GetPackageBytes().Num(), own),
              liberafx::Result::Ok)) return false;
    TestEqual(TEXT("The bound package plays"), LiberaBindSoftLibraries(*first, own, bound, pending, error), ELiberaRuntimeResult::Ok);
    // #589: the next start finds it, while somebody holds it.
    const auto readings = liberafx::packageReadings();
    TestEqual(TEXT("It plays again"), LiberaBindSoftLibraries(*first, own, again, pending, error), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("and nothing is read for it"), again == bound && liberafx::packageReadings() == readings);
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
    TestEqual(TEXT("Swapped, it plays"), LiberaBindSoftLibraries(*second, own, bound, pending, error), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("Swapped, it reads the other library"), bound && bound->package().softLibraries[0].key != own->package().softLibraries[0].key &&
                                                          liberafx::missingLibraries(bound->package()) == 0);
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
    TestEqual(TEXT("Unbound, it waits"), LiberaBindSoftLibraries(*second, own, bound, pending, error), ELiberaRuntimeResult::NotReady);
    TestTrue(FString::Printf(TEXT("The wait names the library (%s)"), *error), error.Contains(TEXT("'Shapes' (")) && error.Contains(TEXT("Soft Libraries[0]")));
    // Scale: many effects bound to one library asset; one registration serves them all.
    constexpr auto effectCount = 256;
    auto played = 0;
    for (auto index = 0; index < effectCount; ++index)
    {
        auto* effect = NewObject<ULiberaSpawnableAsset>();
        if (effect->SetPackageBytes(first->GetPackageBytes()) != ELiberaRuntimeResult::Ok || !effect->SetSoftLibrary(0, library, error)) continue;
        played += LiberaBindSoftLibraries(*effect, own, bound, pending, error) == ELiberaRuntimeResult::Ok &&
                  liberafx::missingLibraries(bound->package()) == 0 ? 1 : 0;
    }
    TestEqual(TEXT("Every effect binds the shared library"), played, effectCount);
    std::array<std::uint8_t, 16> key{};
    TestTrue(TEXT("Register once more"), liberafx::registerLibraryFile(library->GetLibraryBytes().GetData(), library->GetLibraryBytes().Num(), key));
    TestTrue(TEXT("Unregister that"), liberafx::unregisterLibrary(key));
    TestEqual(TEXT("Still registered by the asset alone"), bound ? liberafx::missingLibraries(bound->package()) : 1u, 0u);
    for (auto* asset : {first, second, third, tangent})
    {
        asset->ClearFlags(RF_Public | RF_Standalone);
        asset->MarkAsGarbage();
    }
    library->ClearFlags(RF_Public | RF_Standalone);
    library->MarkAsGarbage();
    return true;
}

// #290: Stop while Play still loads the effect's soft libraries cancels that Play. Two effects wait for one library
// asset saved to disk and unloaded; one is stopped. Once the other plays, the stopped one must not.
struct FLiberaPendingPlayState
{
    FString Mount, Folder;
    UWorld* World = nullptr;
    TStrongObjectPtr<ULiberaSpawnableAsset> Effect, Broken; // Broken: bound to a library that does not exist
    TWeakObjectPtr<ULiberaEffectComponent> Waiting, Stopped, Failing;
    double Deadline = 0;
    int32 FramesAfter = 0;
    ~FLiberaPendingPlayState()
    {
        if (World)
        {
            LiberaTestWorld::Destroy(World);
            GEngine->DestroyWorldContext(World);
        }
        FPackageName::UnRegisterMountPoint(Mount, Folder);
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
    }
};

DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FLiberaPendingPlayCheck, FAutomationTestBase*, Test,
                                               TSharedPtr<FLiberaPendingPlayState>, State);
bool FLiberaPendingPlayCheck::Update()
{
    auto* waiting = State->Waiting.Get();
    auto* stopped = State->Stopped.Get();
    auto* failing = State->Failing.Get();
    if (!Test->TestTrue(TEXT("The components live"), waiting && stopped && failing)) return true;
    if ((!waiting->IsPlaying() || failing->GetState() == ELiberaEffectState::Loading) && State->FramesAfter == 0)
    {
        if (FPlatformTime::Seconds() < State->Deadline) return false;
        Test->AddError(FString::Printf(TEXT("The effect that was not stopped never played (%s), or the one without its library never played (%s)"),
            *waiting->LastError, *failing->LastError));
        return true;
    }
    if (++State->FramesAfter < 10) return false; // the stopped one's load would have completed in the same frames
    Test->TestFalse(TEXT("An effect stopped while loading does not play"), stopped->IsPlaying());
    Test->TestTrue(TEXT("It is Idle"), stopped->GetState() == ELiberaEffectState::Idle);
    Test->TestNull(TEXT("It has no instance"), stopped->GetNativeHostForFields());
    Test->TestTrue(FString::Printf(TEXT("A library that cannot be loaded: the effect plays without its points (%s)"), *failing->LastError),
        failing->GetState() == ELiberaEffectState::Playing && failing->LastError.IsEmpty());
    failing->Stop();
    waiting->Stop();
    stopped->Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLibraryPendingStopTest, "Libera.Runtime.LibraryPendingStop",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaLibraryPendingStopTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The effect has GPU particles."));
    TArray<uint8> soft, small;
    if (!TestTrue(TEXT("Read the effect"), FFileHelper::LoadFileToArray(soft, *FPaths::Combine(directory, TEXT("gpu-point-set-library-soft.lfxp")))) ||
        !TestTrue(TEXT("Read the library"), FFileHelper::LoadFileToArray(small, *FPaths::Combine(directory, TEXT("gpu-point-set-library-small.lfxpts")))))
        return false;
    const auto id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    auto state = MakeShared<FLiberaPendingPlayState>();
    state->Mount = FString::Printf(TEXT("/LiberaPending%s/"), *id);
    state->Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LiberaPending") / id) + TEXT("/");
    FPackageName::RegisterMountPoint(state->Mount, state->Folder);

    const auto root = FString::Printf(TEXT("/Temp/LiberaPending%s"), *id);
    auto* effectPackage = CreatePackage(*(root / TEXT("Effects/Fire")));
    auto* effect = NewObject<ULiberaSpawnableAsset>(effectPackage, TEXT("Fire"), RF_Public | RF_Standalone | RF_Transient);
    state->Effect.Reset(effect);
    soft[28] = 0; // root GPU particles need a manually ended root, as in the Point Set GPU test
    if (!TestEqual(TEXT("Accept the effect"), effect->SetPackageBytes(soft), ELiberaRuntimeResult::Ok)) return false;
    {
        auto* package = CreatePackage(*(state->Mount + TEXT("Shapes")));
        auto* library = NewObject<ULiberaLibraryAsset>(package, TEXT("Shapes"), RF_Public | RF_Standalone);
        FString error;
        if (!TestEqual(TEXT("Accept the library"), library->SetLibraryBytes(small), ELiberaRuntimeResult::Ok) ||
            !TestTrue(FString::Printf(TEXT("Bind the library (%s)"), *error), effect->SetSoftLibrary(0, library, error)))
            return false;
        FSavePackageArgs args;
        args.TopLevelFlags = RF_Public | RF_Standalone;
        args.SaveFlags = SAVE_NoError;
        if (!TestTrue(TEXT("Save the library"), UPackage::SavePackage(package, library, *(state->Folder + TEXT("Shapes.uasset")), args))) return false;
        library->ClearFlags(RF_Public | RF_Standalone);
        package->ClearFlags(RF_Public | RF_Standalone);
        ResetLoaders(package);
        library->MarkAsGarbage();
        package->MarkAsGarbage();
    }
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    if (!TestNull(TEXT("The library is not loaded"), effect->SoftLibraries[0].Get())) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    state->World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), state->World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(state->World);
    auto spawn = [&](ULiberaSpawnableAsset* asset)
    {
        auto* actor = state->World->SpawnActor<AActor>();
        auto* component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        TestEqual(*FString::Printf(TEXT("Play waits for the library (%s)"), *component->LastError), component->Play(), ELiberaRuntimeResult::Ok);
        TestTrue(TEXT("It is Loading"), component->GetState() == ELiberaEffectState::Loading);
        return component;
    };
    state->Stopped = spawn(effect);
    state->Waiting = spawn(effect);
    AddExpectedMessage(TEXT("/Game/LiberaMissing/Shapes"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1); // the engine's own
    auto* broken = NewObject<ULiberaSpawnableAsset>();
    state->Broken.Reset(broken);
    if (!TestEqual(TEXT("Accept the effect again"), broken->SetPackageBytes(soft), ELiberaRuntimeResult::Ok)) return false;
    broken->SoftLibraries = {TSoftObjectPtr<ULiberaLibraryAsset>(FSoftObjectPath(TEXT("/Game/LiberaMissing/Shapes.Shapes")))};
    state->Failing = spawn(broken);
    TestEqual(TEXT("Stop while loading"), state->Stopped->Stop(), ELiberaRuntimeResult::Ok);
    state->Deadline = FPlatformTime::Seconds() + 60;
    ADD_LATENT_AUTOMATION_COMMAND(FLiberaPendingPlayCheck(this, state));
    return true;
}
#endif
