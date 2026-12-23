#pragma once

#include "Evaluation/MovieSceneTrackImplementation.h"
#include "Sequencer/LiberaEffectTrack.h"
#include "LiberaEffectTrackTemplate.generated.h"

/** #370: evaluates the whole track in every frame, also outside its sections, because only the time after a section tells
    whether the sequence played to its end or jumped away. */
USTRUCT()
struct FLiberaEffectTrackImplementation : public FMovieSceneTrackImplementation
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<TObjectPtr<const ULiberaEffectSection>> Sections;

    virtual void SetupOverrides() override { EnableOverrides(CustomEvaluateFlag | RequiresTearDownFlag); }
    virtual void Evaluate(const FMovieSceneEvaluationTrack& Track, TArrayView<const FMovieSceneFieldEntry_ChildTemplate> Children,
        const FMovieSceneEvaluationOperand& Operand, const FMovieSceneContext& Context, const FPersistentEvaluationData& PersistentData,
        FMovieSceneExecutionTokens& ExecutionTokens) const override;
    virtual void TearDown(FPersistentEvaluationData& PersistentData, IMovieScenePlayer& Player) const override;

private:
    virtual UScriptStruct& GetScriptStructImpl() const override { return *StaticStruct(); }
};
