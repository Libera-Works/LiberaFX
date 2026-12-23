#include "Sequencer/LiberaEffectTrack.h"

#include "Evaluation/MovieSceneEvaluationTrack.h"
#include "LiberaEffectTrackTemplate.h"

ULiberaEffectSection::ULiberaEffectSection(const FObjectInitializer& Initializer) : Super(Initializer)
{
    bSupportsInfiniteRange = true;
}

void ULiberaEffectSection::OnEffectStarted_Implementation(ULiberaEffectComponent*) const {}

bool ULiberaEffectSection::OnEffectEnding_Implementation(ULiberaEffectComponent*, const FLiberaClipEnd&) const
{
    return false;
}

bool ULiberaEffectTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
    return SectionClass && SectionClass->IsChildOf<ULiberaEffectSection>();
}

UMovieSceneSection* ULiberaEffectTrack::CreateNewSection()
{
    return NewObject<ULiberaEffectSection>(this, NAME_None, RF_Transactional);
}

void ULiberaEffectTrack::AddSection(UMovieSceneSection& Section) { Sections.Add(&Section); }
const TArray<UMovieSceneSection*>& ULiberaEffectTrack::GetAllSections() const { return ObjectPtrDecay(Sections); }
bool ULiberaEffectTrack::HasSection(const UMovieSceneSection& Section) const { return Sections.Contains(&Section); }
bool ULiberaEffectTrack::IsEmpty() const { return Sections.IsEmpty(); }
void ULiberaEffectTrack::RemoveAllAnimationData() { Sections.Reset(); }
void ULiberaEffectTrack::RemoveSection(UMovieSceneSection& Section) { Sections.Remove(&Section); }
void ULiberaEffectTrack::RemoveSectionAt(int32 SectionIndex) { Sections.RemoveAt(SectionIndex); }

#if WITH_EDITORONLY_DATA
FText ULiberaEffectTrack::GetDefaultDisplayName() const
{
    return NSLOCTEXT("LiberaRuntime", "EffectTrack", "Libera Effect");
}
#endif

FMovieSceneEvalTemplatePtr ULiberaEffectTrack::CreateTemplateForSection(const UMovieSceneSection&) const
{
    return {}; // the track evaluates its sections together
}

void ULiberaEffectTrack::PostCompile(FMovieSceneEvaluationTrack& Track, const FMovieSceneTrackCompilerArgs&) const
{
    FLiberaEffectTrackImplementation Implementation;
    for (const auto& Section : Sections)
        if (const auto* Effect = Cast<ULiberaEffectSection>(Section)) Implementation.Sections.Add(Effect);
    Track.SetTrackImplementation(MoveTemp(Implementation));
}

bool ULiberaEffectTrack::PopulateEvaluationTree(TMovieSceneEvaluationTree<FMovieSceneTrackEvaluationData>& Data) const
{
    Data.Add(TRange<FFrameNumber>::All(), FMovieSceneTrackEvaluationData::FromTrack(const_cast<ULiberaEffectTrack*>(this)));
    return true;
}
