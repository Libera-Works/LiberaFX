#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DecalComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompiler.h"

// #302 a project's own renderer that nobody registered (project-renderer.lfxp, Tests/ProjectRendererFixture.cs), as Unity's
// LiberaProjectRendererVerification and Godot's project_renderer_smoke: the effect plays and its decal is placed, the two draws
// of the project's renderer are not. They are counted when their scope starts (the root and one instance of a group), the
// statistics name the renderer, and one warning says it, once per name and run. project-renderer.decal.lfxp is the same
// effect with decals in place of those draws. The Light Renderers of CPU and GPU particles (#150, Tests/LightsFixture.cs) are left out the
// same way until Unreal makes lights. -LiberaVisualCheckFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaProjectRendererMissingTest, "Libera.Runtime.ProjectRendererMissing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaProjectRendererMissingTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    AddExpectedMessage(TEXT("no renderer 'tests.renderers.fx/Rings' is registered, so its draw is left out."), ELogVerbosity::Warning,
        EAutomationExpectedMessageFlags::Contains, 1);
    AddExpectedMessage(TEXT("no renderer 'Light Renderer' is registered, so its draw is left out."), ELogVerbosity::Warning,
        EAutomationExpectedMessageFlags::Contains, -1); // another test of this run may have said it
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    const auto play = [&](const TCHAR* file, int32 decalCount, int64 leftOut, const TCHAR* name = TEXT("tests.renderers.fx/Rings"))
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString(TEXT("Read ")) + file, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file)))) return;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString(TEXT("Accept ")) + file, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto played = effect->Play();
        if (TestEqual(FString::Printf(TEXT("Play %s: %s"), file, *effect->LastError), played, ELiberaRuntimeResult::Ok))
        {
            for (auto frame = 0; frame < 6; ++frame)
            {
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                LiberaTestFrame::End();
                if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation(); // #518: the editor shows a decal when its shaders are there
            }
            TArray<UDecalComponent*> decals;
            actor->GetComponents<UDecalComponent>(decals);
            decals.RemoveAll([](const UDecalComponent* decal) { return !decal || !decal->IsVisible(); });
            TestEqual(FString(file) + TEXT(": decals"), decals.Num(), decalCount);
            auto statistics = FLiberaEffectStatistics{};
            TestTrue(TEXT("Statistics"), effect->GetStatistics(statistics));
            const auto* counter = statistics.Counters.FindByPredicate([](const auto& item) { return item.Id == TEXT("rendererMissing"); });
            if (TestNotNull(TEXT("The counter rendererMissing"), counter))
                TestEqual(FString(file) + TEXT(": draws left out"), counter->Value, leftOut);
            TestEqual(FString(file) + TEXT(": the missing renderers"), FString::Join(statistics.MissingRenderers, TEXT(", ")),
                FString(leftOut == 0 ? TEXT("") : name));
            effect->Stop();
        }
        actor->Destroy();
    };
    play(TEXT("project-renderer.decal.lfxp"), 9, 0);
    play(TEXT("project-renderer.lfxp"), 1, 2);
    play(TEXT("project-renderer.lfxp"), 1, 2);
    play(TEXT("lights.lfxp"), 0, 1, TEXT("Light Renderer"));
    play(TEXT("lights-gpu.lfxp"), 0, 1, TEXT("Light Renderer"));
    return !HasAnyErrors();
}

#endif
