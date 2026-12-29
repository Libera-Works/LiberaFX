#include "liberafx/engine/Renderer/LbDrawLevels.h"

#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::levels {

auto read(const blocks::Block& block, DrawLevels& out, std::string& message, std::uint32_t featureLevel) -> Result
{
    out = {};
    const auto* value = block.row(block.table<blocks::DrawScopeRecord>()[0].levels);
    if (!value) return Result::Ok;
    const auto fail = [&message](std::string what) {
        message = "drawLevels: " + std::move(what);
        return Result::InvalidBinary;
    };
    auto result = DrawLevels{};
    result.present = true;
    result.hysteresis = value->hysteresis;
    result.transition = value->transition;
    result.defaultTier = value->defaultTier;
    if (result.hysteresis < 0 || result.hysteresis > kLbMaxLodHysteresis) return fail("hysteresis must be 0..0.5");
    if (result.transition < 0 || result.transition > kLbMaxLodTransition) return fail("transition must be 0..10 seconds");
    if (result.defaultTier >= kLbQualityTierCount) return fail("defaultTier must be 0..4");
    const auto tiers = block.rows(value->tiers);
    if (!tiers.empty() && tiers.size() != kLbQualityTierCount) return fail("tiers must list 5 band lists");
    for (auto tier = std::size_t{}; tier < tiers.size(); ++tier)
    {
        const auto list = block.data<double>(tiers[tier].bands);
        if (list.size() > kLbMaxLodBands) return fail("a tier has at most 64 LOD bands");
        for (const auto band : list)
        {
            if (band <= (result.bands[tier].empty() ? 0.0 : result.bands[tier].back()) || band > kLbMaxLodDistance)
                return fail("LOD band distances must be above 0 and increasing");
            result.bands[tier].push_back(band);
        }
    }
    const auto entries = block.rows(value->entries);
    result.entries.reserve(entries.size());
    for (const auto& entry : entries)
    {
        auto membership = Membership{};
        if (entry.all >> kLbQualityTierCount != 0) return fail("an entry has 5 tiers");
        for (auto tier = 0u; tier < kLbQualityTierCount; ++tier)
        {
            auto& slot = membership.tiers[tier];
            slot.all = (entry.all >> tier & 1u) != 0;
            slot.bands = entry.bands[tier * 2] | std::uint64_t{entry.bands[tier * 2 + 1]} << 32;
            const auto count = result.bands[tier].size();
            if (slot.all ? slot.bands != 0 : count < 64 && slot.bands >> count != 0) return fail("an entry names a band its tier does not have");
        }
        if (entry.offAt >= 1u << kLbMaxFeatureLevel) return fail("offAt must be 0..7");
        membership.offAt = static_cast<std::uint8_t>(entry.offAt);
        if (offAt(membership.offAt, featureLevel))
        {
            membership.leftOut = true;
            membership.tiers.fill({false, 0});
        }
        result.entries.push_back(membership);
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
