// Damaged data of embedded libraries (#652). The bytes that an engine's import has checked are read again without the check against their keys
// (loadImportedPackage). So each part of the data is damaged here, lengths and counts too: the package is refused, or it plays without a crash (the
// sanitizer build looks at every access). The checked reading refuses every one of them. Two effects with one key and other data are told apart.
// Arguments: packages that embed libraries.
#include "../../Source/Package/LbPackageLibraries.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#define require(...) LIBERAFX_CHECK(__VA_ARGS__)

namespace liberafx_damaged_library_tests
{
using Bytes = std::vector<std::uint8_t>;
namespace animation = liberafx::vertex_animation;
using liberafx::Result;

auto read(const std::string& path) -> Bytes
{
    auto stream = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), {}};
}

struct Part final
{
    std::size_t at = 0, size = 0;
    bool shared = false; // by its key, with other effects
};

// Where the data of each embedded library is in the file.
auto parts(const Bytes& file, const liberafx::SpawnablePackage& package) -> std::vector<Part>
{
    auto found = std::vector<Part>{};
    const auto add = [&](const Bytes& data, bool shared) {
        const auto at = std::search(file.begin(), file.end(), data.begin(), data.end());
        require(at != file.end());
        found.push_back({static_cast<std::size_t>(at - file.begin()), data.size(), shared});
    };
    for (const auto& item : package.vertexAnimations)
    {
        auto data = Bytes{};
        require(animation::write(*item.animation, data) == Result::Ok);
        add(data, true);
    }
    for (const auto& item : package.pointSetLibraries) add(*item, true);
    auto description = liberafx::draw::RenderDescription{};
    const auto& render = package.rootRenderConfiguration;
    if (!render.empty() && liberafx::draw::describeRender(render.data(), render.size(), description, false, nullptr) == Result::Ok)
        for (const auto& draw : description.draws)
            if (draw.spriteAnimation && !draw.spriteAnimation->values.empty())
            {
                const auto& values = draw.spriteAnimation->values;
                auto data = Bytes(values.size() * sizeof(values[0]));
                std::memcpy(data.data(), values.data(), data.size());
                add(data, false);
            }
    return found;
}

// Everything that reads the data: the host with its particles, the draws, the texture of a model that moves.
void play(liberafx::SpawnablePackage package)
{
    for (const auto& item : package.vertexAnimations)
    {
        auto texture = animation::Texture{};
        (void)animation::makeTexture(*item.animation, {}, texture);
        for (auto vertex = std::uint32_t{}; vertex < 3; ++vertex) (void)animation::columnOf(*item.animation, vertex);
    }
    const auto plan = std::make_shared<const liberafx::host::EffectPlan>(std::move(package));
    plan->readAhead(0, true);
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    if (liberafx::SpawnableHost::create(plan, {}, nullptr, 0, host) != Result::Ok) return;
    for (auto frame = 0; frame < 4; ++frame)
        if (host->advance((frame + 1) / 10.0, 0.1) != Result::Ok) return;
}

// Nothing at end or behind it is changed: that is no longer of the library.
auto damage(const Bytes& file, std::size_t at, std::size_t end, int kind) -> Bytes
{
    auto damaged = file;
    const auto number = [&](std::uint32_t value) {
        for (auto index = 0u; index < 4u && at + index < end; ++index) damaged[at + index] = static_cast<std::uint8_t>(value >> (8 * index));
    };
    switch (kind)
    {
    case 0: damaged[at] ^= 1u; break;
    case 1: damaged[at] ^= 0x80u; break;
    case 2: number(0); break;
    case 3: number(0xFFFFFFFFu); break;
    case 4: number(0x7FFFFFFFu); break;
    default: number(0x7FC00000u); break; // no number, as a float
    }
    return damaged;
}

void each(const std::string& path)
{
    const auto file = read(path);
    auto whole = liberafx::SpawnablePackage{};
    require(!file.empty() && liberafx::loadSpawnablePackage(file.data(), file.size(), whole) == Result::Ok);
    const auto found = parts(file, whole);
    require(!found.empty());
    play(whole);
    whole = {}; // nothing holds its libraries now
    auto refused = std::size_t{}, played = std::size_t{};
    for (const auto& part : found)
    {
        auto places = std::vector<std::size_t>{};
        const auto before = std::min<std::size_t>(part.at, 24); // kind, key and length of the entry
        for (auto at = part.at - before; at < part.at + std::min<std::size_t>(part.size, 160); ++at) places.push_back(at);
        for (auto step = 1u; step < 200u; ++step) places.push_back(part.at + part.size * step / 200u);
        for (auto back = std::min<std::size_t>(part.size, 48); back > 0; --back) places.push_back(part.at + part.size - back);
        for (const auto at : places)
            for (auto kind = 0; kind < 6; ++kind)
            {
                const auto damaged = damage(file, at, part.at + part.size, kind);
                if (damaged == file) continue;
                auto package = liberafx::SpawnablePackage{};
                require(liberafx::loadSpawnablePackage(damaged.data(), damaged.size(), package) != Result::Ok);
                if (liberafx::loadImportedPackage(damaged.data(), damaged.size(), package) != Result::Ok) { ++refused; continue; }
                play(std::move(package));
                ++played;
            }
    }
    std::printf("%s: %zu libraries, %zu damages refused, %zu played\n", path.c_str(), found.size(), refused, played);
    require(refused != 0);
}

// The same key with other data: refused, and the message names both effects.
void namesBoth(const std::string& path)
{
    const auto file = read(path);
    auto first = liberafx::SpawnablePackage{}, second = liberafx::SpawnablePackage{};
    auto problem = std::string("left over");
    require(liberafx::loadImportedPackage(file.data(), file.size(), first, {"Campfire", &problem}) == Result::Ok && problem.empty());
    for (const auto& part : parts(file, first))
    {
        if (!part.shared) continue;
        // A change that stays readable: the lowest bit of one number.
        for (auto step = 1u; step < 100u; ++step)
        {
            const auto damaged = damage(file, part.at + part.size * step / 100u, part.at + part.size, 0);
            const auto result = liberafx::loadImportedPackage(damaged.data(), damaged.size(), second, {"Torch", &problem});
            require(result != Result::Ok);
            if (problem.empty()) continue; // refused for its structure
            require(problem.find("'Campfire'") != std::string::npos && problem.find("'Torch'") != std::string::npos);
            std::printf("%s\n", problem.c_str());
            require(liberafx::loadImportedPackage(file.data(), file.size(), second, {"Torch", &problem}) == Result::Ok && problem.empty());
            first = {};
            second = {};
            return;
        }
    }
    require(!"no change of the data was told apart");
}
} // namespace liberafx_damaged_library_tests

int main(int argc, char** argv)
{
    using namespace liberafx_damaged_library_tests;
    if (argc < 3 || read(argv[1]).empty())
    {
        std::puts("SKIP: the compiler fixtures are missing");
        return 77;
    }
    for (auto index = 1; index < argc; ++index) each(argv[index]);
    namesBoth(argv[1]);
    namesBoth(argv[2]);
    return 0;
}
