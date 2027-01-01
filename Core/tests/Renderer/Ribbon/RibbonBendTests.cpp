// #412: where a ribbon turns more tightly than half its width, the lines across it at neighbouring points cross. The quads
// between them turned over and lay on each other: a comb of bright pixels in a ribbon of light. A corner now stops where its
// line meets a neighbour's, and v is cut with it. Checked on the CPU strip and on the GPU strip geometry (GpuTopologyStrip.lsl
// itself with the corner placement of GpuTopologyStripCorner.lsl), with and without points of Interpolate:
// - no quad of a tight bend turns over, except the one at an open end, there no more than with the full width (and with the full width they do, so the shapes are tight enough to tell);
// - a straight or gently bent ribbon keeps its corners and v bit by bit;
// - CPU and GPU hold the same corners;
// - the edge of the picture (v) is the same on both, also where the engine's axes are LIBERA's in a mirror (#511, #494);
// - points with a Width Direction (#494) have the same edges on both, at their full width however tight the bend;
// - the point before a trail's head does not move its corners while the head's link is still short.
#include "liberafx/LiberaFX.h"
#include "../../TestCheck.h"
#include "GpuInterpolateKernels.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
namespace gr = liberafx::gpu_reference;
using Strip = std::vector<LiberaRibbonPoint>;
constexpr auto kLbPi = 3.14159265358979323846;
int failures = 0;
void check(bool condition, const std::string& what)
{
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what.c_str());
}

struct Shape
{
    std::string name;
    Strip points;
    bool tight = false;
    bool ring = false; // the last point is the first again
};
LiberaRibbonPoint at(double x, double y, double z, double width) { return {float(x), float(y), float(z), float(width), 1, 1, 1, 1}; }

Strip arc(double radius, double degrees, int count, double width)
{
    Strip points;
    for (auto i = 0; i < count; ++i)
    {
        const auto a = degrees * kLbPi / 180 * i / (count - 1);
        points.push_back(at(radius * std::sin(a), radius * (1 - std::cos(a)), 0, width));
    }
    return points;
}

std::vector<Shape> shapes()
{
    std::vector<Shape> all;
    auto add = [&](const char* name, bool tight, int count, auto place)
    {
        Shape shape{name, {}, tight};
        for (auto i = 0; i < count; ++i) shape.points.push_back(place(double(i) / (count - 1)));
        all.push_back(shape);
    };
    add("firework trail", true, 25, [](double t) { const auto x = 2 * t - 1; return at(0.75 * x, -1.5 * x * x, 0, 0.68); });
    add("wave", true, 33, [](double t) { return at(2 * t, 0.45 * std::sin(4 * kLbPi * t), 0, 0.68); });
    add("wave in depth", true, 33, [](double t) { return at(2 * t, 0.45 * std::sin(4 * kLbPi * t), 0.3 * t, 0.68); });
    add("tapering wave", true, 33, [](double t) { return at(2 * t, 0.45 * std::sin(4 * kLbPi * t), 0, 0.9 * (1 - t)); });
    all.push_back({"tight turn", arc(0.18, 270, 19, 0.68), true});
    all.push_back({"tight ring", arc(0.18, 360, 25, 0.68), true, true});
    all.back().points.back() = all.back().points.front();
    add("straight", false, 9, [](double t) { return at(3 * t, t, 0, 0.68); });
    add("straight, uneven", false, 9, [](double t) { return at(3 * t * t, t * t, 0, 0.68); });
    add("gentle wave", false, 33, [](double t) { return at(8 * t, 0.2 * std::sin(4 * kLbPi * t), 0, 0.4); });
    all.push_back({"gentle turn", arc(1.36, 270, 19, 0.68)});
    all.push_back({"gentle ring", arc(1.36, 360, 25, 0.68), false, true});
    all.back().points.back() = all.back().points.front();
    return all;
}

