#pragma once

#include "Animation/LiberaClip.h"
#include "Compilation/IMovieSceneTrackTemplateProducer.h"
#include "CoreMinimal.h"
#include "MovieSceneNameableTrack.h"
#include "MovieSceneSection.h"
#include "LiberaEffectTrack.generated.h"

class ULiberaEffectComponent;

/** #370: a range of a Sequencer track in which an effect plays. At its end the effect gets Finish, whatever ended the range. A
    subclass (C++ or Blueprint) hears the reason in OnEffectEnding. */
UCLASS(Blueprintable, meta = (DisplayName = "Libera Effect"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEffectSection : public UMovieSceneSection
{
    GENERATED_BODY()

public:
    ULiberaEffectSection(const FObjectInitializer& Initializer = FObjectInitializer::Get());

    /** At the end of the section nothing of the effect is left. Off: it emits nothing more, and what is alive ends by itself. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    bool bRemoveAtOnceAtTheEnd = false;

    /** Called in the game right after the effect has started: what is set here counts from its next step on. */
    UFUNCTION(BlueprintNativeEvent, Category = "Libera Runtime")
    void OnEffectStarted(ULiberaEffectComponent* Effect) const;

    /** Called in the game when the section has ended; End says why. Return true when this function has ended the effect itself,
        for example with a Signal that starts its own ending. Otherwise the effect gets Finish, or Stop with Remove at Once at the
        End. */
    UFUNCTION(BlueprintNativeEvent, Category = "Libera Runtime")
    bool OnEffectEnding(ULiberaEffectComponent* Effect, const FLiberaClipEnd& End) const;
};

/** #370: plays the bound Libera Effect component, or that of the bound actor, in each of its sections. In the game the effect
    runs on its own clock; in the editor it shows the time of the Sequencer window. */
UCLASS(meta = (DisplayName = "Libera Effect Track"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEffectTrack : public UMovieSceneNameableTrack, public IMovieSceneTrackTemplateProducer
{
    GENERATED_BODY()

public:
    virtual bool SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const override;
    virtual UMovieSceneSection* CreateNewSection() override;
    virtual void AddSection(UMovieSceneSection& Section) override;
    virtual const TArray<UMovieSceneSection*>& GetAllSections() const override;
    virtual bool HasSection(const UMovieSceneSection& Section) const override;
    virtual bool IsEmpty() const override;
    virtual void RemoveAllAnimationData() override;
    virtual void RemoveSection(UMovieSceneSection& Section) override;
    virtual void RemoveSectionAt(int32 SectionIndex) override;
#if WITH_EDITORONLY_DATA
    virtual FText GetDefaultDisplayName() const override;
#endif

    virtual FMovieSceneEvalTemplatePtr CreateTemplateForSection(const UMovieSceneSection& Section) const override;
    virtual void PostCompile(FMovieSceneEvaluationTrack& Track, const FMovieSceneTrackCompilerArgs& Args) const override;
    virtual bool PopulateEvaluationTree(TMovieSceneEvaluationTree<FMovieSceneTrackEvaluationData>& Data) const override;

private:
    UPROPERTY()
    TArray<TObjectPtr<UMovieSceneSection>> Sections;
};
