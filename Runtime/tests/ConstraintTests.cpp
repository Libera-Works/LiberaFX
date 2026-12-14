// Constraint Solver (#108, docs/design/constraints.md): CPU runtime checks on compiler fixtures written by
// `CommentImageSmokeTests --constraint-fixtures <root>/constraint`. Without the fixture folder the test skips (77).
// constraint-rope: 8 particles 0.25 apart linked by a Chain topology (#193), the first pinned, swinging under gravity.
// constraint-break: the same rope launched apart (particle k at 24 k m/s) with Break Stretch 1.5: each substep
// predicts a 1.8x stretch, past the break ratio.
#include "liberafx/LbInterop.h"
#include <array>
#include "TestCheck.h"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <vector>

namespace {
constexpr auto kParticles = 8u;
constexpr auto kSpacing = 0.25;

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
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 64 * 1024 * 1024, 1024, 10000, &fixture.host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_advance(fixture.host, 0, 0) == LIBERA_OK);
    return fixture;
}

using Positions = std::map<std::uint64_t, std::array<double, 3>>;

// Steps one 60 FPS frame and returns the positions by particle id.
Positions step(Fixture& fixture, int frame)
{
    LIBERAFX_CHECK(libera_spawnable_host_advance(fixture.host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
    auto count = std::uint32_t{};
    LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_count(fixture.host, fixture.id.data(), &count) == LIBERA_OK);
    auto positions = Positions{};
    for (auto index = 0u; index < count; ++index) {
        auto particle = LiberaCpuParticleSnapshot{};
        LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_at(fixture.host, fixture.id.data(), index, &particle) == LIBERA_OK);
        positions[particle.id] = {particle.position[0], particle.position[1], particle.position[2]};
    }
    return positions;
}

double distance(const std::array<double, 3>& a, const std::array<double, 3>& b)
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

Positions runRope(const std::filesystem::path& directory, int frames)
{
    auto fixture = open(directory, "constraint-rope");
    auto positions = Positions{};
    for (auto frame = 1; frame <= frames; ++frame) {
        positions = step(fixture, frame);
        LIBERAFX_CHECK(positions.size() == kParticles);
        // The pin never moves; every link stays within 5% of its rest length.
        for (const auto value : positions[1]) LIBERAFX_CHECK(value == 0);
        for (auto particle = 1u; particle < kParticles; ++particle)
            LIBERAFX_CHECK(std::abs(distance(positions[particle], positions[particle + 1]) - kSpacing) < kSpacing * 0.05);
    }
    LIBERAFX_CHECK(libera_spawnable_host_release(fixture.host) == LIBERA_OK);
    return positions;
}

void verifyRope(const std::filesystem::path& directory)
{
    const auto first = runRope(directory, 120);
    LIBERAFX_CHECK(first.at(kParticles)[1] < -kSpacing * 2); // swung down
    // Deterministic: a second run agrees bit for bit.
    const auto second = runRope(directory, 120);
    LIBERAFX_CHECK(first == second);
}

void verifyBreak(const std::filesystem::path& directory)
{
    auto fixture = open(directory, "constraint-break");
    auto positions = Positions{};
    for (auto frame = 1; frame <= 30; ++frame) positions = step(fixture, frame);
    LIBERAFX_CHECK(positions.size() == kParticles);
    // Broken links stay broken: the last two particles fly apart freely.
    LIBERAFX_CHECK(distance(positions[kParticles - 1], positions[kParticles]) > kSpacing * 3);
    for (const auto value : positions[1]) LIBERAFX_CHECK(value == 0);
    LIBERAFX_CHECK(libera_spawnable_host_release(fixture.host) == LIBERA_OK);
}
}

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "constraint-rope.lfxp")) {
        std::cout << "Constraint fixtures not supplied; skipped.\n";
        return 77;
    }
    const auto directory = std::filesystem::path(argv[1]);
    verifyRope(directory);
    verifyBreak(directory);
    std::cout << "Constraint Solver runtime checks passed.\n";
    return 0;
}
