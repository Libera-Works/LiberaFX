#pragma once

// #146/#185 quality and LOD of draws (docs/design/quality-lod.md §3, §4). A scope's render configuration may carry
// "drawLevels": per quality tier (five slots) a list of LOD bands (increasing distances in metres: band i covers
// [bands[i-1], bands[i]), band 0 starts at 0; beyond the last band is kLbBeyondBands), a hysteresis fraction, and a
// list of membership entries: per tier every distance (true), some bands (a list of band indices) or never (false).
// A draw names its entry with "levels" in its target payload (every renderer kind writes one, GPU bindings included).
// No drawLevels, or a draw without "levels", draws at every tier and distance.
//
// Quality and LOD select drawing only: the simulation never asks, so results within one level stay bit-identical.
// The band is decided per view (each camera draws with its own band); ViewBandTracker keeps the hysteresis state per
// (instance, view).
//
// JSON (written by the compiler, format version unchanged):
//   "drawLevels": { "hysteresis": 0.1, "tiers": [[10, 30], [], [], [], []],
//                   "entries": [ [false, false, [0], true, true] ] }
//   a renderer's "target": { ..., "levels": 0 }
// #391 (target-renderers.md §12): "offAt": [1, 0, 4] beside "entries", only when one is not 0: the Feature Levels that each entry
// is off at (bit l - 1 = level l). The readers of a scope get the level of the renderer in use and leave the draws of such an entry
// out, so an engine prepares nothing for them.

#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::json { class Value; }

