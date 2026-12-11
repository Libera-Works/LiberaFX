#pragma once
#include "LiberaProceduralScope.h"
#include "liberafx/host/LbProceduralCache.h"
#include <map>

// A procedural resource as Core described it, keyed by id text.
struct FLiberaProceduralResourceDefinition
{
    liberafx::procedural_adapter::Definition Native;
    liberafx::procedural_adapter::Identity Identity; // constant resources only, textures included
    FString Textures[4];
};
// A CPU or Direct Draw Model Renderer drawing a Procedural Model (its Procedural Material optional):
// the renderer's Render Graph places each instance.
struct FLiberaProceduralModelUseDefinition
{
    FString Model, Material;
};
struct FLiberaProceduralDefinition
{
    std::map<FString, FLiberaProceduralResourceDefinition> Resources;
    // By renderer node identity.
    std::map<FString, FLiberaProceduralModelUseDefinition> ModelUses;
    uint64 Bytes = 0;
};
