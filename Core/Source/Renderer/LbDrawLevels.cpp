#include "liberafx/engine/Renderer/LbDrawLevels.h"

#include "liberafx/engine/Package/LbJson.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::levels {

namespace detail {

auto bandsHash(const std::vector<double>& bands) noexcept -> std::uint32_t
{
    auto hash = 2166136261u;
    for (const auto band : bands)
    {
        auto bits = std::uint64_t{};
        std::memcpy(&bits, &band, sizeof bits);
        for (auto byte = 0; byte < 8; ++byte) hash = (hash ^ static_cast<std::uint32_t>((bits >> (byte * 8)) & 0xff)) * 16777619u;
    }
    return hash ^ static_cast<std::uint32_t>(bands.size());
}

} // namespace detail

auto parse(const json::Value& value, DrawLevels& out, std::string& message, std::uint32_t featureLevel) -> Result
{
    out = {};
    if (value.isNull()) return Result::Ok;
    const auto fail = [&message](std::string what) {
        message = "drawLevels: " + std::move(what);
        return Result::InvalidBinary;
    };
    if (!value.isObject()) return fail("expected an object");
    auto result = DrawLevels{};
    result.present = true;
    if (value.has("hysteresis"))
    {
        const auto& hysteresis = value["hysteresis"];
        if (!hysteresis.isNumber() || !std::isfinite(hysteresis.number()) || hysteresis.number() < 0 ||
            hysteresis.number() > kLbMaxLodHysteresis)
            return fail("hysteresis must be 0..0.5");
        result.hysteresis = hysteresis.number();
    }
    if (value.has("transition"))
    {
        const auto& transition = value["transition"];
        if (!transition.isNumber() || !std::isfinite(transition.number()) || transition.number() < 0 ||
            transition.number() > kLbMaxLodTransition)
            return fail("transition must be 0..10 seconds");
        result.transition = transition.number();
    }
    if (value.has("defaultTier"))
    {
        const auto& tier = value["defaultTier"];
        if (!tier.isNumber() || tier.number() != std::floor(tier.number()) || tier.number() < 0 ||
            tier.number() >= kLbQualityTierCount)
            return fail("defaultTier must be 0..4");
        result.defaultTier = static_cast<std::uint32_t>(tier.number());
    }
    const auto& tiers = value["tiers"];
    if (!tiers.isNull())
    {
        if (!tiers.isArray() || tiers.size() != kLbQualityTierCount) return fail("tiers must list 5 band lists");
        for (auto tier = 0u; tier < kLbQualityTierCount; ++tier)
        {
            const auto& list = tiers.at(tier);
            if (!list.isArray() || list.size() > kLbMaxLodBands) return fail("a tier has at most 64 LOD bands");
            auto previous = 0.0;
            for (const auto& band : list.items())
            {
                if (!band.isNumber() || !std::isfinite(band.number()) || band.number() <= previous ||
                    band.number() > kLbMaxLodDistance)
                    return fail("LOD band distances must be finite, above 0 and increasing");
                previous = band.number();
                result.bands[tier].push_back(previous);
            }
        }
    }
    const auto& entries = value["entries"];
    if (!entries.isNull() && (!entries.isArray() || entries.size() > kLbMaxLevelEntries))
        return fail("at most 4096 entries");
    for (const auto& tiersOfEntry : entries.items())
    {
        if (!tiersOfEntry.isArray() || tiersOfEntry.size() != kLbQualityTierCount) return fail("an entry lists 5 tiers");
        auto membership = Membership{};
        for (auto tier = 0u; tier < kLbQualityTierCount; ++tier)
        {
            const auto& entry = tiersOfEntry.at(tier);
            auto& slot = membership.tiers[tier];
            if (entry.isBool()) { slot.all = entry.boolean(); slot.bands = 0; continue; }
            if (!entry.isArray()) return fail("a tier entry is true, false or a band list");
            slot.all = false;
            for (const auto& band : entry.items())
            {
                if (!band.isNumber() || std::floor(band.number()) != band.number() || band.number() < 0 ||
                    band.number() >= static_cast<double>(result.bands[tier].size()))
                    return fail("an entry names a band its tier does not have");
                slot.bands |= std::uint64_t{1} << static_cast<unsigned>(band.number());
            }
        }
        result.entries.push_back(membership);
    }
    const auto& masks = value["offAt"];
    if (!masks.isNull())
    {
        if (!masks.isArray() || masks.size() != result.entries.size()) return fail("offAt must have a value for each entry");
        for (auto index = 0u; index < masks.size(); ++index)
        {
            const auto mask = masks.at(index).integer(-1);
            if (mask < 0 || mask >= 1 << kLbMaxFeatureLevel) return fail("offAt must be 0..7");
            auto& entry = result.entries[index];
            entry.offAt = static_cast<std::uint8_t>(mask);
            if (!offAt(entry.offAt, featureLevel)) continue;
            entry.leftOut = true;
            entry.tiers.fill({false, 0});
        }
    }
    out = std::move(result);
    return Result::Ok;
}

