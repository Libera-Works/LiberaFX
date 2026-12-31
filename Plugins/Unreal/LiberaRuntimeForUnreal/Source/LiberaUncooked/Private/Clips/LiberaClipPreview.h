#pragma once

#include "Animation/LiberaClipSubsystem.h"

class UAnimSingleNodeInstance;

// #370 (docs/design/clips.md §3, "Preview in the animation editor"): while the time of an animation is moved by hand, its effects
// show the picture of that time. Forwards they go on by the difference, backwards they start again. On the way the mesh takes the
// pose of each step, so that a sword's trail has the path of the sword.
class FLiberaClipPreview final : public ILiberaClipPreview
{
public:
    explicit FLiberaClipPreview(ULiberaClipSubsystem& clips) : Clips(clips) {}
    static bool IsMovedByHand(const USkeletalMeshComponent* Mesh);
    virtual void Show() override;
    virtual ULiberaEffectComponent* Take(const ULiberaTimedEffectNotifyState& State, const USkeletalMeshComponent* Mesh) override;
    virtual bool Shows(const ULiberaTimedEffectNotifyState& State, const USkeletalMeshComponent* Mesh) const override;

private:
    // One notify that the time has passed, and its effect, stepped to the time that the editor shows.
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

    void Show(USkeletalMeshComponent& Mesh, UAnimSingleNodeInstance& Player, UAnimSequenceBase& Animation);
    void StartShown(FShown& Item);
    void StepShown(FShown& Item, double At);
    void LeaveShown(const FShown& Item);
    static void Collect(const UAnimSequenceBase& Animation, float Now, TArray<FShown>& Out);

    ULiberaClipSubsystem& Clips; // it has this object
    TArray<FShown> Shown;
};
