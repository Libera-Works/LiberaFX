#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaGameApiScene.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Engine/Engine.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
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
};

// What the renderer of this effect holds to draw with.
static int32 Draws(const ULiberaEffectComponent& effect)
{
    int32 objects = 0, primitives = 0, opaque = 0, particles = 0, live = 0, capacity = 0;
    uint64 bytes = 0;
    effect.GetNativeRenderSubmissionStats(objects, primitives, opaque, particles, live, capacity, bytes);
    return objects + primitives + opaque + particles;
}

static int32 PlayRow(FGameScene& scene, const FString& fixtures, const FRow& row)
{
    auto* asset = scene.Read(FPaths::Combine(fixtures, row.File));
    if (!asset) return 0;
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto heard = TArray<FString>{};
    auto step = 0;
    scene.Listener->OnAnySignal = [&](const FLiberaGameIoEvent& event) { heard.Add(FString::Printf(TEXT("%d:%s"), step, *event.Name)); };
    ON_SCOPE_EXIT { scene.Listener->OnAnySignal = nullptr; };
    if (!scene.Play()) return 0;
    auto made = 0;
    auto state = effect->GetState();
    for (step = 1; step <= row.Steps && effect->IsPlaying(); ++step)
    {
        scene.Step();
        made = FMath::Max(made, Draws(*effect));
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
    return made;
}

// GPU particles that live forever in an effect that ends when idle: refused with and without graphics, for the same reason.
static void RefusesWithoutEnd(FGameScene& scene, const FString& file)
{
    auto bytes = TArray<uint8>{};
    if (!scene.Test.TestTrue(*file, FFileHelper::LoadFileToArray(bytes, *file))) return;
    bytes[28] = 1; // End automatically when idle
    const auto changed = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NoGraphics"), TEXT("forever-idle.lfxp"));
    if (!scene.Test.TestTrue(*changed, FFileHelper::SaveArrayToFile(bytes, *changed))) return;
    auto* asset = scene.Read(changed);
    if (!asset) return;
    scene.Place(asset);
    scene.Check(scene.Effect->Play() != kLbOk && scene.Effect->LastError.Contains(TEXT("no known longest lifetime")),
        *FString::Printf(TEXT("An effect without an end is refused: %s"), *scene.Effect->LastError));
}

// Reads the Scene Depth, so a run without graphics warns: once, however often it plays.
static void WarnsOnce(FGameScene& scene, const FString& file)
{
    if (GUsingNullRHI)
        scene.Test.AddExpectedMessage(TEXT("There is no graphics device, so these values from the GPU stay empty: Scene Depth\\. ")
            TEXT("An output that depends on them sends 0 or \"no hit\"\\. The outputs of this effect: hit\\."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    auto* asset = scene.Read(file);
    if (!asset) return;
    for (auto play = 0; play < 2; ++play)
    {
        scene.Place(asset);
        if (!scene.Play()) return;
        scene.Step(5);
        scene.Check(scene.Effect->IsPlaying(), *file);
    }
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
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(scene.World); };
    const FRow rows[] = {
        {TEXT("effect-node/scope-life.lfxp"), 0, TEXT(""), {}, 45, TEXT("12:innerGone 16:played 30:heldEnded 36:outerGone 41:afterGone")},
        {TEXT("gameio/SignalBindings.lfxp"), 4, TEXT("Ping"), {}, 10, TEXT("1:One 1:Two 5:Pong")},
        {TEXT("gameio/RootGameIo.lfxp"), 4, TEXT("trigger"), {}, 10, TEXT("5:finished")},
        {TEXT("gameio/StartSignalOver.lfxp"), 0, TEXT(""), {}, 5, TEXT("1:born 1:Finished")},
        {TEXT("batch/ElementHits.lfxp"), 4, TEXT("HitFire"), {1, 0, 0}, 40, TEXT("")}, // its hit is made of sprites
        {TEXT("finish/finish-cpu-rockets.lfxp"), 30, TEXT("finish"), {}, 150, TEXT("31:Ending 120:Finished")},
        // GPU particles and a fluid: only they do not run. The effect waits for them by time.
        {TEXT("finish/finish-auto.lfxp"), 0, TEXT(""), {}, 40, TEXT("1:Ending 32:finished 32:Finished")},
        {TEXT("finish/finish-gpu-rockets-auto.lfxp"), 0, TEXT(""), {}, 250, TEXT("1:Ending 245:Finished")},
        {TEXT("f2d/cold-fuel.lfxp"), 0, TEXT(""), {}, 20, TEXT("")},
    };
    auto made = 0; // the most that one row made to draw with
    for (const auto& row : rows) made = FMath::Max(made, PlayRow(scene, fixtures, row));
    TestEqual(TEXT("Something is made to be drawn"), made != 0, !GUsingNullRHI);
    WarnsOnce(scene, FPaths::Combine(fixtures, TEXT("sd/cpu-scene-depth-hit.lfxp")));
    RefusesWithoutEnd(scene, FPaths::Combine(fixtures, TEXT("finish/finish-forever.lfxp")));
    if (!GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:null"), TEXT("The same table without a graphics device."));
    return !HasAnyErrors();
}
#endif
