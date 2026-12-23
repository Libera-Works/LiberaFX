#include "LiberaEffectTrackTemplate.h"

#include "Engine/World.h"
#include "Evaluation/MovieSceneEvaluation.h"
#include "Evaluation/MovieSceneExecutionTokens.h"
#include "GameFramework/Actor.h"
#include "IMovieScenePlayer.h"
#include "LiberaEffectComponent.h"
#include "MovieSceneTimeHelpers.h"

namespace LiberaEffectTrackDetail
{
constexpr double LongestPreviewStep = 1.0 / 30;
constexpr double Tolerance = 1e-4;

// One section while it plays one effect.
struct FPlay
{
    TWeakObjectPtr<const ULiberaEffectSection> Section;
    TWeakObjectPtr<ULiberaEffectComponent> Effect;
    FFrameTime Last;
    FFrameTime Step; // how far one evaluation goes
    bool bForwards = true;
    bool bHeld = false; // the sequence pauses
    bool bPreview = false;
    // In the editor: the seconds of the section that the effect has been stepped to. Its own time is another one (Time Scale).
    // Shared, because a step can call the game, which may free the list of plays.
    TSharedRef<double> Shown = MakeShared<double>(0.0);
};

struct FPlays : IPersistentEvaluationData
{
    TArray<FPlay> Items;
};

ULiberaEffectComponent* EffectOf(UObject* Object)
{
    if (const auto* Actor = Cast<AActor>(Object)) return Actor->FindComponentByClass<ULiberaEffectComponent>();
    return Cast<ULiberaEffectComponent>(Object);
}

bool PastEnd(const TRange<FFrameNumber>& Range, FFrameTime Time, bool bForwards)
{
    return bForwards ? Range.HasUpperBound() && Time.FrameNumber >= UE::MovieScene::DiscreteExclusiveUpper(Range)
                     : Range.HasLowerBound() && Time < FFrameTime(UE::MovieScene::DiscreteInclusiveLower(Range));
}

float ProgressOf(const FPlay& Play, const TRange<FFrameNumber>& Range)
{
    if (!Range.HasLowerBound() || !Range.HasUpperBound()) return 0;
    const auto Length = UE::MovieScene::DiscreteSize(Range);
    const auto Part = Length > 0 ? (Play.Last - FFrameTime(UE::MovieScene::DiscreteInclusiveLower(Range))).AsDecimal() / Length : 0.0;
    return static_cast<float>(FMath::Clamp(Play.bForwards ? Part : 1 - Part, 0.0, 1.0));
}

bool IsGoing(const ULiberaEffectComponent& Effect)
{
    const auto* Owner = Effect.GetOwner();
    const auto* World = Effect.GetWorld();
    return Effect.IsBeingDestroyed() || !Effect.IsRegistered() || !World || World->bIsTearingDown || (Owner && Owner->IsActorBeingDestroyed());
}

// The sequence shows its last frame before it stops or begins again: the next step would have left the section.
bool WasAtEnd(const FPlay& Play, const TRange<FFrameNumber>& Range)
{
    return PastEnd(Range, Play.bForwards ? Play.Last + Play.Step + FFrameTime(1) : Play.Last - Play.Step - FFrameTime(1), Play.bForwards);
}

void End(const FPlay& Play, ELiberaClipEndReason Reason)
{
    auto* Effect = Play.Effect.Get();
    const auto* Section = Play.Section.Get();
    if (!Effect) return;
    if (Play.bPreview || !Section)
    {
        (void)Effect->Stop();
        return;
    }
    if (Play.bHeld) (void)Effect->SetPaused(false);
    const auto Range = Section->GetRange();
    FLiberaClipEnd Info;
    Info.Reason = Reason;
    Info.Progress = Reason == ELiberaClipEndReason::ReachedEnd ? 1.0f : ProgressOf(Play, Range);
    if (Section->OnEffectEnding(Effect, Info) || !IsValid(Effect)) return;
    if (Section->bRemoveAtOnceAtTheEnd || Reason == ELiberaClipEndReason::OwnerGone) (void)Effect->Stop();
    else (void)Effect->Finish();
}

// In the editor: from the start again when the time goes back, on by the difference when it goes on.
void Show(ULiberaEffectComponent& Effect, TSharedRef<double> Shown, double Seconds, bool bStart)
{
    if (bStart || Seconds < *Shown - Tolerance)
    {
        *Shown = 0;
        if (Effect.Restart() != ELiberaRuntimeResult::Ok) return;
    }
    while (IsValid(&Effect) && Seconds - *Shown > Tolerance)
    {
        // Not the effect's own time: with Fixed Step it stays for a frame that is shorter than a step, but the frame counts.
        const auto Before = Effect.GetSteppedSeconds();
        Effect.TickComponent(static_cast<float>(FMath::Min(Seconds - *Shown, LongestPreviewStep)), LEVELTICK_All, nullptr);
        const auto Stepped = Effect.GetSteppedSeconds() - Before;
        if (Stepped <= 0) break; // it has finished, or waits for a library or for poses
        *Shown += Stepped;
    }
}

struct FToken : IMovieSceneExecutionToken
{
    explicit FToken(TArray<TObjectPtr<const ULiberaEffectSection>> InSections) : Sections(MoveTemp(InSections)) {}

