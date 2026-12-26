// #409: points between the points of a line (docs/design/line-interpolation.md), on the CPU.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include "../../../Source/Renderer/Ribbon/LbRibbonInterpolate.h"
#include "../../TestCheck.h"
#include <array>
#include <cmath>
#include <vector>

namespace ribbon_interpolate_tests {

using Points = std::vector<LiberaRibbonStripPoint>;

constexpr std::uint32_t kLbCurves[] = {LIBERA_RIBBON_CURVE_CATMULL_ROM, LIBERA_RIBBON_CURVE_B_SPLINE, LIBERA_RIBBON_CURVE_LINEAR};

auto near(double a, double b) -> bool { return std::abs(a - b) < 1e-5; }

auto at(float x, float y, float width = 1, float alpha = 1) -> LiberaRibbonStripPoint
{
    return LiberaRibbonPoint{x, y, 0, width, 1, 1, 1, alpha};
}

auto samePlace(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> bool { return a.x == b.x && a.y == b.y && a.z == b.z; }

auto run(const Points& input, std::uint32_t curve, std::uint32_t pieces, bool ring) -> Points
{
    auto result = Points{};
    liberafx::ribbon_interpolate::interpolate(input, curve, pieces, ring, result);
    return result;
}

void openStrips()
{
    const auto line = Points{at(0.1f, 0.3f, 1), at(1.7f, 2.9f, 3), at(2.3f, -0.7f, 2), at(4.1f, 0.9f, 0)};
    for (const auto curve : kLbCurves)
    {
        for (const auto pieces : {2u, 4u, 64u})
        {
            const auto points = run(line, curve, pieces, false);
            LIBERAFX_CHECK(points.size() == 3 * pieces + 1);
            LIBERAFX_CHECK(samePlace(points.front(), line.front()) && samePlace(points.back(), line.back()));
            for (auto link = 0u; link < 3; ++link)
            {
                // Width is the particle's own at the particle and linear between, whatever the curve.
                LIBERAFX_CHECK(points[link * pieces].width == line[link].width);
                LIBERAFX_CHECK(near(points[link * pieces + pieces / 2].width, (line[link].width + line[link + 1].width) / 2));
                if (curve != LIBERA_RIBBON_CURVE_B_SPLINE) LIBERAFX_CHECK(samePlace(points[link * pieces], line[link]));
            }
        }
    }
    // Halfway along the second link: (-p0 + 9 p1 + 9 p2 - p3) / 16, (p0 + 23 p1 + 23 p2 + p3) / 48 and (p1 + p2) / 2.
    const auto y = [&](std::uint32_t curve) { return static_cast<double>(run(line, curve, 2, false)[3].y); };
    LIBERAFX_CHECK(near(y(LIBERA_RIBBON_CURVE_CATMULL_ROM), (-0.3 + 9 * 2.9 - 9 * 0.7 - 0.9) / 16));
    LIBERAFX_CHECK(near(y(LIBERA_RIBBON_CURVE_B_SPLINE), (0.3 + 23 * 2.9 - 23 * 0.7 + 0.9) / 48));
    LIBERAFX_CHECK(near(y(LIBERA_RIBBON_CURVE_LINEAR), (2.9 - 0.7) / 2));
    // Two points: every curve is the straight link.
    for (const auto curve : kLbCurves)
    {
        const auto two = run({at(0, 0), at(4, 0)}, curve, 4, false);
        LIBERAFX_CHECK(two.size() == 5 && two[0].x == 0 && two[4].x == 4);
        for (auto index = 1u; index < 5; ++index) LIBERAFX_CHECK(two[index].x > two[index - 1].x && two[index].y == 0);
        LIBERAFX_CHECK(near(two[2].x, 2));
    }
}

void stalledPoints()
{
    // The second and third points are one place: Catmull-Rom stays there instead of making a loop.
    const auto line = Points{at(0, 0), at(1, 1), at(1, 1), at(2, 0)};
    const auto held = run(line, LIBERA_RIBBON_CURVE_CATMULL_ROM, 8, false);
    for (auto index = 8u; index <= 16; ++index) LIBERAFX_CHECK(samePlace(held[index], line[1]));
    const auto soft = run(line, LIBERA_RIBBON_CURVE_B_SPLINE, 8, false);
    for (auto index = 1u; index < soft.size(); ++index) LIBERAFX_CHECK(soft[index].x >= soft[index - 1].x); // no way back
}

void rings()
{
    const auto square = Points{at(0, 0), at(2, 0), at(2, 2), at(0, 2)};
    auto byHand = square;
    byHand.push_back(square[0]);
    for (const auto curve : kLbCurves)
    {
        const auto ring = run(square, curve, 4, true);
        LIBERAFX_CHECK(ring.size() == 16);
        // A square looks the same from every corner: the closing link is the first one, turned.
        for (auto step = 0u; step < 4; ++step)
            LIBERAFX_CHECK(near(ring[12 + step].x, ring[step].y) && near(ring[12 + step].y, 2 - ring[step].x));
        // A last point on the first is the seam, not a link of its own.
        const auto seam = run(byHand, curve, 4, true);
        LIBERAFX_CHECK(seam.size() == 17 && samePlace(seam.front(), seam.back()));
        for (auto index = 0u; index < 16; ++index) LIBERAFX_CHECK(samePlace(seam[index], ring[index]));
    }
    LIBERAFX_CHECK(liberafx::ribbon_interpolate::canClose(square) && liberafx::ribbon_interpolate::canClose(byHand));
    LIBERAFX_CHECK(!liberafx::ribbon_interpolate::canClose({at(0, 0), at(1, 0), at(0, 0)}));
    LIBERAFX_CHECK(!liberafx::ribbon_interpolate::canClose({at(0, 0), at(1, 0), at(1, 0)}));
}

auto chain(std::uint32_t pieces) -> LiberaRibbonTopologyDesc
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
    desc.maxParticles = 16;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.subdivisions = pieces;
    return desc;
}

auto particles(const Points& places) -> std::vector<LiberaCpuParticleSnapshot>
{
    auto result = std::vector<LiberaCpuParticleSnapshot>(places.size());
    for (auto index = std::size_t{}; index < places.size(); ++index)
    {
        result[index].id = index + 1;
        result[index].position[0] = places[index].x;
        result[index].position[1] = places[index].y;
        result[index].size[0] = places[index].width;
        for (auto lane = 0; lane < 4; ++lane) result[index].color[lane] = 1;
    }
    return result;
}

struct Built final {
    std::vector<LiberaRibbonPoint> points;
    std::vector<std::uint32_t> starts, flags;
};

auto build(const LiberaRibbonTopologyDesc& desc, const Points& places, const std::vector<std::uint64_t>& broken = {}) -> Built
{
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_set_broken_links(topology, broken.data(), static_cast<std::uint32_t>(broken.size() / 2)) == LIBERA_OK);
    const auto live = particles(places);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, live.data(), static_cast<std::uint32_t>(live.size())) == LIBERA_OK);
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t *starts = nullptr, *flags = nullptr;
    auto count = 0u, strips = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &points, &count, &starts, &strips) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_strip_flags(topology, &flags, &strips) == LIBERA_OK);
    auto built = Built{{points, points + count}, {starts, starts + strips}, {flags, flags + strips}};
    libera_ribbon_topology_destroy(topology);
    return built;
}

