// #301: ribbons in hard geometry. A strip whose direction is parallel or nearly parallel to the view (flying straight
// at the camera or away from it), passing through or behind the camera, repeated points, straight runs, folds back
// (180 degrees), and widths from 0 to huge. Every case must give finite corners, the strip's width across each point
// (never negative), a side perpendicular to the strip and, on the CPU strip, no bow-tie between neighbouring points.
// The GPU strip geometry is checked from GpuTopologyStrip.lsl itself (compiled as C++, see tests/cmake/ribbon.cmake),
// with the corner placement of GpuTopologyDraw.lsl; it must place the same corners as the CPU strip wherever the CPU
// strip has a side of its own, and fall back by the same rule where it has none.
#include "liberafx/LiberaFX.h"
#include "../../TestCheck.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#if defined(LIBERAFX_RIBBON_GPU_STRIP)
#include "../../../Source/Math/LbFloatPolicy.h"
#include "LbLslCpp.h"
namespace liberafx::gpu_reference
{
#include "GpuTopologyStrip.lsl.inl"
// The built points as GpuTopology's Points buffer (3 float4 per point), for the spare side directions Build stores.
std::vector<float4> Points;
#define LIBERA_LOOP
#define LIBERA_LOAD(resource, index) resource.at(index)
#define LIBERA_STORE(resource, index, value) (resource.at(index) = (value))
#include "GpuRibbonSpare.lsl.inl"
#undef LIBERA_LOOP
#undef LIBERA_LOAD
#undef LIBERA_STORE
}
#endif