namespace liberafx::levels {

inline constexpr std::uint32_t kLbQualityTierCount = 5;
// #146: the tier used when neither the game nor the project names one (High).
inline constexpr std::uint32_t kLbDefaultQualityTier = 2;
// A validation limit against corrupt data, not a design limit (bands are stored in a 64-bit mask per tier).
inline constexpr std::size_t kLbMaxLodBands = 64;
inline constexpr std::size_t kLbMaxLevelEntries = 4096;
// A draw without an entry: draws at every tier and distance.
inline constexpr std::int32_t kLbNoLevels = -1;
inline constexpr double kLbMaxLodHysteresis = 0.5, kLbDefaultLodHysteresis = 0.1, kLbMaxLodDistance = 1e9;
// The band of a distance beyond the last band (and of every distance when a tier has no bands).
inline constexpr std::int32_t kLbBeyondBands = -1;
// "No band yet": a view's first band is taken without hysteresis.
inline constexpr std::int32_t kLbNoPreviousBand = -2;
// A view the tracker has not been asked about for this many frames is forgotten.
inline constexpr std::uint64_t kLbForgetViewFrames = 60;
// #249 (quality-lod.md §8.2): the LOD transition window in seconds (0 = instant switch).
inline constexpr double kLbDefaultLodTransition = 0.5, kLbMaxLodTransition = 10;
// A view state's elapsed time when no window is running (any window has ended).
inline constexpr double kLbNoLodTransition = 1e30;

// One draw's membership at one tier.
struct TierMembership final {
    bool all = true;         // draws at every distance
    std::uint64_t bands = 0; // otherwise: bit i = draws in band i
};

struct Membership final {
    std::array<TierMembership, kLbQualityTierCount> tiers{};
    std::uint8_t offAt = 0;   // #391 bit l - 1: off at Feature Level l
    bool leftOut = false; // off at the Feature Level that was read for; its tiers are then never
};

struct DrawLevels final {
    bool present = false; // false: everything draws everywhere
    double hysteresis = kLbDefaultLodHysteresis;
    double transition = kLbDefaultLodTransition; // #249: the window in seconds
    // The project's default tier (0..4, "defaultTier"): the tier engines use while the game provides none (High = 2
    // when the project keeps the built-in default).
    std::uint32_t defaultTier = kLbDefaultQualityTier;
    std::array<std::vector<double>, kLbQualityTierCount> bands;
    std::vector<Membership> entries;
};

// #391 a renderer whose Feature Level is not known (or a reader that wants the whole scope): nothing is left out.
inline constexpr std::uint32_t kLbNoFeatureLevel = 0, kLbMaxFeatureLevel = 3;
// Whether a mask of Feature Levels has this one.
constexpr auto offAt(std::uint32_t mask, std::uint32_t featureLevel) noexcept -> bool
{
    return featureLevel != kLbNoFeatureLevel && featureLevel <= kLbMaxFeatureLevel && (mask >> (featureLevel - 1) & 1u) != 0;
}

// Reads the "drawLevels" member (null = not present) for a renderer of this Feature Level. InvalidBinary with a message on
// malformed or out-of-range data.
LIBERA_RUNTIME_CORE_API auto parse(const json::Value& value, DrawLevels& out, std::string& message,
    std::uint32_t featureLevel = kLbNoFeatureLevel) -> Result;

// #391 whether the draws with this entry are off at the Feature Level the scope was read for.
LIBERA_RUNTIME_CORE_API auto leftOut(const DrawLevels& levels, std::int32_t entry) noexcept -> bool;

// The band of a distance (kLbBeyondBands past the last). With a previous band (not kLbNoPreviousBand), the band only
// changes once the distance has passed the border by the hysteresis fraction: farther at border × (1 + h), nearer at
// border × (1 − h). A non-finite or negative distance counts as 0.
LIBERA_RUNTIME_CORE_API auto bandFor(const double* bands, std::size_t count, double distance, std::int32_t previous,
    double hysteresis) noexcept -> std::int32_t;

// Whether a draw with this entry (kLbNoLevels or out of range = none) draws at this tier and band (tier past 4 reads
// as 4).
LIBERA_RUNTIME_CORE_API auto enabled(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier,
    std::int32_t band) noexcept -> bool;

// True when the draw is limited at this tier (not every distance): only those need a band per view. A draw never
// drawn at the tier is limited too (enabled is false at every band).
LIBERA_RUNTIME_CORE_API auto limited(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier) noexcept -> bool;

// #249 (quality-lod.md §8.2): one (instance, view)'s band and its LOD transition window. band and fromBand are equal
// and elapsed is kLbNoLodTransition while no window runs. elapsed counts seconds since the band last changed.
struct LodViewState final {
    std::int32_t band = kLbNoPreviousBand;
    std::int32_t fromBand = kLbNoPreviousBand;
    double elapsed = kLbNoLodTransition;
};

// Steps a view's state by deltaSeconds: the band with hysteresis (bandFor); a band change starts a window of window
// seconds from the band it left, and a change back to that band inside the window reverses it from where it is (the new
// window starts at window − elapsed). The first step of a new state (band kLbNoPreviousBand) starts no window.
LIBERA_RUNTIME_CORE_API auto stepView(LodViewState& state, const double* bands, std::size_t count, double distance,
    double hysteresis, double deltaSeconds, double window) noexcept -> std::int32_t;

// What one draw does in a view this frame (quality-lod.md §8.2.1): drawn (on in the current band, or going out inside
// the window), fade (1 = fully shown; rises 0→1 coming in, falls 1→0 going out), progress 0..1 through the window (1
// outside one) and direction (+1 coming in, −1 going out, 0 not switching).
struct LodTransition final {
    bool drawn = true;
    double fade = 1, progress = 1, direction = 0;
};
LIBERA_RUNTIME_CORE_API auto transition(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier,
    const LodViewState& state, double window) noexcept -> LodTransition;

// The per-view hysteresis state of one owner (component / node). Keys are engine-chosen: an instance key (scope
// instance) and a view key (camera / scene view). Not thread safe: one tracker per thread that asks.
class LIBERA_RUNTIME_CORE_API ViewBandTracker final {
public:
    // The band of (instance, view) this frame; the first ask for a pair takes the band without hysteresis.
    // #249: seconds is the engine's clock (only differences are used) and window the scope's transition: a band change
    // starts a window (stepView). Asking again at the same seconds re-decides the band without letting time pass.
    auto band(std::uint64_t instance, std::uint64_t view, const std::vector<double>& bands, double distance,
        double hysteresis, std::uint64_t frame, double seconds = 0, double window = 0) -> std::int32_t;
    // #249: the state last decided for (instance, view) (a default state when unknown).
    auto state(std::uint64_t instance, std::uint64_t view) const noexcept -> LodViewState;
    // The band last decided for (instance, view), or kLbNoPreviousBand.
    auto lastBand(std::uint64_t instance, std::uint64_t view) const noexcept -> std::int32_t;
    // Forgets pairs not asked about for kLbForgetViewFrames frames (call once per frame).
    void endFrame(std::uint64_t frame);
    void forgetInstance(std::uint64_t instance);
    void clear() noexcept { entries_.clear(); }
    auto size() const noexcept -> std::size_t { return entries_.size(); }

private:
    struct Entry final {
        LodViewState view;
        std::uint32_t tierBands = 0; // band count when decided: a changed table restarts without hysteresis
        std::uint64_t lastFrame = 0;
        double seconds = 0;
    };
    struct KeyHash final {
        auto operator()(const std::pair<std::uint64_t, std::uint64_t>& key) const noexcept -> std::size_t
        {
            return static_cast<std::size_t>(key.first * 1099511628211ull ^ key.second);
        }
    };
    std::unordered_map<std::pair<std::uint64_t, std::uint64_t>, Entry, KeyHash> entries_;
};

// #249 (quality-lod.md §8.2.8) per-view LOD Fade: the views that draw one draw in a frame, grouped by the LOD Fade they
// see. One group (the normal case: no window runs, or every view sees the same) = one set of render data shared by
// every view; each further group costs one more evaluation and set of render data, drawn only in its views. At most
// kLbMaxLodFadeVariants groups: a further value joins the group with the nearest fade. Variant 0 is the first view's.
inline constexpr std::size_t kLbMaxLodFadeVariants = 4;
class LIBERA_RUNTIME_CORE_API LodFadeVariants final {
public:
    void clear() noexcept { count_ = 0; views_.clear(); }
    // A view that draws the draw, with the LOD Fade it sees (fade, progress, direction). Returns its variant.
    auto add(std::uint64_t view, const double fade[3]) -> std::uint32_t;
    auto count() const noexcept -> std::uint32_t { return count_; }
    // The LOD Fade of a variant (fade, progress, direction, 0); (1, 1, 0, 0) out of range.
    void value(std::uint32_t variant, double out[4]) const noexcept;
    // The variant a view was put in; 0 for a view not added.
    auto variantOf(std::uint64_t view) const noexcept -> std::uint32_t;
    // The views added, with their variants (in the order added).
    auto views() const noexcept -> const std::vector<std::pair<std::uint64_t, std::uint32_t>>& { return views_; }

private:
    double values_[kLbMaxLodFadeVariants][3] = {};
    std::uint32_t count_ = 0;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> views_;
};

} // namespace liberafx::levels
