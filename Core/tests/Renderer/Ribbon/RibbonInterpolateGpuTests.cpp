// #409: GpuTopologyInterpolate.lsl against its CPU twin (LbRibbonInterpolate.cpp): the same points for every curve on open
// strips, rings, strips the Filter cut and strips that stand still; strips close together whatever order the threads run
// in; segments, the draw's arguments and the particle values behind the points.
#include "liberafx/LiberaFX.h"
#include "../../TestCheck.h"
#include "../../../Source/Renderer/Ribbon/LbRibbonInterpolate.h"
#include "GpuInterpolateKernels.h"
#include <cstdio>

namespace interpolate_gpu_test
{
namespace gr = liberafx::gpu_reference;
namespace kernels = liberafx::gpu_reference::interpolate;
using gr::uint;

struct Strip
{
    std::vector<LiberaRibbonStripPoint> points;
    bool closed = false;
};

LiberaRibbonStripPoint point(float x, float y, float z)
{
    static auto source = 0u;
    const auto lane = float(source % 7) / 7.0f;
    LiberaRibbonStripPoint result{};
    result = {LiberaRibbonPoint{x, y, z, 0.5f + lane, lane, 1 - lane, lane * lane, 1}, {source, source, 0.0f}};
    ++source;
    return result;
}

bool near(double a, double b, double tolerance = 2e-5) { return std::abs(a - b) <= tolerance * std::max(1.0, std::abs(b)); }

float span(const gr::float4& a, const gr::float4& b) { return gr::length(gr::float3(a.x - b.x, a.y - b.y, a.z - b.z)); }

// The buffers as Build leaves them, with a ring's seam and the Filter's dropped segments; returns every strip's first point.
std::vector<uint> build(const std::vector<Strip>& strips, float filter, uint rows)
{
    std::vector<uint> firsts;
    std::vector<gr::float4> values;
    kernels::BuiltPoints.clear();
    kernels::BuiltSegments.clear();
    for (const auto& strip : strips)
    {
        const auto first = uint(kernels::BuiltPoints.size() / 3), stored = uint(strip.points.size() + (strip.closed ? 1 : 0));
        firsts.push_back(first);
        for (auto k = 0u; k < stored; ++k)
        {
            const auto& p = strip.points[k % strip.points.size()];
            kernels::BuiltPoints.push_back(gr::float4(p.x, p.y, p.z, p.width));
            kernels::BuiltPoints.push_back(gr::float4(p.r, p.g, p.b, p.a));
            kernels::BuiltPoints.push_back(gr::float4(float(k), 0, gr::asfloat(strip.closed ? first | 2147483648u : first),
                gr::asfloat(first + stored - 1)));
            values.push_back(gr::float4(float(k), float(k) * 2, 3, float(k) * 10));
            values.push_back(gr::float4(float(k) * 4, 0, 0, 0));
            if (k == 0) continue;
            const auto at = kernels::BuiltPoints.size();
            kernels::BuiltSegments.push_back(filter > 0 && span(kernels::BuiltPoints[at - 6], kernels::BuiltPoints[at - 3]) > filter
                ? 0xffffffffu : first + k - 1);
        }
    }
    const auto points = uint(kernels::BuiltPoints.size() / 3), segments = uint(kernels::BuiltSegments.size());
    const auto capacity = points + 5; // the buffers are larger than what is built
    kernels::BuiltPoints.resize(capacity * 3);
    kernels::BuiltPoints.resize(capacity * (3 + rows));
    for (auto i = 0u; i < points; ++i)
        for (auto row = 0u; row < rows; ++row) kernels::BuiltPoints[capacity * 3 + i * rows + row] = values[i * 2 + row];
    kernels::BuiltSegments.resize(capacity);
    kernels::BuiltCounters = {points, segments, 0, 0, 0, 0, 0, 0};
    return firsts;
}

// The points of the CPU for a strip, link by link: a run between two cuts is interpolated by itself.
std::vector<LiberaRibbonStripPoint> expected(const Strip& strip, uint curve, uint pieces, float filter)
{
    const auto n = strip.points.size(), links = strip.closed ? n : n - 1;
    const auto cut = [&](std::size_t link) {
        const auto &a = strip.points[link % n], &b = strip.points[(link + 1) % n];
        return filter > 0 && gr::length(gr::float3(b.x - a.x, b.y - a.y, b.z - a.z)) > filter;
    };
    auto cuts = std::vector<std::size_t>{};
    for (auto link = std::size_t{}; link < links; ++link)
        if (cut(link)) cuts.push_back(link);
    if (strip.closed && cuts.empty())
    {
        auto ring = std::vector<LiberaRibbonStripPoint>{};
        liberafx::ribbon_interpolate::interpolate(strip.points, curve, pieces, true, ring);
        LIBERAFX_CHECK(ring.size() == n * pieces);
        ring.push_back(ring.front());
        return ring;
    }
    auto result = std::vector<LiberaRibbonStripPoint>(links * pieces + 1);
    const auto run = [&](std::size_t from, std::size_t to) { // the points from..to, linked
        auto input = std::vector<LiberaRibbonStripPoint>{};
        for (auto k = from; k <= to; ++k) input.push_back(strip.points[k % n]);
        auto part = input;
        if (input.size() >= 2) liberafx::ribbon_interpolate::interpolate(input, curve, pieces, false, part);
        for (auto k = std::size_t{}; k < part.size(); ++k)
        {
            const auto index = from * pieces + k;
            result[strip.closed ? index % (n * pieces) : index] = part[k];
        }
    };
    if (strip.closed) // from one cut round to the next
        for (auto c = std::size_t{}; c < cuts.size(); ++c)
            run(cuts[c] + 1, c + 1 < cuts.size() ? cuts[c + 1] : cuts[0] + n);
    else
        for (auto c = std::size_t{}; c <= cuts.size(); ++c)
            run(c == 0 ? 0 : cuts[c - 1] + 1, c < cuts.size() ? cuts[c] : n - 1);
    // The points added to a dropped link lie on its first point.
    for (const auto link : cuts)
        for (auto step = 1u; step < pieces; ++step) result[link * pieces + step] = strip.points[link % n];
    if (strip.closed) result.back() = result.front();
    return result;
}

void check(const std::vector<Strip>& strips, float filter)
{
    for (const auto curve : {LIBERA_RIBBON_CURVE_CATMULL_ROM, LIBERA_RIBBON_CURVE_B_SPLINE, LIBERA_RIBBON_CURVE_LINEAR})
        for (const auto pieces : {2u, 3u, 5u, 64u})
            for (const auto backwards : {false, true})
                for (const auto rows : {0u, 1u, 2u})
                {
                    const auto firsts = build(strips, filter, rows);
                    kernels::run(pieces, uint(curve), filter, rows, backwards);
                    auto total = 0u;
                    auto covered = std::vector<int>(gr::Points.size() / (3 + rows));
                    for (auto s = std::size_t{1}; s < strips.size(); ++s) // #634: in the order of the built strips
                        LIBERAFX_CHECK(kernels::Starts[firsts[s]] > kernels::Starts[firsts[s - 1]]);
                    for (auto s = std::size_t{}; s < strips.size(); ++s)
                    {
                        const auto want = expected(strips[s], uint(curve), pieces, filter);
                        const auto start = kernels::Starts[firsts[s]];
                        total += uint(want.size());
                        for (auto k = 0u; k < want.size(); ++k)
                        {
                            const auto& got = gr::Points.at((start + k) * 3);
                            const auto& color = gr::Points.at((start + k) * 3 + 1);
                            const auto& lanes = gr::Points.at((start + k) * 3 + 2);
                            const auto& p = want[k];
                            ++covered.at(start + k);
                            if (!(near(got.x, p.x) && near(got.y, p.y) && near(got.z, p.z) && near(got.w, p.width) && near(color.x, p.r) &&
                                    near(color.y, p.g) && near(color.z, p.b) && near(color.w, p.a)))
                            {
                                std::fprintf(stderr, "curve %u pieces %u strip %zu point %u: (%g %g %g %g), the CPU has (%g %g %g %g)\n",
                                    uint(curve), pieces, s, k, got.x, got.y, got.z, got.w, p.x, p.y, p.z, p.width);
                                LIBERAFX_CHECK(false);
                            }
                            LIBERAFX_CHECK(gr::LiberaTopologyStripFirst(lanes) == start);
                            LIBERAFX_CHECK(gr::LiberaTopologyStripClosed(lanes) == strips[s].closed);
                            LIBERAFX_CHECK(gr::asuint(lanes.w) == start + want.size() - 1);
                            const auto link = k / pieces, step = k % pieces;
                            const auto n = uint(strips[s].points.size());
                            const auto dropped = link + 1 < n + (strips[s].closed ? 1u : 0u) && filter > 0 && [&] {
                                const auto &a = strips[s].points[link % n], &b = strips[s].points[(link + 1) % n];
                                return gr::length(gr::float3(b.x - a.x, b.y - a.y, b.z - a.z)) > filter;
                            }();
                            const auto along = float(link) + (dropped ? 0.0f : float(step) / float(pieces));
                            LIBERAFX_CHECK(near(lanes.x, along)); // U between the built points'
                            if (rows > 0)
                            {
                                const auto& value = gr::Points.at(kernels::PointCapacity * 3 + (start + k) * rows);
                                LIBERAFX_CHECK(near(value.x, along) && near(value.y, along * 2) && near(value.z, 3) && value.w == float(link) * 10);
                                if (rows > 1) LIBERAFX_CHECK(near(gr::Points.at(kernels::PointCapacity * 3 + (start + k) * rows + 1).x, along * 4));
                            }
                        }
                    }
                    LIBERAFX_CHECK(kernels::Counters[0] == total);
                    for (auto i = 0u; i < total; ++i) LIBERAFX_CHECK(covered[i] == 1); // close together
                    const auto segments = kernels::BuiltCounters[1];
                    LIBERAFX_CHECK(kernels::Counters[1] == segments * pieces);
                    LIBERAFX_CHECK(kernels::Counters[4] == segments * pieces * 6 && kernels::Counters[5] == 1);
                    for (auto i = 0u; i < segments; ++i)
                        for (auto step = 0u; step < pieces; ++step)
                        {
                            const auto a = kernels::BuiltSegments[i], fine = kernels::Segments[i * pieces + step];
                            if (a == 0xffffffffu)
                            {
                                LIBERAFX_CHECK(fine == a);
                                continue;
                            }
                            const auto first = gr::LiberaTopologyStripFirst(kernels::BuiltPoints[a * 3 + 2]);
                            LIBERAFX_CHECK(fine == kernels::Starts[first] + (a - first) * pieces + step);
                        }
                }
}

// A ring's last quad ends where its first one starts (#186, #408), bit by bit.
void checkSeam(const Strip& strip)
{
    for (const auto curve : {LIBERA_RIBBON_CURVE_CATMULL_ROM, LIBERA_RIBBON_CURVE_B_SPLINE, LIBERA_RIBBON_CURVE_LINEAR})
        for (const auto pieces : {2u, 7u})
        {
            build({strip}, 0, 0);
            kernels::run(pieces, uint(curve));
            const auto curvePieces = curve == LIBERA_RIBBON_CURVE_CATMULL_ROM ? pieces : 1u;
            const auto end = gr::corner(kernels::Counters[1] - 1, 1, 0, curvePieces, 1, gr::float3(3, 4, -9), gr::float3(0, 1, 0));
            const auto start = gr::corner(0, 0, 0, curvePieces, 1, gr::float3(3, 4, -9), gr::float3(0, 1, 0));
            LIBERAFX_CHECK(end.position.x == start.position.x && end.position.y == start.position.y && end.position.z == start.position.z);
            LIBERAFX_CHECK(end.side.x == start.side.x && end.side.y == start.side.y && end.side.z == start.side.z && end.width == start.width);
        }
}
}

