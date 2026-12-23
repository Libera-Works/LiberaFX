#pragma once

#include "CoreMinimal.h"

class UAnimMontage;
class UAnimSequence;
class UMaterialInterface;
class ULiberaSpawnableAsset;
class USkeletalMesh;
class USkeletalMeshComponent;

/** #287: the sample for effects in animations, made with content of the engine only: a character swings a blade, which draws its
    trail on a range of a montage, and another one walks, with dust at each step. */
struct FLiberaClipSample
{
    /** Where an asset of the sample is made: its package, or the transient one. */
    using FHome = TFunction<UObject*(const TCHAR* Name)>;

    /** Where the plugin ships it, and the name of its level. */
    static constexpr const TCHAR* Folder = TEXT("/LiberaRuntimeForUnreal/Samples/Animations/");
    static constexpr const TCHAR* Level = TEXT("L_EffectsInAnimations");

    TObjectPtr<USkeletalMesh> Mesh;
    TObjectPtr<UAnimSequence> Swing;
    TObjectPtr<UAnimMontage> SwingMontage;
    TObjectPtr<UAnimMontage> WalkMontage;
    TObjectPtr<UMaterialInterface> Ground;
    /** The blade in the space of the hand: along X, its flat side up during the swing. */
    FTransform Blade;

    /** False when the engine's content is missing. */
    bool Make(const FHome& Home, ULiberaSpawnableAsset* Trail, ULiberaSpawnableAsset* Dust);

    /** The sample that the plugin ships. False when a part of it is missing. */
    bool Load(ULiberaSpawnableAsset*& Trail, ULiberaSpawnableAsset*& Dust);

    /** The camera of the level, and an exposure that does not adapt. */
    void PlaceView(UWorld& World) const;

    /** The two characters, a floor and a light. */
    void Place(UWorld& World, USkeletalMeshComponent*& Fighter, USkeletalMeshComponent*& Walker) const;
};
