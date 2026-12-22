// #285 (docs/design/render-graph-compute.md §6, camera-views.md "Per-view evaluation"): render data per view. GPU Scene
// instance data belongs to a primitive, so a draw that depends on the view (facing, Camera Wrap, projection, a View
// Depth / Distance sort) has one primitive per view while more than one view draws it, each built with its view's
// camera. The proxies of such a set carry the set's view keys and their own index (FLiberaViewFilter): a view draws the
// one built for it, and a view the set does not know yet (it appeared after the last build, or the effect is paused)
// draws the first. One view, or a draw that does not depend on the view, has one primitive without a filter, as before.
#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "LiberaDrawPlacement.h"

class FSceneView;
class UWorld;
class ULiberaSpawnableComponent;

namespace LiberaLodViews { struct FScope; }

namespace LiberaDrawViews
{
// A view that rendered recently, with the camera the next build uses.
struct FView
{
    uint64 Key = 0;    // LiberaDrawViews::Key: one per stereo pair unless each eye faces itself
    uint64 LodKey = 0; // LiberaLodViews::ViewKey
    FVector Location = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    FVector4d Projection = FVector4d(0, UE_DOUBLE_HALF_PI, 1, 10); // LiberaCameraProjection.h
};

/// More views than this of one draw share the first view's render data (logged once).
inline constexpr int32 kLbMaxViews = 16;

/// The key that tells a view's render data from another's (any thread). Both eyes of a stereo pair share one, as they
/// share one facing (LiberaRenderViews::FacingCamera), unless Libera.RenderViews.StereoFacing is 1.
uint64 Key(const FSceneView& view);
/// Notes a view about to render (game thread, SetupView, after the Render View tokens were applied).
void Note(const UWorld* world, const FSceneView& view);
/// An owner starts building its render data (game thread, with LiberaLodViews::BeginBuild).
void BeginBuild();
/// Counts the rounds of views (builds followed by views), which age views and LOD Fades: not engine frames, an
/// automation test renders many times inside one.
uint64 Round();
/// The views that draw a scope (its Render View token) and, with LOD, the entry at their band; with their cameras as of
/// now. Empty when one view or none does: the draw then builds once, for the scope's camera. In a stable order.
TArray<FView> Of(const ULiberaSpawnableComponent& owner, FPrimitiveComponentId renderView,
    const TSharedPtr<LiberaLodViews::FScope>& lod, int32 lodEntry);

/// A decal is one component for every view (docs/site/decal-renderer.md): one whose Render Graph reads the camera follows
/// one of them. Warns once per run, naming the effect's actor, when more than one view drew such a decal in the last round.
void WarnDecal(const ULiberaSpawnableComponent& owner, FPrimitiveComponentId renderView,
    const TSharedPtr<LiberaLodViews::FScope>& lod, int32 lodEntry);

/// How often WarnDecal has warned in this process: 0 or 1 (tests).
int32 DecalWarnings();

/// Builds one view's render data while it lives (game thread): the scope camera (LiberaReadRenderCamera) and the LOD Fade
/// are the view's, and new primitives take its filter. An empty set changes nothing.
struct FScopedView
{
    FScopedView(const TArray<FView>& views, int32 index);
    ~FScopedView();
    const FView* PreviousView;
    FLiberaViewFilter PreviousFilter;
};
/// The view being built (null outside FScopedView) and its filter.
const FView* Current();
const FLiberaViewFilter& Filter();
}
