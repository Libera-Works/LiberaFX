#pragma once

#include "MovieSceneTrackEditor.h"

/** #370: adds the Libera Effect track to a Libera Effect component, or to an actor that has one, in the Sequencer window. */
class FLiberaEffectTrackEditor final : public FMovieSceneTrackEditor
{
public:
    explicit FLiberaEffectTrackEditor(TSharedRef<ISequencer> Sequencer) : FMovieSceneTrackEditor(Sequencer) {}

    static TSharedRef<ISequencerTrackEditor> Create(TSharedRef<ISequencer> Sequencer);

    virtual FText GetDisplayName() const override;
    virtual bool SupportsType(TSubclassOf<UMovieSceneTrack> Type) const override;
    virtual TSharedRef<ISequencerSection> MakeSectionInterface(UMovieSceneSection& Section, UMovieSceneTrack& Track, FGuid Binding) override;
    virtual void BuildObjectBindingTrackMenu(FMenuBuilder& Menu, const TArray<FGuid>& Bindings, const UClass* ObjectClass) override;
    virtual TSharedPtr<SWidget> BuildOutlinerEditWidget(const FGuid& Binding, UMovieSceneTrack* Track, const FBuildEditWidgetParams& Params) override;

private:
    void AddTrackTo(TArray<FGuid> Bindings);
    void AddSectionTo(UMovieSceneTrack* Track, UClass* SectionClass);
    TSharedRef<SWidget> SectionMenu(UMovieSceneTrack* Track);
};
