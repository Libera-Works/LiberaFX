#pragma once

#include "Animation/LiberaClip.h"
#include "Subsystems/WorldSubsystem.h"
#include "LiberaClipSubsystem.generated.h"

class UAnimInstance;
class UAnimMontage;
class UAnimSingleNodeInstance;
class ULiberaEffectComponent;
class ULiberaSpawnableAsset;
class ULiberaTimedEffectNotifyState;
struct FAnimNotifyEvent;
struct FAnimNotifyEventReference;

/** One evaluation of a range, from a queued notify or from a branching point. */
struct FLiberaClipMoment
{
    USkeletalMeshComponent* Mesh = nullptr;
    UAnimSequenceBase* Animation = nullptr;
    const FAnimNotifyEvent* Event = nullptr;
    int32 NotifyInstance = INDEX_NONE;
    int32 MontageInstance = INDEX_NONE;
    /** The player inside an animation blueprint; 0 when the engine does not name it. */
    uint32 Player = 0;
    /** The time of the animation at this evaluation. */
    float Time = 0;
    /** Not from a montage: the player of the animation is not fading out. */
    bool bPlayerActive = true;
    bool bBranchingPoint = false;
    /** A branching point: the position left the range (false: the montage is over). */
    bool bLeftRange = false;
};

/** #370 (docs/design/clips.md §3): what belongs to one play of a notify, because the notify object is shared by all characters
    that play the animation: its effect, the montage instance, and what the engine said about its end so far. It also removes the
    spawned effects when they are over. */
UCLASS()
class ULiberaClipSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    static ULiberaClipSubsystem* Of(const USkeletalMeshComponent* Mesh);

    /** Null: there is no package or no such socket, or it cannot play. */
    ULiberaEffectComponent* Spawn(USkeletalMeshComponent* Mesh, const UAnimSequenceBase* Animation, ULiberaSpawnableAsset* Package,
        const FLiberaClipPlace& Place);
    void Begin(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment, float Duration);
    void Move(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment);
    void End(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment);

    /** The animation editor, where the user moves the time by hand: ShowStanding shows the effects then, and the notifies that
        the engine sends on the way play nothing. */
    static bool IsMovedByHand(const USkeletalMeshComponent* Mesh);

    int32 NumPlaying() const { return Plays.Num(); }
    int32 NumSpawned() const { return Spawned.Num(); }

    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;
    virtual bool IsTickable() const override;
    virtual bool IsTickableInEditor() const override { return true; }

protected:
    virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
    struct FPlay
    {
        TWeakObjectPtr<const ULiberaTimedEffectNotifyState> State;
        TWeakObjectPtr<USkeletalMeshComponent> Mesh;
        TWeakObjectPtr<UAnimMontage> Montage;
        TWeakObjectPtr<UAnimInstance> Player;
        TWeakObjectPtr<ULiberaEffectComponent> Effect;
        int32 NotifyInstance = INDEX_NONE;
        int32 MontageInstance = INDEX_NONE;
        uint32 AnimationPlayer = 0;
        TWeakObjectPtr<UAnimSequenceBase> Animation;
        float From = 0;
        float To = 0;
        float Weight = 0; // the notify's threshold: at or below it a fading montage sends it no more
        float First = 0;
        float Last = 0;
        bool bBlendingOut = false;
        bool bInterrupted = false;
        // Which unit the engine's time can still have: seconds, or in a blend space a share of the length (0 to 1).
        bool bSeconds = true;
        bool bShare = false;
        float Length = 0;
        bool bBranchingPoint = false;
        // The engine ended the range though the animation may stand inside it. The next Begin goes on with this play; else Tick
        // ends it, with the reason that was right when the engine ended it.
        bool bHeld = false;
        FLiberaClipEnd HeldEnd;
    };

    UFUNCTION()
    void MontageBlendsOut(UAnimMontage* Montage, bool bInterrupted);

    bool TakeUp(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment);
    bool Stands(const FPlay& Play) const;
    FLiberaClipEnd Describe(const FPlay& Play, const FLiberaClipMoment& Moment) const;
    void Finish(int32 Index, FLiberaClipEnd End);
    float SecondsOf(const FPlay& Play, float Time) const;
    float ProgressAt(const FPlay& Play, float Time, bool bBackwards) const;
    void Observe(FPlay& Play, float Time) const;
    void WorldGoes(UWorld* World);
    int32 Find(const ULiberaTimedEffectNotifyState& State, const FLiberaClipMoment& Moment) const;
    ELiberaClipEndReason Reason(const FPlay& Play, const FLiberaClipMoment& Moment, bool& bBackwards) const;
    void StopListening(UAnimInstance* Player);

#if WITH_EDITOR
    // LiberaClipPreview.cpp: one notify that the time has passed, and its effect, stepped to the time that the editor shows.
    struct FShown
    {
        TWeakObjectPtr<USkeletalMeshComponent> Mesh;
        TWeakObjectPtr<UAnimSequenceBase> Animation;
        TWeakObjectPtr<UObject> Notify;
        TWeakObjectPtr<ULiberaSpawnableAsset> Package;
        FLiberaClipPlace Place;
        float From = 0;
        float To = 0;
        bool bTimed = false;
        TWeakObjectPtr<ULiberaEffectComponent> Effect;
        double At = 0; // the time of the animation that the effect has been stepped to
        bool bBegun = false;
        bool bEnded = false;
    };

    void ShowStanding();
    void Show(USkeletalMeshComponent& Mesh, UAnimSingleNodeInstance& Player, UAnimSequenceBase& Animation);
    void StartShown(FShown& Item);
    void StepShown(FShown& Item, double At);
    void LeaveShown(const FShown& Item);
    ULiberaEffectComponent* TakeShown(const ULiberaTimedEffectNotifyState& State, const USkeletalMeshComponent* Mesh);
    static void Collect(const UAnimSequenceBase& Animation, float Now, TArray<FShown>& Out);

    TArray<FShown> Shown;
#endif

    TArray<FPlay> Plays;
    TArray<TWeakObjectPtr<ULiberaEffectComponent>> Spawned;
    TSet<TPair<FName, FName>> ToldSockets;
    TSet<TPair<FName, FName>> ToldStarts;
};