    virtual void Execute(const FMovieSceneContext& Context, const FMovieSceneEvaluationOperand& Operand,
        FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) override
    {
        auto& Plays = PersistentData.GetOrAddTrackData<FPlays>().Items;
        const auto Time = Context.GetTime();
        const auto bForwards = Context.GetDirection() == EPlayDirection::Forwards;
        const auto bRuns = Context.GetStatus() == EMovieScenePlayerStatus::Playing;
        TArray<TWeakObjectPtr<const ULiberaEffectSection>, TInlineAllocator<4>> EndedNow;
        TArray<TPair<FPlay, ELiberaClipEndReason>, TInlineAllocator<4>> Ends;
        for (auto Index = Plays.Num() - 1; Index >= 0; --Index)
        {
            const auto* Section = Plays[Index].Section.Get();
            if (Section && Sections.Contains(Section) && Section->IsActive() && !Context.IsPreRoll() && Section->GetRange().Contains(Time.FrameNumber)) continue;
            const auto Play = Plays[Index];
            Plays.RemoveAtSwap(Index);
            EndedNow.Add(Section);
            const auto bAtEnd = Section && (Context.HasJumped() ? WasAtEnd(Play, Section->GetRange()) : PastEnd(Section->GetRange(), Time, bForwards));
            Ends.Emplace(Play, bAtEnd ? ELiberaClipEndReason::ReachedEnd : Context.HasJumped() ? ELiberaClipEndReason::Jumped : ELiberaClipEndReason::Unknown);
        }
        // After the loop: what the game does in its function may evaluate the sequence again, or free the data.
        for (const auto& [Play, Reason] : Ends) End(Play, Reason);
        if (Context.IsPreRoll() || Context.IsPostRoll()) return;
        for (const auto& Section : Sections)
        {
            if (!Section || !Section->IsActive()) continue;
            const auto Range = Section->GetRange();
            const auto bInside = Range.Contains(Time.FrameNumber);
            // A section that is shorter than a frame still plays: it begins and ends in one evaluation.
            const auto bPassed = !bInside && bRuns && !Context.HasJumped() && !EndedNow.Contains(Section.Get()) &&
                Context.GetFrameNumberRange().Overlaps(Range) && PastEnd(Range, Time, bForwards);
            if (!bInside && !bPassed) continue;
            const TArray<TWeakObjectPtr<>, TInlineAllocator<4>> Objects(Player.FindBoundObjects(Operand));
            for (const auto& Bound : Objects)
                if (auto* Effect = EffectOf(Bound.Get()))
                    Evaluate(PersistentData.GetOrAddTrackData<FPlays>().Items, *Section, *Effect, Context, Range, bPassed);
        }
    }

