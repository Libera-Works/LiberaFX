#pragma once
#include "LiberaProceduralScope.h"
#include <map>

struct FLiberaProceduralResourceDefinition
{
    liberafx::procedural_adapter::Definition Native;
    FString Textures[4];
};
struct FLiberaProceduralDrawDefinition
{
    FString Model, Material;
    liberafx::procedural_adapter::Input Inputs[4];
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
    std::vector<FLiberaProceduralDrawDefinition> Draws;
    // By renderer node identity.
    std::map<FString, FLiberaProceduralModelUseDefinition> ModelUses;
    uint64 Bytes = 0;
};
