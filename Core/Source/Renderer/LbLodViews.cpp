#include "liberafx/engine/Renderer/LbLodViews.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::levels {

namespace {

// Tells one table of bands from another.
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

} // namespace

auto reach(const LodDraw& draw) noexcept -> LodReach
{
    if (!draw.levels || draw.entry < 0 || static_cast<std::size_t>(draw.entry) >= draw.levels->entries.size()) return LodReach::Always;
    const auto& entry = draw.levels->entries[static_cast<std::size_t>(draw.entry)];
    if (entry.leftOut || offAt(entry.offAt, draw.featureLevel)) return LodReach::Never;
    const auto& tier = entry.tiers[std::min(draw.tier, kLbQualityTierCount - 1)];
    return tier.all ? LodReach::Always : tier.bands == 0 ? LodReach::Never : LodReach::ByDistance;
}

auto LodViews::find(std::uint64_t instance, std::uint64_t view) const noexcept -> const View*
{
    const auto found = instances_.find(instance);
    if (found == instances_.end()) return nullptr;
    for (const auto& item : found->second)
        if (item.key == view) return &item;
    return nullptr;
}

auto LodViews::look(std::uint64_t instance, const DrawLevels& levels, std::uint32_t tier, std::uint64_t view, const Look& at) -> std::int32_t
{
    const auto& bands = levels.bands[std::min(tier, kLbQualityTierCount - 1)];
    const auto table = bandsHash(bands);
    auto& views = instances_[instance];
    auto known = std::find_if(views.begin(), views.end(), [view](const View& item) { return item.key == view; });
    if (known == views.end())
    {
        views.push_back(View{view, at.frame, {}, at.seconds, table, generation_});
        known = std::prev(views.end());
    }
    else if (known->table != table) known->state = {};
    else if (at.oncePerFrame && known->frame == at.frame && known->generation == generation_) return known->state.band;
    const auto units = std::isfinite(at.unitsPerMetre) && at.unitsPerMetre > 0 ? at.unitsPerMetre : 1.0;
    // Asked again at the same clock (another draw, or a frame counter that does not move), no time passes.
    const auto passed = at.seconds - known->seconds;
    stepView(known->state, bands.data(), bands.size(), preview_ >= 0 ? preview_ : at.distance / units, levels.hysteresis,
        std::isfinite(passed) ? std::max(0.0, passed) : 0.0, levels.transition);
    known->table = table;
    known->frame = at.frame;
    known->seconds = at.seconds;
    known->generation = generation_;
    return known->state.band;
}

namespace {

auto whole(bool drawn) noexcept -> LodTransition
{
    auto result = LodTransition{};
    result.drawn = drawn;
    result.fade = drawn ? 1.0 : 0.0;
    return result;
}

auto inState(const LodDraw& draw, const LodViewState& state) noexcept -> LodTransition
{
    return transition(*draw.levels, draw.entry, draw.tier, state, draw.fades ? draw.levels->transition : 0.0);
}

} // namespace

auto LodViews::sees(const LodDraw& draw, std::uint64_t view) const noexcept -> LodTransition
{
    // A window can run at a tier that draws everywhere: the band the view left belonged to the same tier, so both draw. Only by
    // distance is there something to ask.
    const auto how = reach(draw);
    if (how != LodReach::ByDistance) return whole(how == LodReach::Always);
    const auto* known = find(draw.instance, view);
    return known ? inState(draw, known->state) : whole(true);
}

auto LodViews::seen(const LodDraw& draw, std::uint64_t frame) const noexcept -> bool
{
    const auto how = reach(draw);
    if (how != LodReach::ByDistance) return how == LodReach::Always;
    const auto found = instances_.find(draw.instance);
    if (found == instances_.end()) return true;
    return std::any_of(found->second.begin(), found->second.end(), [&](const View& view) {
        return (frame < view.frame || frame - view.frame <= kLbLodRecentFrames) &&
            (view.generation != generation_ || inState(draw, view.state).drawn);
    });
}

auto LodViews::groups(const LodDraw& draw, std::uint64_t since) const -> LodFadeVariants
{
    auto result = LodFadeVariants{};
    const auto found = instances_.find(draw.instance);
    if (found == instances_.end()) return result;
    for (const auto& view : found->second)
    {
        if (view.frame < since) continue;
        const auto at = sees(draw, view.key);
        if (!at.drawn) continue;
        const double fade[3]{at.fade, at.progress, at.direction};
        result.add(view.key, fade);
    }
    return result;
}

void LodViews::setPreviewDistance(double metres) noexcept
{
    const auto wanted = std::isfinite(metres) && metres >= 0 ? metres : -1.0;
    if (wanted == preview_) return;
    preview_ = wanted;
    decideAgain();
}

auto LodViews::state(std::uint64_t instance, std::uint64_t view) const noexcept -> LodViewState
{
    const auto* known = find(instance, view);
    return known ? known->state : LodViewState{};
}

void LodViews::endFrame(std::uint64_t frame)
{
    if (frame == endedFrame_) return;
    endedFrame_ = frame;
    for (auto it = instances_.begin(); it != instances_.end();)
    {
        auto& views = it->second;
        views.erase(std::remove_if(views.begin(), views.end(), [frame](const View& view) {
            return frame > view.frame && frame - view.frame > kLbForgetViewFrames;
        }), views.end());
        it = views.empty() ? instances_.erase(it) : std::next(it);
    }
}

auto LodViews::size() const noexcept -> std::size_t
{
    auto count = std::size_t{};
    for (const auto& item : instances_) count += item.second.size();
    return count;
}

} // namespace liberafx::levels
