#include "liberafx/LbDrawLevels.h"

#include "liberafx/detail/LbJson.h"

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

auto parse(const json::Value& value, DrawLevels& out, std::string& message) -> Result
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

auto limited(const DrawLevels& levels, std::int32_t entry, std::uint32_t tier) noexcept -> bool
{
    if (entry < 0 || static_cast<std::size_t>(entry) >= levels.entries.size()) return false;
    return !levels.entries[static_cast<std::size_t>(entry)].tiers[std::min(tier, kLbQualityTierCount - 1)].all;
}

auto ViewBandTracker::band(std::uint64_t instance, std::uint64_t view, const std::vector<double>& bands,
    double distance, double hysteresis, std::uint64_t frame) -> std::int32_t
{
    auto& entry = entries_[{instance, view}];
    const auto table = detail::bandsHash(bands);
    const auto previous = entry.band != kLbNoPreviousBand && entry.tierBands == table ? entry.band : kLbNoPreviousBand;
    entry.band = bandFor(bands.data(), bands.size(), distance, previous, hysteresis);
    entry.tierBands = table;
    entry.lastFrame = frame;
    return entry.band;
}

auto ViewBandTracker::lastBand(std::uint64_t instance, std::uint64_t view) const noexcept -> std::int32_t
{
    const auto found = entries_.find({instance, view});
    return found == entries_.end() ? kLbNoPreviousBand : found->second.band;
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

} // namespace liberafx::levels
