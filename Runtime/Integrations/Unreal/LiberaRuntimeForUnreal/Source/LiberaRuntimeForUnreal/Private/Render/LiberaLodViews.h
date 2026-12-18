// #146/#185 LOD per view (docs/design/quality-lod.md §3.4, §3.5). Each scope definition whose render configuration has
// drawLevels registers one token per entry: a primitive id no primitive uses, like the Render View tokens
// (LiberaRenderViewTokens.h). Before a view renders (game thread, SetupView) LiberaLodViews::Apply computes, per
// registered scope, the band of the view's distance to the scope owner (hysteresis per view) at the current quality
// tier and adds to FSceneView::HiddenPrimitives the token of every entry not drawn at that band. Proxies and GPU passes
// whose placement carries such a token then skip the view, as they skip a Render View they do not draw.
#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "liberafx/LbDrawLevels.h"
#include "LiberaDrawPlacement.h"

#include <memory>

class FSceneView;
struct FLiberaGpuLodFades;
class UWorld;
class UObject;

namespace LiberaLodViews
{
struct FScope
{
    // The scope owner (a ULiberaSpawnableComponent): its anchor is every instance's origin (LiberaDrawPlacement::OwnerFrame).
    TWeakObjectPtr<const UObject> Owner;
    // #262: a Spawnable instance's scope measures from its Instance Matrix position (null: the owner's anchor).
    TSharedPtr<const FLiberaInstanceAnchor> Anchor;
    // Owner units per metre (the component's coordinate basis).
    double UnitsPerMetre = 100;
    std::shared_ptr<const liberafx::levels::DrawLevels> Levels;
    TArray<FPrimitiveComponentId> Tokens; // by entry
    // The last frame some view drew each entry, and the last frame Apply decided for the scope (0 = never).
    TArray<uint64> DrawnFrame;
    // #236: Builds said no for the entry when it last decided; Apply hides it even where the band draws it until Builds
    // says yes again, so render data that was not built is never shown. (Not a frame number: an automation test runs
    // many updates inside one engine frame.)
    TArray<bool> Off;
    // #249 (quality-lod.md §8.2): an entry some draw's Render Graph reads LOD Fade for (it takes part in transition
    // windows; the others switch at once). Per entry (§8.2.8) the LOD Fade each view that drew it saw last (ViewFades,
    // forgotten after kLbForgetViewFrames rounds of views without it, LiberaDrawViews::Round), Built the groups of views the current render data
    // was built for (taken at the first build of an update, BuiltSerial = BeginBuild's serial), and per group a token (VariantTokens[entry * kLbMaxLodFadeVariants + group]): a view hides
    // every group's token but its own, so each view draws the render data built with its own LOD Fade.
    TArray<bool> Fades;
    struct FViewFade
    {
        uint64 View = 0;
        double Fade[3]{1, 1, 0};
        uint64 Serial = 0;
    };
    TArray<TArray<FViewFade>> ViewFades;
    TArray<liberafx::levels::LodFadeVariants> Built;
    TArray<uint64> BuiltSerial;
    TArray<FPrimitiveComponentId> VariantTokens;
    uint64 AppliedFrame = 0;
    uint64 Key = 0;
};

/// A scope's registration (game thread): null when the levels limit nothing. Kept alive by the definition; the
/// registry drops it once released.
TSharedPtr<FScope> Register(const UObject* owner, double unitsPerMetre, liberafx::levels::DrawLevels levels);
/// The token of an entry (invalid for kLbNoLevels or without a scope).
FPrimitiveComponentId Token(const TSharedPtr<FScope>& scope, int32 entry);
/// Whether some view drew the entry in the last two frames (true before any view decided, and for kLbNoLevels).
/// Engine objects that cannot be hidden per view (decals) draw when this holds.
bool DrawnAnywhere(const TSharedPtr<FScope>& scope, int32 entry);
/// #236 (quality-lod.md §8.1.5): whether a renderer with this entry builds its render data this frame (game thread,
/// before the views of the frame). False while it draws at no distance at the current tier, or no view's band drew it
/// in the last two frames; the entry is then hidden in every view this frame and comes back the frame after a view's
/// band includes it. True for kLbNoLevels, without a scope and before any view decided.
bool Builds(const TSharedPtr<FScope>& scope, int32 entry);
/// #249: marks an entry whose draw reads LOD Fade (game thread; called when the draw is set up each frame).
void MarkFades(const TSharedPtr<FScope>& scope, int32 entry);
/// #285: whether the view with this ViewKey drew the entry when it last rendered (true for kLbNoLevels, without a scope
/// and before that view decided). Game thread.
bool DrawnIn(const TSharedPtr<FScope>& scope, int32 entry, uint64 viewKey);
/// #249: the entry's LOD Fade for the render data being built: the view's inside LiberaDrawViews::FScopedView (#285), else the current variant's (FScopedVariant; variant 0
/// otherwise) from the views of the last frame (1, 1, 0, 0 when no window runs, for kLbNoLevels and without a scope).
/// Game thread.
void LodFade(const TSharedPtr<FScope>& scope, int32 entry, double out[4]);
/// #249 (§8.2.8): how many sets of render data the entry needs this frame: 1 while every view that draws it sees the
/// same LOD Fade (and for entries that do not fade); up to kLbMaxLodFadeVariants while views disagree. Game thread.
int32 FadeVariants(const TSharedPtr<FScope>& scope, int32 entry);
/// #249: the token of an entry's variant (invalid for kLbNoLevels or without a scope). Variant 0's is every
/// placement's FadeToken; a view hides the tokens of the variants it does not use.
FPrimitiveComponentId FadeToken(const TSharedPtr<FScope>& scope, int32 entry, int32 variant);
/// #249 (§8.2.8): the entry's LOD Fade per view for a GPU draw whose passes run per view.
void GpuFades(const TSharedPtr<FScope>& scope, int32 entry, FLiberaGpuLodFades& out);
/// #249: an owner starts building its render data (game thread, once per update, before any FadeVariants / LodFade /
/// GpuFades): the views drawn since its last build decide the groups of this build.
void BeginBuild();
/// #249: builds one variant's render data: LodFade gives that variant's value while it lives. Game thread.
struct FScopedVariant
{
    explicit FScopedVariant(int32 variant);
    ~FScopedVariant();
    int32 Previous;
};
/// #256: the variant being built (0 outside FScopedVariant). Game thread.
int32 CurrentVariant();
/// Hides from View the entries not drawn at its band (game thread, from SetupView).
void Apply(const UWorld* world, FSceneView& view);
/// #146/#185 editor preview: a fixed distance in metres every view uses instead of its own (negative = Auto, the view's
/// distance). Game thread.
void SetDistanceOverride(double metres);
double DistanceOverride();
/// The quality tier LOD uses: the game's (or the profile's default) tier, else the project's default tier baked into
/// the scope's drawLevels (projectDefault; High when the project keeps it).
uint32 CurrentTier(uint32 projectDefault = liberafx::levels::kLbDefaultQualityTier);
/// The band a scope has in a view key after the last Apply (tests); kLbNoPreviousBand when unknown.
int32 LastBand(const FScope& scope, uint64 viewKey);
/// The view key LOD uses for a view (its view state key, else one from the player and stereo index).
uint64 ViewKey(const FSceneView& view);
}
