// #301: ribbons in hard geometry. A strip whose direction is parallel or nearly parallel to the view (flying straight
// at the camera or away from it), passing through or behind the camera, repeated points, straight runs, folds back
// (180 degrees), and widths from 0 to huge. Every case must give finite corners, the strip's width across each point
// (never negative), a side perpendicular to the strip and, on the CPU strip, no bow-tie between neighbouring points.
// The GPU strip geometry is checked from GpuTopologyStrip.lsl itself (compiled as C++, see tests/cmake/ribbon.cmake),
// with the corner placement of GpuTopologyStripCorner.lsl; it must place the same corners as the CPU strip wherever the CPU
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
#include "GpuInterpolateKernels.h"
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
        const auto sizing = libera_ribbon_generate_strip(c.points.data(), uint32_t(c.points.size()), nullptr, nullptr, &options,
            mode, 0, nullptr, 0, nullptr, 0, nullptr, &counts);
        if (sizing != LIBERA_OK && sizing != LIBERA_INSUFFICIENT_WORK)
        {
            fail(c, "cpu", "sizing failed: " + std::to_string(int(sizing)));
            continue;
        }
        std::vector<LiberaSpriteVertex> vertices(counts.vertices);
        std::vector<uint32_t> indices(counts.indices);
        const auto result = libera_ribbon_generate_strip(c.points.data(), uint32_t(c.points.size()), nullptr, nullptr, &options,
            mode, 0, vertices.data(), counts.vertices, indices.data(), counts.indices, nullptr, &counts);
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
                // #412: a corner held in a tight bend has its v cut with it, so v tells how much of the width is left.
                if (l.v < 0 || l.v > 0.5f || r.v < 0.5f || r.v > 1) fail(c, where.c_str(), "v outside its half");
                if (!widthMatches(len(across), p.width * (double(r.v) - l.v), coordinate))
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

// The strip as GpuTopology builds it (the points, then their spare side directions), and with pieces above 1 as
// GpuTopologyInterpolate turns it into more points: gr::Points then holds what the draw reads.
bool buildGpu(const Case& c, uint32_t pieces, uint32_t curve, V3 offset = {})
{
    const auto count = uint32_t(c.points.size());
    if (count < 2) return false;
    gr::Points.assign(count * 3, gr::float4());
    for (auto i = 0u; i < count; ++i)
    {
        const auto& p = c.points[i];
        gr::Points[i * 3] = gr::float4(float(p.x + offset.x), float(p.y + offset.y), float(p.z + offset.z), p.width);
        gr::Points[i * 3 + 2] = gr::float4(float(i), 0, gr::asfloat(0u), gr::asfloat(count - 1));
    }
    gr::LiberaRibbonStoreSpares(0, count - 1, false, 1);
    if (pieces == 1) return true;
    gr::interpolate::BuiltPoints = gr::Points;
    gr::interpolate::BuiltSegments.resize(count);
    for (auto i = 0u; i < count; ++i) gr::interpolate::BuiltSegments[i] = i;
    gr::interpolate::BuiltCounters = {count, count - 1, 0, 0, 0, 0, 0, 0};
    gr::interpolate::run(pieces, curve);
    return true;
}
constexpr uint32_t curves[] = {LIBERA_RIBBON_CURVE_CATMULL_ROM, LIBERA_RIBBON_CURVE_B_SPLINE, LIBERA_RIBBON_CURVE_LINEAR};
uint32_t curvePieces(uint32_t pieces, uint32_t curve) { return curve == LIBERA_RIBBON_CURVE_CATMULL_ROM ? pieces : 1; }
gr::float3 f3(V3 v) { return gr::float3(float(v.x), float(v.y), float(v.z)); }

