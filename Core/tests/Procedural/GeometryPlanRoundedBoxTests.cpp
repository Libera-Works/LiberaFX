// #192: Rounded Box. Flat sides, edges and corners of one radius, normals that turn with them, and the texture of a Box.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>

namespace rounded_box_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using Place = std::array<float, 3>;

static auto step(std::uint32_t flat, std::uint32_t corner, float radius, Place size) -> Step
{
    auto out = Step{};
    auto& d = out.shape;
    d.version = 1; d.shape = LIBERA_SHAPE_ROUNDED_BOX; d.segmentsU = flat; d.segmentsV = corner;
    std::copy(size.begin(), size.end(), d.size);
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = radius;
    d.pivotMode = LIBERA_PIVOT_ORIGIN;
    return out;
}

static void check(std::uint32_t flat, std::uint32_t corner, float share, Place size)
{
    const auto one = step(flat, corner, share, size);
    auto plan = Plan{};
    auto instance = Instance{};
    LIBERAFX_CHECK(Plan::create(&one, 1, {}, plan) == Result::Ok);
    LIBERAFX_CHECK(Instance::create(plan, instance) == Result::Ok);
    const auto view = instance.view();
    auto counts = Counts{};
    LIBERAFX_CHECK(predict(&one, 1, {}, counts) == Result::Ok);
    LIBERAFX_CHECK(counts.vertices == view.vertexCount && counts.indices == view.indexCount);

    const auto radius = double{std::min({size[0], size[1], size[2]})} * std::clamp(share, .001f, .49f);
    const auto place = [&](std::uint32_t vertex) -> Place {
        const auto& p = view.vertices[vertex].position;
        return {p[0], p[1], p[2]};
    };
    auto places = std::map<Place, std::uint32_t>{};
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto p = place(i);
        places.emplace(p, i);
        // The distance to the inner box is the radius everywhere, and the normal points away from it.
        auto away = std::array<double, 3>{};
        auto length = 0.0;
        for (auto axis = 0u; axis < 3; ++axis)
        {
            const auto inner = size[axis] * .5 - radius;
            away[axis] = p[axis] - std::clamp(double{p[axis]}, -inner, inner);
            length += away[axis] * away[axis];
        }
        length = std::sqrt(length);
        LIBERAFX_CHECK(std::abs(length - radius) < 1.e-5);
        const auto& n = view.vertices[i].normal;
        LIBERAFX_CHECK((n[0] * away[0] + n[1] * away[1] + n[2] * away[2]) / length > .8);
        const auto& uv = view.vertices[i].uv;
        LIBERAFX_CHECK(uv[0] >= -1.e-6f && uv[0] <= 1.000001f && uv[1] >= -1.e-6f && uv[1] <= 1.000001f);
    }
    const auto sides = flat + 2 * corner;
    LIBERAFX_CHECK(places.size() == 6 * sides * sides + 2);

    auto edges = std::map<std::pair<Place, Place>, int>{};
    auto volume = 0.0;
    for (auto i = 0u; i < view.indexCount; i += 3)
    {
        const auto a = place(view.indices[i]), b = place(view.indices[i + 1]), c = place(view.indices[i + 2]);
        volume += (a[0] * (double{b[1]} * c[2] - double{b[2]} * c[1]) + a[1] * (double{b[2]} * c[0] - double{b[0]} * c[2]) +
            a[2] * (double{b[0]} * c[1] - double{b[1]} * c[0])) / 6;
        for (const auto& edge : {std::pair{a, b}, std::pair{b, c}, std::pair{c, a}}) ++edges[edge];
    }
    // Closed: every edge is there once in each direction.
    for (const auto& [edge, used] : edges)
    {
        const auto back = edges.find({edge.second, edge.first});
        LIBERAFX_CHECK(back != edges.end() && back->second == used);
    }
    const auto x = size[0] - 2 * radius, y = size[1] - 2 * radius, z = size[2] - 2 * radius;
    const auto pi = 3.14159265358979;
    const auto whole = x * y * z + 2 * radius * (x * y + y * z + z * x) + pi * radius * radius * (x + y + z) +
        4 * pi * radius * radius * radius / 3;
    LIBERAFX_CHECK(volume > 0 && volume < whole + 1.e-4 && (corner < 4 || volume > .98 * whole));
    std::cout << "rounded box " << flat << " + " << corner << ", radius " << share << ": " << places.size() << " points, volume "
              << volume << " of " << whole << '\n';
}

}

int main()
{
    using namespace rounded_box_tests;
    for (const auto flat : {1u, 3u})
        for (const auto corner : {1u, 2u, 4u, 9u})
            for (const auto radius : {0.0f, .05f, .1f, .3f, .5f})
            {
                check(flat, corner, radius, {1, 1, 1});
                check(flat, corner, radius, {2, .5f, 3});
            }
    // More than a model may have is refused before anything is built.
    auto plan = Plan{};
    const auto large = step(256, 128, .1f, {1, 1, 1});
    LIBERAFX_CHECK(Plan::create(&large, 1, {}, plan) != Result::Ok);
    std::cout << "rounded boxes pass\n";
}
