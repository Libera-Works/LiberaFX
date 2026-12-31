#pragma once
#include "CoreMinimal.h"

class UMaterialInterface;
class UStaticMesh;

// Sprites through materials (docs/design/sprite-materials.md): a sprite is a unit quad instance drawn
// with a material that reads the system custom-data channels (0-3 colour, 4-19 flipbook and time).
// The built-in sprite materials ship in the plugin's Content/Materials; the editor makes any that are missing (LiberaShippedMaterials.h).
namespace LiberaSpriteMaterials
{
// The built-in quad: corners at +-0.5 in local x/y, normal -z (the side it shows, #344), uv (0,0) at the top-left corner (-0.5, +0.5).
UStaticMesh* Quad(FString& error);
// builtin:default-sprite-alpha / builtin:default-sprite-additive: Texture through the flipbook, times
// the colour. Without a texture binding the runtime sets the soft white dot.
LIBERARUNTIMEFORUNREAL_API UMaterialInterface* Default(bool additive, FString& error);
// builtin:ribbon when the project binds nothing (#211): M_LiberaRibbon, unlit, translucent, two-sided; its global
// Texture parameter times the ribbon colour, read unclamped from UV2 (r, g) and UV3 (b, a) (#223).
UMaterialInterface* DefaultRibbon(FString& error);
// A Direct Decal without an Engine Material (#282): M_LiberaDecal, a deferred decal whose base colour and opacity are
// the Decal Color times its Texture parameter (the shape; white = the whole box).
LIBERARUNTIMEFORUNREAL_API UMaterialInterface* DefaultDecal(FString& error);
// The sprite materials a material identity names, or null when it is not a built-in sprite material.
bool IsDefault(const FString& identity, bool& additive);
// Number of custom data floats after the colour that a sprite instance carries (channels 4-19).
constexpr int32 kLbSystemChannels = 16;
}
