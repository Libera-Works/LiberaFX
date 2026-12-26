#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGpuEffectRuntime.h"
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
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
        world->DestroyWorld(false);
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
        world->DestroyWorld(false);
    }
    return !HasAnyErrors();
}
#endif