const auto kLbSquare = Points{at(0, 0), at(2, 0), at(2, 2), at(0, 2)};

// Cuts come before the curve: each run is a line of its own, and no curve looks over the cut.
void cuts()
{
    const auto line = Points{at(0, 0), at(1, 1), at(2, 0), at(12, 5), at(13, 6), at(14, 5)};
    const auto left = Points(line.begin(), line.begin() + 3), right = Points(line.begin() + 3, line.end());
    for (const auto curve : kLbCurves)
    {
        auto desc = chain(4);
        desc.curve = curve;
        auto filtered = desc, split = desc;
        filtered.filterLength = 3;
        split.maxSegment = 3;
        for (const auto& built : {build(filtered, line), build(split, line), build(desc, line, {3, 4})})
        {
            LIBERAFX_CHECK(built.starts == std::vector<std::uint32_t>({0, 9}) && built.points.size() == 18);
            const auto a = run(left, curve, 4, false), b = run(right, curve, 4, false);
            for (auto index = 0u; index < 9; ++index)
                LIBERAFX_CHECK(samePlace(built.points[index], a[index]) && samePlace(built.points[9 + index], b[index]));
        }
    }
}

// The renderer's Loop: the closing link is round like the others; the strip's own flag stays open, for Topology Points.
void loop()
{
    auto desc = chain(4);
    const auto open = build(desc, kLbSquare);
    LIBERAFX_CHECK(open.points.size() == 13);
    desc.loop = 1;
    const auto looped = build(desc, kLbSquare);
    auto closedDesc = chain(4);
    closedDesc.rule = LIBERA_RIBBON_TOPOLOGY_POINT_ORDER;
    closedDesc.closed = 1;
    const auto closed = build(closedDesc, kLbSquare);
    LIBERAFX_CHECK(looped.points.size() == 16 && looped.flags == std::vector<std::uint32_t>{0});
    LIBERAFX_CHECK(closed.points.size() == 16 && closed.flags == std::vector<std::uint32_t>{LIBERA_RIBBON_STRIP_CLOSED});
    for (auto index = 0u; index < 16; ++index) LIBERAFX_CHECK(samePlace(looped.points[index], closed.points[index]));
    // Loop does not close a torn strip, nor two points: they are the open strips of before.
    LIBERAFX_CHECK(build(desc, kLbSquare, {2, 3}).points.size() == 5 + 5);
    LIBERAFX_CHECK(build(desc, {at(0, 0), at(1, 0)}).points.size() == 5);
    // Without added points there is nothing to round.
    desc.subdivisions = 1;
    LIBERAFX_CHECK(build(desc, kLbSquare).points.size() == 4);
    // The tail runs along the strip itself, as without Loop, and the closing link leads from the head back to the tail.
    desc = chain(4);
    desc.tailWidth = desc.tailAlpha = 0;
    desc.curve = LIBERA_RIBBON_CURVE_LINEAR;
    const auto faded = build(desc, kLbSquare);
    desc.loop = 1;
    const auto fadedLoop = build(desc, kLbSquare);
    for (auto index = 0u; index < 13; ++index)
        LIBERAFX_CHECK(fadedLoop.points[index].width == faded.points[index].width && fadedLoop.points[index].a == faded.points[index].a);
    for (auto step = 1u; step < 4; ++step)
        LIBERAFX_CHECK(near(fadedLoop.points[12 + step].width, 1 - step / 4.0) && near(fadedLoop.points[12 + step].a, 1 - step / 4.0));
}

