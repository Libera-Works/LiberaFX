#include "LiberaEffectTrackEditor.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "ISequencerSection.h"
#include "LiberaEffectComponent.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Sequencer/LiberaEffectTrack.h"
#include "SequencerUtilities.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "LiberaEffectTrackEditor"

namespace LiberaEffectTrackEditorDetail
{
constexpr double NewSectionSeconds = 2;

class FSection final : public FSequencerSection
{
public:
    using FSequencerSection::FSequencerSection;

    virtual FText GetSectionTitle() const override
    {
        const auto* Section = WeakSection.Get();
        return Section ? Section->GetClass()->GetDisplayNameText() : FText();
    }
};
}

TSharedRef<ISequencerTrackEditor> FLiberaEffectTrackEditor::Create(TSharedRef<ISequencer> Sequencer)
{
    return MakeShared<FLiberaEffectTrackEditor>(Sequencer);
}

FText FLiberaEffectTrackEditor::GetDisplayName() const
{
    return LOCTEXT("Name", "Libera Effect");
}

bool FLiberaEffectTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
    return Type == ULiberaEffectTrack::StaticClass();
}

TSharedRef<ISequencerSection> FLiberaEffectTrackEditor::MakeSectionInterface(UMovieSceneSection& Section, UMovieSceneTrack&, FGuid)
{
    return MakeShared<LiberaEffectTrackEditorDetail::FSection>(Section);
}

void FLiberaEffectTrackEditor::BuildObjectBindingTrackMenu(FMenuBuilder& Menu, const TArray<FGuid>& Bindings, const UClass* ObjectClass)
{
    auto bHasEffect = ObjectClass && ObjectClass->IsChildOf<ULiberaEffectComponent>();
    if (!bHasEffect && ObjectClass && ObjectClass->IsChildOf<AActor>() && Bindings.Num() > 0)
        for (const auto& Bound : GetSequencer()->FindObjectsInCurrentSequence(Bindings[0]))
            if (const auto* Actor = Cast<AActor>(Bound.Get())) bHasEffect |= Actor->FindComponentByClass<ULiberaEffectComponent>() != nullptr;
    if (!bHasEffect) return;
    Menu.AddMenuEntry(LOCTEXT("AddTrack", "Libera Effect"),
        LOCTEXT("AddTrackTip", "Plays the effect in each section of the track and finishes it at the end."), FSlateIcon(),
        FUIAction(FExecuteAction::CreateSP(this, &FLiberaEffectTrackEditor::AddTrackTo, Bindings)));
}

TSharedPtr<SWidget> FLiberaEffectTrackEditor::BuildOutlinerEditWidget(const FGuid&, UMovieSceneTrack* Track, const FBuildEditWidgetParams& Params)
{
    return FSequencerUtilities::MakeAddButton(LOCTEXT("AddSection", "Section"),
        FOnGetContent::CreateSP(this, &FLiberaEffectTrackEditor::SectionMenu, Track), Params.NodeIsHovered, GetSequencer());
}

// The section of the plugin, and those that the project has written.
TSharedRef<SWidget> FLiberaEffectTrackEditor::SectionMenu(UMovieSceneTrack* Track)
{
    TArray<UClass*> Classes{ULiberaEffectSection::StaticClass()};
    GetDerivedClasses(ULiberaEffectSection::StaticClass(), Classes);
    FMenuBuilder Menu(true, nullptr);
    for (auto* Class : Classes)
        if (!Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_Hidden | CLASS_NewerVersionExists) && !Class->GetName().StartsWith(TEXT("SKEL_")))
            Menu.AddMenuEntry(Class->GetDisplayNameText(), Class->GetToolTipText(), FSlateIcon(),
                FUIAction(FExecuteAction::CreateSP(this, &FLiberaEffectTrackEditor::AddSectionTo, Track, Class)));
    return Menu.MakeWidget();
}

void FLiberaEffectTrackEditor::AddTrackTo(TArray<FGuid> Bindings)
{
    auto* MovieScene = GetFocusedMovieScene();
    if (!MovieScene || MovieScene->IsReadOnly()) return;
    const FScopedTransaction Transaction(LOCTEXT("AddTrackTransaction", "Add Libera Effect Track"));
    MovieScene->Modify();
    for (const auto& Binding : Bindings)
        if (!MovieScene->FindTrack<ULiberaEffectTrack>(Binding))
            if (auto* Track = MovieScene->AddTrack<ULiberaEffectTrack>(Binding)) AddSectionTo(Track, ULiberaEffectSection::StaticClass());
    GetSequencer()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
}

void FLiberaEffectTrackEditor::AddSectionTo(UMovieSceneTrack* Track, UClass* SectionClass)
{
    auto* MovieScene = GetFocusedMovieScene();
    if (!MovieScene || MovieScene->IsReadOnly() || !IsValid(Track)) return;
    const FScopedTransaction Transaction(LOCTEXT("AddSectionTransaction", "Add Libera Effect Section"));
    Track->Modify();
    auto* Section = NewObject<ULiberaEffectSection>(Track, SectionClass, NAME_None, RF_Transactional);
    const auto Rate = MovieScene->GetTickResolution();
    const auto Start = GetSequencer()->GetLocalTime().ConvertTo(Rate).RoundToFrame();
    Section->SetRange(TRange<FFrameNumber>(Start, Start + Rate.AsFrameNumber(LiberaEffectTrackEditorDetail::NewSectionSeconds)));
    auto Row = 0;
    for (const auto* Other : Track->GetAllSections()) Row = FMath::Max(Row, Other->GetRange().Overlaps(Section->GetRange()) ? Other->GetRowIndex() + 1 : 0);
    Section->SetRowIndex(Row);
    Track->AddSection(*Section);
    GetSequencer()->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
}

#undef LOCTEXT_NAMESPACE
