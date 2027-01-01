#pragma once
#include "LiberaProceduralScope.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include <map>

// A procedural resource as Core described it, keyed by id text.
struct FLiberaProceduralResourceDefinition
{
    liberafx::procedural_adapter::Definition Native;
    liberafx::procedural_adapter::Identity Identity; // constant resources only, textures included
    uint64 Bytes = 0;
    FString Textures[LIBERA_PIXEL_MAX_TEXTURES]; // the Procedural Texture in each slot, or empty
    struct FFluid { int32 Slot = 0; FGuid Producer; liberafx::draw::TextureOutput Output{}; };
    TArray<FFluid> Fluids; // #488: the slots that show a fluid
    TStrongObjectPtr<UTexture> File; // #357: the asset that shows a constant texture, or null; of an Engine Texture always
    FString Path; // #647: the asset that an Engine Texture names
};
struct FLiberaProceduralDefinition
{
    std::map<FString, FLiberaProceduralResourceDefinition> Resources;
    std::map<FString, std::shared_ptr<const liberafx::vertex_animation::Animation>> Animations; // #351
    uint64 Bytes = 0;
};
