// #168 per-particle sort inside one renderer (docs/design/particle-sort.md).
#include "liberafx/LbParticleSort.h"
#include "TestCheck.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using liberafx::ParticleSortMode;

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

int main()
{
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

    // Cost (printed for docs/site/limits-and-costs.md): 10,000 and 100,000 particles by view depth.
    for (const std::size_t large : {std::size_t{10000}, std::size_t{100000}})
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
    }
    return 0;
}
