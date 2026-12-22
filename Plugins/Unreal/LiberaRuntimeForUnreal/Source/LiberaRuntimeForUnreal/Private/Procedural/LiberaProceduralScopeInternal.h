#pragma once
#include "LiberaProceduralScope.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include <map>

// A procedural resource as Core described it, keyed by id text.
struct FLiberaProceduralResourceDefinition
{
    liberafx::procedural_adapter::Definition Native;
    liberafx::procedural_adapter::Identity Identity; // constant resources only, textures included
    FString Textures[4];
};
struct FLiberaProceduralDefinition
{
    std::map<FString, FLiberaProceduralResourceDefinition> Resources;
    uint64 Bytes = 0;
};
