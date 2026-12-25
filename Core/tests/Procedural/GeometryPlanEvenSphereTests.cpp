// #479: Even Sphere and Even Hemisphere. Their points are spread evenly over the ball and their triangles close it.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <vector>

namespace even_sphere_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using Place = std::array<float, 3>;

static auto step(std::uint32_t shape, std::uint32_t segments, std::uint32_t flags = 0) -> Step
{
    auto out = Step{};
    auto& d = out.shape;
    d.version = 1; d.shape = shape; d.segmentsU = segments; d.segmentsV = 1;
    d.size[0] = d.size[1] = d.size[2] = 2;
    if (shape == LIBERA_SHAPE_EVEN_HEMISPHERE) d.size[1] = 1; // half of a ball with the radius 1
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = .08f;
    d.pivotMode = LIBERA_PIVOT_ORIGIN;
    d.flags = flags;
    return out;
}

static auto create(const Step& one) -> Instance
{
    auto plan = Plan{};
    auto out = Instance{};
    LIBERAFX_CHECK(Plan::create(&one, 1, {}, plan) == Result::Ok);
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    return out;
}

static auto distance(const Place& a, const Place& b) -> double
{
    return std::sqrt((double{a[0]} - b[0]) * (double{a[0]} - b[0]) + (double{a[1]} - b[1]) * (double{a[1]} - b[1]) +
        (double{a[2]} - b[2]) * (double{a[2]} - b[2]));
}

static void check(std::uint32_t segments, bool half, bool capped)
{
    const auto one = step(half ? LIBERA_SHAPE_EVEN_HEMISPHERE : LIBERA_SHAPE_EVEN_SPHERE, segments, capped ? LIBERA_PROCEDURAL_CAPPED : 0u);
    const auto instance = create(one);
    const auto view = instance.view();
    auto counts = Counts{};
    LIBERAFX_CHECK(predict(&one, 1, {}, counts) == Result::Ok);
    LIBERAFX_CHECK(counts.vertices == view.vertexCount && counts.indices == view.indexCount);

    const auto place = [&](std::uint32_t vertex) -> Place {
        const auto& p = view.vertices[vertex].position;
        return {p[0], p[1], p[2]};
    };
    auto places = std::map<Place, std::uint32_t>{};
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto p = place(i);
        places.emplace(p, i);
        const auto& n = view.vertices[i].normal;
        const auto radius = distance(p, {0, 0, 0});
        const auto cap = capped && p[1] == 0 && n[1] < -.99f;
        LIBERAFX_CHECK(cap || std::abs(radius - 1) < 1.e-6);
        LIBERAFX_CHECK(cap || p[0] * n[0] + p[1] * n[1] + p[2] * n[2] > .7f);
        LIBERAFX_CHECK(!half || p[1] >= 0);
    }
    // Vertices of one place have the very same numbers: the count of places is the count of an icosahedron's divisions.
    const auto n = half ? segments + segments % 2 : segments;
    LIBERAFX_CHECK(places.size() == (half ? 5 * n * n + 5 * n / 2 + 1 + (capped ? 1 : 0) : 10 * n * n + 2));

    LIBERAFX_CHECK(capped || view.vertexCount == places.size()); // one point for each place, so particles on them are never double

    // An edge is used once in each direction, or it is on the open rim. No triangle faces in.
    auto edges = std::map<std::pair<Place, Place>, std::uint32_t>{};
    auto volume = 0.0, longest = 0.0, shortest = 1.e9;
    for (auto i = 0u; i < view.indexCount; i += 3)
    {
        const auto a = place(view.indices[i]), b = place(view.indices[i + 1]), c = place(view.indices[i + 2]);
        const auto part = (a[0] * (double{b[1]} * c[2] - double{b[2]} * c[1]) + a[1] * (double{b[2]} * c[0] - double{b[0]} * c[2]) +
            a[2] * (double{b[0]} * c[1] - double{b[1]} * c[0])) / 6;
        const auto cap = capped && a[1] == 0 && b[1] == 0 && c[1] == 0;
        LIBERAFX_CHECK(cap || part > 0);
        volume += part;
        for (const auto& edge : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}})
        {
            LIBERAFX_CHECK(++edges[edge] == 1);
            if (cap) continue;
            longest = std::max(longest, distance(edge.first, edge.second));
            shortest = std::min(shortest, distance(edge.first, edge.second));
        }
        if (cap) continue;
        // The picture lies on the half ball without a seam: neighbours have places near each other in it.
        const auto apart = [&](std::uint32_t lane) {
            const auto at = [&](std::uint32_t corner) { return view.vertices[view.indices[i + corner]].uv[lane]; };
            return std::max({at(0), at(1), at(2)}) - std::min({at(0), at(1), at(2)});
        };
        LIBERAFX_CHECK(!half || std::max(apart(0), apart(1)) < 1.7f / static_cast<float>(n));
    }
    auto open = 0u;
    for (const auto& [edge, used] : edges)
        if (edges.find({edge.second, edge.first}) == edges.end())
        {
            LIBERAFX_CHECK(edge.first[1] == 0 && edge.second[1] == 0);
            ++open;
        }
    LIBERAFX_CHECK(open == (half && !capped ? 5 * n : 0));
    const auto whole = 4.18879 * (half ? .5 : 1);
    LIBERAFX_CHECK(volume < whole && (n < 8 || volume > .97 * whole));
    std::cout << (half ? "half ball " : "ball ") << segments << ": " << places.size() << " points, longest edge / shortest "
              << longest / shortest << '\n';
    LIBERAFX_CHECK(longest / shortest < 1.24);
}

}

int main()
{
    using namespace even_sphere_tests;
    for (const auto segments : {1u, 2u, 3u, 5u, 8u, 16u, 33u, 64u}) check(segments, false, false);
    for (const auto segments : {1u, 2u, 3u, 8u, 9u, 32u})
    {
        check(segments, true, false);
        check(segments, true, true);
    }
    // More than a model may have is refused before anything is built.
    auto plan = Plan{};
    const auto large = step(LIBERA_SHAPE_EVEN_SPHERE, 256);
    LIBERAFX_CHECK(Plan::create(&large, 1, {}, plan) != Result::Ok);
    std::cout << "even balls pass\n";
}
