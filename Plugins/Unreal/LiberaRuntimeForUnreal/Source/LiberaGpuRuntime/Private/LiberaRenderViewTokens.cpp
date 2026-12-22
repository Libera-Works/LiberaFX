// Per-view drawing (#128): view-name tokens and stereo facing (LiberaRenderViewTokens.h).
#include "Render/LiberaRenderViewTokens.h"

#include "HAL/IConsoleManager.h"
#include "PrimitiveSceneInfoData.h"
#include "SceneView.h"

#include "liberafx/engine/Renderer/LbRenderViews.h"

namespace
{
TAutoConsoleVariable<int32> CVarStereoFacing(TEXT("Libera.RenderViews.StereoFacing"), 0,
    TEXT("How camera-facing Libera draws face a stereo (VR) pair: 0 = the shared centre of both eyes (default; one ")
    TEXT("evaluation per pair, both eyes see the same card), 1 = each eye (only the passes Unreal runs per view)."),
    ECVF_Default);

TMap<FName, FPrimitiveComponentId>& Tokens()
{
    static TMap<FName, FPrimitiveComponentId> tokens;
    return tokens;
}

// A Render View matrix in host world (columns Right, Up, Forward, Position) from an inverse view matrix (Unreal
// view space: X right, Y up, Z forward) and its origin.
void ToRows(const FMatrix& inverseView, const FVector& origin, double out[16])
{
    const auto right = inverseView.GetUnitAxis(EAxis::X), up = inverseView.GetUnitAxis(EAxis::Y),
               forward = inverseView.GetUnitAxis(EAxis::Z);
    const double rows[16]{right.X, up.X, forward.X, origin.X, right.Y, up.Y, forward.Y, origin.Y,
        right.Z, up.Z, forward.Z, origin.Z, 0, 0, 0, 1};
    FMemory::Memcpy(out, rows, sizeof(rows));
}
}

FPrimitiveComponentId LiberaRenderViews::Token(FName View)
{
    check(IsInGameThread());
    if (View.IsNone()) View = FName(TEXT("Game"));
    if (const auto* found = Tokens().Find(View)) return *found;
    // A primitive id that no primitive uses: the same counter the engine allocates scene ids from.
    const FPrimitiveSceneInfoData allocation;
    return Tokens().Add(View, allocation.PrimitiveSceneId);
}

void LiberaRenderViews::ForEachToken(TFunctionRef<void(FName, FPrimitiveComponentId)> Visit)
{
    check(IsInGameThread());
    for (const auto& [name, token] : Tokens()) Visit(name, token);
}

int32 LiberaRenderViews::StereoFacing()
{
    return CVarStereoFacing.GetValueOnAnyThread() == 1 ? 1 : 0;
}

void LiberaRenderViews::FacingCamera(const FSceneView& View, FMatrix& InverseView, FVector& Origin)
{
    InverseView = View.ViewMatrices.GetViewToWorld();
    Origin = View.ViewMatrices.GetViewOrigin();
    if (View.StereoPass == EStereoscopicPass::eSSP_FULL || StereoFacing() == 1 || !View.Family) return;
    // The other eye of the pair: the first other stereo view of the family.
    const FSceneView* other = nullptr;
    for (const auto* candidate : View.Family->Views)
        if (candidate && candidate != &View && candidate->StereoPass != EStereoscopicPass::eSSP_FULL)
        {
            other = candidate;
            break;
        }
    if (!other) return;
    double left[16], right[16], centre[16];
    ToRows(InverseView, Origin, left);
    ToRows(other->ViewMatrices.GetViewToWorld(), other->ViewMatrices.GetViewOrigin(), right);
    if (liberafx::render_views::stereoCentre(left, right, centre) != liberafx::Result::Ok) return;
    const auto column = [&centre](int32 c) { return FVector(centre[c], centre[4 + c], centre[8 + c]); };
    Origin = column(3);
    InverseView = FMatrix(column(0), column(1), column(2), FVector::ZeroVector);
    InverseView.SetOrigin(Origin);
}