// The whole way of a CPU ribbon: Loop on the card, added points by the topology.
void adapterLoop()
{
    auto definition = liberafx::ribbon_adapter::Definition{};
    definition.particles = true;
    definition.topology = chain(4);
    definition.options = LiberaRibbonOptions{0, 0, 0, 0, 1, 0, 0, 0, 1};
    for (auto name : {"width", "tint"})
    {
        auto input = liberafx::ribbon_adapter::Input{};
        input.id = name;
        input.defaults = {0.1, 1, 1, 1};
        input.width = std::string(name) == "width" ? 1u : 4u;
        definition.inputs.push_back(input);
    }
    const auto live = particles(kLbSquare);
    const auto readParticles = [&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity, std::uint32_t& written) {
        written = std::min(capacity, static_cast<std::uint32_t>(live.size()) - std::min(first, static_cast<std::uint32_t>(live.size())));
        std::copy(live.begin() + first, live.begin() + first + written, output);
        return LiberaResult{LIBERA_OK};
    };
    for (const auto closing : {false, true})
    {
        definition.loop = closing;
        auto geometry = liberafx::ribbon_adapter::Geometry{definition};
        auto history = liberafx::ribbon_adapter::HistoryScope{};
        LIBERAFX_CHECK(geometry.update(definition, history, liberafx::ribbon_adapter::Read{}, 0,
            liberafx::ribbon_adapter::cameraAt(0, 0, 5), readParticles) == LIBERA_OK);
        // 12 pieces open; Loop has 16, where a straight closing link would make 13.
        LIBERAFX_CHECK(geometry.counts().indices == (closing ? 16u : 12u) * 6);
    }
}

void validation()
{
    const auto valid = [](std::uint32_t pieces, std::uint32_t curve, std::uint32_t closing) {
        auto desc = chain(pieces);
        desc.curve = curve;
        desc.loop = closing;
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        const auto result = libera_ribbon_topology_create(&desc, &topology);
        libera_ribbon_topology_destroy(topology);
        return result == LIBERA_OK;
    };
    LIBERAFX_CHECK(valid(1, 0, 0) && valid(64, 2, 1) && valid(2, 1, 0));
    LIBERAFX_CHECK(!valid(0, 0, 0) && !valid(65, 0, 0) && !valid(4, 3, 0) && !valid(1, 1, 0) && !valid(4, 0, 2));
}

}

int main()
{
    ribbon_interpolate_tests::openStrips();
    ribbon_interpolate_tests::stalledPoints();
    ribbon_interpolate_tests::rings();
    ribbon_interpolate_tests::cuts();
    ribbon_interpolate_tests::loop();
    ribbon_interpolate_tests::adapterLoop();
    ribbon_interpolate_tests::validation();
    return 0;
}
