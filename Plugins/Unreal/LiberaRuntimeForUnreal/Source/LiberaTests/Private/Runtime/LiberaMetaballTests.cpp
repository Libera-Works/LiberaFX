#if WITH_DEV_AUTOMATION_TESTS

// CPU and GPU Metaball Renderers (docs/design/metaball-renderer.md) from the compiler's fixtures
// (CommentImageSmokeTests --metaball-fixture <dir>: cpu-metaball.lfxp, direct-metaball.lfxp, gpu-metaball.lfxp). Each plays
// through the public effect component for a few frames, then is destroyed while its surface is live
// (the CPU batch releases its upload arrays after the primitive; the GPU surface after its render command).

#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableRenderState.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "DynamicMeshBuilder.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMetaballFixtureTest,
    "Libera.Runtime.Spawnable.MetaballFixtures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMetaballFixtureTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMetaballFixtures="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMetaballFixtures"));
    }
    TestEqual(TEXT("Core GPU vertex budget at the default resolution"), liberafx::metaball::GpuVertexBudget(48), 165888u);
    TestEqual(TEXT("Core GPU vertex budget is clamped to the maximum"), liberafx::metaball::GpuVertexBudget(200), 663552u);
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaMetaballWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated metaball world"), world)) return false;

    const auto run = [this, world, &directory](const TCHAR* name, bool gpu)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s fixture reads"), name),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp")))))
            return false;
        auto metadata = liberafx::SpawnablePackage{};
        if (!TestTrue(FString::Printf(TEXT("%s package validates"), name),
                liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), metadata) == liberafx::Result::Ok))
            return false;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("%s package imports"), name), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        auto actor = world->SpawnActor<AActor>();
        auto root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            FlushRenderingCommands();
        };
        if (!TestEqual(FString::Printf(TEXT("%s starts"), name), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError);
            return false;
        }
        for (auto frame = 0; frame < 4; ++frame) step(1.0f / 30.0f);
        const auto builtBefore = FLiberaSpawnableRenderState::MetaballBuilds;
        step(1.0f / 30.0f);
        const auto built = FLiberaSpawnableRenderState::MetaballBuilds - builtBefore;
        TestEqual(FString::Printf(TEXT("%s plays without a renderer error"), name), component->LastResult, ELiberaRuntimeResult::Ok);
        if (!component->LastError.IsEmpty()) AddError(component->LastError);
        if (gpu)
        {
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            auto steps = 0, budget = 0;
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
                    for (const auto& flow : runtime->GetMetaballSteps())
                    {
                        ++steps;
                        budget = runtime->GetMetaballMaxVertices(flow);
                        TestFalse(TEXT("A metaball step is not drawn as sprites"), runtime->GetSpriteSteps().Contains(flow));
                    }
            TestEqual(TEXT("The GPU fixture has one metaball step"), steps, 1);
            TestTrue(TEXT("The GPU metaball surface has a whole-triangle vertex budget"), budget > 0 && budget % 3 == 0);
        }
        else
        {
            // #492: the moving balls are meshed and sent each frame; the Direct one rests and keeps its surface.
            auto objects = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
            auto sent = uint64{};
            component->GetNativeRenderSubmissionStats(objects, primitives, opaque, batches, live, capacity, sent);
            TestEqual(FString::Printf(TEXT("%s: a surface for each renderer"), name), primitives, FCString::Strstr(name, TEXT("shared")) ? 2 : 1);
            const auto rests = FCString::Strstr(name, TEXT("direct")) != nullptr;
            TestEqual(FString::Printf(TEXT("%s: surfaces built in the last frame"), name), built, rests ? uint64{0} : uint64{1});
            TestTrue(FString::Printf(TEXT("%s: %llu bytes sent in the last frame"), name, sent),
                rests ? sent == 0 : sent > sizeof(FDynamicMeshVertex) * 3);
        }
        // Destroy while the surface is live: no use-after-free of the CPU upload arrays or GPU surface.
        component->DestroyComponent();
        FlushRenderingCommands();
        actor->Destroy();
        return true;
    };
    auto success = run(TEXT("cpu-metaball"), false);
    success &= run(TEXT("shared-metaball"), false); // #499: two renderers, one build
    success &= run(TEXT("direct-metaball"), false);
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        LiberaTestSkip::Skip(*this, TEXT("rhi:sm5"), TEXT("the GPU metaball half needs a real SM5 GPU"));
    else
        success &= run(TEXT("gpu-metaball"), true);
    LiberaTestWorld::Destroy(world);
    return success;
}

#endif
