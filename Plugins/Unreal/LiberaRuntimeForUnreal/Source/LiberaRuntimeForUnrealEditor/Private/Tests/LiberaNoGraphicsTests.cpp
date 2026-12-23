#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGameApiScene.h"
#include "LiberaTestSkip.h"
#include "Engine/Engine.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

// #390: a server without graphics plays effects and hears their Signals at the same steps as a game that draws. The main run plays
// the table with a graphics device and skips with {rhi:null}; the runner then plays it again in an editor with -nullrhi. Unity's
// LiberaNoGraphicsVerification and Godot's no_graphics_smoke have the same rows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNoGraphicsTest, "Libera.Runtime.NoGraphics", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaNoGraphicsTest
{
using namespace LiberaGameApiTest;

struct FRow
{
    const TCHAR* File;
    int32 ActAfter; // the step after which the game acts
    const TCHAR* Action; // "finish" or the name of a Signal
    TArray<double> Value; // of the Signal
    int32 Steps;
    const TCHAR* Heard; // "step:Signal" and "step:state", in order
    bool bDraws = false; // #390, not done yet: an effect that draws a Procedural Material is refused without a graphics device
};

static void PlayRow(FGameScene& scene, const FString& fixtures, const FRow& row)
{
    auto* asset = scene.Read(FPaths::Combine(fixtures, row.File));
    if (!asset) return;
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto heard = TArray<FString>{};
    auto step = 0;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event) { heard.Add(FString::Printf(TEXT("%d:%s"), step, *event.Name)); };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    if (!scene.Play()) return;
    auto state = effect->GetState();
    for (step = 1; step <= row.Steps && effect->IsPlaying(); ++step)
    {
        scene.Step();
        if (effect->GetState() != state)
        {
            state = effect->GetState();
            heard.Add(FString::Printf(TEXT("%d:%s"), step, *StaticEnum<ELiberaEffectState>()->GetNameStringByValue(static_cast<int64>(state))));
        }
        if (step != row.ActAfter) continue;
        const auto action = FString{row.Action};
        const auto result = action == TEXT("finish") ? effect->Finish()
            : row.Value.IsEmpty() ? effect->SendSignal(action) : effect->SendSignalValues(action, row.Value);
        scene.Test.TestEqual(*FString::Printf(TEXT("%s takes %s"), row.File, row.Action), result, kLbOk);
    }
    scene.Test.TestEqual(row.File, FString::Join(heard, TEXT(" ")), FString{row.Heard});
}

// What cannot run without a graphics device is refused with a reason. A fluid took the whole process down.
static void Refuses(FGameScene& scene, const FString& file)
{
    auto* asset = scene.Read(file);
    if (!asset) return;
    scene.Place(asset);
    scene.Check(scene.Effect->Play() != kLbOk && scene.Effect->GetState() == ELiberaEffectState::Failed && !scene.Effect->LastError.IsEmpty(),
        *FString::Printf(TEXT("%s is refused with a reason"), *file));
    scene.Step(2);
}
}

bool FLiberaNoGraphicsTest::RunTest(const FString&)
{
    using namespace LiberaNoGraphicsTest;
    auto gameIo = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    const auto fixtures = FPaths::GetPath(FPaths::GetPath(gameIo));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), scene.World)) return false;
    ON_SCOPE_EXIT { scene.World->DestroyWorld(false); };
    const FRow rows[] = {
        {TEXT("effect-node/scope-life.lfxp"), 0, TEXT(""), {}, 45, TEXT("12:innerGone 16:played 30:heldEnded 36:outerGone 41:afterGone")},
        {TEXT("gameio/SignalBindings.lfxp"), 4, TEXT("Ping"), {}, 10, TEXT("1:One 1:Two 5:Pong")},
        {TEXT("gameio/RootGameIo.lfxp"), 4, TEXT("trigger"), {}, 10, TEXT("5:finished")},
        {TEXT("gameio/StartSignalOver.lfxp"), 0, TEXT(""), {}, 5, TEXT("1:born 1:Finished")},
        {TEXT("batch/ElementHits.lfxp"), 4, TEXT("HitFire"), {1, 0, 0}, 40, TEXT(""), true}, // its hit is made of sprites
        {TEXT("finish/finish-cpu-rockets.lfxp"), 30, TEXT("finish"), {}, 150, TEXT("31:Ending 120:Finished"), true},
    };
    for (const auto& row : rows)
        if (!row.bDraws || !GUsingNullRHI) PlayRow(scene, fixtures, row);
    if (!GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:null"), TEXT("The same table without a graphics device."));
    for (const auto* file : {TEXT("f2d/cold-fuel.lfxp"), TEXT("finish/finish-gpu-rockets.lfxp")}) Refuses(scene, FPaths::Combine(fixtures, file));
    return !HasAnyErrors();
}
#endif