struct Edge
{
    gr::float3 left, right, fullLeft, fullRight;
    float leftV, rightV, half;
};
// How much of the quad between two edges looks the other way than the ribbon does (twice the area of such triangles, 0 for
// none). The camera looks along z.
double turnedOver(const gr::float3& l0, const gr::float3& r0, const gr::float3& l1, const gr::float3& r1, float sign)
{
    const auto area = [](const gr::float3& a, const gr::float3& b, const gr::float3& c)
    { return (double(b.x) - a.x) * (double(c.y) - a.y) - (double(b.y) - a.y) * (double(c.x) - a.x); };
    const auto over = std::max(0.0, -sign * area(l0, r0, l1)) + std::max(0.0, -sign * area(l1, r0, r1));
    return over > 1e-6 ? over : 0;
}

void checkEdges(const std::string& name, const Shape& shape, const std::vector<std::pair<Edge, Edge>>& quads, float sign)
{
    auto folds = 0, foldsFull = 0;
    for (auto k = std::size_t{}; k < quads.size(); ++k)
    {
        const auto& [a, b] = quads[k];
        const auto over = turnedOver(a.left, a.right, b.left, b.right, sign), overFull = turnedOver(a.fullLeft, a.fullRight, b.fullLeft, b.fullRight, sign);
        // The end of an open strip gives way alone, so its one quad may keep a fold, never a larger one than before.
        const auto end = !shape.ring && (k == 0 || k + 1 == quads.size());
        folds += end ? over > overFull + 1e-6 : over > 0;
        foldsFull += overFull > 0;
        if (shape.tight) continue;
        const auto same = [](const gr::float3& p, const gr::float3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
        check(same(a.left, a.fullLeft) && same(a.right, a.fullRight) && same(b.left, b.fullLeft) && same(b.right, b.fullRight) &&
                a.leftV == 0.0f && a.rightV == 1.0f && b.leftV == 0.0f && b.rightV == 1.0f,
            name + ": a gentle ribbon does not keep its corners");
    }
    check(folds == 0, name + ": " + std::to_string(folds) + " quads turn over");
    check(shape.tight == (foldsFull > 0), name + ": with the full width " + std::to_string(foldsFull) + " quads turn over");
}

std::vector<Edge> cpu(const Shape& shape, uint32_t mode)
{
    LiberaRibbonOptions options{};
    options.facing = 2;
    options.cameraZ = -1;
    const auto count = uint32_t(shape.points.size());
    const auto flags = shape.ring ? uint32_t(LIBERA_RIBBON_STRIP_CLOSED) : 0u;
    LiberaRibbonCounts counts{};
    libera_ribbon_generate_strip(shape.points.data(), count, nullptr, nullptr, &options, mode, flags, nullptr, 0, nullptr, 0, nullptr, &counts);
    std::vector<LiberaSpriteVertex> vertices(counts.vertices);
    std::vector<uint32_t> indices(counts.indices);
    check(libera_ribbon_generate_strip(shape.points.data(), count, nullptr, nullptr, &options, mode, flags, vertices.data(), counts.vertices,
              indices.data(), counts.indices, nullptr, &counts) == LIBERA_OK && counts.vertices == count * 2 * (mode + 1), shape.name + ": the CPU strip");
    std::vector<Edge> edges;
    for (auto k = 0u; k < counts.vertices / 2; ++k)
    {
        const auto& l = vertices[k * 2];
        const auto& r = vertices[k * 2 + 1];
        const auto& p = shape.points[k % count];
        const gr::float3 left(l.x, l.y, l.z), right(r.x, r.y, r.z), place(p.x, p.y, p.z);
        const auto side = gr::LiberaTopologyStripSafeNormal(right - left, gr::float3(0, 0, 0));
        const auto half = 0.5f * p.width;
        // The full corners: those drawn when nothing is held.
        const auto held = l.v != 0.0f || r.v != 1.0f;
        edges.push_back({left, right, held ? place - side * half : left, held ? place + side * half : right, l.v, r.v, half});
    }
    return edges;
}

void run(const Shape& shape)
{
    const auto count = uint32_t(shape.points.size());
    const auto strip = cpu(shape, 0);
    std::vector<std::pair<Edge, Edge>> quads;
    for (auto k = 0u; k + 1 < count; ++k) quads.push_back({strip[k], strip[k + 1]});
    // Left is on the other side than the camera's x runs: the sign of an unfolded quad, from the ribbon's first one.
    const auto signOf = [](const Edge& a, const Edge& b)
    {
        const auto along = b.left + b.right - a.left - a.right, across = a.fullRight - a.fullLeft;
        return across.x * along.y - across.y * along.x < 0 ? -1.0f : 1.0f;
    };
    checkEdges(shape.name + " [cpu]", shape, quads, signOf(quads[0].first, quads[0].second));

    for (const auto pieces : {1u, 2u, 4u, 16u})
        for (const auto curve : {uint32_t(LIBERA_RIBBON_CURVE_CATMULL_ROM), uint32_t(LIBERA_RIBBON_CURVE_B_SPLINE)})
        {
            if (pieces == 1 && curve != LIBERA_RIBBON_CURVE_CATMULL_ROM) continue;
            gr::Points.assign(count * 3, gr::float4());
            const auto firstWord = gr::asfloat(shape.ring ? 0x80000000u : 0u);
            for (auto i = 0u; i < count; ++i)
            {
                const auto& p = shape.points[i];
                gr::Points[i * 3] = gr::float4(p.x, p.y, p.z, p.width);
                gr::Points[i * 3 + 2] = gr::float4(float(i), 0, firstWord, gr::asfloat(count - 1));
            }
            gr::LiberaRibbonStoreSpares(0, count - 1, shape.ring, 1);
            if (pieces > 1)
            {
                gr::interpolate::BuiltPoints = gr::Points;
                gr::interpolate::BuiltSegments.resize(count);
                for (auto i = 0u; i < count; ++i) gr::interpolate::BuiltSegments[i] = i;
                gr::interpolate::BuiltCounters = {count, count - 1, 0, 0, 0, 0, 0, 0};
                gr::interpolate::run(pieces, curve);
            }
            const auto name = shape.name + " [gpu, curve " + std::to_string(curve) + ", pieces " + std::to_string(pieces) + "]";
            const auto edge = [&](uint32_t a, uint32_t end)
            {
                const auto v = gr::corner(a, end, 0, curve == LIBERA_RIBBON_CURVE_CATMULL_ROM ? pieces : 1, 2, gr::float3(0, 0, -1), gr::float3(0, 1, 0));
                const auto half = 0.5f * v.width;
                return Edge{v.position - v.side * v.leftReach, v.position + v.side * v.rightReach, v.position - v.side * half,
                    v.position + v.side * half, gr::LiberaTopologyStripAcross(v.leftReach, half, 0), gr::LiberaTopologyStripAcross(v.rightReach, half, 1), half};
            };
            quads.clear();
            for (auto a = 0u; a < (count - 1) * pieces; ++a) quads.push_back({edge(a, 0), edge(a, 1)});
            checkEdges(name, shape, quads, signOf(quads[0].first, quads[0].second));
            if (pieces != 1) continue;
            for (auto k = 0u; k + 1 < count; ++k) // the CPU strip's corners, whichever of the two is its left
            {
                const auto near = [](const gr::float3& p, const gr::float3& q) { return gr::length(p - q) < 1e-4f; };
                const auto& g = quads[k].first;
                const auto& c = strip[k];
                check((near(g.left, c.left) && near(g.right, c.right) && std::abs(g.leftV - c.leftV) < 1e-3f && std::abs(g.rightV - c.rightV) < 1e-3f) ||
                        (near(g.left, c.right) && near(g.right, c.left) && std::abs(g.leftV + c.rightV - 1) < 1e-3f && std::abs(g.rightV + c.leftV - 1) < 1e-3f),
                    name + ": point " + std::to_string(k) + " is not held as on the CPU");
            }
        }
}

// A trail's head comes closer to the last laid point than any other link is long. In a gentle turn the laid points keep
// their full width all the time; in a tight one their reach changes little from one of 100 places of the head to the next.
void head()
{
    for (const auto radius : {1.36, 0.17})
    {
        std::vector<float> before;
        for (auto place = 1; place <= 100; ++place)
        {
            const auto laid = 12;
            const auto turn = 0.2 / radius; // per link
            Shape shape{"trail head", {}};
            for (auto i = 0; i < laid; ++i) shape.points.push_back(at(radius * std::cos(i * turn), radius * std::sin(i * turn), 0, 0.68));
            const auto t = place / 100.0, a = (laid - 1) * turn, b = laid * turn;
            shape.points.push_back(at(radius * (std::cos(a) + (std::cos(b) - std::cos(a)) * t), radius * (std::sin(a) + (std::sin(b) - std::sin(a)) * t), 0, 0.68));
            std::vector<float> reach;
            const auto edges = cpu(shape, 0);
            for (auto k = 0; k < laid; ++k) reach.push_back(edges[k].rightV - edges[k].leftV);
            for (auto k = 0; k < laid; ++k)
            {
                if (radius > 1) check(reach[k] == 1.0f, "gentle trail: laid point " + std::to_string(k) + " is held while the head is at " + std::to_string(t));
                else if (!before.empty())
                    check(std::abs(reach[k] - before[k]) < 0.03f, "tight trail: the width of laid point " + std::to_string(k) + " jumps by " + std::to_string(reach[k] - before[k]) + " at " + std::to_string(t));
            }
            before = reach;
        }
    }
}

// #494: each point its own Width Direction, one of them zero (today's rule), in a flat and in a cross ribbon.
void slanted(const Shape& shape)
{
    const auto count = uint32_t(shape.points.size());
    std::vector<float> directions;
    for (auto i = 0u; i < count; ++i)
    {
        const auto a = 0.7 * i;
        const auto none = i == 2;
        for (const auto lane : {std::cos(a), std::sin(a), 0.5}) directions.push_back(none ? 0.0f : float(3 * lane));
    }
    LiberaRibbonOptions options{};
    options.facing = 2;
    options.cameraZ = -1;
    LiberaRibbonCounts counts{};
    std::vector<LiberaSpriteVertex> vertices(count * 4);
    std::vector<uint32_t> indices(count * 12);
    check(libera_ribbon_generate_strip(shape.points.data(), count, nullptr, directions.data(), &options, 1, 0, vertices.data(), count * 4,
              indices.data(), count * 12, nullptr, &counts) == LIBERA_OK && counts.vertices == count * 4, shape.name + ": the slanted CPU strip");
    gr::Points.assign(count * 3, gr::float4());
    for (auto i = 0u; i < count; ++i)
    {
        const auto& p = shape.points[i];
        const auto bits = gr::LiberaTopologyStripPackWidth(gr::float3(directions[i * 3], directions[i * 3 + 1], directions[i * 3 + 2]));
        check((bits != 0) == (i != 2) && !gr::LiberaTopologyStripHasNormal(bits), shape.name + ": the packed Width Direction");
        gr::Points[i * 3] = gr::float4(p.x, p.y, p.z, p.width);
        gr::Points[i * 3 + 2] = gr::float4(float(i), gr::asfloat(bits), gr::asfloat(0u), gr::asfloat(count - 1));
    }
    gr::LiberaRibbonStoreSpares(0, count - 1, false, 1); // leaves them
    for (auto plane = 0u; plane < 2; ++plane)
        for (auto i = 0u; i < count; ++i)
        {
            if (i == 2) continue;
            const auto v = i + 1 < count ? gr::corner(i, 0, plane, 1, 2, gr::float3(0, 0, -1), gr::float3(0, 1, 0))
                                         : gr::corner(i - 1, 1, plane, 1, 2, gr::float3(0, 0, -1), gr::float3(0, 1, 0));
            const auto& l = vertices[(plane * count + i) * 2];
            const auto& r = vertices[(plane * count + i) * 2 + 1];
            const auto half = 0.5f * v.width;
            const gr::float3 left(l.x, l.y, l.z), right(r.x, r.y, r.z), a = v.position - v.side * half, b = v.position + v.side * half;
            // The packed direction is some 0.001 from the author's. Plane 1 turns it about the tangent, which makes that larger
            // the nearer the two are to parallel; and the CPU keeps that plane's sign along the strip (#301), so left may be right.
            const auto given = gr::LiberaTopologyStripUnpackWidth(gr::asuint(gr::Points[i * 3 + 2].y));
            const auto apart = plane == 0 ? 1.0f : gr::length(gr::cross(v.tangent, given));
            const auto near = [&](const gr::float3& p, const gr::float3& q) { return gr::length(p - q) <= 1e-6f + 2e-3f * v.width / apart; };
            check(v.leftReach == half && v.rightReach == half && ((near(a, left) && near(b, right)) || (plane == 1 && near(a, right) && near(b, left))),
                shape.name + ": plane " + std::to_string(plane) + ", slanted point " + std::to_string(i) + " is not as on the CPU");
        }
}

// Which corner has v = 1: the CPU strip in LIBERA's axes against the GPU strip in the engine's, which may be a mirror of them.
void pictureEdges()
{
    LiberaRibbonOptions options{};
    options.facing = 2;
    options.cameraZ = -1;
    const auto unit = [](const gr::float3& v) { return v * (1 / gr::length(v)); };
    const auto tangent = unit(gr::float3(0.2f, 1, 0.3f));
    const LiberaRibbonPoint strip[2] = {at(0, 0, 0, 1), at(tangent.x, tangent.y, tangent.z, 1)};
    for (const auto mirror : {false, true})
        for (const auto sign : {0.0f, 1.0f, -1.0f}) // of the Width Direction; 0: none
        {
            const auto host = [&](const gr::float3& v) { return gr::float3(v.x, v.y, mirror ? -v.z : v.z); };
            const auto given = unit(gr::float3(0.8f, 0.1f, 0.6f)) * sign;
            const float directions[6] = {given.x, given.y, given.z, given.x, given.y, given.z};
            LiberaSpriteVertex vertices[8];
            uint32_t indices[12];
            LiberaRibbonCounts counts{};
            check(libera_ribbon_generate_strip(strip, 2, nullptr, directions, &options, 1, 0, vertices, 8, indices, 12, nullptr, &counts) == LIBERA_OK &&
                counts.vertices == 8, "the strip of two planes");
            for (auto plane = 0u; plane < 2; ++plane)
            {
                const auto side = sign != 0 ? gr::LiberaTopologyStripGiven(host(given), host(tangent), plane)
                    : gr::LiberaTopologyStripSide(host(tangent), host(gr::float3(0, 0, -1)), gr::float3(0, 0, 0), plane);
                const auto edge = gr::LiberaTopologyStripEdge(1u, plane, sign != 0, host(gr::float3(1, 0, 0)), host(gr::float3(0, 1, 0)), host(gr::float3(0, 0, 1)));
                const auto &zero = vertices[plane * 4], &one = vertices[plane * 4 + 1];
                const auto along = gr::dot(host(gr::float3(one.x - zero.x, one.y - zero.y, one.z - zero.z)), side);
                check(zero.v == 0 && one.v == 1 && std::abs(std::abs(along) - 1) < 1e-4f && (along > 0) == (edge == 1u),
                    "plane " + std::to_string(plane) + ", Width Direction " + std::to_string(int(sign)) + (mirror ? ", mirrored" : "") + ": the picture is the other way round than on the CPU");
            }
        }
}
} // namespace

int main()
{
    pictureEdges();
    for (const auto& shape : shapes())
    {
        run(shape);
        cpu(shape, 1); // a cross ribbon is made too
        if (!shape.ring) slanted(shape);
    }
    head();
    std::fprintf(stderr, "%d failures\n", failures);
    LIBERAFX_CHECK(failures == 0);
    return 0;
}
