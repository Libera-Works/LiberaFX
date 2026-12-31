#if WITH_DEV_AUTOMATION_TESTS
#include "Application/ThrottleManager.h"
#include "LiberaClipTestStage.h"

#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimStateEntryNode.h"
#include "AnimStateNode.h"
#include "AnimStateTransitionNode.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/BlendSpace1D.h"
#include "AnimationGraph.h"
#include "AnimationGraphSchema.h"
#include "AnimationStateMachineGraph.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Tests/AutomationEditorCommon.h"
#include "UnrealEdGlobals.h"

// #370 (docs/design/clips.md §3): what a game does around a range. A state machine and a blend space, a level that is unloaded,
// another animation class, updates that are left out, several updates in one frame, and a second stop during a fade.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipCaseTest, "Libera.Runtime.ClipCases",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipPlayInEditorTest, "Libera.Runtime.ClipPlayInEditor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaClipTest
{
static UEdGraphPin* posePin(UEdGraphNode* node, EEdGraphPinDirection direction)
{
    for (auto* pin : node->Pins)
        if (pin->Direction == direction && UAnimationGraphSchema::IsPosePin(pin->PinType)) return pin;
    return nullptr;
}

template <typename Node, typename Prepare>
static Node* addNode(UEdGraph* graph, Prepare prepare)
{
    FGraphNodeCreator<Node> creator(*graph);
    auto* node = creator.CreateNode();
    prepare(*node);
    creator.Finalize();
    return node;
}

// Two states that play one sequence each. The first goes over to the second 1 s before its end, in 0.25 s.
static UClass* makeStateMachine(FStage& scene, UAnimSequence* first, UAnimSequence* second, FName group)
{
    auto* factory = NewObject<UAnimBlueprintFactory>();
    factory->TargetSkeleton = scene.Mesh->GetSkeleton();
    factory->ParentClass = UAnimInstance::StaticClass();
    auto* package = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/LiberaClipStates")).ToString());
    auto* blueprint = Cast<UAnimBlueprint>(factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), package, TEXT("States"),
        RF_Public | RF_Transient, nullptr, GWarn));
    if (!scene.Check(blueprint != nullptr, TEXT("an animation blueprint"))) return nullptr;
    scene.Kept.Emplace(blueprint);
    UEdGraph* graph = nullptr;
    for (const auto& each : blueprint->FunctionGraphs)
        if (each->IsA<UAnimationGraph>()) graph = each;
    TArray<UAnimGraphNode_Root*> roots;
    if (graph) graph->GetNodesOfClass(roots);
    if (!scene.Check(roots.Num() == 1, TEXT("an animation graph"))) return nullptr;
    auto* machine = addNode<UAnimGraphNode_StateMachine>(graph, [](auto&) {});
    posePin(machine, EGPD_Output)->MakeLinkTo(posePin(roots[0], EGPD_Input));
    auto* states = machine->EditorStateMachineGraph.Get();
    TArray<UAnimStateNode*> nodes;
    for (auto* sequence : {first, second})
    {
        auto* state = addNode<UAnimStateNode>(states, [](auto&) {});
        auto* player = addNode<UAnimGraphNode_SequencePlayer>(state->BoundGraph, [&](UAnimGraphNode_SequencePlayer& node)
        {
            node.Node.SetSequence(sequence);
            node.Node.SetLoopAnimation(false);
            if (group.IsNone()) return;
            node.Node.SetGroupName(group);
            node.Node.SetGroupMethod(EAnimSyncMethod::SyncGroup);
        });
        posePin(player, EGPD_Output)->MakeLinkTo(state->GetPoseSinkPinInsideState());
        nodes.Add(state);
    }
    states->EntryNode->GetOutputPin()->MakeLinkTo(nodes[0]->GetInputPin());
    auto* transition = addNode<UAnimStateTransitionNode>(states, [](UAnimStateTransitionNode& node)
    {
        node.CrossfadeDuration = 0.25f;
        node.bAutomaticRuleBasedOnSequencePlayerInState = true;
        node.AutomaticRuleTriggerTime = 1;
    });
    transition->CreateConnections(nodes[0], nodes[1]);
    FKismetEditorUtilities::CompileBlueprint(blueprint);
    scene.Check(blueprint->Status != BS_Error, TEXT("the animation blueprint compiles"));
    return blueprint->GeneratedClass;
}

