#pragma once
#include "CoreMinimal.h"

class ULiberaSpawnableAsset;

// #203 stage C (dependency-graph.md §7): logs a loaded package's dependency table (embedded effects, resources,
// shared names it reads and publishes) and warns about hard dependencies Unreal cannot resolve: a renderer resource
// whose object path names no package and that no resource override replaces. Loading stays Unreal's: nothing is
// loaded here. Returns the number of unresolved hard dependencies.
int32 LiberaReportPackageDependencies(const ULiberaSpawnableAsset &asset);
