// #556 the places of the Radial Blur Renderers (LbRadialBlurCards.h, docs/design/post-process.md §10.2).
#include "liberafx/engine/Renderer/LbRadialBlurCards.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx::draw {

namespace radial_blur_cards_detail {
using post_process::PointValue;
struct Column final { PointValue value; const char* output; bool length; };
constexpr Column kLbColumns[] = {{PointValue::Reach, "reach", true}, {PointValue::Falloff, "falloff", false}, {PointValue::Length, "length", false},
    {PointValue::Spin, "spin", false}, {PointValue::InnerRadius, "innerRadius", false}, {PointValue::Softness, "softness", false},
    {PointValue::Opacity, "opacity", false}, {PointValue::DepthMargin, "depthMargin", true}};
} // namespace radial_blur_cards_detail
using namespace radial_blur_cards_detail;

auto RadialBlurCards::read(const RenderDescription& description) -> std::unique_ptr<RadialBlurCards>
{
    auto result = std::make_unique<RadialBlurCards>();
    for (const auto& draw : description.draws)
    {
        if (draw.kind != Kind::RadialBlur) continue;
        auto card = Card{};
        if (RendererFrame::create(draw, card.frame) != Result::Ok) return nullptr;
        const auto column = [&](const char* output) {
            const auto found = card.frame->findColumn(output);
            return found >= 0 && card.frame->columnInfo(static_cast<std::size_t>(found))->width == 1 ? found : std::ptrdiff_t{-1};
        };
        card.columns.fill(-1);
        for (const auto& item : kLbColumns) card.columns[static_cast<std::size_t>(item.value)] = column(item.output);
        card.position = card.frame->findColumn("position");
        card.strength = column("strength");
        card.levels = draw.target.levels;
        card.depthTest = draw.radialBlur.depthTest;
        result->cards_.push_back(std::move(card));
    }
    if (result->cards_.empty()) return nullptr;
    result->levels_ = description.levels;
    return result;
}

auto RadialBlurCards::add(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view, const post_process::RadialBlurCamera& seen,
    double weight, std::int32_t priority, post_process::Mode mode, std::vector<post_process::RadialBlurPoint>& out) -> Result
{
    const auto metres = 1 / host.coordinateBasis().unitsPerMetre;
    const auto quality = host.hostQuality();
    const auto tier = quality.availability == HostQualityAvailability::Known ? static_cast<std::uint32_t>(quality.tier) : levels_.defaultTier;
    for (auto& card : cards_)
    {
        if (const auto status = card.frame->update(host, scope, view); status != Result::Ok) return status;
        const auto count = card.frame->count();
        if (count == 0) continue;
        if (levels_.present)
        {
            // The band by the distance of the card's Draw Matrix, as for the other renderers. It has no hysteresis: a place that comes or
            // goes at a border changes the blur a little and nothing else.
            const auto& matrix = card.frame->drawMatrix();
            auto distance = 0.0;
            for (auto axis = std::size_t{}; axis < 3; ++axis)
            {
                const auto part = matrix[axis * 4 + 3] * metres - seen.matrix[axis * 4 + 3];
                distance += part * part;
            }
            const auto& bands = levels_.bands[std::min(tier, static_cast<std::uint32_t>(levels_.bands.size() - 1))];
            if (!levels::enabled(levels_, card.levels, tier, levels::bandFor(bands.data(), bands.size(), std::sqrt(distance), levels::kLbNoPreviousBand, 0)))
                continue;
        }
        const auto values = [&](std::ptrdiff_t column) { return column < 0 ? nullptr : card.frame->columnValues(static_cast<std::size_t>(column)); };
        const auto* positions = values(card.position);
        const auto* strengths = values(card.strength);
        const auto& origin = card.frame->origin();
        auto source = post_process::RadialBlurSource{};
        source.values[static_cast<std::size_t>(PointValue::DepthTest)] = card.depthTest ? 1 : 0;
        for (auto index = std::size_t{}; index < count; ++index)
        {
            source.strength = strengths ? strengths[index] : 0;
            if (!(source.strength > 0) && mode != post_process::Mode::Override) continue;
            for (auto axis = std::size_t{}; axis < 3; ++axis) source.place[axis] = (positions[index * 3 + axis] + origin[axis]) * metres;
            for (const auto& item : kLbColumns)
                if (const auto* given = values(card.columns[static_cast<std::size_t>(item.value)]))
                    source.values[static_cast<std::size_t>(item.value)] = given[index] * (item.length ? metres : 1);
            auto point = post_process::RadialBlurPoint{};
            if (post_process::seeRadialBlur(source, seen, weight, priority, mode, point)) out.push_back(point);
        }
    }
    return Result::Ok;
}

} // namespace liberafx::draw
