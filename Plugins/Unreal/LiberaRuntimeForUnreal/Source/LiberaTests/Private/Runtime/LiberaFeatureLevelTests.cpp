#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGpuEffectRuntime.h"
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

// #391 (docs/design/target-renderers.md, section 12): an effect starts in a renderer that could not play one of its parts, when that part
// is off at the renderer's Feature Level. In these packages everything that runs on the GPU is off at the level that every renderer has:
// a Fluid 2D and a Fluid 3D beside sprites that stay; a fluid whose texture a ribbon shows; fluids that a GPU particle reads in a
// group further in. Below SM5 no fluid can run, so none may be made. With SM5 they are made and stay off. The editor does not start on such a
// device, but a game does, so this test also runs there: run-ue-tests.py ... -- -game -featureleveles31.
// Fixtures: `CommentImageSmokeTests --draw-order-fixtures <dir>`, given with -LiberaDrawOrderFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidOffAtLevelTest, "Libera.Runtime.FluidOffAtLevel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidOffAtLevelTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    for (const auto* name : {TEXT("2d"), TEXT("3d"), TEXT("texture"), TEXT("nested")})
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(TEXT("Read the package"), FFileHelper::LoadFileToArray(bytes,
                *FPaths::Combine(directory, FString::Printf(TEXT("fluid-off-unreal-%s.lfxp"), name))))) return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        const auto runs = world->GetFeatureLevel() >= ERHIFeatureLevel::SM5;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto started = effect->Play();
        TestEqual(FString::Printf(TEXT("%s starts (%s)"), name, *effect->LastError), started, ELiberaRuntimeResult::Ok);
        for (auto frame = 0; frame < 8 && started == ELiberaRuntimeResult::Ok; ++frame)
        {
            effect->TickComponent(1.f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.f / 60);
            LiberaTestFrame::End();
        }
        TestTrue(FString::Printf(TEXT("%s plays on (%s)"), name, *effect->LastError), effect->LastError.IsEmpty());
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects);
        auto made = 0;
        for (auto* object : objects)
            if (const auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState()) ++made;
        auto draws = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect->GetNativePrimitiveSortInfo(draws);
        AddInfo(FString::Printf(TEXT("%s at %s: %d parts on the GPU, %d draws of the CPU"), name, *LexToString(world->GetFeatureLevel()), made, draws.Num()));
        if (!runs) TestEqual(FString::Printf(TEXT("%s: nothing is made on the GPU"), name), made, 0);
        if (name[1] == TEXT('d')) TestTrue(FString::Printf(TEXT("%s: the sprites are drawn"), name), draws.Num() > 0);
#if WITH_EDITOR // the helpers of the pictures are; the editor's program with -game takes them too, a packaged game does not
        if (name[1] == TEXT('d') && !GUsingNullRHI)
        {
            const auto eye = FVector(-300, 0, 0);
            auto capture = LiberaNativeRenderRhiTests::CreateCapture(*world, FVector::ZeroVector, 400);
            capture.Actor->SetActorLocationAndRotation(eye, (-eye).Rotation());
            auto pixels = TArray<FColor>{};
            TestTrue(FString::Printf(TEXT("%s is seen"), name), LiberaNativeRenderRhiTests::CapturePixels(*world, capture, pixels) &&
                LiberaNativeRenderRhiTests::HasAnyBrightPixels(pixels));
            LiberaTestCapture::Save(name, capture.Target, pixels);
        }
#endif
        effect->Stop();
        effect->DestroyComponent();
        LiberaTestWorld::Destroy(world);
    }
    return !HasAnyErrors();
}

