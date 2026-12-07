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
struct FLiberaProceduralDefinition
{
    std::map<FString, FLiberaProceduralResourceDefinition> Resources;
    std::vector<FLiberaProceduralDrawDefinition> Draws;
    uint64 Bytes = 0;
};
