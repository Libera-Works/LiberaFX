#include "liberafx/LbDrawLevels.h"

#include "liberafx/detail/LbJson.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::levels {

namespace detail {

auto parseId(std::string_view text, Id& out) noexcept -> bool
{
    auto digit = 0;
    out = {};
    for (const auto ch : text)
    {
        if (ch == '-' || ch == '{' || ch == '}') continue;
        auto nibble = 0;
        if (ch >= '0' && ch <= '9') nibble = ch - '0';
        else if (ch >= 'a' && ch <= 'f') nibble = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') nibble = ch - 'A' + 10;
        else return false;
        if (digit >= 32) return false;
        out[static_cast<std::size_t>(digit / 2)] |= static_cast<std::uint8_t>(digit % 2 == 0 ? nibble << 4 : nibble);
        ++digit;
    }
    return digit == 32;
}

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

auto DrawLevels::find(const Id& nodeId) const noexcept -> const Membership*
{
    for (const auto& [id, membership] : draws)
        if (id == nodeId) return &membership;
    return nullptr;
}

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
    const auto& draws = value["draws"];
    if (!draws.isNull() && (!draws.isArray() || draws.size() > kLbMaxLevelDraws)) return fail("at most 4096 draws");
    for (const auto& draw : draws.items())
    {
        auto id = Id{};
        if (!draw.isObject() || !detail::parseId(draw["nodeId"].string(), id)) return fail("each draw needs a nodeId");
        if (result.find(id)) return fail("two entries name the same draw");
        const auto& entries = draw["tiers"];
        if (!entries.isArray() || entries.size() != kLbQualityTierCount) return fail("a draw lists 5 tiers");
        auto membership = Membership{};
        for (auto tier = 0u; tier < kLbQualityTierCount; ++tier)
        {
            const auto& entry = entries.at(tier);
            auto& slot = membership.tiers[tier];
            if (entry.isBool()) { slot.all = entry.boolean(); slot.bands = 0; continue; }
            if (entry.isNull()) { slot.all = false; slot.bands = 0; continue; }
            if (!entry.isArray()) return fail("a tier entry is true, false or a band list");
            slot.all = false;
            for (const auto& band : entry.items())
            {
                if (!band.isNumber() || std::floor(band.number()) != band.number() || band.number() < 0 ||
                    band.number() >= static_cast<double>(result.bands[tier].size()))
                    return fail("a draw names a band its tier does not have");
                slot.bands |= std::uint64_t{1} << static_cast<unsigned>(band.number());
            }
        }
        result.draws.emplace_back(id, membership);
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

auto enabled(const DrawLevels& levels, const Id& nodeId, std::uint32_t tier, std::int32_t band) noexcept -> bool
{
    if (!levels.present) return true;
    const auto* membership = levels.find(nodeId);
    if (!membership) return true;
    const auto& slot = membership->tiers[std::min(tier, kLbQualityTierCount - 1)];
    if (slot.all) return true;
    return band >= 0 && band < 64 && (slot.bands >> static_cast<unsigned>(band) & 1u) != 0;
}

auto limited(const DrawLevels& levels, const Id& nodeId, std::uint32_t tier) noexcept -> bool
{
    if (!levels.present) return false;
    const auto* membership = levels.find(nodeId);
    return membership && !membership->tiers[std::min(tier, kLbQualityTierCount - 1)].all;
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
