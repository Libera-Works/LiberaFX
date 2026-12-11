// Per-view drawing (#128, docs/design/camera-views.md "Drawing per view"). Every package scope names the Render View
// it draws into ("renderView", Game by default). Unreal filters views with one token per view name: a primitive id
// that no primitive uses. Before a view renders (game thread, SetupView), the Libera view extension adds to
// FSceneView::HiddenPrimitives the token of every view name the view does not draw. Libera's scene proxies, GPU
// passes and post process then skip a view whose HiddenPrimitives holds their scope's token (render thread, a set
// lookup). The rules (which camera draws which names) are liberafx::render_views (LbRenderViews.h).
#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"

class FSceneView;

namespace LiberaRenderViews
{
/// The token of a view name (game thread; allocated on first use and kept for the process). Empty or None = Game.
LIBERAGPURUNTIME_API FPrimitiveComponentId Token(FName View);
/// Every view name that has a token, with it (game thread).
LIBERAGPURUNTIME_API void ForEachToken(TFunctionRef<void(FName, FPrimitiveComponentId)> Visit);
/// Whether View draws the scope whose token is Token. An invalid token always draws.
inline bool Draws(const FSceneView& View, FPrimitiveComponentId Token);

/// How camera-facing parts face the two eyes of a stereo pair (#128 VR, docs: "Stereo"). 0 = the shared centre of the
/// pair (default), 1 = each eye. Console variable Libera.RenderViews.StereoFacing.
LIBERAGPURUNTIME_API int32 StereoFacing();
/// The camera-to-world matrix and origin a stereo view's Render View uses: the view's own under StereoFacing 1 or for
/// a mono view, else the centre of the view's pair (liberafx::render_views::stereoCentre).
LIBERAGPURUNTIME_API void FacingCamera(const FSceneView& View, FMatrix& InverseView, FVector& Origin);
}

#include "SceneView.h"

inline bool LiberaRenderViews::Draws(const FSceneView& View, FPrimitiveComponentId Token)
{
    return !Token.IsValid() || !View.HiddenPrimitives.Contains(Token);
}