auto bandFor(const double* bands, std::size_t count, double distance, std::int32_t previous, double hysteresis) noexcept
    -> std::int32_t
{
    if (!bands || count == 0) return kLbBeyondBands;
    if (!std::isfinite(distance) || distance < 0) distance = 0;
    hysteresis = std::isfinite(hysteresis) ? std::clamp(hysteresis, 0.0, kLbMaxLodHysteresis) : 0.0;
    const auto raw = [&] {
        for (auto index = std::size_t{}; index < count; ++index)
            if (distance < bands[index]) return static_cast<std::int32_t>(index);
        return kLbBeyondBands;
    }();
    const auto valid = previous == kLbBeyondBands || (previous >= 0 && static_cast<std::size_t>(previous) < count);
    if (!valid || raw == previous) return raw;
    const auto rank = [count](std::int32_t band) {
        return band == kLbBeyondBands ? static_cast<std::int64_t>(count) : static_cast<std::int64_t>(band);
    };
    if (rank(raw) > rank(previous))
    {
        // Farther: past the previous band's far border by the hysteresis.
        const auto border = bands[static_cast<std::size_t>(previous)];
        return distance >= border * (1 + hysteresis) ? raw : previous;
    }
    // Nearer: below the previous band's near border by the hysteresis.
    const auto near = previous == kLbBeyondBands ? bands[count - 1] : bands[static_cast<std::size_t>(previous) - 1];
    return distance < near * (1 - hysteresis) ? raw : previous;
}

auto enabled(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier, std::int32_t band) noexcept -> bool
{
    if (entry < 0 || static_cast<std::size_t>(entry) >= levels.entries.size()) return true;
    const auto& slot = levels.entries[static_cast<std::size_t>(entry)].tiers[std::min(tier, kLbQualityTierCount - 1)];
    if (slot.all) return true;
    return band >= 0 && band < 64 && (slot.bands >> static_cast<unsigned>(band) & 1u) != 0;
}

auto leftOut(const DrawLevels& levels, std::int32_t entry) noexcept -> bool
{
    return entry >= 0 && static_cast<std::size_t>(entry) < levels.entries.size() && levels.entries[static_cast<std::size_t>(entry)].leftOut;
}

auto limited(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier) noexcept -> bool
{
    if (entry < 0 || static_cast<std::size_t>(entry) >= levels.entries.size()) return false;
    return !levels.entries[static_cast<std::size_t>(entry)].tiers[std::min(tier, kLbQualityTierCount - 1)].all;
}

auto stepView(LodViewState& state, const double* bands, std::size_t count, double distance, double hysteresis,
    double deltaSeconds, double window) noexcept -> std::int32_t
{
    window = std::isfinite(window) ? std::clamp(window, 0.0, kLbMaxLodTransition) : 0.0;
    if (state.band == kLbNoPreviousBand)
    {
        state.band = state.fromBand = bandFor(bands, count, distance, kLbNoPreviousBand, hysteresis);
        state.elapsed = kLbNoLodTransition;
        return state.band;
    }
    const auto band = bandFor(bands, count, distance, state.band, hysteresis);
    if (band != state.band)
    {
        const auto running = state.elapsed < window;
        // Back to the band the window came from: reverse from where it is; otherwise a new window from the old band.
        state.elapsed = running && band == state.fromBand ? window - state.elapsed : 0.0;
        state.fromBand = state.band;
        state.band = band;
        return band;
    }
    if (state.elapsed < kLbNoLodTransition && std::isfinite(deltaSeconds) && deltaSeconds > 0)
        state.elapsed = state.elapsed + deltaSeconds >= window ? kLbNoLodTransition : state.elapsed + deltaSeconds;
    if (state.elapsed >= window) state.elapsed = kLbNoLodTransition, state.fromBand = state.band;
    return band;
}

