// #420 several renderers in one system (Tests/ManyRenderersFixture.cs) through the engine API.
//   liberafx_many_renderers_tests <effect-node folder>
// many-renderers-kinds.lfxp: two sprites, models, metaballs, decals and lights, once in a CPU Particle and once in a Direct
// Draw. Every draw has a nodeId of its own; the two of a system name the same system and read the same particles.
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
using namespace liberafx;

auto load(const std::filesystem::path& path) -> SpawnablePackage
{
    auto file = std::ifstream(path, std::ios::binary);
    LIBERAFX_CHECK(file.good());
    const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), {}};
    auto package = SpawnablePackage{};
    LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
    return package;
}

auto describe(const std::string& json, draw::RenderDescription& out, draw::DescribeError& error) -> Result
{
    return draw::describeRender(reinterpret_cast<const std::uint8_t*>(json.data()), json.size(), out, false, &error);
}

void everyKind(const std::filesystem::path& file)
{
    auto package = load(file);
    const auto json = std::string(package.rootRenderConfiguration.begin(), package.rootRenderConfiguration.end());
    auto description = draw::RenderDescription{};
    auto error = draw::DescribeError{};
    if (describe(json, description, error) != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
    LIBERAFX_CHECK(error.message.empty() && description.draws.size() == 20);

    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(std::move(package), {}, host) == Result::Ok);
    for (auto step = 0; step <= 5; ++step) LIBERAFX_CHECK(host->advance(step * 0.1, step ? 0.1 : 0) == Result::Ok);

    auto cards = std::set<draw::Id>{};
    auto systems = std::map<draw::Id, std::vector<draw::Kind>>{};
    for (const auto& draw : description.draws)
    {
        LIBERAFX_CHECK(cards.insert(draw.nodeId).second && draw.nodeId != draw.systemNodeId);
        systems[draw.systemNodeId].push_back(draw.kind);
        auto count = std::size_t{}, written = std::size_t{};
        LIBERAFX_CHECK(host->cpuParticleCount({}, draw.systemNodeId.data(), count) == Result::Ok && count == 1);
        const auto customs = static_cast<std::size_t>(draw.renderGraph->customSlotCount());
        auto custom = std::vector<double>(customs + 1);
        auto particle = RenderParticle{};
        LIBERAFX_CHECK(host->cpuParticleReadRender({}, draw.systemNodeId.data(), 0, &particle, 1, written, custom.data(), customs) == Result::Ok && written == 1);
        if (draw.kind != draw::Kind::Light) continue;
        auto lights = std::unique_ptr<draw::LightCard>{};
        LIBERAFX_CHECK(draw::LightCard::create(draw, lights) == Result::Ok);
        LIBERAFX_CHECK(lights->update(*host, {}, {}) == Result::Ok && lights->lights().size() == 1);
    }
    LIBERAFX_CHECK(systems.size() == 10);
    auto kinds = std::map<draw::Kind, int>{};
    for (const auto& [system, both] : systems)
    {
        LIBERAFX_CHECK(both.size() == 2 && both[0] == both[1]);
        ++kinds[both[0]];
    }
    LIBERAFX_CHECK(kinds.size() == 5);
    for (const auto& [kind, count] : kinds) LIBERAFX_CHECK(count == 2); // a CPU Particle and a Direct Draw

    // A package from before systemNodeId is refused with a message, and so is a nodeId that two draws share.
    const auto field = std::string("\"systemNodeId\":");
    auto old = json;
    old.replace(old.find(field), field.size(), "\"formerNodeId\":");
    auto refused = draw::RenderDescription{};
    LIBERAFX_CHECK(describe(old, refused, error) != Result::Ok && error.message.find("systemNodeId") != std::string::npos);
    const auto id = [&](std::size_t from) { return json.find("\"nodeId\":\"", json.find(from == 0 ? "\"cpuParticles\"" : field, from)) + 10; };
    const auto first = id(0), second = id(first);
    auto twice = json;
    twice.replace(second, 36, json.substr(first, 36));
    LIBERAFX_CHECK(second != first && describe(twice, refused, error) != Result::Ok && error.message.find("nodeId") != std::string::npos);
}
} // namespace

int main(int argc, char** argv)
{
    LIBERAFX_CHECK(argc == 2);
    const auto folder = std::filesystem::path(argv[1]);
    everyKind(folder / "many-renderers-kinds.lfxp");
    auto description = draw::RenderDescription{};
    auto error = draw::DescribeError{};
    const auto picture = load(folder / "many-renderers.lfxp").rootRenderConfiguration;
    LIBERAFX_CHECK(describe(std::string(picture.begin(), picture.end()), description, error) == Result::Ok && description.draws.size() == 4);
    std::puts("many renderers in one system: ok");
    return 0;
}
