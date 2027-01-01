#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuVerification.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "RenderingThread.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

// A package with GPU particles that one editor saves plays in the next one.
namespace LiberaSavedPackage
{
const TCHAR* const kLbName = TEXT("/LiberaTestWork/FX_Saved");

bool ReadFixture(TArray<uint8>& bytes)
{
    auto fixture = FString{};
    return FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnableRootGpuFixture="), fixture) && FFileHelper::LoadFileToArray(bytes, *fixture);
}

ULiberaGpuEffectRuntime* FindRuntime(AActor* actor)
{
    auto objects = TArray<UObject*>{};
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    for (auto* object : objects)
        if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) return runtime;
    return nullptr;
}
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSavedPackageWriteTest,
    "Libera.Runtime.SavedPackage.Write",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSavedPackageWriteTest::RunTest(const FString&)
{
    auto root = FString{};
    if (!LiberaTestSkip::MountTwoStepWorkRoot(root)) return LiberaTestSkip::TwoStep(*this, TEXT("write"));
    const auto filename = FPackageName::LongPackageNameToFilename(LiberaSavedPackage::kLbName, FPackageName::GetAssetPackageExtension());
    if (!TestFalse(TEXT("The work root starts empty"), IFileManager::Get().FileExists(*filename))) return false;
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("The fixture -LiberaSpawnableRootGpuFixture loads"), LiberaSavedPackage::ReadFixture(bytes))) return false;
    auto* package = CreatePackage(LiberaSavedPackage::kLbName);
    auto* asset = NewObject<ULiberaSpawnableAsset>(package, TEXT("FX_Saved"), RF_Public | RF_Standalone);
    if (!TestEqual(TEXT("The package is taken"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto args = FSavePackageArgs{};
    args.TopLevelFlags = RF_Public | RF_Standalone;
    args.SaveFlags = SAVE_NoError;
    return TestTrue(TEXT("The asset is saved"), UPackage::SavePackage(package, asset, *filename, args));
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSavedPackagePlayTest,
    "Libera.Runtime.SavedPackage.PlaysInTheNextEditor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSavedPackagePlayTest::RunTest(const FString&)
{
    auto root = FString{};
    if (!LiberaTestSkip::MountTwoStepWorkRoot(root)) return LiberaTestSkip::TwoStep(*this, TEXT("read"));
    auto* asset = LoadObject<ULiberaSpawnableAsset>(nullptr, *(FString(LiberaSavedPackage::kLbName) + TEXT(".FX_Saved")));
    if (!TestNotNull(TEXT("The saved asset loads"), asset)) return false;
    auto bytes = TArray<uint8>{};
    TestTrue(TEXT("It has the bytes of the fixture"), LiberaSavedPackage::ReadFixture(bytes) && TArray<uint8>(asset->GetPackageBytes()) == bytes);
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSavedPackageWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("A world of its own"), world)) return false;
    world->AddToRoot(); // the garbage collection below
    auto* actor = world->SpawnActor<AActor>();
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    const auto advance = [&]
    {
        component->TickComponent(0.25f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0.25f);
        FlushRenderingCommands();
    };
    const auto lives = [&](const TCHAR* what)
    {
        auto report = FString{};
        auto* runtime = LiberaSavedPackage::FindRuntime(actor);
        TestTrue(what, runtime && FLiberaGpuVerification::VerifyGpuSmoke(*runtime, report));
        AddInfo(report);
        return runtime;
    };
    TestEqual(TEXT("The component takes it"), component->SetPackage(asset), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("It plays"), component->Play(), ELiberaRuntimeResult::Ok);
    advance();
    lives(TEXT("Its GPU particles live"));
    TestNotEqual(TEXT("An asset without a package is refused"), component->SetPackage(NewObject<ULiberaSpawnableAsset>()), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("The one that plays goes on"), component->Package == asset && component->IsPlaying());
    CollectGarbage(RF_NoFlags);
    advance();
    const auto* before = lives(TEXT("They live on after a garbage collection"));
    const auto time = before ? before->GetSimulationTime() : 0;
    TestEqual(TEXT("It starts again"), component->Restart(), ELiberaRuntimeResult::Ok);
    advance();
    const auto* fresh = lives(TEXT("A new start has particles of its own"));
    TestTrue(TEXT("and its own time"), fresh && fresh->GetSimulationTime() < time);
    component->Stop();
    TestTrue(TEXT("Stop keeps the asset and no GPU particles"), component->Package == asset && !component->IsPlaying() && component->GetGpuInstanceCount() == 0);
    world->RemoveFromRoot();
    LiberaTestWorld::Destroy(world);
    return true;
}

#endif
