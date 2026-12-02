#pragma once

#include "CoreMinimal.h"

// Emitter default only, never a presentation transform or a precision
// guarantee. Explicit Position writes and existing World history do not move
// with the actor. Particle positions, Trail samples and vertices remain floats.
namespace LibraGpuPrivate
{
    inline auto worldRibbonPlacementError(bool identityOnly = false) -> const TCHAR*
    {
        if (identityOnly)
        {
            return TEXT("The existing limited GPU PIE vertex-color diagnostic still requires an identity actor. Cooked World emitter-default placement does not grant PIE or actual-material permission.");
        }
        return TEXT("World GPU Ribbon needs a finite actor transform and float-representable emitter translation. Translation supplies only an unconnected spawn Position default; rotation/scale do not transform World particles or Trail history. Absolute World float precision, including small widths/motion far from the origin, remains limited; no rebase or Local fallback is performed.");
    }

    inline auto captureWorldRibbonEmitterPosition(const FTransform& transform, FVector3f& position,
        bool identityOnly = false) -> bool
    {
        const auto translation = transform.GetTranslation();
        if ((identityOnly && !transform.Equals(FTransform::Identity, 0.0)) || transform.ContainsNaN() ||
            !FMath::IsFinite(translation.X) || !FMath::IsFinite(translation.Y) || !FMath::IsFinite(translation.Z) ||
            FMath::Abs(translation.X) > MAX_flt || FMath::Abs(translation.Y) > MAX_flt ||
            FMath::Abs(translation.Z) > MAX_flt)
        {
            return false; // Check double-space range BEFORE float narrowing.
        }
        position = FVector3f(static_cast<float>(translation.X), static_cast<float>(translation.Y),
            static_cast<float>(translation.Z));
        return !position.ContainsNaN();
    }
}
