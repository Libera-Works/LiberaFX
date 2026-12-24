// #495: the smooth normal of a point weighs each triangle by the angle it has there, not by its area.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../../Source/Procedural/ProceduralModelKernels.h"
#include "../TestCheck.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace normal_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
namespace model = liberafx::procedural_model;

static auto sphere(std::uint32_t segments, std::uint32_t rings, std::uint32_t flags = 0) -> Step
{
    auto out = Step{};
    auto& d = out.shape;
    d.version = 1; d.shape = LIBERA_SHAPE_SPHERE; d.segmentsU = segments; d.segmentsV = rings;
    d.size[0] = d.size[1] = d.size[2] = 1;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = .08f;
    d.flags = flags;
    return out;
}

static auto create(const std::vector<Step>& steps) -> Instance
{
    auto plan = Plan{};
    auto out = Instance{};
    LIBERAFX_CHECK(Plan::create(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, plan) == Result::Ok);
    LIBERAFX_CHECK(Instance::create(plan, out) == Result::Ok);
    return out;
}

// The largest angle, in degrees, between a normal of a ball and the way out from its middle.
static auto largestError(std::uint32_t segments, std::uint32_t rings) -> double
{
    const auto instance = create({sphere(segments, rings)});
    const auto view = instance.view();
    LIBERAFX_CHECK(view.vertexCount > 0);
    auto out = 0.0;
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto& p = view.vertices[i].position;
        const auto& n = view.vertices[i].normal;
        const auto length = std::sqrt(double{p[0]} * p[0] + double{p[1]} * p[1] + double{p[2]} * p[2]);
        const auto cosine = (double{p[0]} * n[0] + double{p[1]} * n[1] + double{p[2]} * n[2]) / length;
        out = std::max(out, std::acos(std::min(1.0, cosine)) * 57.29577951308232);
    }
    return out;
}

static void ballsAreRound()
{
    const struct { std::uint32_t segments, rings; double most; } cases[]{{8, 6, 3.1}, {12, 8, 1.8}, {16, 10, 1.2}, {32, 16, .4}};
    for (const auto& c : cases)
    {
        const auto error = largestError(c.segments, c.rings);
        std::cout << "ball " << c.segments << " x " << c.rings << ": " << error << " degrees\n";
        LIBERAFX_CHECK(error <= c.most);
    }
}

// The normal at a pole is the axis, for every vertex of its row.
static void polesPointAlongTheAxis()
{
    const struct { std::uint32_t shape; bool both; } shapes[]{{LIBERA_SHAPE_SPHERE, true}, {LIBERA_SHAPE_CAPSULE, true},
        {LIBERA_SHAPE_HEMISPHERE, false}, {LIBERA_SHAPE_CONE, false}, {LIBERA_SHAPE_SPIKE, false}};
    const struct { std::uint32_t segments, rings; } counts[]{{8, 8}, {12, 9}, {32, 16}, {128, 64}};
    const float sizes[][3]{{1, 1, 1}, {2, 2, 2}, {1, 3, .5f}};
    for (const auto& shape : shapes)
        for (const auto& count : counts)
            for (const auto& size : sizes)
                for (const auto flags : {0u, std::uint32_t{LIBERA_PROCEDURAL_CAPPED}, std::uint32_t{LIBERA_PROCEDURAL_TANGENTS}})
                {
                    auto step = sphere(count.segments, count.rings, flags);
                    step.shape.shape = shape.shape;
                    std::copy_n(size, 3, step.shape.size);
                    const auto instance = create({step});
                    const auto view = instance.view();
                    const auto row = count.segments + 1;
                    LIBERAFX_CHECK(view.vertexCount >= row * (count.rings + 1));
                    for (auto i = 0u; i < row; ++i)
                    {
                        LIBERAFX_CHECK(view.vertices[row * count.rings + i].normal[1] > .99999f);
                        LIBERAFX_CHECK(!shape.both || view.vertices[i].normal[1] < -.99999f);
                    }
                }
}

