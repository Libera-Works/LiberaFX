#pragma once
#include "Animation/AnimInstance.h"
#include "Animation/LiberaEffectNotifies.h"
#include "CoreMinimal.h"
#include "LiberaEffectComponent.h"
#include "LiberaClipTestNotify.generated.h"

// What a project's own notify hears (Libera.Runtime.Clips). The notify objects are shared and const, so it is written here.
struct FLiberaClipTestLog
{
    int32 Begins = 0;
    float Offset = 0;
    TArray<FLiberaClipEnd> Ends;
    TArray<ELiberaEffectState> StatesAtEnd;
    bool bEndsItself = false;

    static FLiberaClipTestLog& Get()
    {
        static FLiberaClipTestLog log;
        return log;
    }
};

UCLASS(Hidden, Transient)
class ULiberaClipTestNotifyState : public ULiberaTimedEffectNotifyState
{
    GENERATED_BODY()
public:
    virtual void OnEffectSpawned_Implementation(ULiberaEffectComponent* Effect, const FLiberaClipBegin& Begin) const override
    {
        ++FLiberaClipTestLog::Get().Begins;
        FLiberaClipTestLog::Get().Offset = Begin.Offset;
    }

    virtual bool OnEffectEnding_Implementation(ULiberaEffectComponent* Effect, const FLiberaClipEnd& End) const override
    {
        auto& log = FLiberaClipTestLog::Get();
        log.Ends.Add(End);
        log.StatesAtEnd.Add(Effect->GetState());
        return log.bEndsItself;
    }
};

// Another class of animation, for a game that changes it.
UCLASS(Hidden, Transient)
class ULiberaClipTestAnimInstance : public UAnimInstance
{
    GENERATED_BODY()
};