    // Plays is not used any more once a function of the game was called.
    void Evaluate(TArray<FPlay>& Plays, const ULiberaEffectSection& Section, ULiberaEffectComponent& Effect, const FMovieSceneContext& Context,
        const TRange<FFrameNumber>& Range, bool bPassed) const
    {
        const auto* World = Effect.GetWorld();
        if (!World || !Effect.IsRegistered()) return;
        const auto bRuns = Context.GetStatus() == EMovieScenePlayerStatus::Playing;
        auto* Play = Plays.FindByPredicate([&](const FPlay& Item) { return Item.Section == &Section && Item.Effect == &Effect; });
        if (!World->IsGameWorld())
        {
            if (bPassed) return;
            const auto bStart = !Play;
            if (bStart) Play = &Plays.Add_GetRef(Begin(Section, Effect, Context));
            Play->bPreview = true;
            const auto From = Range.HasLowerBound() ? FFrameTime(UE::MovieScene::DiscreteInclusiveLower(Range)) : FFrameTime(0);
            Show(Effect, Play->Shown, FMath::Max(0.0, Context.GetFrameRate().AsSeconds(Context.GetTime() - From)), bStart);
            return;
        }
        if (!Play)
        {
            if (!bRuns) return; // the sequence stands here: nothing starts before it plays
            const auto Started = Begin(Section, Effect, Context);
            if (!bPassed) Plays.Add(Started);
            (void)Effect.Restart(); // from its start, also while the end of the section before still fades
            Section.OnEffectStarted(&Effect);
            if (bPassed) End(Started, ELiberaClipEndReason::ReachedEnd);
            return;
        }
        if (Play->bHeld == bRuns)
        {
            Play->bHeld = !bRuns;
            (void)Effect.SetPaused(!bRuns);
        }
        if (!bRuns) return;
        Play->bForwards = Context.GetDirection() == EPlayDirection::Forwards;
        Play->Step = Context.HasJumped() ? FFrameTime(0) : Context.GetRange().Size<FFrameTime>();
        Play->Last = Context.GetTime();
    }

    static FPlay Begin(const ULiberaEffectSection& Section, ULiberaEffectComponent& Effect, const FMovieSceneContext& Context)
    {
        FPlay Play;
        Play.Section = &Section;
        Play.Effect = &Effect;
        Play.Last = Context.GetTime();
        Play.bForwards = Context.GetDirection() == EPlayDirection::Forwards;
        return Play;
    }

    TArray<TObjectPtr<const ULiberaEffectSection>> Sections;
};
}

void FLiberaEffectTrackImplementation::Evaluate(const FMovieSceneEvaluationTrack&, TArrayView<const FMovieSceneFieldEntry_ChildTemplate>,
    const FMovieSceneEvaluationOperand&, const FMovieSceneContext& Context, const FPersistentEvaluationData&, FMovieSceneExecutionTokens& ExecutionTokens) const
{
    ExecutionTokens.SetContext(Context); // the engine sets it only for the templates of sections
    ExecutionTokens.Add(LiberaEffectTrackDetail::FToken(Sections));
}

// The sequence has stopped, or the shot that holds the track is over.
void FLiberaEffectTrackImplementation::TearDown(FPersistentEvaluationData& PersistentData, IMovieScenePlayer&) const
{
    using namespace LiberaEffectTrackDetail;
    auto* Data = PersistentData.FindTrackData<FPlays>();
    if (!Data) return;
    // Out of the data first: what the game does in its function may evaluate the sequence again, or free the data.
    const auto Items = MoveTemp(Data->Items);
    for (const auto& Play : Items)
    {
        const auto* Effect = Play.Effect.Get();
        const auto* Section = Play.Section.Get();
        if (!Effect) continue;
        End(Play, IsGoing(*Effect) ? ELiberaClipEndReason::OwnerGone
            : Section && WasAtEnd(Play, Section->GetRange()) ? ELiberaClipEndReason::ReachedEnd : ELiberaClipEndReason::Interrupted);
    }
}
