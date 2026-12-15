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

#include "liberafx/LbRuntimeResult.h"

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

// One draw's membership at one tier.
struct TierMembership final {
    bool all = true;         // draws at every distance
    std::uint64_t bands = 0; // otherwise: bit i = draws in band i
};

struct Membership final {
    std::array<TierMembership, kLbQualityTierCount> tiers{};
};

struct DrawLevels final {
    bool present = false; // false: everything draws everywhere
    double hysteresis = kLbDefaultLodHysteresis;
    // The project's default tier (0..4, "defaultTier"): the tier engines use while the game provides none (High = 2
    // when the project keeps the built-in default).
    std::uint32_t defaultTier = kLbDefaultQualityTier;
    std::array<std::vector<double>, kLbQualityTierCount> bands;
    std::vector<Membership> entries;
};

// Reads the "drawLevels" member (null = not present). InvalidBinary with a message on malformed or out-of-range data.
LIBERA_RUNTIME_CORE_API auto parse(const json::Value& value, DrawLevels& out, std::string& message) -> Result;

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

// The per-view hysteresis state of one owner (component / node). Keys are engine-chosen: an instance key (scope
// instance) and a view key (camera / scene view). Not thread safe: one tracker per thread that asks.
class LIBERA_RUNTIME_CORE_API ViewBandTracker final {
public:
    // The band of (instance, view) this frame; the first ask for a pair takes the band without hysteresis.
    auto band(std::uint64_t instance, std::uint64_t view, const std::vector<double>& bands, double distance,
        double hysteresis, std::uint64_t frame) -> std::int32_t;
    // The band last decided for (instance, view), or kLbNoPreviousBand.
    auto lastBand(std::uint64_t instance, std::uint64_t view) const noexcept -> std::int32_t;
    // Forgets pairs not asked about for kLbForgetViewFrames frames (call once per frame).
    void endFrame(std::uint64_t frame);
    void forgetInstance(std::uint64_t instance);
    void clear() noexcept { entries_.clear(); }
    auto size() const noexcept -> std::size_t { return entries_.size(); }

private:
    struct Entry final {
        std::int32_t band = kLbNoPreviousBand;
        std::uint32_t tierBands = 0; // band count when decided: a changed table restarts without hysteresis
        std::uint64_t lastFrame = 0;
    };
    struct KeyHash final {
        auto operator()(const std::pair<std::uint64_t, std::uint64_t>& key) const noexcept -> std::size_t
        {
            return static_cast<std::size_t>(key.first * 1099511628211ull ^ key.second);
        }
    };
    std::unordered_map<std::pair<std::uint64_t, std::uint64_t>, Entry, KeyHash> entries_;
};

} // namespace liberafx::levels
