#pragma once
#include "CoreMinimal.h"

class UMaterial;
class UMaterialExpression;
class UMaterialFunction;
class UMaterialInterface;
class UStaticMesh;

// Sprites through materials (docs/design/sprite-materials.md): a sprite is a unit quad instance drawn
// with a material that reads the system custom-data channels (0-3 colour, 4-19 flipbook and time).
// The material functions and the built-in sprite materials ship in the plugin's Content/Materials;
// the editor generates any that are missing, like the procedural material masters.
namespace LiberaSpriteMaterials
{
// The built-in quad: corners at +-0.5 in local x/y, normal -z (the side it shows, #344), uv (0,0) at the top-left corner (-0.5, +0.5).
UStaticMesh* Quad(FString& error);
// MF_LiberaColor: the instance colour (channels 0-3).
UMaterialFunction* ColorFunction(FString& error);
// MF_LiberaFlipbook: the texture sampled at the current and next cell rects and mixed by the blend
// channel, plus the time values (phase, frame position, frame count, age, normalized age).
UMaterialFunction* FlipbookFunction(FString& error);
// MF_LiberaLodFade: Fade, Progress and Direction of the draw's LOD transition in its view, from Custom Primitive Data
// (Render/LiberaMaterialLodFade.h, quality-lod.md §8.2.9). For users' materials.
UMaterialFunction* LodFadeFunction(FString& error);
// MF_LiberaExposure: Light with the view's exposure taken out by Compensation (0 to 1), for Emissive of users' materials (#284).
UMaterialFunction* ExposureFunction(FString& error);
// builtin:default-sprite-alpha / builtin:default-sprite-additive: Texture through the flipbook, times
// the colour. Without a texture binding the runtime sets the soft white dot.
UMaterialInterface* Default(bool additive, FString& error);
#if WITH_EDITOR
// Adds what the water of a Fluid 3D in front of the pixel leaves of it (#470, LiberaWaterFade.ush) to a translucent master that is being
// made: one float. It reads RT_LiberaWaterExtent, which is made when it is missing. metresPerUnit: the master's parameter of that name.
UMaterialExpression* WaterFade(UMaterial* material, UMaterialExpression* metresPerUnit, FString& error);
#endif
// builtin:ribbon when the project binds nothing (#211): M_LiberaRibbon, unlit, translucent, two-sided; its global
// Texture parameter times the ribbon colour, read unclamped from UV2 (r, g) and UV3 (b, a) (#223).
UMaterialInterface* DefaultRibbon(FString& error);
// A Direct Decal without an Engine Material (#282): M_LiberaDecal, a deferred decal whose base colour and opacity are
// the Decal Color times its Texture parameter (the shape; white = the whole box).
UMaterialInterface* DefaultDecal(FString& error);
// The sprite materials a material identity names, or null when it is not a built-in sprite material.
bool IsDefault(const FString& identity, bool& additive);
// Number of custom data floats after the colour that a sprite instance carries (channels 4-19).
constexpr int32 kLbSystemChannels = 16;
}
