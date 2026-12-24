#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class ULevelSequence;
class ULiberaSpawnableAsset;
class USkeletalMesh;
class UWorld;
struct FLiberaHumanoidTable;

/** #287: makes the sample for effects in animations: a figure of our own walks, with dust at every landing of a foot, and strikes
    three times, with a trail on the blade. The effects are notifies on its animations; a Level Sequence plays these one after
    the other. What happens when comes from the table in the figure's file. */
struct FLiberaClipSample
{
    /** Where the plugin ships it, and the name of its level. */
    static constexpr const TCHAR* Folder = TEXT("/LiberaRuntimeForUnreal/Samples/Animations/");
    static constexpr const TCHAR* Level = TEXT("L_EffectsInAnimations");
    static constexpr const TCHAR* Sequence = TEXT("LS_EffectsInAnimations");

    /** The figure and its animations lie in Folder already (Tools/import-humanoid.py). Puts the effects on the animations. */
    static bool AddEffects(const FLiberaHumanoidTable& Table, ULiberaSpawnableAsset* Trail, ULiberaSpawnableAsset* Dust);

    /** Puts the figure, a floor, lights and a camera into the level, and lets Show play. The materials are made in Folder. */
    static bool Place(UWorld& World, const FLiberaHumanoidTable& Table, ULevelSequence& Show);

    /** The figure's mesh, or an animation of it: "Walk". */
    static USkeletalMesh* Mesh();
    static UAnimSequence* Animation(const FString& Clip);
};
