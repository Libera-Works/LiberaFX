// Particle Goal (#99, docs/design/particle-goal.md): CPU runtime checks on compiler fixtures written by
// `CommentImageSmokeTests --particle-goal-fixtures <root>/goal`. Without the fixture folder the test skips (77).
#include "liberafx/LbInterop.h"
#include <algorithm>
#include <array>
#include "../TestCheck.h"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

namespace {
struct Fixture {
    LiberaSpawnableHostHandle host = 0;
    std::array<std::uint8_t, 16> id{};
};

Fixture open(const std::filesystem::path& directory, const char* name)
{
    auto file = std::ifstream(directory / (std::string(name) + ".lfxp"), std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto idFile = std::ifstream(directory / (std::string(name) + ".id"), std::ios::binary);
    auto fixture = Fixture{};
    idFile.read(reinterpret_cast<char*>(fixture.id.data()), fixture.id.size());
    LIBERAFX_CHECK(idFile.gcount() == 16);
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, &fixture.host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(fixture.host, 0, 0) == LIBERA_OK);
    return fixture;
}

// Steps one frame and returns the single particle's snapshot and age.
LiberaCpuParticleSnapshot step(Fixture& fixture, double time, double delta, double& age)
{
    LIBERAFX_CHECK(libera_spawnable_host_advance(fixture.host, time, delta) == LIBERA_OK);
    auto count = std::uint32_t{};
    LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_count(fixture.host, fixture.id.data(), &count) == LIBERA_OK && count == 1);
    auto particle = LiberaCpuParticleSnapshot{};
    LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_at(fixture.host, fixture.id.data(), 0, &particle) == LIBERA_OK);
    const auto scope = std::array<std::uint8_t, 16>{};
    auto life = 0.0;
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_timing(fixture.host, scope.data(), 0, fixture.id.data(), 0, &age, &life) == LIBERA_OK);
    return particle;
}

// Arrive (linear, 0.5 s) from Home (the origin) to Target (1, 2, -3): on the segment, moving forward,
// and exactly on the target from the arrival time on.
void verifyArrive(const std::filesystem::path& directory)
{
    auto fixture = open(directory, "goal-arrive");
    const double target[3] = {1, 2, -3};
    auto previous = -1.0;
    auto arrived = false;
    for (auto frame = 1; frame <= 60; ++frame) {
        auto age = 0.0;
        const auto particle = step(fixture, frame / 60.0, 1 / 60.0, age);
        const auto progress = particle.position[0];
        for (auto axis = 0; axis < 3; ++axis)
            LIBERAFX_CHECK(std::abs(particle.position[axis] - target[axis] * progress) < 1e-6);
        LIBERAFX_CHECK(progress >= previous - 1e-9 && progress <= 1 + 1e-9);
        previous = progress;
        if (age >= 0.5 + 1 / 60.0) {
            LIBERAFX_CHECK(std::abs(progress - 1) < 1e-9);
            arrived = true;
        }
    }
    LIBERAFX_CHECK(arrived);
    LIBERAFX_CHECK(libera_spawnable_host_release(fixture.host) == LIBERA_OK);
}

// A critically damped Spring pulls a particle that leaves home upward (Spawn velocity 2.5 m/s) back home
// without passing below it, and it settles.
void verifySpring(const std::filesystem::path& directory)
{
    auto fixture = open(directory, "goal-spring");
    auto lowest = 0.0, highest = 0.0;
    auto particle = LiberaCpuParticleSnapshot{};
    for (auto frame = 1; frame <= 600; ++frame) {
        auto age = 0.0;
        particle = step(fixture, frame / 60.0, 1 / 60.0, age);
        lowest = std::min(lowest, double{particle.position[1]});
        highest = std::max(highest, double{particle.position[1]});
    }
    LIBERAFX_CHECK(highest > 0.05);
    LIBERAFX_CHECK(lowest > -1e-4);
    for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(std::abs(particle.position[axis]) < 1e-3);
    LIBERAFX_CHECK(libera_spawnable_host_release(fixture.host) == LIBERA_OK);
}
// #197 Moving Home: Home drifts on the same curl noise as the particle, and a Spring pulls the particle to it. The calm
// particle stays on its Home and drifts far from its birth place; the pushed one (ages 0.5-1 s) leaves the calm path
// and settles back onto it, not onto its birth place.
void verifyMovingHome(const std::filesystem::path& directory)
{
    auto calm = open(directory, "goal-moving-home-calm");
    auto pushed = open(directory, "goal-moving-home-pushed");
    const double birth[3] = {0, 1, 0};
    auto widest = 0.0;
    auto separation = 0.0, drift = 0.0;
    for (auto frame = 1; frame <= 480; ++frame) {
        auto age = 0.0;
        const auto a = step(calm, frame / 60.0, 1 / 60.0, age);
        const auto b = step(pushed, frame / 60.0, 1 / 60.0, age);
        separation = 0.0;
        drift = 0.0;
        for (auto axis = 0; axis < 3; ++axis) {
            separation += (a.position[axis] - b.position[axis]) * (a.position[axis] - b.position[axis]);
            drift += (a.position[axis] - birth[axis]) * (a.position[axis] - birth[axis]);
        }
        separation = std::sqrt(separation);
        drift = std::sqrt(drift);
        widest = std::max(widest, separation);
    }
    std::cout << "Moving Home: widest " << widest << " m, final separation " << separation << " m, calm drift " << drift << " m\n";
    LIBERAFX_CHECK(widest > 0.2);       // the push moved it off the path
    LIBERAFX_CHECK(separation < 0.005); // and it came back onto the calm path
    LIBERAFX_CHECK(drift > 0.5);        // which is far from the birth place: Home moved
    LIBERAFX_CHECK(libera_spawnable_host_release(calm.host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_release(pushed.host) == LIBERA_OK);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "goal-arrive.lfxp")) {
        std::cout << "SKIP Particle Goal fixtures were not generated.\n";
        return 77;
    }
    const auto directory = std::filesystem::path(argv[1]);
    verifyArrive(directory);
    verifySpring(directory);
    verifyMovingHome(directory);
    std::cout << "Particle Goal runtime checks passed.\n";
    return 0;
}
