// #168 per-particle sort inside one renderer (docs/design/particle-sort.md).
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "../TestCheck.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using liberafx::ParticleSortMethod;
using liberafx::ParticleSortMode;
using liberafx::ParticleSortSettings;

static void identityView(double view[16], double x, double y, double z)
{
    // Columns Right, Up, Forward (+Z) and Position.
    const double values[16]{1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z, 0, 0, 0, 1};
    for (auto index = 0; index < 16; ++index) view[index] = values[index];
}

static auto sorted(ParticleSortMode mode, const double view[16], const std::vector<double>& outputs, std::size_t stride,
    std::size_t offset, const std::vector<liberafx::RenderParticle>& particles) -> std::vector<std::uint32_t>
{
    auto keys = std::vector<float>(particles.size());
    auto order = std::vector<std::uint32_t>(particles.size());
    LIBERAFX_CHECK(liberafx::sortParticles(mode, view, outputs.data(), stride, offset, particles.data(), particles.size(),
        keys.data(), order.data()) == liberafx::Result::Ok);
    return order;
}

// #226: sorts with a method and checks the result is a permutation whose every inverted pair (by the exact key) is within
// the method's bound, and that one cell / bucket keeps ascending id.
static auto sortedWith(const ParticleSortSettings& settings, const double view[16], const std::vector<double>& outputs,
    std::size_t stride, std::size_t offset, const std::vector<liberafx::RenderParticle>& particles,
    std::vector<float>& keys) -> std::vector<std::uint32_t>
{
    keys.assign(particles.size(), 0.0f);
    auto work = std::vector<std::uint32_t>(liberafx::particleSortWorkWords(settings, particles.size()) + 1);
    auto order = std::vector<std::uint32_t>(particles.size());
    LIBERAFX_CHECK(liberafx::sortParticles(settings, view, outputs.data(), stride, offset, particles.data(),
        particles.size(), keys.data(), work.data(), order.data()) == liberafx::Result::Ok);
    auto seen = std::vector<bool>(particles.size(), false);
    for (const auto index : order)
    {
        LIBERAFX_CHECK(index < particles.size() && !seen[index]);
        seen[index] = true;
    }
    return order;
}

static void checkApproximate(std::size_t count, const double view[16])
{
    auto outputs = std::vector<double>(count * 3);
    auto particles = std::vector<liberafx::RenderParticle>(count);
    auto state = std::uint32_t{777};
    for (std::size_t index = 0; index < count; ++index)
    {
        for (auto lane = 0; lane < 3; ++lane)
        {
            state = state * 1664525u + 1013904223u;
            outputs[index * 3 + lane] = static_cast<double>(state >> 8) / 16777216.0 * 40.0 - 20.0;
        }
        particles[index].id = 1000 + index;
    }
    // The box of these positions is about 40 m: n cells per axis are 40/n m, so a depth error is below sqrt(3)*40/n.
    for (const std::uint32_t n : {2u, 4u, 8u})
    {
        auto keys = std::vector<float>();
        const auto order = sortedWith({ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, n}, view, outputs, 3, 0,
            particles, keys);
        const auto bound = std::sqrt(3.0) * 40.0 / n + 1e-3;
        auto maxKey = -std::numeric_limits<double>::infinity();
        for (const auto index : order)
        {
            // Every particle drawn later is at most one cell nearer than the farthest drawn before it... keys ascend
            // within the bound: no later key is smaller than an earlier one by more than the bound.
            LIBERAFX_CHECK(keys[index] >= maxKey - bound);
            maxKey = std::max(maxKey, static_cast<double>(keys[index]));
        }
    }
    for (const std::uint32_t buckets : {16u, 128u, 512u})
    {
        auto keys = std::vector<float>();
        const auto order = sortedWith({ParticleSortMode::Distance, ParticleSortMethod::Buckets, buckets}, view, outputs,
            3, 0, particles, keys);
        auto low = std::numeric_limits<double>::infinity(), high = -low;
        for (const auto key : keys)
        {
            low = std::min(low, static_cast<double>(key));
            high = std::max(high, static_cast<double>(key));
        }
        const auto width = (high - low) / buckets * 1.0001;
        auto maxKey = -std::numeric_limits<double>::infinity();
        for (std::size_t rank = 0; rank < order.size(); ++rank)
        {
            const auto key = static_cast<double>(keys[order[rank]]);
            LIBERAFX_CHECK(key >= maxKey - width);
            maxKey = std::max(maxKey, key);
            // Inside one bucket ids ascend: a smaller id after a larger one only when its key is in a later bucket.
            const auto digit = [&](double value) {
                return std::min(std::floor((value - low) * (buckets / (high - low))), buckets - 1.0);
            };
            if (rank > 0 && particles[order[rank]].id < particles[order[rank - 1]].id)
                LIBERAFX_CHECK(digit(key) > digit(keys[order[rank - 1]]));
        }
    }
}