// #549: a part of the GPU that is played without an effect asks the world, as an effect does, and not the device. The editor's mobile
// preview is a world below SM5 on a device that can do more. To draw there stops the editor, because our shaders are made for SM5.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuBelowSm5Test, "Libera.Runtime.GpuPartBelowSm5",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuBelowSm5Test::RunTest(const FString&)
{
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real RHI"));
    for (const auto level : {ERHIFeatureLevel::ES3_1, ERHIFeatureLevel::Num})
    {
        // Without a scene below SM5: the engine makes one only with the global shaders of that level, which an editor for SM5 has not loaded.
        auto init = UWorld::InitializationValues().InitializeScenes(level != ERHIFeatureLevel::ES3_1).AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, level, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        const auto runs = world->GetFeatureLevel() >= ERHIFeatureLevel::SM5;
        const auto name = LexToString(world->GetFeatureLevel());
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto fluid = TStrongObjectPtr<ULiberaGpuEffectRuntime>(NewObject<ULiberaGpuEffectRuntime>(actor, NAME_None, RF_Transient));
        fluid->Initialize(actor);
        TestTrue(FString::Printf(TEXT("%s: the fluid is configured (%s)"), *name, *fluid->LastError),
            fluid->SetFluid2D(liberafx::gpu::Fluid2DSettings{}, 1, FMatrix44f::Identity, true));
        TestEqual(FString::Printf(TEXT("%s: it plays with SM5 only (%s)"), *name, *fluid->LastError), fluid->Play(), runs);
        if (!runs) TestTrue(FString::Printf(TEXT("%s: it says why (%s)"), *name, *fluid->LastError), fluid->LastError.Contains(TEXT("Shader Model 5")));
        fluid->Stop();
        fluid.Reset();
        LiberaTestWorld::Destroy(world);
    }
    return !HasAnyErrors();
}

#if WITH_EDITOR // a packaged game has no such preview, and the engine no such event
// The editor's preview of another renderer changes the level of a world whose effects play. feature-levels-unreal.lfxp: at the mobile
// renderer red and blue, at the others red, green and a GPU sprite. What is off was not read, so the effect begins again.
// The scene stays the one of SM5 and no view draws it: the engine would need the global shaders of ES3.1, which an editor for SM5 has not loaded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRendererChangesTest, "Libera.Runtime.RendererChanges",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaRendererChangesTest::RunTest(const FString&)
{
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real RHI"));
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Read the package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("feature-levels-unreal.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    const auto full = world->GetFeatureLevel();
    auto* actor = world->SpawnActor<AActor>();
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    TestEqual(TEXT("The effect plays: ") + effect->LastError, effect->Play(), ELiberaRuntimeResult::Ok);
    const auto step = [&]
    {
        for (auto frame = 0; frame < 4; ++frame)
        {
            effect->TickComponent(1.f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.f / 60);
            LiberaTestFrame::End();
        }
    };
    struct FParts { int32 Gpu = 0, Cpu = 0; };
    const auto parts = [&]
    {
        auto found = FParts{};
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects);
        for (auto* object : objects)
            if (const auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); IsValid(object) && runtime && runtime->HasRuntimeState()) ++found.Gpu;
        auto draws = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect->GetNativePrimitiveSortInfo(draws);
        found.Cpu = draws.Num();
        AddInfo(FString::Printf(TEXT("%s: %d parts on the GPU, %d draws of the CPU"), *LexToString(world->GetFeatureLevel()), found.Gpu, found.Cpu));
        return found;
    };
    // As UWorld::ShaderPlatformChanged does it, but for the new scene.
    const auto change = [&](ERHIFeatureLevel::Type level)
    {
        effect->UnregisterComponent();
        world->SetFeatureLevel(level);
        FWorldDelegates::OnPreRecreateScene.Broadcast(world);
        effect->RegisterComponent();
    };
    step();
    const auto before = parts();
    TestTrue(TEXT("The full renderer has the GPU sprite"), before.Gpu > 0);
    change(ERHIFeatureLevel::ES3_1);
    TestEqual(TEXT("Nothing of the old renderer is left when the new one draws"), parts().Gpu, 0);
    step();
    TestTrue(TEXT("It plays on in the mobile renderer: ") + effect->LastError, effect->bIsPlaying);
    const auto mobile = parts();
    TestEqual(TEXT("The GPU sprite is off there"), mobile.Gpu, 0);
    TestTrue(TEXT("The sprites that are on there are drawn"), mobile.Cpu > 0);
    effect->SetPaused(true);
    change(full);
    step();
    TestTrue(TEXT("A paused effect stays paused"), effect->IsPaused());
    effect->SetPaused(false);
    step();
    const auto after = parts();
    TestTrue(TEXT("The full renderer has everything again"), after.Gpu == before.Gpu && after.Cpu == before.Cpu);
    effect->Stop();
    change(ERHIFeatureLevel::ES3_1);
    step();
    TestFalse(TEXT("A stopped effect does not begin again"), effect->bIsPlaying);
    world->SetFeatureLevel(full);
    effect->DestroyComponent();
    LiberaTestWorld::Destroy(world);
    return !HasAnyErrors();
}
#endif
#endif