auto transition(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier, const LodViewState& state,
    double window) noexcept -> LodTransition
{
    auto result = LodTransition{};
    const auto now = enabled(levels, entry, tier, state.band);
    const auto before = enabled(levels, entry, tier, state.fromBand);
    if (!(std::isfinite(window) && window > 0) || state.elapsed >= window || now == before ||
        state.fromBand == kLbNoPreviousBand)
    {
        result.drawn = now;
        result.fade = now ? 1.0 : 0.0;
        return result;
    }
    result.progress = std::clamp(state.elapsed / window, 0.0, 1.0);
    result.drawn = true;
    result.direction = now ? 1.0 : -1.0;
    result.fade = now ? result.progress : 1.0 - result.progress;
    return result;
}

auto ViewBandTracker::band(std::uint64_t instance, std::uint64_t view, const std::vector<double>& bands,
    double distance, double hysteresis, std::uint64_t frame, double seconds, double window) -> std::int32_t
{
    auto& entry = entries_[{instance, view}];
    const auto table = detail::bandsHash(bands);
    if (entry.view.band == kLbNoPreviousBand || entry.tierBands != table) entry.view = LodViewState{};
    // Asked again at the same clock (another draw, or a frame counter that does not move), no time passes.
    const auto delta = std::isfinite(seconds - entry.seconds) ? std::max(0.0, seconds - entry.seconds) : 0.0;
    stepView(entry.view, bands.data(), bands.size(), distance, hysteresis, delta, window);
    entry.tierBands = table;
    entry.lastFrame = frame;
    entry.seconds = seconds;
    return entry.view.band;
}

auto ViewBandTracker::lastBand(std::uint64_t instance, std::uint64_t view) const noexcept -> std::int32_t
{
    const auto found = entries_.find({instance, view});
    return found == entries_.end() ? kLbNoPreviousBand : found->second.view.band;
}

auto ViewBandTracker::state(std::uint64_t instance, std::uint64_t view) const noexcept -> LodViewState
{
    const auto found = entries_.find({instance, view});
    return found == entries_.end() ? LodViewState{} : found->second.view;
}

void ViewBandTracker::endFrame(std::uint64_t frame)
{
    for (auto it = entries_.begin(); it != entries_.end();)
        if (frame > it->second.lastFrame && frame - it->second.lastFrame > kLbForgetViewFrames) it = entries_.erase(it);
        else ++it;
}

void ViewBandTracker::forgetInstance(std::uint64_t instance)
{
    for (auto it = entries_.begin(); it != entries_.end();)
        if (it->first.first == instance) it = entries_.erase(it);
        else ++it;
}

auto LodFadeVariants::add(std::uint64_t view, const double fade[3]) -> std::uint32_t
{
    for (const auto& item : views_)
        if (item.first == view) return item.second;
    auto chosen = count_;
    for (auto variant = 0u; variant < count_; ++variant)
        if (values_[variant][0] == fade[0] && values_[variant][1] == fade[1] && values_[variant][2] == fade[2])
        {
            chosen = variant;
            break;
        }
    if (chosen == count_ && count_ == kLbMaxLodFadeVariants)
    {
        auto nearest = 2.0;
        for (auto variant = 0u; variant < count_; ++variant)
        {
            const auto difference = std::abs(values_[variant][0] - fade[0]);
            if (difference < nearest)
            {
                nearest = difference;
                chosen = variant;
            }
        }
    }
    if (chosen == count_)
    {
        for (auto lane = 0; lane < 3; ++lane) values_[chosen][lane] = fade[lane];
        ++count_;
    }
    views_.emplace_back(view, chosen);
    return chosen;
}

void LodFadeVariants::value(std::uint32_t variant, double out[4]) const noexcept
{
    out[0] = 1, out[1] = 1, out[2] = 0, out[3] = 0;
    if (variant >= count_) return;
    for (auto lane = 0; lane < 3; ++lane) out[lane] = values_[variant][lane];
}

auto LodFadeVariants::variantOf(std::uint64_t view) const noexcept -> std::uint32_t
{
    for (const auto& item : views_)
        if (item.first == view) return item.second;
    return 0;
}

} // namespace liberafx::levels