static bool told(FStage& scene, bool right, const TCHAR* wanted)
{
    scene.Test.AddInfo(scene.Row + TEXT(": ") + scene.Told());
    return scene.Check(right, FString(wanted) + TEXT(", got ") + scene.Told());
}

static bool endsAre(TConstArrayView<EReason> reasons, TConstArrayView<float> progress)
{
    const auto& ends = FStage::Log().Ends;
    if (ends.Num() != reasons.Num()) return false;
    for (auto index = 0; index < ends.Num(); ++index)
        if (ends[index].Reason != reasons[index] || FMath::Abs(ends[index].Progress - progress[index]) > 0.08f) return false;
    return true;
}

static void stateMachineRows(FStage& scene)
{
    const auto& log = FStage::Log();
    for (const auto synchronized : {false, true})
    {
        scene.Row = synchronized ? TEXT("a state machine with a sync group") : TEXT("a state machine leaves the state");
        scene.MakeSequence();
        auto* first = scene.Sequence;
        scene.AddRange(first, {0.2f, 1.8f});
        scene.MakeSequence();
        auto* second = scene.Sequence;
        if (synchronized) scene.AddRange(second, {0.2f, 1.8f});
        auto* states = makeStateMachine(scene, first, second, synchronized ? FName(TEXT("Walk")) : NAME_None);
        if (!states) continue;
        scene.Place();
        scene.Body->SetAnimInstanceClass(states);
        scene.StepUntil([&] { return log.Ends.Num() == (synchronized ? 2 : 1); }, 300);
        // Together in a sync group only the heavier one sends its notifies: the first one goes at half of the cross-fade.
        if (synchronized)
            told(scene, log.Begins == 2 && endsAre({EReason::BlendingOut, EReason::ReachedEnd}, {0.58f, 1.0f}), TEXT("the first fades out, the second plays to its end"));
        else
            told(scene, log.Begins == 1 && endsAre({EReason::BlendingOut}, {0.65f}), TEXT("the range ends with the cross-fade"));
        scene.Actor->Destroy();
        scene.Clear();
    }
}

static void blendSpaceRows(FStage& scene)
{
    const auto& log = FStage::Log();
    // The heavier animation alone sends its notifies. Its weight changes in the second row, in the middle of the range.
    for (const auto moved : {false, true})
    {
        scene.Row = moved ? TEXT("a blend space goes over to the other animation") : TEXT("a blend space");
        auto* space = NewObject<UBlendSpace1D>();
        scene.Kept.Emplace(space);
        space->SetSkeleton(scene.Mesh->GetSkeleton());
        space->NotifyTriggerMode = ENotifyTriggerMode::HighestWeightedAnimation;
        for (const auto place : {0.0, 100.0})
        {
            scene.MakeSequence();
            if (place == 0) scene.AddRange(scene.Sequence, {0.2f, 1.0f});
            PRAGMA_DISABLE_DEPRECATION_WARNINGS
            space->AddSample(scene.Sequence, FVector(place, 0, 0));
            PRAGMA_ENABLE_DEPRECATION_WARNINGS
        }
        space->ResampleData();
        scene.Place();
        scene.Body->PlayAnimation(space, false);
        auto* player = scene.Body->GetSingleNodeInstance();
        if (!scene.Check(player != nullptr, TEXT("a player of one asset"))) continue;
        player->SetBlendSpacePosition(FVector(25, 0, 0));
        scene.Step(36);
        scene.Check(log.Begins == 1 && log.Ends.Num() == 0, TEXT("the effect plays in the range: ") + scene.Told());
        if (moved) player->SetBlendSpacePosition(FVector(75, 0, 0));
        scene.StepUntil([&] { return log.Ends.Num() > 0; }, 120);
        scene.Expect(moved ? EReason::Unknown : EReason::ReachedEnd, moved ? 0.5f : 1.0f);
        scene.Clear();
    }
    scene.MakeSequence();
}

static UAnimMontage* playRange(FStage& scene, const TCHAR* name, bool branching, float to = 0.6f, float blendOut = 0.1f, float trigger = -1)
{
    scene.Row = FString(branching ? TEXT("branching point, ") : TEXT("queued, ")) + name;
    scene.Place();
    auto* montage = scene.MakeMontage(TEXT("DefaultGroup.DefaultSlot"), blendOut, trigger);
    scene.AddRange(montage, {0.2f, to, branching});
    scene.Player()->Montage_Play(montage);
    return montage;
}