// The six points of a folded strip: two flat rectangles that meet in the edge 1-2, each cut in two along one diagonal.
struct Strip {
    std::vector<model::Vec3> positions{{0, 0, 0}, {1, 0, 0}, {1, 0, 2}, {0, 0, 2}, {1, 3, 0}, {1, 3, 2}};
    std::vector<model::Vec3> normals = std::vector<model::Vec3>(6);
    auto positionOf(std::uint32_t i) const -> model::Vec3 { return positions[i]; }
    auto uOf(std::uint32_t) const -> float { return 0; }
    auto vOf(std::uint32_t) const -> float { return 0; }
    void store(std::uint32_t i, model::Vec3 n, model::Vec3, float) { normals[i] = n; }
};

static auto stripNormals(std::vector<std::uint32_t> indices) -> std::vector<model::Vec3>
{
    auto topology = model::Topology{};
    topology.vertexCount = topology.weldCount = topology.normalGroupCount = 6;
    topology.indices = std::move(indices);
    topology.welds = topology.normalGroups = {0, 1, 2, 3, 4, 5};
    auto work = model::EvaluationWork{};
    work.normalSums.resize(6);
    auto strip = Strip{};
    model::rebuildNormalsOf(topology, work, false, strip, [](std::size_t) { return false; });
    return strip.normals;
}

static void theDiagonalDoesNotMatter()
{
    const auto one = stripNormals({0, 2, 1, 0, 3, 2, 1, 2, 5, 1, 5, 4});
    const auto other = stripNormals({0, 3, 1, 1, 3, 2, 1, 2, 4, 2, 5, 4});
    const auto withFlat = stripNormals({0, 2, 1, 0, 3, 2, 1, 2, 5, 1, 5, 4, 1, 1, 2, 0, 0, 0}); // no area: no part in it
    for (auto i = 0u; i < 6; ++i)
        for (auto axis = 0u; axis < 3; ++axis)
        {
            LIBERAFX_CHECK(std::abs(one[i][axis] - other[i][axis]) < 1.e-6f);
            LIBERAFX_CHECK(one[i][axis] == withFlat[i][axis]);
        }
    // Both faces have a right angle at the fold, whatever their sizes: the normal is in the middle.
    LIBERAFX_CHECK(std::abs(std::abs(one[1].x) - std::abs(one[1].y)) < 1.e-6f && std::abs(one[1].z) < 1.e-6f);
}

// `--cost`, no part of the test: a ball that Noise moves, evaluated again and again.
static void measure()
{
    for (const auto segments : {16u, 64u, 128u})
    {
        auto noise = Step{};
        noise.operation = Operation::Modifier;
        noise.inputCount = 1;
        noise.modifier.kind = LIBERA_MOD_NOISE; noise.modifier.axis = 1; noise.modifier.count = 3; noise.modifier.seed = 7;
        noise.modifier.flags = LIBERA_MOD_ENABLED | LIBERA_MOD_ANIMATED;
        noise.modifier.values[0] = .15f; noise.modifier.values[1] = 2; noise.modifier.values[3] = 1; noise.modifier.values[4] = .5f;
        const auto steps = std::vector<Step>{sphere(segments, segments / 2, LIBERA_PROCEDURAL_TANGENTS), noise};
        auto instance = create(steps);
        auto best = 1.e9;
        for (auto part = 0; part < 20; ++part)
        {
            const auto rounds = 20000 / segments;
            const auto start = std::chrono::steady_clock::now();
            for (auto round = 0u; round < rounds; ++round)
            {
                auto changed = std::uint32_t{};
                LIBERAFX_CHECK(instance.evaluate(steps.data(), 2, part + round * .01, changed) == Result::Ok);
            }
            const std::chrono::duration<double, std::micro> time = std::chrono::steady_clock::now() - start;
            best = std::min(best, time.count() / rounds);
        }
        std::cout << "ball " << segments << " x " << segments / 2 << " with Noise, " << instance.view().indexCount / 3
                  << " triangles: " << best << " us an update\n";
    }
}

}

int main(int argc, char** argv)
{
    using namespace normal_tests;
    if (argc > 1 && std::strcmp(argv[1], "--cost") == 0)
    {
        measure();
        return 0;
    }
    ballsAreRound();
    polesPointAlongTheAxis();
    theDiagonalDoesNotMatter();
    std::cout << "smooth normals pass\n";
}
