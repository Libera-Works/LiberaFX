#pragma once
#include "CoreMinimal.h"

class ULiberaSpawnableAsset;

// #203 stage C / #217 (dependency-graph.md §7): the package's dependency table (embedded effects, resources, shared
// names it reads and publishes) and its hard dependencies. Loading stays Unreal's: nothing is loaded here.

// The unresolved hard dependencies, one line each: an engine resource of the table (or a renderer key) whose object
// path names no package and that no resource override replaces; a resource the table names only by its display name
// (no Unreal asset: the effect was not exported for Unreal).
TArray<FString> LiberaCheckPackageDependencies(const ULiberaSpawnableAsset &asset);

// Logs the table and warns about each unresolved hard dependency. Returns their number.
int32 LiberaReportPackageDependencies(const ULiberaSpawnableAsset &asset);

#if WITH_EDITOR
// #285 (LiberaSpawnableAsset.cpp): the sprite and model materials without "Used with Instanced Static Meshes", one line
// each naming the material and the fix (those renderers are not drawn). Loads the materials and meshes: editor only.
TArray<FString> LiberaCheckInstancedMaterials(const ULiberaSpawnableAsset &asset, bool setFlag = false);
#endif