static void updateRows(FStage& scene, bool branching)
{
    const auto& log = FStage::Log();
    const auto ended = [&] { return log.Ends.Num() > 0; };

    auto* montage = playRange(scene, TEXT("updates are left out"), branching);
    scene.Body->bEnableUpdateRateOptimizations = true;
    auto skipped = 0;
    for (auto frame = 0; frame < 120 && !ended(); ++frame)
    {
        const auto before = scene.Player()->Montage_GetPosition(montage);
        scene.Step();
        skipped += scene.Player()->Montage_GetPosition(montage) == before;
    }
    scene.Check(skipped > 10, FString::Printf(TEXT("%d frames without an update"), skipped));
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    playRange(scene, TEXT("only montages while it is not drawn"), branching);
    scene.Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickMontagesWhenNotRendered;
    scene.StepUntil(ended, 120);
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    playRange(scene, TEXT("no animation while it is not drawn"), branching);
    scene.Step(24);
    scene.Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
    scene.Step(120);
    scene.Check(log.Begins == 1 && log.Ends.Num() == 0, TEXT("the range waits with the animation: ") + scene.Told());
    scene.Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    scene.StepUntil(ended, 120);
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();

    // As the server does for a character of a remote player with root motion: one update for each move that has arrived.
    playRange(scene, TEXT("several updates in one frame, then none"), branching);
    scene.Body->bOnlyAllowAutonomousTickPose = true;
    for (auto frame = 0; frame < 120 && !ended(); ++frame)
    {
        if (frame % 4 == 0)
        {
            scene.Body->bIsAutonomousTickPose = true;
            for (auto move = 0; move < 4; ++move) scene.Body->TickPose(kLbStep, true);
            scene.Body->bIsAutonomousTickPose = false;
        }
        scene.Step();
    }
    scene.Expect(EReason::ReachedEnd, 1);
    scene.Clear();
}

static void cutRows(FStage& scene, bool branching)
{
    const auto& log = FStage::Log();
    const auto ended = [&] { return log.Ends.Num() > 0; };

    playRange(scene, TEXT("another class of animation"), branching);
    scene.Step(24);
    scene.Body->SetAnimInstanceClass(ULiberaClipTestAnimInstance::StaticClass());
    scene.StepUntil(ended, 10);
    // The engine ends a queued range before it stops the montage, and says nothing about it.
    scene.Expect(branching ? EReason::Interrupted : EReason::Unknown, kLbHalf);
    scene.Clear();

    // The montage fades out by itself from 1.0 s on, for 1 s. At 1.4 s the game cuts the fade short.
    for (const auto replaced : {false, true})
    {
        auto* montage = playRange(scene, replaced ? TEXT("another montage during the fade") : TEXT("a second stop during the fade"), branching, 1.9f, 1.0f, 1.0f);
        // The engine gives no position by the montage's name while it fades.
        const auto id = scene.Player()->GetActiveInstanceForMontage(montage)->GetInstanceID();
        scene.StepUntil([&]
        {
            const auto* instance = scene.Player()->GetMontageInstanceForID(id);
            return !instance || instance->GetPosition() >= 1.4f;
        }, 120);
        scene.Check(log.Begins == 1 && log.Ends.Num() == 0 && !scene.Player()->Montage_IsActive(montage), TEXT("the montage fades out: ") + scene.Told());
        if (replaced) scene.Player()->Montage_Play(scene.MakeMontage());
        else scene.Player()->StopAllMontages(0); // Montage_Stop leaves out a montage that fades already
        scene.StepUntil(ended, 60);
        scene.Expect(EReason::BlendingOut, 0.7f, replaced);
        scene.Clear();
    }

    scene.Row = FString(branching ? TEXT("branching point, ") : TEXT("queued, ")) + TEXT("the level is unloaded");
    auto loaded = false;
    auto* streaming = ULevelStreamingDynamic::LoadLevelInstance(scene.World, TEXT("/Engine/Maps/Entry"), FVector::ZeroVector, FRotator::ZeroRotator, loaded);
    if (!scene.Check(loaded && streaming, TEXT("a level instance"))) return;
    scene.World->FlushLevelStreaming();
    scene.Level = streaming->GetLoadedLevel();
    if (scene.Check(scene.Level && scene.Level->bIsVisible, TEXT("the level is in the world")))
    {
        playRange(scene, TEXT("the level is unloaded"), branching);
        scene.Step(24);
        scene.Check(log.Begins == 1 && log.Ends.Num() == 0, TEXT("the effect plays in the range: ") + scene.Told());
        streaming->SetIsRequestingUnloadAndRemoval(true);
        scene.World->FlushLevelStreaming();
        scene.Step(2);
        scene.Expect(EReason::OwnerGone, kLbHalf);
        scene.Actor = nullptr; // it is no part of the world any more
    }
    scene.Level = nullptr;
    scene.Clear();
}

