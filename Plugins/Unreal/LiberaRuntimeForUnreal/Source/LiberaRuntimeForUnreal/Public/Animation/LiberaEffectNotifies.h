#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/LiberaClip.h"
#include "LiberaEffectNotifies.generated.h"

class ULiberaEffectComponent;
class ULiberaSpawnableAsset;

/** #370: plays an effect at one moment of an animation. The effect ends by itself and is removed then. */
UCLASS(Blueprintable, meta = (DisplayName = "Libera Effect"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEffectNotify : public UAnimNotify
{
    GENERATED_BODY()

public:
    ULiberaEffectNotify();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    TObjectPtr<ULiberaSpawnableAsset> Package;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect", meta = (ShowOnlyInnerProperties))
    FLiberaClipPlace Place;

    /** Called right after the effect has started: what is set here counts from its next step on. */
    UFUNCTION(BlueprintNativeEvent, Category = "Libera Runtime")
    void OnEffectSpawned(ULiberaEffectComponent* Effect, const FLiberaClipBegin& Begin) const;

    virtual void Notify(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Reference) override;
    virtual FString GetNotifyName_Implementation() const override;
#if WITH_EDITOR
    /** Warns of an effect with End automatically when idle off: nothing ends what this notify plays. */
    virtual void ValidateAssociatedAssets() override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

private:
    void Spawn(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, UAnimMontage* Montage) const;
};

/** #370: plays an effect on a range of an animation. At the end the effect gets Finish, whatever ended the range. A subclass
    hears the reason in OnEffectEnding. */
UCLASS(Blueprintable, meta = (DisplayName = "Libera Effect (Timed)"))
class LIBERARUNTIMEFORUNREAL_API ULiberaTimedEffectNotifyState : public UAnimNotifyState
{
    GENERATED_BODY()

public:
    ULiberaTimedEffectNotifyState(const FObjectInitializer& Initializer = FObjectInitializer::Get());

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    TObjectPtr<ULiberaSpawnableAsset> Package;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect", meta = (ShowOnlyInnerProperties))
    FLiberaClipPlace Place;

    /** At the end of the range nothing of the effect is left. Off: it emits nothing more, and what is alive ends by itself. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    bool bRemoveAtOnceAtTheEnd = false;

    /** Called right after the effect has started: what is set here counts from its next step on. */
    UFUNCTION(BlueprintNativeEvent, Category = "Libera Runtime")
    void OnEffectSpawned(ULiberaEffectComponent* Effect, const FLiberaClipBegin& Begin) const;

    /** The range has ended; End says why. Return true when this function has ended the effect itself, for example with a Signal
        that starts its own ending. Otherwise the effect gets Finish, or Stop with Remove at Once at the End. */
    UFUNCTION(BlueprintNativeEvent, Category = "Libera Runtime")
    bool OnEffectEnding(ULiberaEffectComponent* Effect, const FLiberaClipEnd& End) const;

    virtual void NotifyBegin(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, float Duration, const FAnimNotifyEventReference& Reference) override;
    virtual void NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, float DeltaTime, const FAnimNotifyEventReference& Reference) override;
    virtual void NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& Reference) override;
    virtual void BranchingPointNotifyBegin(FBranchingPointNotifyPayload& Payload) override;
    virtual void BranchingPointNotifyTick(FBranchingPointNotifyPayload& Payload, float DeltaTime) override;
    virtual void BranchingPointNotifyEnd(FBranchingPointNotifyPayload& Payload) override;
    virtual FString GetNotifyName_Implementation() const override;
};
