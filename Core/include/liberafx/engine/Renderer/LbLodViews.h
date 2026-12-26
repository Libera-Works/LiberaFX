#pragma once

// #571 (docs/design/culling-in-core.md "LOD", quality-lod.md §3.4, §8.2): which draws of an effect a view draws now. One answer for
// every engine: the plugin says who looks from how far away, and draws what it is told; the bands, their hysteresis, the LOD
// transition window and the frames that count as "just now" are here and nowhere else.
//
// A view looks at an instance (look) once a frame, before anything asks. An instance is what is measured from one place: an effect's
// scope, or one draw in an engine that gives every draw its own place. The rules for one table and one state are in LbDrawLevels.h.
// Not thread safe: the engine asks from one thread, or locks.

#include "liberafx/engine/Renderer/LbDrawLevels.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace liberafx::levels {

// A view counts as looking now when it looked in this frame or in the two before it: engines build a frame before its views ask.
inline constexpr std::uint64_t kLbLodRecentFrames = 2;

// One draw of one instance as the engine knows it in this frame.
struct LodDraw final {
    std::uint64_t instance = 0;
    const DrawLevels* levels = nullptr;       // null: draws everywhere
    std::int32_t entry = kLbNoLevels;
    std::uint32_t tier = kLbDefaultQualityTier;
    std::uint32_t featureLevel = kLbNoFeatureLevel; // of the renderer that draws now: it can change while an effect plays
    bool fades = false;                       // its material reads LOD Fade: it draws through a transition window, the others switch at once
};

// What a draw's tier and Feature Level say before anybody asks for a distance.
enum class LodReach : std::uint8_t { Always, ByDistance, Never };
LIBERA_RUNTIME_CORE_API auto reach(const LodDraw& draw) noexcept -> LodReach;

class LIBERA_RUNTIME_CORE_API LodViews final {
public:
    // Where a view is this frame, in the engine's units. seconds is the engine's real clock: only differences count.
    struct Look final {
        double distance = 0, unitsPerMetre = 1;
        std::uint64_t frame = 0;
        double seconds = 0;
        // The band that was decided first in a frame stays for that frame, also when the camera moves within it: for an engine that
        // builds a draw for the views and asks again when each of them renders.
        bool oncePerFrame = false;
    };
    // The band and window of (instance, view) for this frame. levels as in LodDraw; another table of bands begins without hysteresis.
    auto look(std::uint64_t instance, const DrawLevels& levels, std::uint32_t tier, std::uint64_t view, const Look& at) -> std::int32_t;

    // What the draw does in the view, as of its last look. A view that never looked draws it, unless no distance does.
    auto sees(const LodDraw& draw, std::uint64_t view) const noexcept -> LodTransition;
    // Whether some view draws it now (kLbLodRecentFrames). True until any view has looked at the instance, and
    // while a view has yet to decide again (decideAgain): what it draws then has to be there.
    auto seen(const LodDraw& draw, std::uint64_t frame) const noexcept -> bool;
    // The views that draw it, grouped by the LOD Fade they see (quality-lod.md §8.2.8), of the looks since the frame `since`.
    auto groups(const LodDraw& draw, std::uint64_t since) const -> LodFadeVariants;

    // The editor's preview: a distance in metres that every view uses instead of its own (negative or not finite: its own).
    void setPreviewDistance(double metres) noexcept;
    auto previewDistance() const noexcept -> double { return preview_; }
    // Views decide again, also within a frame that has its bands.
    void decideAgain() noexcept { ++generation_; }

    auto state(std::uint64_t instance, std::uint64_t view) const noexcept -> LodViewState;
    // Forgets views that did not look for kLbForgetViewFrames frames, once a frame.
    void endFrame(std::uint64_t frame);
    void forget(std::uint64_t instance) { instances_.erase(instance); }
    void clear() noexcept { instances_.clear(); }
    auto size() const noexcept -> std::size_t;

private:
    struct View final {
        std::uint64_t key = 0, frame = 0;
        LodViewState state;
        double seconds = 0;
        std::uint32_t table = 0, generation = 0;
    };
    auto find(std::uint64_t instance, std::uint64_t view) const noexcept -> const View*;

    std::unordered_map<std::uint64_t, std::vector<View>> instances_;
    std::uint64_t endedFrame_ = ~0ull;
    double preview_ = -1;
    std::uint32_t generation_ = 0;
};

} // namespace liberafx::levels
