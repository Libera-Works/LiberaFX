#include "../Math/LbFloatPolicy.h"
#include "liberafx/engine/Renderer/LbViewBoxes.h"

#include <cmath>

namespace liberafx::views {
namespace view_boxes_detail {

// How wrong a coordinate or a plane can be: each was rounded to float once (2^-24 of itself), and an engine works its planes out in float
// from numbers of that size, with a few steps. 16 such errors.
constexpr double kLbSlack = 16.0 / 16777216.0;

} // namespace view_boxes_detail
using namespace view_boxes_detail;

auto inView(const DrawBox& box, BoxState state, const View& view) noexcept -> bool
{
    if (state != BoxState::Normal && state != BoxState::AroundView) return true;
    double low[3], high[3], size[3];
    for (auto axis = 0; axis < 3; ++axis)
    {
        const auto place = state == BoxState::AroundView ? static_cast<double>(view.place[axis]) : 0.0;
        low[axis] = static_cast<double>(box.min[axis]) + place;
        high[axis] = static_cast<double>(box.max[axis]) + place;
        if (!(low[axis] <= high[axis])) return true;
        const auto a = std::fabs(static_cast<double>(box.min[axis])), b = std::fabs(static_cast<double>(box.max[axis]));
        size[axis] = (a > b ? a : b) + std::fabs(place);
    }
    for (auto index = 0u; index < view.planeCount; ++index)
    {
        const auto* plane = view.planes + index * 4;
        const double x = plane[0], y = plane[1], z = plane[2], d = plane[3];
        // The corner furthest inside. Outside means outside by more than every number can be wrong; not a number is never outside.
        const auto inside = x * (x >= 0 ? high[0] : low[0]) + y * (y >= 0 ? high[1] : low[1]) + z * (z >= 0 ? high[2] : low[2]) + d;
        const auto slack = kLbSlack * (std::fabs(x) * size[0] + std::fabs(y) * size[1] + std::fabs(z) * size[2] + std::fabs(d));
        if (inside < -slack) return false;
    }
    return true;
}

auto select(const Request& request, Lists& lists) noexcept -> Result
{
    lists.groupCount = 0;
    const auto views = request.viewCount, draws = request.drawCount;
    if (views == 0) return Result::Ok;
    if (views > kLbMostViews || !request.views || !lists.groupOfView || !lists.first || !lists.count || (draws > 0 && !request.boxes))
        return Result::InvalidArgument;
    for (auto view = 0u; view < views; ++view)
        if (request.views[view].planeCount > 0 && !request.views[view].planes) return Result::InvalidArgument;

    // members[group]: its views, by bit. A view joins the first one whose bit is the same as its own in every draw.
    std::uint64_t members[kLbMostViews]{};
    std::uint64_t differs[kLbMostViews]{};
    if (request.mayDraw && views > 1)
        for (auto draw = 0u; draw < draws; ++draw)
        {
            const auto bits = request.mayDraw[draw];
            for (auto view = 0u; view < views; ++view) differs[view] |= (bits >> view & 1u) != 0 ? ~bits : bits;
        }
    std::uint32_t leader[kLbMostViews]{};
    auto groups = 0u;
    for (auto view = 0u; view < views; ++view)
    {
        auto group = 0u;
        while (group < groups && (differs[view] >> leader[group] & 1u) != 0) ++group;
        if (group == groups) leader[groups++] = view;
        lists.groupOfView[view] = group;
        members[group] |= std::uint64_t{1} << view;
    }

    auto used = 0u;
    for (auto group = 0u; group < groups; ++group)
    {
        lists.first[group] = used;
        for (auto draw = 0u; draw < draws; ++draw)
        {
            if (request.mayDraw && (request.mayDraw[draw] >> leader[group] & 1u) == 0) continue;
            const auto state = request.states ? request.states[draw] : BoxState::Normal;
            auto seen = false;
            for (auto view = leader[group]; view < views && !seen; ++view)
                seen = (members[group] >> view & 1u) != 0 && inView(request.boxes[draw], state, request.views[view]);
            if (!seen) continue;
            if (used == lists.capacity || !lists.draws) return Result::InsufficientWork;
            lists.draws[used++] = draw;
        }
        lists.count[group] = used - lists.first[group];
    }
    lists.groupCount = groups;
    return Result::Ok;
}

} // namespace liberafx::views
