#pragma once

#include "CoreMinimal.h"

class UMaterialFunction;

/** The materials, material functions and textures of the plugin's Content folder. An editor that does not find one makes and saves it; commit
    only what the oldest supported Unreal has saved (#248). After a change of a maker, delete its assets, and they are made again. */
namespace LiberaShippedMaterials
{
// The asset of this package name (/LiberaRuntimeForUnreal/...). Null: it has no maker, or error says what went wrong.
LIBERAUNCOOKED_API UObject* Make(const FString& packageName, FString& error);

// One of the material functions of Content/Materials, for a user's material.
LIBERAUNCOOKED_API UMaterialFunction* LoadFunction(const TCHAR* name, FString& error);
}

struct LIBERAUNCOOKED_API FLiberaShippedMasters
{
    // Loads every master that an effect can draw with, so that the first effect does not wait for one, and the cook finds them.
    static bool LoadAll(FString& error);
};
