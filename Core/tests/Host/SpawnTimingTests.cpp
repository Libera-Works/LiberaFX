// #224 Spawn timing (docs/design/time-determinism.md, "Start step"): the CPU reference the engines are checked
// against. Play runs the start step, advance(0, 0): the t = 0 burst is born there and no time passes; a second
// zero-delta advance at the same time births nothing more; each frame of 1/60 s then moves the particles by
// Speed / 60. Fixture: `CommentImageSmokeTests --spawn-timing-fixtures <root>/spawn-timing`
// (spawn-timing.lfxp and spawn-timing.txt). Without the fixture folder the test skips (77).
#include "liberafx/LbInterop.h"
#include "../TestCheck.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
constexpr auto kLbCount = 8u;
constexpr auto kLbFrames = 3;
constexpr auto kLbSpeed = 1.0;

// "<role> <guid>" lines; the GUID's hex digits in order are the node id bytes (big-endian, as the compiler writes).
std::array<std::uint8_t, 16> readId(const std::filesystem::path& file, const std::string& role)
{
    auto input = std::ifstream(file);
    auto name = std::string{};
    auto text = std::string{};
    while (input >> name >> text) {
        if (name != role) continue;
        auto id = std::array<std::uint8_t, 16>{};
        auto digits = std::string{};
        for (const auto c : text)
            if (c != '-') digits.push_back(c);
        LIBERAFX_CHECK(digits.size() == 32);
        for (auto index = 0u; index < 16; ++index) id[index] = static_cast<std::uint8_t>(std::stoul(digits.substr(index * 2, 2), nullptr, 16));
        return id;
    }
    LIBERAFX_CHECK(false);
    return {};
}

void checkParticles(LiberaSpawnableHostHandle host, const std::array<std::uint8_t, 16>& id, double expectedX, const char* when)
{
    auto count = std::uint32_t{};
    LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_count(host, id.data(), &count) == LIBERA_OK);
    std::cout << "OBS: " << when << ": " << count << " particles";
    LIBERAFX_CHECK(count == kLbCount);
    for (auto index = 0u; index < count; ++index) {
        auto particle = LiberaCpuParticleSnapshot{};
        LIBERAFX_CHECK(libera_spawnable_host_cpu_particle_at(host, id.data(), index, &particle) == LIBERA_OK);
        if (index == 0) std::cout << ", x " << particle.position[0];
        LIBERAFX_CHECK(std::abs(particle.position[0] - expectedX) < 1e-5);
        LIBERAFX_CHECK(std::abs(particle.position[1] - 1) < 1e-6 && std::abs(particle.position[2]) < 1e-6);
    }
    std::cout << '\n';
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "spawn-timing.lfxp")) {
        std::cout << "SKIP: spawn timing fixtures are missing\n";
        return 77;
    }
    const auto directory = std::filesystem::path(argv[1]);
    auto file = std::ifstream(directory / "spawn-timing.lfxp", std::ios::binary);
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    const auto cpu = readId(directory / "spawn-timing.txt", "cpu");
    auto host = LiberaSpawnableHostHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 128, 10000, &host) == LIBERA_OK);
    // Before Play's start step nothing is born.
    auto count = std::uint32_t{};
    const auto before = libera_spawnable_host_cpu_particle_count(host, cpu.data(), &count);
    LIBERAFX_CHECK(before != LIBERA_OK || count == 0);
    // The start step births the burst where it spawns; no time passes.
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    checkParticles(host, cpu, 0, "Play");
    // Another zero-delta advance at the same time (a queue retry, an engine frame of zero) births nothing more.
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    checkParticles(host, cpu, 0, "Play again");
    for (auto frame = 1; frame <= kLbFrames; ++frame) {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, frame / 60.0, 1 / 60.0) == LIBERA_OK);
        const auto label = "frame " + std::to_string(frame);
        checkParticles(host, cpu, kLbSpeed * frame / 60.0, label.c_str());
    }
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK);
    std::cout << "PASS: the start step births the burst; each frame moves it by Speed / 60\n";
    return 0;
}
