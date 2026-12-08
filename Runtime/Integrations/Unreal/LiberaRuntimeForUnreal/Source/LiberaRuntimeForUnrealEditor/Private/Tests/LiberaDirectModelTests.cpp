#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

// Direct Draw with a CPU Model Renderer: one engine Cube drawn at the Draw Matrix for as long as
// the effect plays. Fixture: CommentImageSmokeTests --direct-draw-fixture PATH model.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDirectModelTest, "Libera.Editor.DirectDraw.Model",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaDirectModelTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDirectModelFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaDirectModelFixture=<absolute direct-model.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Direct Draw model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Direct Draw model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    if (!TestEqual(*FString::Printf(TEXT("Direct Draw model plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    for (const auto seconds : {0.0f, 0.5f, 10.0f})
    {
        component->TickComponent(seconds, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        FlushRenderingCommands();
        auto logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
        auto submitted = uint64{};
        component->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, submitted);
        if (!TestTrue(*FString::Printf(TEXT("One drawn model after %.1f s (batches %d, live %d): %s"),
                seconds, batches, live, *component->LastError), batches == 1 && live == 1))
            return false;
    }
    component->Stop();
    return true;
}
#endif
