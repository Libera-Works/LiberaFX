#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "LiberaTestWorld.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "LiberaSequencerTestSection.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "UObject/Package.h"

// #370 (docs/design/clips.md §5): an effect on a Sequencer track. The same table as the notifies (LiberaClipTests.cpp), then
// the editor, where the effect shows the time of the sequence. Fixtures: finish-cpu-rockets.lfxp, finish-cpu-rockets-fixed.lfxp. The sequence is 2 s long and
// the section goes from 0.5 to 1 s where a row does not say another.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSequencerTrackTest, "Libera.Runtime.SequencerTrack",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaSequencerTest
{
constexpr auto kLbStep = 1.0f / 60;
using EReason = ELiberaClipEndReason;

struct FStage
{
    FAutomationTestBase& Test;
    ULiberaSpawnableAsset* Package = nullptr;
    UWorld* World = nullptr;
    TWeakObjectPtr<AActor> Actor; // the garbage may be collected between two steps
    ULiberaEffectComponent* Effect = nullptr;
    ULiberaSequencerTestSection* Section = nullptr;
    ALevelSequenceActor* Stage = nullptr;
    ULevelSequencePlayer* Player = nullptr;
    FString Row;

    bool Check(bool condition, const FString& what) { return Test.TestTrue(*(Row + TEXT(": ") + what), condition); }

    void OpenWorld(EWorldType::Type type)
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(type, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(type).SetCurrentWorld(World);
        if (type != EWorldType::Game) return;
        World->InitializeActorsForPlay(FURL());
        World->GetWorldSettings()->NotifyBeginPlay();
    }

    void CloseWorld()
    {
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
    }

    void Place(const FString& name, double from = 0.5, double to = 1, int32 loops = 0)
    {
        Row = name;
        Actor = World->SpawnActor<AActor>();
        Effect = NewObject<ULiberaEffectComponent>(Actor.Get());
        Effect->bAutoPlay = false;
        Effect->Package = Package;
        Actor->SetRootComponent(Effect);
        Effect->RegisterComponent();

        auto* sequence = NewObject<ULevelSequence>(GetTransientPackage());
        sequence->Initialize();
        auto* scene = sequence->GetMovieScene();
        const auto rate = scene->GetTickResolution();
        scene->SetDisplayRate(FFrameRate(30, 1));
        scene->SetPlaybackRange(0, rate.AsFrameNumber(2).Value);
        const auto binding = scene->AddPossessable(TEXT("Effect"), AActor::StaticClass());
        auto* track = scene->AddTrack<ULiberaEffectTrack>(binding);
        Section = NewObject<ULiberaSequencerTestSection>(track);
        Section->SetRange(TRange<FFrameNumber>(rate.AsFrameNumber(from), rate.AsFrameNumber(to)));
        track->AddSection(*Section);

        FMovieSceneSequencePlaybackSettings settings;
        settings.LoopCount.Value = loops;
        Player = ULevelSequencePlayer::CreateLevelSequencePlayer(World, sequence, settings, Stage);
        Stage->SetBinding(FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(binding)), {Actor.Get()});
    }

    void Step(int32 count = 1)
    {
        for (auto index = 0; index < count; ++index)
        {
            ++GFrameCounter;
            World->Tick(LEVELTICK_All, kLbStep);
            World->SendAllEndOfFrameUpdates();
        }
    }

    bool StepUntil(TFunctionRef<bool()> done, int32 most = 240)
    {
        for (auto index = 0; index < most && !done(); ++index) Step();
        return done();
    }

    double Time() const { return Player->GetCurrentTime().AsSeconds(); }

    void GoTo(double seconds, EUpdatePositionMethod how)
    {
        Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(static_cast<float>(seconds), how));
    }

    FString Told() const
    {
        auto text = FString::Printf(TEXT("%d begins, ends"), Section->Begins);
        for (const auto& end : Section->Ends)
            text += FString::Printf(TEXT(" %s at %.2f"), *StaticEnum<EReason>()->GetNameStringByValue(static_cast<int64>(end.Reason)), end.Progress);
        return text;
    }

    void Expect(EReason reason, float progress, ELiberaEffectState after = ELiberaEffectState::Ending)
    {
        Test.AddInfo(Row + TEXT(": ") + Told());
        if (!Check(Section->Begins == 1 && Section->Ends.Num() == 1, TEXT("one begin and one end, not ") + Told())) return;
        Check(Section->Ends[0].Reason == reason && FMath::Abs(Section->Ends[0].Progress - progress) < 0.08f,
            FString::Printf(TEXT("wanted reason %d at %.2f, got %s"), static_cast<int32>(reason), progress, *Told()));
        Check(Section->StateAtEnd == ELiberaEffectState::Playing && Effect->GetState() == after,
            FString::Printf(TEXT("the effect plays until then, and is %d afterwards"), static_cast<int32>(Effect->GetState())));
    }

    void Clear()
    {
        Player->Stop();
        Stage->Destroy();
        if (Actor.IsValid()) Actor->Destroy();
        Step();
    }
};

