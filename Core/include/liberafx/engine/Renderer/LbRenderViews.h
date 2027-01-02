#pragma once

// Per-view drawing (#128, docs/design/camera-views.md "Drawing per view"). The simulation runs once; the engines draw
// it per view. Every package scope names the Render View it draws into ("renderView", absent = Game). A host camera
// carries the list of view names it draws (engine glue: a camera tag / component / metadata). These helpers hold the
// rules the three engines share.
//
// Rules (decided 2026-12-11):
// - A camera without a view list draws Game only. A camera with a list draws exactly the views it names ("Game" may be
//   one of them). So a minimap camera tagged "Minimap" draws no Game effects, and an untagged player camera draws only
//   Game scopes.
// - A scope whose Render View no camera draws is not drawn anywhere; the engine logs it once per name.
// - VR / stereo: both eyes are views. Facing uses the shared centre of the pair by default (one evaluation per pair,
//   both eyes see the same card, so the stereo depth of a sprite stays consistent); per-eye facing is an engine option.

#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Math/LbSharedName.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::render_views {

inline constexpr std::string_view kLbGame = "Game";
inline constexpr std::size_t kLbMaximumNameLength = 32;

// 1 to 32 ASCII letters, digits or '_'.
LIBERA_RUNTIME_CORE_API bool validName(std::string_view name) noexcept;

// The Render View a scope draws into: empty reads Game.
inline std::string_view effective(std::string_view scopeView) noexcept { return scopeView.empty() ? kLbGame : scopeView; }

// #580: the Render View of a scope in one play of its effect. The view that the game chose for the play (empty: none) takes the
// place of Game; a scope whose author named another view keeps it. An engine checks the name that comes out (validName).
inline std::string_view ofPlay(std::string_view scopeView, std::string_view playView) noexcept
{
    return effective(scopeView) == kLbGame ? effective(playView) : scopeView;
}

// Whether a camera whose view list is cameraViews draws a scope that names scopeView (empty = Game). cameraViews holds
// names separated by ',', ';' or white space; an empty list (or one with no valid name) means Game only. Invalid
// tokens are ignored. Names compare case-sensitively.
LIBERA_RUNTIME_CORE_API bool cameraDraws(std::string_view scopeView, std::string_view cameraViews) noexcept;

// #593: the same rule with the numbers of shared names (LbSharedName.h), for the frames.
// The Render View of a scope: empty reads Game. "No name" when the name is refused: no camera draws the scope.
inline auto scopeName(std::string_view scopeView) noexcept -> NameId { return sharedName(effective(scopeView)); }
// The valid names of a camera's view list. A refused name stays in it as "no name", so a camera that names only such a view does
// not draw Game, as one without a name does.
LIBERA_RUNTIME_CORE_API std::vector<NameId> cameraNames(std::string_view cameraViews);
inline bool cameraDraws(NameId scope, SharedNames camera) noexcept
{
    if (camera.count == 0) return scope == NameId{kLbGame};
    for (auto i = std::size_t{}; scope && i < camera.count; ++i)
        if (camera.data[i] == scope) return true;
    return false;
}

// How camera-facing parts face a stereo pair's two eye views.
enum class StereoFacing : std::uint8_t {
    // Both eyes use the centre view (stereoCentre): one Render Graph evaluation per pair. Default.
    Centre = 0,
    // Each eye uses its own view: one evaluation per eye.
    Eye = 1,
};

// The shared centre of a stereo pair. Matrices are Render View matrices (row-major, column vectors; columns Right, Up,
// Forward, Position). Position is the average; Forward the normalized sum of both forwards; Up and Right the averages
// made orthonormal against it (Gram-Schmidt, so the handedness of the inputs is kept). InvalidArgument for null
// pointers or a degenerate pair (opposite forwards), NonFinite for non-finite input.
LIBERA_RUNTIME_CORE_API Result stereoCentre(const double left[16], const double right[16], double out[16]) noexcept;

// Whether two views evaluate alike: every matrix lane and projection lane within tolerance (absolute). Engines
// evaluate a view-dependent Render Graph once for views that coincide (a camera drawn twice, a stereo pair under
// Centre facing).
LIBERA_RUNTIME_CORE_API bool sameView(const double a[16], const double aProjection[4], const double b[16],
    const double bProjection[4], double tolerance) noexcept;

} // namespace liberafx::render_views
