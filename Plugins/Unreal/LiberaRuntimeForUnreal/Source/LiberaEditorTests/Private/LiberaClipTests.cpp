#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaClipTestStage.h"

// #370 (docs/design/clips.md §3): an effect on a notify and on a notify state. For each way the range can end: how often it
// began and ended, the reason and the progress that the project's function gets, and that nothing of the effect is left
// afterwards; as a queued notify and as a branching point. The same table as Godot's clip_smoke and Unity's
// LiberaClipVerification. Fixture: finish-cpu-rockets.lfxp (`LiberaFx.Tests --finish-fixtures <dir>`), whose particles live 2 s.
// The montage has the sections A (0 to 1 s) and B (1 to 2 s); the range is 0.2 to 0.6 s where a row does not say another.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipTest, "Libera.Runtime.Clips",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaClipTest
{
struct FRow
{
    const TCHAR* Name;
    FRange Range;
    float BlendOutTrigger;
    TFunction<void(FStage&, UAnimMontage*)> Act; // in the middle of the range
    EReason Reason;
    float Progress;
    bool bReplaced = false;
};

static void montageRows(FStage& scene, bool branching)
{
    const TArray<FRow> rows = {
        {TEXT("the range ends"), {}, -1, [](FStage&, UAnimMontage*) {}, EReason::ReachedEnd, 1},
        {TEXT("the range ends with the montage"), {1.4f, 2.0f}, 0, [](FStage&, UAnimMontage*) {}, EReason::ReachedEnd, 1},
        {TEXT("the montage fades out before"), {1.0f, 1.95f}, 0.5f, [](FStage&, UAnimMontage*) {}, EReason::BlendingOut, 0.63f},
        {TEXT("the game stops it"), {}, -1, [](FStage& s, UAnimMontage* m) { s.Player()->Montage_Stop(0.2f, m); }, EReason::Interrupted, kLbHalf},
        {TEXT("the game stops it at once"), {}, -1, [](FStage& s, UAnimMontage* m) { s.Player()->Montage_Stop(0, m); }, EReason::Interrupted, kLbHalf},
        {TEXT("another montage of the group"), {}, -1, [](FStage& s, UAnimMontage*) { s.Player()->Montage_Play(s.MakeMontage()); },
            EReason::Interrupted, kLbHalf, true},
        {TEXT("another group"), {}, -1, [](FStage& s, UAnimMontage*) { s.Player()->Montage_Play(s.MakeMontage(TEXT("OtherSlot"))); },
            EReason::ReachedEnd, 1},
        {TEXT("a jump inside the range"), {}, -1, [](FStage& s, UAnimMontage* m) { s.Player()->Montage_SetPosition(m, 0.55f); },
            EReason::ReachedEnd, 1},
        {TEXT("a jump behind the range"), {}, -1, [](FStage& s, UAnimMontage* m) { s.Player()->Montage_JumpToSection(TEXT("B"), m); },
            EReason::Jumped, kLbHalf},
        {TEXT("a jump before the range"), {0.2f, 1.0f}, -1, [](FStage& s, UAnimMontage* m)
            {
                s.Player()->Montage_SetNextSection(TEXT("A"), TEXT("B"), m);
                s.Player()->Montage_SetPosition(m, 0.0f);
                s.Player()->Montage_Pause(m);
            }, EReason::Jumped, kLbHalf},
        {TEXT("the actor is destroyed"), {}, -1, [](FStage& s, UAnimMontage*) { s.Actor->Destroy(); }, EReason::OwnerGone, kLbHalf},
        {TEXT("the mesh is destroyed"), {}, -1, [](FStage& s, UAnimMontage*) { s.Body->DestroyComponent(); }, EReason::OwnerGone, kLbHalf}};
    for (const auto& row : rows)
    {
        scene.Row = FString(branching ? TEXT("branching point, ") : TEXT("queued, ")) + row.Name;
        scene.Place();
        auto* montage = scene.MakeMontage(TEXT("DefaultGroup.DefaultSlot"), 0.1f, row.BlendOutTrigger);
        auto range = row.Range;
        range.bBranchingPoint = branching;
        scene.AddRange(montage, range);
        scene.Check(scene.Player()->Montage_Play(montage) > 0, TEXT("the montage plays"));
        const auto middle = (range.From + range.To) / 2;
        scene.StepUntil([&] { return scene.Player()->Montage_GetPosition(montage) >= middle - 1e-3f; }, 200);
        scene.Check(FLiberaClipTestLog::Get().Begins == 1 && FLiberaClipTestLog::Get().Ends.Num() == 0 && scene.Effects() == 1,
            TEXT("the effect plays in the range: ") + scene.Told());
        row.Act(scene, montage);
        scene.StepUntil([] { return FLiberaClipTestLog::Get().Ends.Num() > 0; }, 120);
        scene.Expect(row.Reason, row.Progress, row.bReplaced);
        scene.Clear();
    }

    const auto play = [&](const TCHAR* name, TFunctionRef<void(UAnimMontage*, ULiberaClipTestNotifyState*)> prepare, float rate = 1, float at = 0)
    {
        scene.Row = FString(branching ? TEXT("branching point, ") : TEXT("queued, ")) + name;
        scene.Place();
        auto* montage = scene.MakeMontage();
        FRange range;
        range.bBranchingPoint = branching;
        auto* state = scene.AddRange(montage, range);
        prepare(montage, state);
        scene.Player()->Montage_Play(montage, rate, EMontagePlayReturnType::MontageLength, at);
        return montage;
    };
    const auto& log = FLiberaClipTestLog::Get();

    play(TEXT("a loop"), [](UAnimMontage* m, ULiberaClipTestNotifyState*) { m->CompositeSections[0].NextSectionName = TEXT("A"); });
    scene.StepUntil([&] { return log.Ends.Num() == 3; }, 240);
    scene.Check(log.Begins == 3 && log.Ends.Num() == 3 && !log.Ends.ContainsByPredicate([](const FLiberaClipEnd& end)
        { return end.Reason != EReason::ReachedEnd; }), TEXT("each round begins and ends: ") + scene.Told());
    scene.Player()->Montage_Stop(0);
    scene.Clear();

    auto* again = play(TEXT("the same montage again"), [](UAnimMontage*, ULiberaClipTestNotifyState*) {});
    scene.Step(24);
    scene.Player()->Montage_Play(again);
    scene.StepUntil([&] { return log.Ends.Num() == 2; }, 120);
    scene.Check(log.Begins == 2 && log.Ends.Num() == 2 && log.Ends[0].Reason == EReason::Interrupted && log.Ends[1].Reason == EReason::ReachedEnd,
        TEXT("the first is interrupted and the second plays to its end: ") + scene.Told());
    scene.Clear();

    for (const auto pause : {false, true})
    {
        const auto hold = [&](UAnimMontage* m, bool on)
        {
            if (!pause) scene.Player()->Montage_SetPlayRate(m, on ? 0 : 1);
            else if (on) scene.Player()->Montage_Pause(m);
            else scene.Player()->Montage_Resume(m);
        };
        auto* held = play(pause ? TEXT("a pause and on again") : TEXT("rate 0 and on again"), [](UAnimMontage*, ULiberaClipTestNotifyState*) {});
        scene.Step(24);
        hold(held, true);
        scene.Step(30);
        scene.Check(log.Begins == 1 && log.Ends.Num() == 0, TEXT("a montage that stands keeps the range: ") + scene.Told());
        hold(held, false);
        scene.StepUntil([&] { return log.Ends.Num() > 0; }, 120);
        scene.Expect(EReason::ReachedEnd, 1);
        scene.Clear();

        held = play(pause ? TEXT("a pause and a stop") : TEXT("rate 0 and a stop"), [](UAnimMontage*, ULiberaClipTestNotifyState*) {});
        scene.Step(24);
        hold(held, true);
        scene.Step(10);
        scene.Player()->Montage_Stop(0, held);
        scene.StepUntil([&] { return log.Ends.Num() > 0; }, 60);
        scene.Expect(EReason::Interrupted, kLbHalf);
        scene.Clear();

        held = play(pause ? TEXT("a pause and on again outside") : TEXT("rate 0 and on again outside"), [](UAnimMontage*, ULiberaClipTestNotifyState*) {});
        scene.Step(24);
        hold(held, true);
        scene.Step(10);
        scene.Player()->Montage_SetPosition(held, 0.05f);
        scene.Player()->Montage_SetPlayRate(held, 0.01f);
        if (pause) scene.Player()->Montage_Resume(held);
        scene.StepUntil([&] { return log.Ends.Num() > 0; }, 10);
        scene.Expect(EReason::Jumped, kLbHalf);
        scene.Clear();
    }

    play(TEXT("backwards"), [](UAnimMontage*, ULiberaClipTestNotifyState*) {}, -1, 0.9f);
    scene.StepUntil([&] { return log.Ends.Num() > 0; }, 120);
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    auto* wrong = play(TEXT("two ranges, one ends as the other is cut"), [&](UAnimMontage* m, ULiberaClipTestNotifyState*)
        { FRange longer{0.25f, 1.5f, branching}; scene.AddRange(m, longer); });
    scene.StepUntil([&] { return log.Ends.Num() == 1; }, 120);
    scene.Player()->Montage_Stop(0.1f, wrong);
    scene.StepUntil([&] { return log.Ends.Num() == 2; }, 120);
    scene.Check(log.Begins == 2 && log.Ends.Num() == 2 && log.Ends[0].Reason == EReason::ReachedEnd && log.Ends[1].Reason == EReason::Interrupted,
        TEXT("the end of one does not mark the other: ") + scene.Told());
    scene.Clear();

    for (const auto itself : {false, true})
    {
        play(itself ? TEXT("the project ends it") : TEXT("removed at once"), [](UAnimMontage*, ULiberaClipTestNotifyState* s) { s->bRemoveAtOnceAtTheEnd = true; });
        FLiberaClipTestLog::Get().bEndsItself = itself;
        scene.StepUntil([&] { return log.Ends.Num() > 0; }, 120);
        scene.Step(2);
        scene.Check(scene.Effects() == (itself ? 1 : 0), FString::Printf(TEXT("%d effects are left"), scene.Effects()));
        scene.Actor->Destroy();
        scene.Clear();
    }
}

static void otherRows(FStage& scene)
{
    const auto& log = FLiberaClipTestLog::Get();
    // A sequence without a montage: it says less.
    scene.Row = TEXT("a looped sequence");
    scene.Place();
    scene.MakeSequence();
    scene.AddRange(scene.Sequence, {1.5f, 2.0f});
    scene.Body->PlayAnimation(scene.Sequence, true);
    scene.StepUntil([&] { return log.Ends.Num() == 2; }, 300);
    scene.Check(log.Ends.Num() == 2 && log.Ends[0].Reason == EReason::ReachedEnd && log.Ends[1].Reason == EReason::ReachedEnd,
        TEXT("each round ends at the end of the range: ") + scene.Told());
    scene.Actor->Destroy(); // else the next round begins
    scene.Clear();

    scene.Row = TEXT("a sequence that is stopped");
    scene.Place();
    scene.MakeSequence();
    scene.AddRange(scene.Sequence, {0.2f, 1.0f});
    scene.Body->PlayAnimation(scene.Sequence, false);
    scene.Step(36);
    scene.Body->SetAnimation(nullptr);
    scene.StepUntil([&] { return log.Ends.Num() > 0; }, 60);
    scene.Expect(EReason::Unknown, 0.5f);
    scene.Clear();
    scene.MakeSequence();

    // A notify without a range, attached and left where it began; and a socket that is not there.
    for (const auto attached : {true, false})
    {
        scene.Row = attached ? TEXT("a notify, attached") : TEXT("a notify, not attached");
        scene.Place();
        auto* montage = scene.MakeMontage();
        auto* notify = NewObject<ULiberaEffectNotify>(montage);
        montage->AnimNotifyTracks.Add(FAnimNotifyTrack(TEXT("1"), FLinearColor::White));
        notify->Package = scene.Package;
        notify->Place.bAttached = attached;
        notify->Place.Location = FVector(10, 0, 0);
        auto& event = montage->Notifies.AddDefaulted_GetRef();
        event.Notify = notify;
        event.Link(montage, 0.2f);
        montage->RefreshCacheData();
        scene.Player()->Montage_Play(montage);
        scene.Step(20);
        if (!scene.Check(scene.Effects() == 1, FString::Printf(TEXT("one effect, not %d"), scene.Effects()))) continue;
        ULiberaEffectComponent* effect = nullptr;
        for (TActorIterator<AActor> actor(scene.World); actor && !effect; ++actor) effect = actor->FindComponentByClass<ULiberaEffectComponent>();
        scene.Actor->SetActorLocation(FVector(0, 100, 0));
        scene.Step();
        scene.Check(effect->GetComponentLocation().Equals(FVector(10, attached ? 100 : 0, 0), 0.1), effect->GetComponentLocation().ToString());
        effect->Finish(); // this package does not end by itself
        scene.Clear();
    }
    scene.Row = TEXT("a socket that is not there");
    scene.Place();
    auto* montage = scene.MakeMontage();
    scene.AddRange(montage, {})->Place.Socket = TEXT("NoSuchSocket");
    montage->CompositeSections[0].NextSectionName = TEXT("A");
    scene.Test.AddExpectedError(TEXT("plays an effect at the socket NoSuchSocket"), EAutomationExpectedErrorFlags::Contains, 1);
    scene.Player()->Montage_Play(montage);
    scene.Step(150);
    scene.Check(log.Begins == 0 && log.Ends.Num() == 0 && scene.Effects() == 0, TEXT("nothing plays: ") + scene.Told());
    scene.Clear();
}
}

bool FLiberaClipTest::RunTest(const FString&)
{
    using namespace LiberaClipTest;
    FStage scene{*this};
    if (!scene.Open()) return false;
    montageRows(scene, false);
    montageRows(scene, true);
    otherRows(scene);
    scene.Close();
    return !HasAnyErrors();
}
#endif