struct FRow
{
    const TCHAR* Name;
    TFunction<void(FStage&)> Act; // in the middle of the section
    EReason Reason;
    float Progress;
    double To = 1;
};

static void gameRows(FStage& scene)
{
    const TArray<FRow> rows = {
        {TEXT("the section ends"), [](FStage&) {}, EReason::ReachedEnd, 1},
        {TEXT("the section ends with the sequence"), [](FStage&) {}, EReason::ReachedEnd, 1, 2},
        {TEXT("the game stops the sequence"), [](FStage& s) { s.Player->Stop(); }, EReason::Interrupted, 0.5f},
        {TEXT("a jump behind the section"), [](FStage& s) { s.GoTo(1.5, EUpdatePositionMethod::Jump); }, EReason::Jumped, 0.5f},
        {TEXT("a jump before the section"), [](FStage& s) { s.GoTo(0.1, EUpdatePositionMethod::Jump); s.Player->Pause(); }, EReason::Jumped, 0.5f},
        {TEXT("a jump inside the section"), [](FStage& s) { s.GoTo(0.9, EUpdatePositionMethod::Jump); }, EReason::ReachedEnd, 1},
        {TEXT("a pause and on again"), [](FStage& s)
            {
                s.Player->Pause();
                s.Step(2);
                const auto time = s.Effect->GetEffectTime();
                s.Step(20);
                s.Check(s.Effect->IsPaused() && s.Effect->GetEffectTime() == time && s.Section->Ends.Num() == 0, TEXT("the effect pauses too: ") + s.Told());
                s.Player->Play();
                s.Step(2);
                s.Check(!s.Effect->IsPaused(), TEXT("and goes on"));
            }, EReason::ReachedEnd, 1}};
    for (const auto& row : rows)
    {
        scene.Place(row.Name, 0.5, row.To);
        scene.Player->Play();
        scene.StepUntil([&] { return scene.Time() >= (0.5 + row.To) / 2 - 1e-3; });
        scene.Check(scene.Section->Begins == 1 && scene.Section->Ends.Num() == 0 && scene.Effect->GetState() == ELiberaEffectState::Playing,
            FString::Printf(TEXT("the effect plays in the section at %.2f, %d: "), scene.Time(), static_cast<int32>(scene.Player->IsPlaying())) + scene.Told());
        row.Act(scene);
        scene.StepUntil([&] { return scene.Section->Ends.Num() > 0; });
        scene.Expect(row.Reason, row.Progress);
        scene.Check(scene.StepUntil([&] { return scene.Effect->GetState() == ELiberaEffectState::Finished; }, 400), TEXT("the effect ends"));
        scene.Clear();
    }

    scene.Place(TEXT("backwards"));
    scene.GoTo(1.9, EUpdatePositionMethod::Jump);
    scene.Player->PlayReverse();
    scene.StepUntil([&] { return scene.Section->Ends.Num() > 0; });
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    scene.Place(TEXT("a section shorter than a frame"), 0.504, 0.506);
    scene.Player->Play();
    scene.StepUntil([&] { return scene.Section->Ends.Num() > 0; });
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    for (const auto end : {1.0, 2.0})
    {
        scene.Place(end < 2 ? TEXT("a loop") : TEXT("a loop, the section ends with the sequence"), 0.5, end, 2);
        scene.Player->Play();
        scene.StepUntil([&] { return scene.Section->Ends.Num() == 3; }, 480);
        scene.Check(scene.Section->Begins == 3 && scene.Section->Ends.Num() == 3 && !scene.Section->Ends.ContainsByPredicate(
            [](const FLiberaClipEnd& one) { return one.Reason != EReason::ReachedEnd; }), TEXT("each round begins and ends: ") + scene.Told());
        scene.Clear();
    }

    scene.Place(TEXT("a section over the whole loop"), 0, 2, 2);
    scene.Player->Play();
    scene.Step(300);
    scene.Check(scene.Section->Begins == 1 && scene.Section->Ends.Num() == 0, TEXT("it goes on: ") + scene.Told());
    scene.Clear();

    for (const auto itself : {false, true})
    {
        scene.Place(itself ? TEXT("the project ends it") : TEXT("removed at once"));
        scene.Section->bRemoveAtOnceAtTheEnd = true;
        scene.Section->bEndsItself = itself;
        scene.Player->Play();
        scene.StepUntil([&] { return scene.Section->Ends.Num() > 0; });
        scene.Expect(EReason::ReachedEnd, 1, itself ? ELiberaEffectState::Playing : ELiberaEffectState::Idle);
        scene.Clear();
    }

    // The project's function plays the sequence again, while the end that called it is still being handled.
    for (const auto stopped : {false, true})
    {
        scene.Place(stopped ? TEXT("stopped, and played again in the function") : TEXT("played again in the function"));
        scene.Section->AtFirstEnd = [&scene] { scene.Player->Stop(); scene.Player->Play(); };
        scene.Player->Play();
        scene.StepUntil([&] { return scene.Time() >= 0.75 - 1e-3; });
        if (stopped) scene.Player->Stop();
        scene.StepUntil([&] { return scene.Section->Ends.Num() > 0; });
        scene.Player->Play();
        scene.StepUntil([&] { return scene.Section->Ends.Num() == 2; });
        scene.Test.AddInfo(scene.Row + TEXT(": ") + scene.Told());
        scene.Check(scene.Section->Begins == 2 && scene.Section->Ends.Num() == 2 &&
            scene.Section->Ends[0].Reason == (stopped ? EReason::Interrupted : EReason::ReachedEnd) &&
            scene.Section->Ends[1].Reason == EReason::ReachedEnd, TEXT("it plays twice: ") + scene.Told());
        scene.Clear();
    }

    scene.Place(TEXT("the actor is destroyed"));
    scene.Player->Play();
    scene.StepUntil([&] { return scene.Section->Begins == 1; });
    scene.Actor->Destroy();
    scene.Step(60);
    scene.Check(scene.Section->Ends.Num() == 0, TEXT("the effect has gone with it: ") + scene.Told());
    scene.Clear();
}

