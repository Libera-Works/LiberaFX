#pragma once
#include "CoreMinimal.h"
namespace liberafx::procedural_adapter { enum class Blend : std::uint32_t; }
class UMaterialInterface;
class UTexture2D;
namespace LiberaProceduralMaterial
{
    LIBERARUNTIMEFORUNREAL_API UTexture2D* WhiteTexture();
    UTexture2D* ClearTexture(); // black and transparent, for a picture that is not there: of a fluid (#488) or of a Procedural Texture (#645)
    // The parameter of a master that holds the texture in this slot (below LIBERA_PIXEL_MAX_TEXTURES).
    LIBERARUNTIMEFORUNREAL_API FName TextureParameter(int32 slot);
// fog (#647): false for a material that does not receive the scene's fog. That is a setting of the master, so there is a second one of each alpha
// and additive kind. The engine puts the fog over opaque and masked ones with the scene: they have none without it.
// The master of a surface without particles (metaballs), or of a ribbon: its vertices carry UV1 = (value row, place along the
// segment) and UV2, UV3 = the exact colour, its parameter RibbonValueTexels the texels of a row of ParticleValues (0: the
// material reads none), RibbonRepeat 1 for the Tile U mappings (docs/design/ribbon-materials.md, LiberaRibbonMaterial.ush).
LIBERARUNTIMEFORUNREAL_API UMaterialInterface* Resolve(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, bool ribbon = false, bool fog = true);
// The master of a sprite quad instance (docs/design/sprite-materials.md): particle colour, age, lifetime,
// random and index come from the instance custom data (0-3, 16, 18, 19, 20); the custom attribute blocks
// from the ParticleValues texture when ParticleValuesEnabled is 1 (CPU particles with material links). A model's custom
// attribute blocks are zero when it is 2, and channels 4-15 when it is 3 (#337, LiberaInstanceParameters::ModelValues).
// #340: from 20 on it is the custom data channel where a GPU sprite's instance holds its particle's attribute words, which the
// pixel reads from the instance itself: the interpolators are all taken.
// Sprites are double-sided in every engine; models follow their material (#342).
// moving (#351): the master whose vertices follow a Vertex Animation (FLiberaVertexAnimationModel::Bind), at the place in custom
// data channel 22. A master of its own, so that no sprite pays for it.
LIBERARUNTIMEFORUNREAL_API UMaterialInterface* ResolveSprite(liberafx::procedural_adapter::Blend blend, FString& error, bool doubleSided = true, bool moving = false, bool fog = true);
}