// The montage plays in a real session of the editor, and the session ends in the middle of the range.
// While assets or shaders compile, the editor keeps its own windows quick and does not tick the played world: its time stands
// still, and nothing in the session ever ends (#480). This test asks it to tick all the same.
class FPlayInEditor : public IAutomationLatentCommand
{
public:
    explicit FPlayInEditor(FAutomationTestBase& test) : Scene(test) { FSlateThrottleManager::Get().DisableThrottle(true); }
    virtual ~FPlayInEditor() override { FSlateThrottleManager::Get().DisableThrottle(false); }

    virtual bool Update() override
    {
        const auto& log = FStage::Log();
        if (++Frames > 3000 && Step < 2)
            return Fail(FString::Printf(TEXT("step %d does not end: %s, the mesh %s, the world at %.2f s, the montage at %.2f"), Step, *Scene.Told(),
                Scene.Mesh && Scene.Mesh->IsCompiling() ? TEXT("is still built") : TEXT("is ready"),
                GEditor->PlayWorld ? GEditor->PlayWorld->GetTimeSeconds() : -1.0,
                Step == 1 && Scene.Player() ? Scene.Player()->Montage_GetPosition(Montage) : -1.0f));
        switch (Step)
        {
        case 0:
            if (!GEditor->PlayWorld || !GEditor->PlayWorld->HasBegunPlay()) return false;
            if (!Scene.Open(GEditor->PlayWorld)) return Fail(TEXT("the stage does not open"));
            Montage = playRange(Scene, TEXT("Play In Editor ends"), Branching, 1.9f);
            ++Step;
            return false;
        case 1:
            if (!GEditor->PlayWorld || GEditor->PlayWorld != Scene.World) return Fail(TEXT("the session went away by itself"));
            if (!Scene.Player()) return Fail(TEXT("the mesh has no animation instance"));
            if (Scene.Player()->Montage_GetPosition(Montage) < 0.6f) return false;
            Scene.Check(log.Begins == 1 && log.Ends.Num() == 0, TEXT("the effect plays in the range: ") + Scene.Told());
            GUnrealEd->RequestEndPlayMap();
            ++Step;
            return false;
        default:
            if (GEditor->PlayWorld) return false;
            if (Failed) return true;
            told(Scene, log.Begins == 1 && log.Ends.Num() == 1 && log.Ends[0].Reason == EReason::OwnerGone, TEXT("one end, the owner is gone"));
            return true;
        }
    }

    bool Branching = false;

private:
    // The session ends here too: the next row would find this one's world, which goes away under it.
    bool Fail(const FString& why)
    {
        Scene.Check(false, why);
        Failed = true;
        Step = 2;
        if (GEditor->PlayWorld) GUnrealEd->RequestEndPlayMap();
        return false;
    }

    bool Failed = false;
    FStage Scene;
    UAnimMontage* Montage = nullptr;
    int32 Step = 0;
    int32 Frames = 0;
};
}

