#if WITH_DEV_AUTOMATION_TESTS
#include "AnimPreviewInstance.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "LiberaClipTestStage.h"
#include "UObject/Package.h"

// #370 (docs/design/clips.md §3, "Preview in the animation editor"): the time of an animation is moved by hand in a world like
// that of the animation editor, with the editor's own mesh component and player. The effect of a notify is at the seconds that
// the game would have reached; it starts again when the time goes back, and goes on when the animation plays.
// Fixture: finish-cpu-rockets.lfxp (`LiberaFx.Tests --finish-fixtures <dir>`).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipPreviewTest, "Libera.Editor.ClipPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaClipTest
{
constexpr const TCHAR* kLbWalkFolder = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/");

struct FPreview
{
    FStage& Scene;
    UDebugSkelMeshComponent* Body = nullptr;

    UAnimPreviewInstance& Player() const { return *Body->PreviewInstance; }

    void Open(const TCHAR* row, USkeletalMesh* mesh, UAnimSequenceBase* animation)
    {
        Scene.Row = row;
        FStage::Log() = {};
        Scene.Actor = Scene.World->SpawnActor<AActor>();
        Body = NewObject<UDebugSkelMeshComponent>(Scene.Actor.Get());
        Scene.Actor->SetRootComponent(Body);
        Body->SetSkeletalMesh(mesh);
        Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Body->RegisterComponent();
        Body->EnablePreview(true, animation);
        Player().SetPlaying(false);
    }

    // As the scrub bar of the animation editor does it, with the notifies on the way.
    void Move(float time)
    {
        Player().SetPosition(time);
        Scene.Step();
    }

    void Close()
    {
        if (auto* effect = FStage::Log().Effect.Get()) effect->Stop();
        Scene.Actor->Destroy();
        Scene.Actor = nullptr;
        Scene.Step(2);
        Scene.Check(Scene.Effects() == 0, FString::Printf(TEXT("%d effects are left"), Scene.Effects()));
    }

    void Expect(double seconds, ELiberaEffectState state = ELiberaEffectState::Playing) const
    {
        const auto* effect = FStage::Log().Effect.Get();
        if (!Scene.Check(Scene.Effects() == 1 && effect, FString::Printf(TEXT("one effect, not %d"), Scene.Effects()))) return;
        Scene.Check(effect->GetState() == state && FMath::Abs(effect->GetSteppedSeconds() - seconds) < 2e-3,
            FString::Printf(TEXT("wanted %.3f s and state %d, got %.3f s and %d"), seconds, static_cast<int32>(state),
                effect->GetSteppedSeconds(), static_cast<int32>(effect->GetState())));
    }
};

static void timeRows(FStage& scene)
{
    const auto& log = FStage::Log();
    FPreview view{scene};
    scene.MakeSequence(); // 2 s
    scene.AddRange(scene.Sequence, {0.2f, 1.0f});
    view.Open(TEXT("by hand"), scene.Mesh, scene.Sequence);
    view.Move(0.1f);
    scene.Check(scene.Effects() == 0, TEXT("nothing before the range"));
    view.Move(0.7f);
    view.Expect(0.5);
    scene.Step(10);
    view.Expect(0.5); // the world goes on, the time stands
    const auto first = log.Effect;
    view.Move(0.85f);
    view.Expect(0.65);
    scene.Check(log.Effect == first && log.Begins == 1, TEXT("forwards it goes on: ") + scene.Told());
    view.Move(0.5f);
    view.Expect(0.3);
    scene.Check(log.Effect != first && log.Begins == 2, TEXT("backwards it starts again: ") + scene.Told());
    view.Move(1.5f);
    view.Expect(1.3, ELiberaEffectState::Ending);
    scene.Check(log.Ends.Num() == 1 && log.Ends[0].Reason == EReason::ReachedEnd, TEXT("after the range it fades: ") + scene.Told());
    view.Move(0.05f);
    scene.Step(2);
    scene.Check(scene.Effects() == 0, FString::Printf(TEXT("before the range again: %d effects"), scene.Effects()));

    // The user plays from here: the same effect goes on, and ends with the range.
    view.Move(0.6f);
    view.Expect(0.4);
    const auto shown = log.Effect;
    const auto begins = log.Begins, ends = log.Ends.Num();
    view.Player().SetPlaying(true);
    scene.Step(12);
    view.Expect(0.6);
    scene.Check(log.Effect == shown && log.Begins == begins, TEXT("playing goes on with it: ") + scene.Told());
    scene.StepUntil([&] { return log.Ends.Num() > ends; }, 60);
    scene.Check(log.Ends.Num() == ends + 1 && log.Ends.Last().Reason == EReason::ReachedEnd, TEXT("and ends it: ") + scene.Told());
    // And stops it again, in the middle of the fading.
    view.Player().SetPlaying(false);
    view.Move(1.25f);
    view.Expect(1.05, ELiberaEffectState::Ending);
    view.Close();

    // The range is on the sequence inside a montage, whose first section begins at 0.
    auto* montage = scene.MakeMontage();
    view.Open(TEXT("a sequence in a montage"), scene.Mesh, montage);
    view.Move(0.7f);
    view.Expect(0.5);
    view.Close();
}

// The effect hangs on a hand that walks: on the way to the time it was at each place of the hand.
static void pathRow(FStage& scene)
{
    auto* character = LoadObject<USkeletalMesh>(nullptr, *(FString(kLbWalkFolder) + TEXT("TutorialTPP.TutorialTPP")));
    const auto* walk = LoadObject<UAnimSequence>(nullptr, *(FString(kLbWalkFolder) + TEXT("Tutorial_Walk_Fwd.Tutorial_Walk_Fwd")));
    if (!scene.Test.TestNotNull(TEXT("Character"), character) || !scene.Test.TestNotNull(TEXT("Walk"), walk)) return;
    auto* animation = DuplicateObject(walk, GetTransientPackage());
    scene.Kept.Emplace(character);
    scene.Kept.Emplace(animation);
    scene.AddRange(animation, {0.1f, 0.9f})->Place.Socket = TEXT("hand_l");
    FPreview view{scene};
    view.Open(TEXT("on a hand that moves"), character, animation);
    view.Move(0.1f + 6.0f / 30);
    const auto places = FStage::Log().Places;
    if (scene.Check(places.Num() == 7, FString::Printf(TEXT("a start and six steps, not %d places"), places.Num())))
        for (auto step = 6; step >= 0; --step)
        {
            view.Player().SetPosition(0.1f + step / 30.0f, false);
            view.Body->TickAnimation(0, false);
            view.Body->RefreshBoneTransforms();
            const auto hand = view.Body->GetSocketLocation(TEXT("hand_l"));
            scene.Check(places[step].Equals(hand, 0.02), FString::Printf(TEXT("step %d: %s, the hand is at %s"), step, *places[step].ToString(), *hand.ToString()));
        }
    view.Close();
}
}

bool FLiberaClipPreviewTest::RunTest(const FString&)
{
    using namespace LiberaClipTest;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(world);
    world->InitializeActorsForPlay(FURL()); // as the editor's preview scene does: without it no pose ticks
    FStage scene{*this};
    if (scene.Open(world))
    {
        timeRows(scene);
        pathRow(scene);
    }
    scene.World = world;
    scene.Close();
    return !HasAnyErrors();
}
#endif
