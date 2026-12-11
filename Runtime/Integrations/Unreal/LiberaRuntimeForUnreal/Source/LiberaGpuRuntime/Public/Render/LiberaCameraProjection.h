// Camera projections for the Libera runtime (#124, docs/design/camera-views.md). A host projection is four
// doubles in Unreal units: X mode (0 perspective / 1 orthographic), Y the vertical field of view in radians or the
// orthographic view height, Z aspect = width / height, W the near plane distance. liberafx::renderProjectionFromHost
// turns it into effect space (metres) for the Render Graph; libera_spawnable_host_post_process_entries takes it as is.
#pragma once

#include "CoreMinimal.h"

/// What a view reads without a camera: 90 degrees, square, 10 cm near (the Core's kLbDefaultRenderProjection in cm).
inline FVector4d LiberaDefaultHostProjection()
{
    return FVector4d(0, UE_DOUBLE_HALF_PI, 1, 10);
}

/// An Unreal camera's projection. Unreal field of view is horizontal (the default Maintain X-Axis FOV constraint);
/// the Libera projection is vertical. OrthoWidth spans the view width.
inline FVector4d LiberaHostProjection(bool bOrthographic, double HorizontalFovDegrees, double OrthoWidth, double Aspect,
    double NearPlane)
{
    const auto aspect = FMath::IsFinite(Aspect) && Aspect > 0 ? Aspect : 1.0;
    const auto nearPlane = FMath::IsFinite(NearPlane) && NearPlane >= 0 ? NearPlane : 0.0;
    if (bOrthographic)
    {
        const auto height = OrthoWidth / aspect;
        return FMath::IsFinite(height) && height > 0 ? FVector4d(1, height, aspect, nearPlane) : LiberaDefaultHostProjection();
    }
    const auto horizontal = FMath::DegreesToRadians(HorizontalFovDegrees);
    const auto vertical = 2.0 * FMath::Atan(FMath::Tan(horizontal * 0.5) / aspect);
    return FMath::IsFinite(vertical) && vertical > 0 && vertical < UE_DOUBLE_PI
        ? FVector4d(0, vertical, aspect, nearPlane) : LiberaDefaultHostProjection();
}

/// A scene view's projection matrix (Unreal reversed-Z): perspective M[1][1] = 1 / tan(fovY / 2); orthographic
/// M[1][1] = 2 / height (M[3][3] = 1). Aspect = M[1][1] / M[0][0] in both.
inline FVector4d LiberaHostProjection(const FMatrix& Projection, double NearPlane)
{
    const auto y = Projection.M[1][1], x = Projection.M[0][0];
    if (!(y > 0) || !(x > 0)) return LiberaDefaultHostProjection();
    const auto aspect = y / x;
    const auto nearPlane = FMath::IsFinite(NearPlane) && NearPlane >= 0 ? NearPlane : 0.0;
    return Projection.M[3][3] >= 0.5 ? FVector4d(1, 2.0 / y, aspect, nearPlane)
        : FVector4d(0, 2.0 * FMath::Atan(1.0 / y), aspect, nearPlane);
}

inline bool LiberaIsOrthographic(const FVector4d& HostProjection)
{
    return HostProjection.X == 1;
}
