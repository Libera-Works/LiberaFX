#pragma once
#include "CoreMinimal.h"
class UMaterialInterface;

/// #285 (quality-lod.md §8.2.9): LOD Fade as a per-view constant a material reads. Each LIBERA primitive draws one group of
/// views, so its value is in the primitive's Custom Primitive Data: changing it touches neither the material nor the
/// instances.
namespace LiberaMaterialLodFade
{
/// Lanes 33, 34, 35 (the last of 36): 1 - fade, 1 - progress, direction. Zero, what a primitive without data reads, is
/// fully shown.
inline constexpr int32 kLbFirstLane = 33;
inline constexpr int32 kLbLanes = 3;
/// Whether a material has a parameter on these lanes. Remembered until the material is recompiled. Game thread.
LIBERARUNTIMEFORUNREAL_API bool Reads(const UMaterialInterface* material);
/// What the lanes hold for a LOD Fade (fade, progress, direction).
LIBERARUNTIMEFORUNREAL_API FVector3f Stored(const double fade[4]);
}