int main()
{
    using namespace interpolate_gpu_test;
    const auto wave = [](int n, float turn) {
        auto strip = Strip{};
        for (auto i = 0; i < n; ++i) strip.points.push_back(point(std::sin(float(i) * turn) * 2, float(i) * 0.4f, std::cos(float(i) * 1.3f)));
        return strip;
    };
    const auto two = Strip{{point(0, 0, 0), point(1, 2, 3)}};
    const auto pair = Strip{{point(5, 0, 0), point(5, 0, 1)}};
    const auto still = Strip{{point(0, 0, 0), point(1, 0, 0), point(1, 0, 0), point(2, 1, 0), point(2, 1, 0)}};
    const auto ring = Strip{{point(0, 0, 0), point(1, 0, 0), point(1, 1, 0), point(0, 1, 1)}, true};
    const auto triangle = Strip{{point(0, 0, 0), point(1, 0, 0), point(0, 1, 0)}, true};
    const auto jump = Strip{{point(0, 0, 0), point(1, 0.5f, 0), point(2, 0, 0), point(9, 0, 0), point(10, 1, 0), point(11, 0, 0), point(20, 0, 0)}};
    const auto brokenRing = Strip{{point(0, 0, 0), point(1, 0.5f, 0), point(2, 0, 0), point(2, 5, 0), point(1, 5.5f, 0)}, true};
    const auto openRing = Strip{{point(0, 0, 0), point(1, 1, 0), point(2, 1, 0), point(3, 0, 0), point(4, 0, 0)}, true}; // its seam is cut
    check({two}, 0);
    check({ring}, 0);
    check({two, wave(9, 0.7f), ring, still, pair, triangle, wave(70, 0.2f), jump}, 0);
    check({jump, brokenRing, two, openRing, wave(5, 0.7f)}, 3);
    checkSeam(ring);
    checkSeam(triangle);
    std::puts("ribbon interpolate on the GPU: OK");
    return 0;
}