namespace LiberaClipTest
{
struct FLoopRow
{
    const TCHAR* Name;
    FRange Range;
    float Frame; // how long one frame is, in seconds
};

// #456: a range on an animation that loops, with long frames that jump over its start, its end or both, and over the end of the
// loop. One begin and one end in each round, never two at once.
static void loopRows(FStage& scene)
{
    // The montage loops its first second. The sequence is made as long as that.
    constexpr FLoopRow rows[] = {
        {TEXT("a range inside, short frames"), {0.4f, 0.6f}, kLbStep},
        {TEXT("frames over the start or the end"), {0.4f, 0.7f}, 0.23f},
        {TEXT("frames over the whole range"), {0.45f, 0.5f}, 0.23f},
        {TEXT("a range to the end of the loop"), {0.7f, 1.0f}, 0.23f},
        {TEXT("a range to the end of the loop, short frames"), {0.7f, 1.0f}, kLbStep},
        {TEXT("a range from the start of the loop"), {0.0f, 0.3f}, 0.23f}};
    constexpr FLoopRow over[] = {
        {TEXT("a range over the end of the section"), {0.7f, 1.3f}, kLbStep},
        {TEXT("a range over the end of the section, long frames"), {0.7f, 1.3f}, 0.23f}};
    constexpr auto kLbRounds = 4;
    const auto& log = FStage::Log();
    const auto play = [&](const FLoopRow& row, const TCHAR* kind, int32 way)
    {
        scene.Row = FString::Printf(TEXT("%s, %s"), kind, row.Name);
        scene.Place();
        scene.MakeSequence();
        auto range = row.Range;
        range.bBranchingPoint = way == 2;
        if (way == 0)
        {
            auto& controller = scene.Sequence->GetController();
            controller.SetNumberOfFrames(30, false);
            scene.AddRange(scene.Sequence, range);
            scene.Body->PlayAnimation(scene.Sequence, true);
        }
        else
        {
            auto* montage = scene.MakeMontage();
            montage->CompositeSections[0].NextSectionName = TEXT("A");
            scene.AddRange(montage, range);
            scene.Player()->Montage_Play(montage);
        }
        auto most = 0;
        auto time = 0.0f;
        // Into the last round, before its range: the ends of the rounds before have come. A range from the start has begun again.
        while (time < kLbRounds + FMath::Max(0.0f, row.Range.From - 2 * row.Frame))
        {
            scene.Step(1, row.Frame);
            time += row.Frame;
            most = FMath::Max(most, log.Begins - log.Ends.Num());
        }
        // A branching point stops the montage at its time. On the end of a section the engine then forgets the next section and
        // plays on into the one behind it, so the loop is over after one round.
        const auto leaves = way == 2 && row.Range.To == 1.0f;
        const auto begins = leaves ? 1 : FMath::FloorToInt32(time - row.Range.From) + 1;
        scene.Check(leaves == (way > 0 && !scene.Player()->GetActiveMontageInstance()), TEXT("only the engine's own case leaves the loop"));
        scene.Test.AddInfo(FString::Printf(TEXT("%s: %.2f s: %s"), *scene.Row, time, *scene.Told()));
        scene.Check(log.Begins == begins && begins - log.Ends.Num() <= 1 && most <= 1, FString::Printf(
            TEXT("wanted %d begins, each with its end, one at a time; got %s, at most %d at once"), begins, *scene.Told(), most));
        scene.Check(!log.Ends.ContainsByPredicate([](const FLiberaClipEnd& end) { return end.Reason != EReason::ReachedEnd && end.Reason != EReason::Jumped; }),
            TEXT("the ends are told: ") + scene.Told());
        if (way == 0) scene.Body->SetAnimation(nullptr);
        else scene.Player()->Montage_Stop(0);
        scene.StepUntil([&] { return log.Ends.Num() == log.Begins; }, 10);
        scene.Check(log.Ends.Num() == log.Begins, TEXT("nothing plays on: ") + scene.Told());
        scene.Clear();
    };
    for (const auto& row : rows)
    {
        play(row, TEXT("looping sequence"), 0);
        play(row, TEXT("looping montage, queued"), 1);
        play(row, TEXT("looping montage, branching point"), 2);
    }
    for (const auto& row : over)
    {
        play(row, TEXT("looping montage, queued"), 1);
        play(row, TEXT("looping montage, branching point"), 2);
    }
    scene.MakeSequence();
}
}

bool FLiberaClipCaseTest::RunTest(const FString&)
{
    using namespace LiberaClipTest;
    FStage scene{*this};
    if (!scene.Open()) return false;
    stateMachineRows(scene);
    blendSpaceRows(scene);
    loopRows(scene);
    for (const auto branching : {false, true})
    {
        updateRows(scene, branching);
        cutRows(scene, branching);
    }
    scene.Close();
    return !HasAnyErrors();
}

bool FLiberaClipPlayInEditorTest::RunTest(const FString&)
{
    for (const auto branching : {false, true})
    {
        auto row = MakeShared<LiberaClipTest::FPlayInEditor>(*this);
        row->Branching = branching;
        FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStartPIECommand>(true));
        FAutomationTestFramework::Get().EnqueueLatentCommand(row);
    }
    return true;
}
#endif