// The corners GpuTopologyStripCorner.lsl places for an open strip (no Draw Matrix, no Render Graph Normal), with and without
// points of Interpolate between the built ones.
void checkGpu(const Case& c, const std::vector<V3>& cpuSides)
{
    const auto& points = c.points;
    const auto count = uint32_t(points.size());
    if (!buildGpu(c, 1, 0)) return;
    for (auto i = 0u; i < count; ++i)
    {
        const auto bits = gr::asuint(gr::Points[i * 3 + 2].y);
        if (bits == 0) continue;
        const auto spare = gr::LiberaTopologyStripUnpackSpare(bits);
        if (std::abs(len(v3(spare)) - 1.0) > 1e-4 ||
            std::abs(dot(v3(spare), v3(gr::LiberaRibbonSpareTangent(i, 0, count - 1, false, 1)))) > 2e-3 ||
            gr::LiberaTopologyStripHasNormal(bits))
            fail(c, ("gpu point " + std::to_string(i)).c_str(), "spare side direction not a unit direction across the strip");
    }
    const auto order = distinctOrder(points);
    for (const auto curve : curves)
        for (const auto pieces : {1u, 2u, 3u, 4u, 16u})
        {
            if (pieces == 1 && curve != 0) continue;
            buildGpu(c, pieces, curve);
            for (auto plane = 0u; plane < 2u; ++plane)
                for (auto a = 0u; a < (count - 1) * pieces; ++a)
                {
                    const auto where = "gpu curve " + std::to_string(curve) + " pieces " + std::to_string(pieces) + " plane " +
                        std::to_string(plane) + " quad " + std::to_string(a);
                    if (gr::LiberaTopologyStripSegmentEmpty(gr::Points[a * 3 + 3].xyz() - gr::Points[a * 3].xyz())) continue;
                    gr::float3 sideAt[2];
                    for (auto end = 0u; end < 2u; ++end)
                    {
                        const auto v = gr::corner(a, end, plane, curvePieces(pieces, curve), c.facing, f3(c.camera), f3(c.up));
                        sideAt[end] = v.side;
                        const auto left = v3(v.position - v.side * v.leftReach), right = v3(v.position + v.side * v.rightReach);
                        if (!finite(left) || !finite(right))
                        {
                            fail(c, where.c_str(), "corner not finite");
                            continue;
                        }
                        const auto coordinate = std::max({std::abs(double(v.position.x)), std::abs(double(v.position.y)), std::abs(double(v.position.z))});
                        if (!(v.leftReach >= 0.0f) || !(v.rightReach >= 0.0f) || v.leftReach > 0.5f * v.width || v.rightReach > 0.5f * v.width)
                            fail(c, where.c_str(), "a corner reaches further than half the width, or to the other side"); // #412
                        if (!(v.width >= 0.0f) || !widthMatches(len(right - left), double(v.leftReach) + v.rightReach, coordinate))
                            fail(c, where.c_str(), "width " + std::to_string(len(right - left)) + " for " + std::to_string(v.width));
                        if (std::abs(dot(v3(v.side), v3(v.tangent))) > 1e-3)
                            fail(c, where.c_str(), "side not perpendicular to the strip");
                        // At a built point the GPU strip takes the CPU strip's side, up to its sign.
                        const auto k = a + end;
                        if (pieces == 1 && plane == 0 && order.size() == points.size() && k < cpuSides.size() && v.width > 1e-6f &&
                            std::abs(std::abs(dot(cpuSides[k], v3(v.side))) - 1.0) > 1e-3)
                        {
                            ++notes;
                            std::fprintf(stderr, "NOTE %s [%s]: GPU side differs from the CPU side (dot %.4f)\n",
                                c.name.c_str(), where.c_str(), dot(cpuSides[k], v3(v.side)));
                        }
                    }
                    // At the tip of a fold of nearly 180 degrees the strip runs square to both its links: 90 degrees, up to rounding.
                    if (const auto turn = dot(v3(sideAt[0]), v3(sideAt[1])); turn < -0.01)
                        fail(c, where.c_str(), "bow-tie: the side turns more than 90 degrees within one quad (" + std::to_string(turn) + ")");
                }
        }
}

// #408: two neighbouring quads share an edge: the end of one and the start of the next place the same two corners, bit by
// bit (either way round: at a fold back left and right change places), also far from the origin. Otherwise single pixels
// between them are left out or drawn twice.
void checkJoints(const Case& c, V3 offset)
{
    const auto count = uint32_t(c.points.size());
    if (count < 3 || distinctOrder(c.points).size() != count) return;
    auto same = [](const gr::float3& a, const gr::float3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    for (const auto curve : curves)
        for (auto pieces = 1u; pieces <= 4u; ++pieces)
        {
            if (pieces == 1 && curve != 0) continue;
            buildGpu(c, pieces, curve, offset);
            const auto camera = c.facing == 1 ? f3(c.camera + offset) : f3(c.camera);
            auto empty = [&](uint32_t a) { return gr::LiberaTopologyStripSegmentEmpty(gr::Points[a * 3 + 3].xyz() - gr::Points[a * 3].xyz()); };
            for (auto plane = 0u; plane < 2u; ++plane)
                for (auto quad = 1u; quad < (count - 1) * pieces; ++quad)
                {
                    if (empty(quad - 1) || empty(quad)) continue; // rounded together far away: not drawn
                    struct Edge { gr::float3 left, right; };
                    auto edge = [&](uint32_t a, uint32_t end)
                    {
                        const auto v = gr::corner(a, end, plane, curvePieces(pieces, curve), c.facing, camera, f3(c.up));
                        return Edge{v.position - v.side * v.leftReach, v.position + v.side * v.rightReach};
                    };
                    const auto before = edge(quad - 1, 1), after = edge(quad, 0);
                    if ((same(before.left, after.left) && same(before.right, after.right)) ||
                        (same(before.left, after.right) && same(before.right, after.left))) continue;
                    fail(c, ("gpu joint, curve " + std::to_string(curve) + " pieces " + std::to_string(pieces) + " plane " +
                                std::to_string(plane) + " quad " + std::to_string(quad) + " offset " + std::to_string(offset.x)).c_str(),
                        "the two quads do not share their edge");
                }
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
    gr::LiberaRibbonStoreSpares(0, 5, true, 1);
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
