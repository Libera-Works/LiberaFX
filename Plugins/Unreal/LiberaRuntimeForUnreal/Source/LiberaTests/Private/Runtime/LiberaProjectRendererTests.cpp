#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DecalComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderers.h"
#include "ShaderCompiler.h"

// #302 a project's own renderer that nobody registered (project-renderer.lfxp, Tests/ProjectRendererFixture.cs), as Unity's
// LiberaProjectRendererVerification and Godot's project_renderer_smoke: the effect plays and its decal is placed, the two draws
// of the project's renderer are not. They are counted when their scope starts (the root and one instance of a group), the
// statistics name the renderer, and one warning says it, once per name and run. project-renderer.decal.lfxp is the same
// effect with decals in place of those draws. -LiberaVisualCheckFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaProjectRendererMissingTest, "Libera.Runtime.ProjectRendererMissing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaProjectRendererMissingTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    AddExpectedMessage(TEXT("no renderer 'tests.renderers.fx/Rings' is registered, so its draw is left out."), ELogVerbosity::Warning,
        EAutomationExpectedMessageFlags::Contains, 1);
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto play = [&](const TCHAR* file, int32 decalCount, int64 leftOut)
    {
        TArray<uint8> bytes;
        if (!TestTrue(FString(TEXT("Read ")) + file, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file)))) return;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString(TEXT("Accept ")) + file, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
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
                FString(leftOut == 0 ? TEXT("") : TEXT("tests.renderers.fx/Rings")));
            effect->Stop();
        }
        actor->Destroy();
    };
    play(TEXT("project-renderer.decal.lfxp"), 9, 0);
    play(TEXT("project-renderer.lfxp"), 1, 2);
    play(TEXT("project-renderer.lfxp"), 1, 2);
    return !HasAnyErrors();
}

// #302 the same effect with its renderer registered, while it plays and before: what the project's code is told, in which order, and that
// it may unregister itself and destroy its effect. Then the sample of docs/site/project-renderers.md draws it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaProjectRendererDrawnTest, "Libera.Runtime.ProjectRendererDrawn",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

TUniquePtr<ILiberaRenderer> MakeSampleRings(); // LiberaProjectRendererSample.cpp

namespace
{
const TCHAR* const RingsName = TEXT("tests.renderers.fx/Rings");
const TCHAR* const RingsType = TEXT("30200000-0000-4000-8000-000000000001");

struct FRingsLog
{
    FString Calls;
    FLiberaRendererSetup Setup;
    TArray<FVector> Places;
};
struct FRingsTest
{
    TArray<TSharedPtr<FRingsLog>> All;
    TFunction<void(FRingsLog&, const FLiberaRendererFrame&)> Drawing;
};
class FTestRings final : public ILiberaRenderer
{
public:
    explicit FTestRings(FRingsTest& test) : Test(test), Log(MakeShared<FRingsLog>()) { Test.All.Add(Log); }
    void Begin(const FLiberaRendererSetup& setup) override
    {
        Log->Calls += TEXT("b");
        Log->Setup = setup;
    }
    void Draw(const FLiberaRendererFrame& frame) override
    {
        Log->Calls += TEXT("d");
        Log->Places.Reset();
        for (const auto& place : frame.Column<FVector3f>(TEXT("position"))) Log->Places.Add(frame.Origin() + FVector(place));
        if (Test.Drawing) Test.Drawing(*Log, frame);
        Log->Calls += TEXT(".");
    }
    void End() override { Log->Calls += TEXT("e"); }

private:
    FRingsTest& Test;
    TSharedRef<FRingsLog> Log;
};
}

bool FLiberaProjectRendererDrawnTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaVisualCheckFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaVisualCheckFixtures"));
    AddExpectedMessage(TEXT("so its draw is left out."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1); // the first time in a run
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto rings = FRingsTest{};
    ON_SCOPE_EXIT
    {
        FLiberaRenderers::Unregister(RingsName);
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read the effect"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("project-renderer.lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept the effect"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    const auto play = [&]
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto played = effect->Play();
        TestEqual(FString(TEXT("Play: ")) + effect->LastError, played, ELiberaRuntimeResult::Ok);
        return effect;
    };
    const auto step = [&](ULiberaEffectComponent* effect)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    };
    const auto enlist = [&](const TCHAR* typeId) { return FLiberaRenderers::Register(RingsName, typeId, [&rings] { return MakeUnique<FTestRings>(rings); }); };
    const auto missing = [](const ULiberaEffectComponent* effect)
    {
        auto statistics = FLiberaEffectStatistics{};
        return effect->GetStatistics(statistics) ? statistics.MissingRenderers.Num() : -1;
    };

    TestTrue(TEXT("Registered with another type id"), enlist(TEXT("30200000-0000-4000-8000-000000000002")));
    auto* effect = play();
    step(effect);
    TestEqual(TEXT("The type id is checked, too: objects"), rings.All.Num(), 0);
    TestEqual(TEXT("The type id is checked, too: missing"), missing(effect), 1);
    enlist(RingsType); // while the effect plays
    step(effect);
    TestEqual(TEXT("One object for each draw of each instance"), rings.All.Num(), 2);
    TestEqual(TEXT("Nothing is missing any more"), missing(effect), 0);
    step(effect);
    for (const auto& one : rings.All)
    {
        TestEqual(TEXT("Begun once, drawn each frame"), one->Calls, FString(TEXT("bd.d.")));
        const auto apart = one->Places.Num() == 5 ? 100.0 : 200.0; // the Draw Matrix of "Cell"
        TestTrue(TEXT("5 or 3 particles"), one->Places.Num() == 5 || one->Places.Num() == 3);
        auto row = one->Places;
        row.Sort([](const FVector& a, const FVector& b) { return a.Y < b.Y; }); // they come from far to near, so not in the order of their row
        for (auto index = 1; index < row.Num(); ++index)
            TestEqual(TEXT("Centimetres between the particles"), FVector::Dist(row[index - 1], row[index]), apart, 0.1);
        const auto& setup = one->Setup;
        TestTrue(TEXT("The setup names the effect"), setup.Effect.Get() == effect);
        TestTrue(TEXT("The card's own parameters"), setup.Int(TEXT("rings")) == 3 && setup.Bool(TEXT("filled")) && setup.Text(TEXT("label")) == TEXT("A") &&
            setup.Vector(TEXT("tint")) == FVector4(1, 0.5, 0.25, 1) && setup.Float(TEXT("none"), 7) == 7);
    }
    const auto early = rings.All;
    effect->GetOwner()->SetActorScale3D(FVector(2));
    enlist(RingsType); // again, as a reload does
    step(effect);
    for (const auto& one : early) TestTrue(TEXT("A second registration ends the running draws: ") + one->Calls, one->Calls.EndsWith(TEXT(".e")));
    if (TestEqual(TEXT("and begins new ones"), rings.All.Num(), 4) && TestTrue(TEXT("with a parent"), rings.All[2]->Setup.Parent.IsValid()))
        TestEqual(TEXT("that has no scale of its owner"), rings.All[2]->Setup.Parent->GetComponentScale(), FVector::OneVector);
    FLiberaRenderers::Unregister(RingsName);
    for (const auto& one : rings.All)
    {
        TestTrue(TEXT("Unregistered: every draw has ended once: ") + one->Calls, one->Calls.EndsWith(TEXT(".e")));
        TestFalse(TEXT("The parent is gone"), one->Setup.Parent.IsValid());
    }
    step(effect);
    effect->GetOwner()->Destroy();

    rings.All.Reset();
    enlist(RingsType);
    effect = play();
    rings.Drawing = [&](FRingsLog& one, const FLiberaRendererFrame& frame)
    {
        FLiberaRenderers::Unregister(RingsName);
        effect->GetOwner()->Destroy();
        TestTrue(TEXT("What the code uses lives until it returns"), frame.Ids().Num() == one.Places.Num() && !one.Calls.Contains(TEXT("e")));
    };
    step(effect);
    rings.Drawing = nullptr;
    if (TestEqual(TEXT("An effect that its renderer destroys begins no other object"), rings.All.Num(), 1))
        TestEqual(TEXT("and ends this one once"), rings.All[0]->Calls, FString(TEXT("bd.e")));

    FLiberaRenderers::Register(RingsName, RingsType, [] { return MakeSampleRings(); });
    effect = play();
    step(effect);
    TArray<UStaticMeshComponent*> shown;
    effect->GetOwner()->GetComponents<UStaticMeshComponent>(shown);
    shown.RemoveAll([](const UStaticMeshComponent* item) { return !item->IsVisible(); });
    TestEqual(TEXT("The sample of the guide shows a sphere for each of the 5 and 3 particles"), shown.Num(), 8);
    auto* actor = effect->GetOwner();
    effect->Stop();
    actor->GetComponents<UStaticMeshComponent>(shown);
    TestEqual(TEXT("They go with the effect"), shown.Num(), 0);
    actor->Destroy();
    return !HasAnyErrors();
}

#endif