// In the editor the effect stands where the sequence stands, also after a step back, and the project's functions do not run.
static void editorRows(FStage& scene)
{
    scene.Place(TEXT("in the editor"));
    for (const auto time : {0.6, 0.9, 0.7, 0.55})
    {
        scene.GoTo(time, EUpdatePositionMethod::Scrub);
        scene.Check(FMath::Abs(scene.Effect->GetEffectTime() - (time - 0.5)) < 0.02,
            FString::Printf(TEXT("the effect shows %.3f s at %.2f"), scene.Effect->GetEffectTime(), time));
    }
    for (const auto time : {1.5, 0.2})
    {
        scene.GoTo(0.7, EUpdatePositionMethod::Scrub);
        scene.GoTo(time, EUpdatePositionMethod::Scrub);
        scene.Check(scene.Effect->GetState() == ELiberaEffectState::Idle, FString::Printf(TEXT("nothing is left at %.1f"), time));
    }
    scene.Check(scene.Section->Begins == 0 && scene.Section->Ends.Num() == 0, scene.Told());
    scene.Clear();

    // The section is in seconds of the sequence: the effect is stepped with them, and its Time Scale makes its own time.
    struct FClock { float Scale; bool bRealTime; };
    for (const auto clock : {FClock{0.5f, false}, FClock{3, false}, FClock{1, true}})
    {
        scene.Place(FString::Printf(TEXT("in the editor, Time Scale %.1f, Use Real Time %d"), clock.Scale, clock.bRealTime ? 1 : 0));
        scene.Effect->TimeScale = clock.Scale;
        scene.Effect->bUseRealTime = clock.bRealTime;
        for (const auto time : {0.6, 0.62, 0.9, 0.7, 0.55})
        {
            scene.GoTo(time, EUpdatePositionMethod::Scrub);
            scene.Check(FMath::Abs(scene.Effect->GetEffectTime() - (time - 0.5) * clock.Scale) < 0.02,
                FString::Printf(TEXT("the effect shows %.3f s at %.2f"), scene.Effect->GetEffectTime(), time));
        }
        scene.Clear();
    }
}

// Shown forwards at 60 frames a second, an effect with a Fixed Step of 30 Hz stands still in every second frame and must not run ahead.
static void fixedStepRow(FStage& scene)
{
    scene.Place(TEXT("in the editor, Fixed Step"));
    for (auto frame = 0; frame < 30; ++frame)
    {
        const auto seconds = frame / 60.0;
        scene.GoTo(0.5 + seconds, EUpdatePositionMethod::Scrub);
        scene.Check(FMath::Abs(scene.Effect->GetEffectTime() - seconds) < 1.0 / 30 + 0.005,
            FString::Printf(TEXT("the effect shows %.3f s at %.3f"), scene.Effect->GetEffectTime(), seconds));
    }
    scene.Clear();
}
}

bool FLiberaSequencerTrackTest::RunTest(const FString&)
{
    using namespace LiberaSequencerTest;
    FString directory;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), directory);
    TArray<uint8> bytes, fixedStep;
    if (!TestTrue(TEXT("Read finish-cpu-rockets.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("finish-cpu-rockets.lfxp")))) ||
        !TestTrue(TEXT("Read finish-cpu-rockets-fixed.lfxp"), FFileHelper::LoadFileToArray(fixedStep, *FPaths::Combine(directory, TEXT("finish-cpu-rockets-fixed.lfxp"))))) return false;
    FStage scene{*this};
    scene.Package = NewObject<ULiberaSpawnableAsset>();
    scene.Package->AddToRoot();
    if (!TestEqual(TEXT("Accept the package"), scene.Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    scene.OpenWorld(EWorldType::Game);
    gameRows(scene);
    scene.CloseWorld();
    scene.OpenWorld(EWorldType::EditorPreview);
    editorRows(scene);
    if (TestEqual(TEXT("Accept the package with a Fixed Step"), scene.Package->SetPackageBytes(fixedStep), ELiberaRuntimeResult::Ok)) fixedStepRow(scene);
    scene.CloseWorld();
    scene.Package->RemoveFromRoot();
    return !HasAnyErrors();
}
#endif
