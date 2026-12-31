#pragma once
#include "CoreMinimal.h"
#include "LiberaEffectComponent.h"
#include "Sequencer/LiberaEffectTrack.h"
#include "LiberaSequencerTestSection.generated.h"

// What a project's own section hears (Libera.Runtime.SequencerTrack).
UCLASS(Hidden, Transient)
class ULiberaSequencerTestSection : public ULiberaEffectSection
{
    GENERATED_BODY()
public:
    mutable int32 Begins = 0;
    mutable TArray<FLiberaClipEnd> Ends;
    mutable ELiberaEffectState StateAtEnd = ELiberaEffectState::Idle;
    bool bEndsItself = false;
    TFunction<void()> AtFirstEnd; // what a game does with the sequence in its function

    virtual void OnEffectStarted_Implementation(ULiberaEffectComponent* Effect) const override { ++Begins; }

    virtual bool OnEffectEnding_Implementation(ULiberaEffectComponent* Effect, const FLiberaClipEnd& End) const override
    {
        Ends.Add(End);
        StateAtEnd = Effect->GetState();
        if (AtFirstEnd && Ends.Num() == 1) AtFirstEnd();
        return bEndsItself;
    }
};
