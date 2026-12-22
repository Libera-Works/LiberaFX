// #328 (docs/design/node-pack-contract.md, section 1.2): a program that stands for a game. The C++ version of a pack's
// operator is compiled in and handed over through the project node registry, as the Unity and Godot plugins do. A CPU
// particle's Update computes one curve over Age by the C++ version (red), by a pack's formula (green) and by the built-in
// node (blue). Fixture: `CommentImageSmokeTests --project-shader-fixtures <root>/project-shader`, folder cpu. Without it
// the test skips (77).
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbProjectNodes.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace liberafx;

static auto load(const std::filesystem::path& file) -> SpawnablePackage
{
    auto input = std::ifstream(file, std::ios::binary);
    LIBERAFX_CHECK(input.good());
    const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}

static auto play(const std::filesystem::path& folder, const std::string& name, const host::ProjectNodeRegistry& nodes) -> Result
{
    auto line = std::ifstream(folder / (name + ".txt"));
    auto role = std::string{};
    auto text = std::string{};
    LIBERAFX_CHECK(static_cast<bool>(line >> role >> text));
    std::uint8_t particle[16]{};
    auto digit = 0u;
    for (const auto c : text)
        if (c != '-' && digit < 32u)
        {
            particle[digit / 2u] = static_cast<std::uint8_t>(particle[digit / 2u] * 16 + std::stoi(std::string(1, c), nullptr, 16));
            ++digit;
        }
    LIBERAFX_CHECK(digit == 32u);

    auto host = std::unique_ptr<SpawnableHost>{};
    if (const auto status = SpawnableHost::create(load(folder / (name + ".lfxp")), SpawnableHostOptions{}, nodes.descriptors, nodes.count, host);
        status != Result::Ok)
        return status;
    auto rising = 0u;
    for (auto frame = 0; frame <= 60; ++frame)
    {
        if (const auto status = host->advance(frame / 60.0, frame == 0 ? 0.0 : 1.0 / 60.0); status != Result::Ok) return status;
        auto count = std::size_t{};
        LIBERAFX_CHECK(host->cpuParticleCount(particle, count) == Result::Ok);
        for (auto index = std::size_t{}; index < count; ++index)
        {
            auto one = CpuParticleSnapshot{};
            LIBERAFX_CHECK(host->cpuParticleAt(particle, index, one) == Result::Ok);
            LIBERAFX_CHECK(std::fabs(one.color[0] - one.color[2]) < 1e-6f && std::fabs(one.color[1] - one.color[2]) < 1e-6f);
            if (one.color[2] > 0.05f && one.color[2] < 0.95f) ++rising;
        }
    }
    LIBERAFX_CHECK(rising > 50u); // the curve was seen between its ends
    return Result::Ok;
}

int main(int argc, char** argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "cpu.lfxp"))
    {
        std::puts("pack operator nodes: no fixtures, skipped");
        return 77;
    }
    const auto folder = std::filesystem::path(argv[1]);
    const auto nodes = host::projectNodes();
    LIBERAFX_CHECK(nodes.count == 1);
    LIBERAFX_CHECK(play(folder, "cpu", nodes) == Result::Ok);
    // The formula needs nothing in the game; without its C++ version the other effect is refused.
    LIBERAFX_CHECK(play(folder, "formula", {}) == Result::Ok);
    LIBERAFX_CHECK(play(folder, "cpu", {}) == Result::UnknownCustomNode);
    std::puts("pack operator nodes: the C++ version, the formula and the built-in node give one curve");
    return 0;
}