namespace
{
struct V3
{
    double x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double len(V3 a) { return std::sqrt(dot(a, a)); }
bool finite(V3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

struct Case
{
    std::string name;
    std::vector<LiberaRibbonPoint> points;
    uint32_t facing = 1; // 0 up, 1 camera position, 2 camera direction
    V3 camera{0, 0, -10};
    V3 up{0, 1, 0};
};

int failures = 0;
int notes = 0;
void fail(const Case& c, const char* where, const std::string& what)
{
    ++failures;
    std::fprintf(stderr, "FAIL %s [%s]: %s\n", c.name.c_str(), where, what.c_str());
}

LiberaRibbonPoint point(V3 p, float width) { return {float(p.x), float(p.y), float(p.z), width, 1, 1, 1, 1}; }

// The width check: the corners sit width apart (relative for huge widths, absolute for tiny ones, scaled by the
// coordinates' own float precision).
bool widthMatches(double measured, double width, double coordinate)
{
    const auto tolerance = 1e-4 * width + 4e-6 * std::max(1.0, coordinate);
    return std::abs(measured - width) <= tolerance;
}

std::vector<uint32_t> distinctOrder(const std::vector<LiberaRibbonPoint>& points)
{
    std::vector<uint32_t> order;
    for (auto i = 0u; i < points.size(); ++i)
    {
        if (!order.empty())
        {
            const auto& a = points[order.back()];
            const auto& b = points[i];
            if (len(V3{a.x - b.x, a.y - b.y, a.z - b.z}) <= 1e-6) continue;
        }
        order.push_back(i);
    }
    return order;
}

LiberaRibbonOptions optionsFor(const Case& c)
{
    LiberaRibbonOptions options{};
    options.facing = c.facing;
    options.upX = float(c.up.x);
    options.upY = float(c.up.y);
    options.upZ = float(c.up.z);
    options.cameraX = float(c.camera.x);
    options.cameraY = float(c.camera.y);
    options.cameraZ = float(c.camera.z);
    return options;
}

// The CPU strip's side at each distinct point (plane 0), for the GPU comparison.
std::vector<V3> checkCpu(const Case& c)
{
    std::vector<V3> sides;
    const auto options = optionsFor(c);
    const auto order = distinctOrder(c.points);
    std::vector<float> tangents(c.points.size() * 3);
    if (libera_ribbon_tangents(c.points.data(), uint32_t(c.points.size()), tangents.data()) != LIBERA_OK)
    {
        fail(c, "cpu", "libera_ribbon_tangents failed");
        return sides;
    }
    for (auto mode = 0u; mode < 2u; ++mode)
    {
        LiberaRibbonCounts counts{};
        const auto sizing = libera_ribbon_generate_strip(c.points.data(), uint32_t(c.points.size()), nullptr, &options,
            mode, 0, nullptr, 0, nullptr, 0, &counts);
        if (sizing != LIBERA_OK && sizing != LIBERA_INSUFFICIENT_WORK)
        {
            fail(c, "cpu", "sizing failed: " + std::to_string(int(sizing)));
            continue;
        }
        std::vector<LiberaSpriteVertex> vertices(counts.vertices);
        std::vector<uint32_t> indices(counts.indices);
        const auto result = libera_ribbon_generate_strip(c.points.data(), uint32_t(c.points.size()), nullptr, &options,
            mode, 0, vertices.data(), counts.vertices, indices.data(), counts.indices, &counts);
        if (result != LIBERA_OK)
        {
            fail(c, "cpu", "generate failed: " + std::to_string(int(result)) + " (the strip is not drawn)");
            continue;
        }
        if (order.size() < 2)
        {
            if (counts.vertices != 0) fail(c, "cpu", "a strip of one distinct point draws something");
            continue;
        }
        const auto rings = order.size();
        if (counts.vertices != rings * 2 * (mode + 1))
        {
            fail(c, "cpu", "vertex count " + std::to_string(counts.vertices));
            continue;
        }
        for (auto plane = 0u; plane <= mode; ++plane)
        {
            V3 previous{};
            for (auto k = 0u; k < rings; ++k)
            {
                const auto& l = vertices[plane * rings * 2 + k * 2];
                const auto& r = vertices[plane * rings * 2 + k * 2 + 1];
                const V3 left{l.x, l.y, l.z}, right{r.x, r.y, r.z};
                const auto& p = c.points[order[k]];
                const auto where = "cpu plane " + std::to_string(plane) + " point " + std::to_string(k);
                if (!finite(left) || !finite(right) || !std::isfinite(l.u))
                {
                    fail(c, where.c_str(), "corner not finite");
                    continue;
                }
                const auto across = right - left;
                const auto coordinate = std::max({std::abs(double(p.x)), std::abs(double(p.y)), std::abs(double(p.z))});
                if (!widthMatches(len(across), p.width, coordinate))
                    fail(c, where.c_str(), "width " + std::to_string(len(across)) + " for " + std::to_string(p.width));
                const V3 tangent{tangents[order[k] * 3], tangents[order[k] * 3 + 1], tangents[order[k] * 3 + 2]};
                if (p.width > 0 && len(across) > 0 && std::abs(dot(across, tangent)) > 1e-3 * len(across))
                    fail(c, where.c_str(), "side not perpendicular to the strip");
                const auto side = len(across) > 0 ? across * (1.0 / len(across)) : V3{};
                if (k > 0 && len(previous) > 0 && len(side) > 0 && dot(previous, side) < 0)
                    fail(c, where.c_str(), "bow-tie: the side turned more than 90 degrees from the previous point");
                if (len(side) > 0) previous = side;
                if (plane == 0) sides.push_back(side);
            }
        }
    }
    return sides;
}

#if defined(LIBERAFX_RIBBON_GPU_STRIP)
namespace gr = liberafx::gpu_reference;
V3 v3(const gr::float3& v) { return {v.x, v.y, v.z}; }

// GpuTopologyDraw.lsl's corner placement for the segment a -> a + 1 of an open strip of built points (no Draw Matrix,
// no Render Graph Normal), at each smoothing step's ends.
void checkGpu(const Case& c, const std::vector<V3>& cpuSides)
{
    const auto& points = c.points;
    const auto count = uint32_t(points.size());
    if (count < 2) return;
    auto position = [&](uint32_t i) { return gr::float3(points[i].x, points[i].y, points[i].z); };
    // As BuildMain: the points, then the strip's spare side directions (each a unit direction across the strip, or none).
    gr::Points.assign(count * 3, gr::float4());
    for (auto i = 0u; i < count; ++i) gr::Points[i * 3] = gr::float4(position(i), points[i].width);
    gr::LiberaRibbonStoreSpares(0, count - 1, false);
    auto spareBits = [&](uint32_t i) { return gr::asuint(gr::Points[i * 3 + 2].y); };
    for (auto i = 0u; i < count; ++i)
    {
        const auto spare = gr::LiberaTopologyStripUnpackSpare(spareBits(i));
        if (spareBits(i) == 0) continue;
        if (std::abs(len(v3(spare)) - 1.0) > 1e-4 ||
            std::abs(dot(v3(spare), v3(gr::LiberaRibbonSpareTangent(i, 0, count - 1, false)))) > 2e-3 ||
            gr::LiberaTopologyStripHasNormal(spareBits(i)))
            fail(c, ("gpu point " + std::to_string(i)).c_str(), "spare side direction not a unit direction across the strip");
    }
    for (auto steps = 1u; steps <= 4u; steps += 3u)
    {
        for (auto plane = 0u; plane < 2u; ++plane)
        {
            for (auto a = 0u; a + 1 < count; ++a)
            {
                const auto b = a + 1;
                if (gr::LiberaTopologyStripSegmentEmpty(position(a), position(b))) continue; // as GpuTopologyDraw
                gr::float3 sideAt[2];
                for (auto smoothing = 0u; smoothing < steps; ++smoothing)
                {
                    for (auto end = 0u; end < 2u; ++end)
                    {
                        const auto t = float(smoothing + end) / float(steps);
                        gr::float3 derivative;
                        const auto p0 = position(gr::LiberaTopologyStripBefore(a, 0, count - 1, false));
                        const auto p3 = position(gr::LiberaTopologyStripAfter(b, 0, count - 1, false));
                        const auto host = gr::LiberaTopologyStripCurve(p0, position(a), position(b), p3, t, derivative);
                        const auto width = gr::lerp(points[a].width, points[b].width, t);
                        const auto tangent = gr::LiberaTopologyStripSafeNormal(derivative, gr::float3(1.0f, 0.0f, 0.0f));
                        const auto reference = c.facing == 1 ? gr::float3(float(c.camera.x), float(c.camera.y), float(c.camera.z)) - host
                            : c.facing == 2 ? gr::float3(float(c.camera.x), float(c.camera.y), float(c.camera.z))
                                            : gr::float3(float(c.up.x), float(c.up.y), float(c.up.z));
                        const auto spare = gr::LiberaTopologyStripParallel(tangent, reference)
                            ? gr::LiberaTopologyStripSpare(spareBits(a), spareBits(b), t) : gr::float3(0, 0, 0);
                        auto side = gr::LiberaTopologyStripSide(tangent, reference, spare, plane);
                        if (t > 0 && t < 1)
                            side = gr::LiberaTopologyStripHold(side, tangent, reference,
                                gr::LiberaTopologyStripGuide(p0, position(a), position(b), p3, t), plane);
                        sideAt[end] = side;
                        const auto half = 0.5f * width;
                        const auto left = v3(host - side * half);
                        const auto right = v3(host + side * half);
                        const auto where = "gpu steps " + std::to_string(steps) + " plane " + std::to_string(plane) +
                            " segment " + std::to_string(a) + " t " + std::to_string(t);
                        if (!finite(left) || !finite(right))
                        {
                            fail(c, where.c_str(), "corner not finite");
                            continue;
                        }
                        const auto coordinate = std::max({std::abs(double(host.x)), std::abs(double(host.y)), std::abs(double(host.z))});
                        if (!(width >= 0.0f) || !widthMatches(len(right - left), width, coordinate))
                            fail(c, where.c_str(), "width " + std::to_string(len(right - left)) + " for " + std::to_string(width));
                        if (len(v3(derivative)) > 0 && std::abs(dot(v3(side), v3(tangent))) > 1e-3)
                            fail(c, where.c_str(), "side not perpendicular to the strip");
                        // At a built point (no smoothing), the GPU strip takes the CPU strip's side, up to its sign.
                        if (steps == 1 && plane == 0 && !cpuSides.empty() && width > 1e-6f)
                        {
                            const auto order = distinctOrder(points);
                            if (order.size() == points.size())
                            {
                                const auto k = end == 0 ? a : b;
                                if (k < cpuSides.size() && std::abs(std::abs(dot(cpuSides[k], v3(side))) - 1.0) > 1e-3)
                                {
                                    ++notes;
                                    std::fprintf(stderr, "NOTE %s [%s]: GPU side differs from the CPU side (dot %.4f)\n",
                                        c.name.c_str(), where.c_str(), dot(cpuSides[k], v3(side)));
                                }
                            }
                        }
                    }
                    if (dot(v3(sideAt[0]), v3(sideAt[1])) < 0)
                        fail(c, ("gpu steps " + std::to_string(steps) + " plane " + std::to_string(plane) + " segment " +
                                    std::to_string(a)).c_str(), "bow-tie: the side turns more than 90 degrees within one quad");
                }
            }
        }
    }
}
#endif

#if defined(LIBERAFX_RIBBON_GPU_STRIP)
// #408: two neighbouring quads share an edge: the end of one and the start of the next place the same two corners, bit by
// bit (either way round: at a fold back left and right change places), also far from the origin. Otherwise single pixels
// between them are left out or drawn twice.
void checkJoints(const Case& c, V3 offset)
{
    const auto count = uint32_t(c.points.size());
    if (count < 3 || distinctOrder(c.points).size() != count) return;
    auto position = [&](uint32_t i) { return gr::float3(float(c.points[i].x + offset.x), float(c.points[i].y + offset.y),
        float(c.points[i].z + offset.z)); };
    for (auto i = 1u; i < count; ++i)
        if (gr::LiberaTopologyStripSegmentEmpty(position(i - 1), position(i))) return; // the offset rounds them together
    gr::Points.assign(count * 3, gr::float4());
    for (auto i = 0u; i < count; ++i) gr::Points[i * 3] = gr::float4(position(i), c.points[i].width);
    gr::LiberaRibbonStoreSpares(0, count - 1, false);
    auto bits = [&](uint32_t i) { return gr::asuint(gr::Points[i * 3 + 2].y); };
    struct Edge { gr::float3 left, right; };
    auto edge = [&](uint32_t a, uint32_t smoothing, uint32_t end, uint32_t steps, uint32_t plane)
    {
        const auto t = gr::LiberaTopologyStripPlace(smoothing, end, steps);
        gr::float3 derivative;
        const auto p0 = position(gr::LiberaTopologyStripBefore(a, 0, count - 1, false));
        const auto p3 = position(gr::LiberaTopologyStripAfter(a + 1, 0, count - 1, false));
        const auto host = gr::LiberaTopologyStripCurve(p0, position(a), position(a + 1), p3, t, derivative);
        const auto tangent = gr::LiberaTopologyStripSafeNormal(derivative, gr::float3(1.0f, 0.0f, 0.0f));
        const auto camera = gr::float3(float(c.camera.x + offset.x), float(c.camera.y + offset.y), float(c.camera.z + offset.z));
        const auto reference = c.facing == 1 ? camera - host
            : c.facing == 2 ? gr::float3(float(c.camera.x), float(c.camera.y), float(c.camera.z))
                            : gr::float3(float(c.up.x), float(c.up.y), float(c.up.z));
        const auto spare = gr::LiberaTopologyStripParallel(tangent, reference)
            ? gr::LiberaTopologyStripSpare(bits(a), bits(a + 1), t) : gr::float3(0, 0, 0);
        auto side = gr::LiberaTopologyStripSide(tangent, reference, spare, plane);
        if (t > 0 && t < 1)
            side = gr::LiberaTopologyStripHold(side, tangent, reference,
                gr::LiberaTopologyStripGuide(p0, position(a), position(a + 1), p3, t), plane);
        const auto half = 0.5f * gr::LiberaTopologyStripBetween(c.points[a].width, c.points[a + 1].width, t);
        return Edge{host + side * -half, host + side * half};
    };
    auto same = [](const gr::float3& a, const gr::float3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    for (auto steps = 1u; steps <= 4u; ++steps)
        for (auto plane = 0u; plane < 2u; ++plane)
            for (auto quad = 1u; quad < (count - 1) * steps; ++quad)
            {
                const auto before = edge((quad - 1) / steps, (quad - 1) % steps, 1, steps, plane);
                const auto after = edge(quad / steps, quad % steps, 0, steps, plane);
                if ((same(before.left, after.left) && same(before.right, after.right)) ||
                    (same(before.left, after.right) && same(before.right, after.left))) continue;
                fail(c, ("gpu joint, steps " + std::to_string(steps) + " plane " + std::to_string(plane) + " quad " +
                            std::to_string(quad) + " offset " + std::to_string(offset.x)).c_str(),
                    "the two quads do not share their edge");
            }
}

// A ring's seam (its last point, the first again) holds the first point's spare direction, and a point with a Render
// Graph Normal keeps it.
void checkRing()
{
    const Case c{"ring"};
    const V3 ring[] = {{0, 0, 0}, {0, 1, 0}, {0, 2, 0}, {1, 3, 1}, {2, 1, 0}, {0, 0, 0}};
    gr::Points.assign(18, gr::float4());
    for (auto i = 0u; i < 6; ++i) gr::Points[i * 3] = gr::float4(float(ring[i].x), float(ring[i].y), float(ring[i].z), 1);
    const auto normal = gr::asfloat(gr::LiberaTopologyStripPackNormal(gr::float3(0, 0, 1)));
    gr::Points[2 * 3 + 2].y = normal;
    gr::LiberaRibbonStoreSpares(0, 5, true);
    for (auto i = 0u; i < 6; ++i)
        if (i != 2 && len(v3(gr::LiberaTopologyStripUnpackSpare(gr::asuint(gr::Points[i * 3 + 2].y)))) < 0.99)
            fail(c, ("gpu point " + std::to_string(i)).c_str(), "no spare side direction");
    if (gr::asuint(gr::Points[2].y) != gr::asuint(gr::Points[17].y)) fail(c, "gpu seam", "not the first point's spare direction");
    if (gr::asuint(gr::Points[8].y) != gr::asuint(normal)) fail(c, "gpu point 2", "its Normal was replaced");
}
#endif

std::vector<Case> cases()
{
    std::vector<Case> all;
    const auto line = [](V3 from, V3 to, int n, float width)
    {
        std::vector<LiberaRibbonPoint> points;
        for (auto i = 0; i < n; ++i) points.push_back(point(from + (to - from) * (double(i) / (n - 1)), width));
        return points;
    };
    const double degree = 3.14159265358979323846 / 180.0;
    // Straight at the camera (camera at z = -10) from far to near, and away from it; exactly on the view axis and
    // tilted by 0.01 and 1e-5 degrees.
    for (const auto tilt : {0.0, 0.01 * degree, 1e-5 * degree})
    {
        const V3 offset{std::sin(tilt) * 40.0, 0, 0};
        all.push_back({"toward camera tilt " + std::to_string(tilt / degree), line(V3{0, 0, 30} + offset, {0, 0, -9}, 8, 1)});
        all.push_back({"away from camera tilt " + std::to_string(tilt / degree), line({0, 0, -9}, V3{0, 0, 30} + offset, 8, 1)});
        auto ortho = all.back();
        ortho.name = "orthographic along view tilt " + std::to_string(tilt / degree);
        ortho.facing = 2;
        ortho.camera = {0, 0, -1};
        all.push_back(ortho);
    }
    // A curve whose direction turns through the view direction (the camera sees the strip end-on mid-way).
    {
        Case c{"curve turning through the view"};
        for (auto i = 0; i <= 16; ++i)
        {
            const auto a = (i / 16.0 - 0.5) * 60.0 * degree;
            c.points.push_back(point({std::sin(a) * 20.0, 0, 20.0 - std::cos(a) * 20.0 + 5.0}, 1));
        }
        c.camera = {0, 0, -30};
        all.push_back(c);
    }
    // Through and behind the camera.
    all.push_back({"through the camera", line({0, 0, 10}, {0, 0, -30}, 9, 1)});
    {
        Case c{"point at the camera", {point({-1, 0, -10}, 1), point({0, 0, -10}, 1), point({1, 0, -10}, 1)}};
        all.push_back(c);
    }
    all.push_back({"behind the camera", line({1, 0, -20}, {1, 0, -40}, 5, 1)});
    // Repeated, collinear and folded points.
    all.push_back({"repeated points", {point({0, 0, 0}, 1), point({0, 0, 0}, 1), point({1, 0, 0}, 1), point({1, 0, 0}, 1),
                                         point({2, 0, 0}, 1)}});
    all.push_back({"all points repeated", {point({3, 0, 0}, 1), point({3, 0, 0}, 1), point({3, 0, 0}, 1)}});
    all.push_back({"fold back 180", {point({0, 0, 0}, 1), point({1, 0, 0}, 1), point({0, 0, 0}, 1), point({1, 0, 0}, 1)}});
    all.push_back({"fold back nearly 180", {point({0, 0, 0}, 1), point({1, 0, 0}, 1), point({0, 1e-4f, 0}, 1)}});
    all.push_back({"fold back along view", {point({0, 0, 0}, 1), point({0, 0, 5}, 1), point({0, 0, 0}, 1)}});
    // Widths.
    all.push_back({"width 0", line({0, 0, 0}, {4, 1, 0}, 5, 0)});
    all.push_back({"width tiny", line({0, 0, 0}, {4, 1, 0}, 5, 1e-30f)});
    all.push_back({"width huge", line({0, 0, 0}, {4, 1, 0}, 5, 1e30f)});
    all.push_back({"width near float max", line({0, 0, 0}, {4, 1, 0}, 5, FLT_MAX / 4)});
    // Far from the origin, still along the view.
    {
        Case c{"far along view", line({1e6, 0, 1e6 + 30}, {1e6, 0, 1e6 - 9}, 8, 1)};
        c.camera = {1e6, 0, 1e6 - 10};
        all.push_back(c);
    }
    // Fixed up parallel to the strip (a vertical ribbon with up = Y).
    {
        Case c{"up parallel to the strip", line({0, -5, 0}, {0, 5, 0}, 6, 1)};
        c.facing = 0;
        all.push_back(c);
        c.name = "up parallel then turning";
        c.points.push_back(point({1, 6, 0}, 1));
        c.points.push_back(point({2, 6, 0}, 1));
        all.push_back(c);
        // The same strip built the other way round, turning to another side, with a down reference, and off the axes
        // (where a parallel reference leaves only float rounding).
        std::reverse(c.points.begin(), c.points.end());
        c.name = "turning then up parallel";
        all.push_back(c);
        c.up = {0, -1, 0};
        c.name = "turning then down parallel";
        all.push_back(c);
        c.up = {0, 1, 0};
        c.points = line({0, -5, 0}, {0, 5, 0}, 6, 1);
        c.points.push_back(point({0, 6, 1}, 1));
        c.points.push_back(point({0, 6, 2}, 1));
        c.name = "up parallel then turning to z";
        all.push_back(c);
        c.up = {0.3, 0.7, -0.2};
        c.points = line({0, 0, 0}, V3{0.3, 0.7, -0.2} * 7.0, 8, 1);
        c.points.push_back(point({3, 5, 1}, 1));
        c.points.push_back(point({4, 5, 2}, 1));
        c.name = "oblique up parallel then turning";
        all.push_back(c);
        std::reverse(c.points.begin(), c.points.end());
        c.name = "turning then oblique up parallel";
        all.push_back(c);
    }
    // #301: the strip runs straight at the camera, then turns away (and the other way round).
    {
        Case c{"toward camera then turning", line({0, 0, 30}, {0, 0, 0}, 6, 1)};
        c.points.push_back(point({1, 1, -2}, 1));
        c.points.push_back(point({3, 2, -2}, 1));
        all.push_back(c);
        std::reverse(c.points.begin(), c.points.end());
        c.name = "turning then away from camera";
        all.push_back(c);
    }
    // Two cameras (#285 per view): only the second sees the strip end-on.
    {
        Case c{"second camera sees it end-on", line({0, 0, 30}, {0, 0, -9}, 8, 1)};
        c.camera = {10, 0, 10};
        all.push_back(c);
        c.name = "second camera end-on (view 2)";
        c.camera = {0, 0, -10};
        all.push_back(c);
    }
    return all;
}
} // namespace

int main()
{
    for (const auto& c : cases())
    {
        const auto sides = checkCpu(c);
#if defined(LIBERAFX_RIBBON_GPU_STRIP)
        checkGpu(c, sides);
        for (const auto offset : {0.0, 100.0, 1000.0}) checkJoints(c, {offset, 0, offset});
#else
        (void)sides;
#endif
    }
#if defined(LIBERAFX_RIBBON_GPU_STRIP)
    checkRing();
#endif
    std::fprintf(stderr, "%d failures, %d notes\n", failures, notes);
    LIBERAFX_CHECK(failures == 0);
    LIBERAFX_CHECK(notes == 0); // the GPU strip lies as the CPU strip does at every built point
    return 0;
}
