#pragma once

#include "CoreMinimal.h"

// Host placement, not a precision guarantee. Particle positions, Trail samples
// and vertices are still absolute World floats. Far-travelling particles and
// arbitrary sub-ULP widths/motion remain unresolved even with an origin actor.
namespace LibraGpuPrivate
{
    inline auto worldRibbonPlacementError() -> const TCHAR*
    {
        return TEXT("GPU Ribbon requires identity placement: position exactly zero, identity rotation and unit scale. Non-origin placement/motion is disabled until precision-safe relative storage is connected; float range is not a precision guarantee. Even at the origin, particles travelling far away and sub-ULP widths/motion can lose precision.");
    }

    inline auto captureWorldRibbonEmitterPosition(const FTransform& transform, FVector3f& position) -> bool
    {
        const auto translation = transform.GetTranslation();
        if (transform.ContainsNaN() || translation.X != 0.0 || translation.Y != 0.0 || translation.Z != 0.0 ||
            !transform.GetRotation().Equals(FQuat::Identity, 0.0) ||
            !transform.GetScale3D().Equals(FVector::OneVector, 0.0) ||
            !FMath::IsFinite(translation.X) || !FMath::IsFinite(translation.Y) || !FMath::IsFinite(translation.Z))
        {
            return false; // Exact double-space check BEFORE any float narrowing.
        }
        position = FVector3f::ZeroVector; // Only the actual identity was admitted.
        return true;
    }
}