int main()
{
    // #226 methods: names and settings.
    auto method = ParticleSortMethod::Exact;
    LIBERAFX_CHECK(liberafx::parseParticleSortMethod("cells", method) && method == ParticleSortMethod::Cells);
    LIBERAFX_CHECK(liberafx::parseParticleSortMethod("buckets", method) && method == ParticleSortMethod::Buckets);
    LIBERAFX_CHECK(!liberafx::parseParticleSortMethod("Cells", method));
    LIBERAFX_CHECK(liberafx::validParticleSortSettings({ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, 4}));
    LIBERAFX_CHECK(!liberafx::validParticleSortSettings({ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, 9}));
    LIBERAFX_CHECK(!liberafx::validParticleSortSettings({ParticleSortMode::OldestFirst, ParticleSortMethod::Buckets, 64}));
    LIBERAFX_CHECK(!liberafx::validParticleSortSettings({ParticleSortMode::Distance, ParticleSortMethod::Buckets, 8}));
    LIBERAFX_CHECK(!liberafx::validParticleSortSettings({ParticleSortMode::Distance, ParticleSortMethod::Exact, 4}));
    LIBERAFX_CHECK(liberafx::particleSortDigits({ParticleSortMode::Distance, ParticleSortMethod::Cells, 8}) == 512);
    LIBERAFX_CHECK(liberafx::particleSortWorkWords({ParticleSortMode::Distance, ParticleSortMethod::Exact, 0}, 100) == 0);

    // Names.
    auto parsed = ParticleSortMode::None;
    LIBERAFX_CHECK(liberafx::parseParticleSortMode("viewDepth", parsed) && parsed == ParticleSortMode::ViewDepth);
    LIBERAFX_CHECK(liberafx::parseParticleSortMode("youngestFirst", parsed) && parsed == ParticleSortMode::YoungestFirst);
    LIBERAFX_CHECK(!liberafx::parseParticleSortMode("ViewDepth", parsed) && !liberafx::parseParticleSortMode(nullptr, parsed));

    // Five particles on the view axis and one off to the side; position at offset 1 of a stride-4 row.
    double view[16];
    identityView(view, 0, 0, 0);
    const double positions[][3]{{0, 0, 2}, {0, 0, 8}, {0, 0, 5}, {6, 0, 1}, {0, 0, 5}, {0, 0, -3}};
    constexpr std::size_t count = 6, stride = 4, offset = 1;
    auto outputs = std::vector<double>(count * stride, 0.0);
    auto particles = std::vector<liberafx::RenderParticle>(count);
    const double ages[]{0.5, 3, 1, 2, 1, 0.25};
    const std::uint64_t ids[]{40, 10, 31, 20, 30, 50};
    for (std::size_t index = 0; index < count; ++index)
    {
        for (auto lane = 0; lane < 3; ++lane) outputs[index * stride + offset + lane] = positions[index][lane];
        particles[index].age = ages[index];
        particles[index].id = ids[index];
    }

    // None keeps simulation order.
    LIBERAFX_CHECK((sorted(ParticleSortMode::None, view, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5}));
    // View depth: farthest along forward first; the side particle has depth 1; behind the camera (-3) last.
    // Equal depth (indices 2 and 4, both 5) keep ascending id: 4 (id 30) before 2 (id 31).
    LIBERAFX_CHECK((sorted(ParticleSortMode::ViewDepth, view, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{1, 4, 2, 0, 3, 5}));
    // Distance: the side particle (sqrt 37 ~ 6.1) comes before the 5 m pair; -3 is 3 m away (before 2 m).
    LIBERAFX_CHECK((sorted(ParticleSortMode::Distance, view, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{1, 3, 4, 2, 5, 0}));
    // Ages: oldest first 3, 2, 1 (ids 30 < 31), 0.5, 0.25; youngest first the reverse with the same tie rule.
    LIBERAFX_CHECK((sorted(ParticleSortMode::OldestFirst, view, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{1, 3, 4, 2, 0, 5}));
    LIBERAFX_CHECK((sorted(ParticleSortMode::YoungestFirst, view, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{5, 0, 4, 2, 3, 1}));

    // A camera behind the particles looking back (-Z) reverses the view-depth order.
    double back[16]{-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 20, 0, 0, 0, 1};
    LIBERAFX_CHECK((sorted(ParticleSortMode::ViewDepth, back, outputs, stride, offset, particles) ==
        std::vector<std::uint32_t>{5, 3, 0, 4, 2, 1}));

    // A non-finite position sorts last; keys are binary32.
    outputs[0 * stride + offset + 2] = std::numeric_limits<double>::quiet_NaN();
    const auto withNan = sorted(ParticleSortMode::ViewDepth, view, outputs, stride, offset, particles);
    LIBERAFX_CHECK(withNan.back() == 0);
    const double far[3]{0, 0, 1e40};
    LIBERAFX_CHECK(std::isinf(liberafx::particleSortKey(ParticleSortMode::ViewDepth, view, far, 0)) &&
        liberafx::particleSortKey(ParticleSortMode::ViewDepth, view, far, 0) > 0);
    LIBERAFX_CHECK(liberafx::particleSortKey(ParticleSortMode::OldestFirst, view, nullptr, 2.0) == -2.0f);

    // Bad arguments.
    auto keys = std::vector<float>(count);
    auto order = std::vector<std::uint32_t>(count);
    LIBERAFX_CHECK(liberafx::sortParticles(ParticleSortMode::ViewDepth, view, outputs.data(), stride, 2, particles.data(),
        count, keys.data(), order.data()) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(liberafx::sortParticles(static_cast<ParticleSortMode>(9), view, outputs.data(), stride, offset,
        particles.data(), count, keys.data(), order.data()) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(liberafx::sortParticles(ParticleSortMode::None, nullptr, nullptr, 0, 0, nullptr, 0, nullptr, nullptr) ==
        liberafx::Result::Ok);

    // #226: the six particles with Cells 2 (the box 6 x 0 x 11 m): the -3 particle is in the near cell, the 8 m one in
    // the far cell; inside a cell ids ascend.
    {
        auto keysOut = std::vector<float>();
        const auto cells = sortedWith({ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, 2}, view, outputs, stride,
            offset, particles, keysOut);
        LIBERAFX_CHECK(cells.back() == 0); // index 0 has the NaN position from above: last
        auto distanceKeys = std::vector<float>();
        const auto buckets = sortedWith({ParticleSortMode::Distance, ParticleSortMethod::Buckets, 16}, view, outputs,
            stride, offset, particles, distanceKeys);
        LIBERAFX_CHECK(buckets.front() == 1 && buckets.back() == 0);
    }
    checkApproximate(5000, view);
    double tilted[16]{0.8, 0, 0.6, 3, 0, 1, 0, -2, -0.6, 0, 0.8, -30, 0, 0, 0, 1};
    checkApproximate(5000, tilted);

    // GPU plan: Buckets over a box with the camera outside it; Cells ranks are a permutation, the far cell first.
    {
        liberafx::GpuParticleSortPlan plan;
        const double centre[3]{0, 0, 10}, extent[3]{2, 2, 2};
        LIBERAFX_CHECK(liberafx::particleSortPlan({ParticleSortMode::ViewDepth, ParticleSortMethod::Buckets, 64}, view,
            centre, extent, plan) == liberafx::Result::Ok);
        LIBERAFX_CHECK(plan.method == 2 && plan.digits == 64 && plan.keyMin == -12.0f && plan.keyScale == 16.0f);
        LIBERAFX_CHECK(liberafx::particleSortPlan({ParticleSortMode::Distance, ParticleSortMethod::Buckets, 64}, view,
            centre, extent, plan) == liberafx::Result::Ok);
        LIBERAFX_CHECK(plan.keyMin == -152.0f && plan.keyScale == static_cast<float>(64.0 / (152.0 - 64.0)));
        LIBERAFX_CHECK(liberafx::particleSortPlan({ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, 2}, view,
            centre, extent, plan) == liberafx::Result::Ok);
        LIBERAFX_CHECK(plan.digits == 8 && plan.cellsPerAxis == 2 && plan.boxMin[2] == 8.0f && plan.invCell[0] == 0.5f);
        // Cells 4..7 have z = 1 (far): ranks 0..3 in cell order; cells 0..3 ranks 4..7.
        for (std::uint32_t cell = 0; cell < 8; ++cell) LIBERAFX_CHECK(plan.cellRanks[cell] == (cell < 4 ? cell + 4 : cell - 4));
        LIBERAFX_CHECK(liberafx::particleSortPlan({ParticleSortMode::OldestFirst, ParticleSortMethod::Exact, 0}, view,
            nullptr, nullptr, plan) == liberafx::Result::Ok && plan.method == 0 && plan.digits == 0);
    }

    // Cost (printed for docs/site/limits-and-costs.md): 10,000, 100,000 and 1,000,000 particles by view depth, Exact
    // against Cells 8 and Buckets 512.
    for (const std::size_t large : {std::size_t{10000}, std::size_t{100000}, std::size_t{1000000}})
    {
        auto bigOutputs = std::vector<double>(large * 3);
        auto bigParticles = std::vector<liberafx::RenderParticle>(large);
        auto state = std::uint32_t{12345};
        for (std::size_t index = 0; index < large; ++index)
        {
            for (auto lane = 0; lane < 3; ++lane)
            {
                state = state * 1664525u + 1013904223u;
                bigOutputs[index * 3 + lane] = static_cast<double>(state >> 8) / 16777216.0 * 100.0 - 50.0;
            }
            bigParticles[index].id = index;
        }
        auto bigKeys = std::vector<float>(large);
        auto bigOrder = std::vector<std::uint32_t>(large);
        const auto start = std::chrono::steady_clock::now();
        LIBERAFX_CHECK(liberafx::sortParticles(ParticleSortMode::ViewDepth, view, bigOutputs.data(), 3, 0, bigParticles.data(),
            large, bigKeys.data(), bigOrder.data()) == liberafx::Result::Ok);
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        for (std::size_t index = 1; index < large; ++index) LIBERAFX_CHECK(bigKeys[bigOrder[index - 1]] <= bigKeys[bigOrder[index]]);
        std::printf("particle sort: %zu particles by view depth in %.2f ms\n", large, elapsed);
        for (const ParticleSortSettings settings : {ParticleSortSettings{ParticleSortMode::ViewDepth, ParticleSortMethod::Cells, 8},
                 ParticleSortSettings{ParticleSortMode::ViewDepth, ParticleSortMethod::Buckets, 512}})
        {
            auto work = std::vector<std::uint32_t>(liberafx::particleSortWorkWords(settings, large));
            const auto begin = std::chrono::steady_clock::now();
            LIBERAFX_CHECK(liberafx::sortParticles(settings, view, bigOutputs.data(), 3, 0, bigParticles.data(), large,
                bigKeys.data(), work.data(), bigOrder.data()) == liberafx::Result::Ok);
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            std::printf("particle sort: %zu particles, %s %u in %.2f ms\n", large,
                settings.method == ParticleSortMethod::Cells ? "cells" : "buckets", settings.resolution, ms);
        }
    }
    return 0;
}
