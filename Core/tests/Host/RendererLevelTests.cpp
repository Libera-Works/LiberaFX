// #391 (docs/design/target-renderers.md §12): the engine reports its renderer by id, the package turns the id into LIBERA FX's
// Feature Level, and rows set to Stop that are off at that level stop, whatever the quality tier. An id that the package does
// not know switches nothing off and gives one sentence for the log.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

using namespace liberafx;
using namespace scope_life_packages;

namespace {
constexpr auto kLbLevels = std::string_view{R"("featureLevels":{"wide":3,"narrow":1})"};
constexpr auto kLbGroup = std::string_view{"00000000-0000-0000-0000-00000000002a"}; // id(42), the child of listening()
constexpr auto kLbStep = 0.25;

// The id of the CPU particle system that particlesOf() makes.
auto particleSystem() -> Id { auto result = Id{}; result[0] = 1; return result; }
constexpr auto kLbSystem = std::string_view{"01000000-0000-0000-0000-000000000000"};

auto stop(std::string_view kind, std::string_view container, std::string_view system, int tiers, int offAt) -> std::string
{
    auto text = "{\"kind\":\"" + std::string(kind) + "\"";
    if (!container.empty()) text += ",\"container\":\"" + std::string(container) + "\"";
    if (!system.empty()) text += ",\"system\":\"" + std::string(system) + "\"";
    return text + ",\"tiers\":" + std::to_string(tiers) + ",\"offAt\":" + std::to_string(offAt) + "}";
}
auto create(const std::string& properties, std::unique_ptr<SpawnableHost>& host) -> Result
{
    auto data = listening();
    const auto render = "{\"type\":\"render_config\"," + properties + "}";
    data.rootRenderConfiguration.assign(render.begin(), render.end());
    return SpawnableHost::create(std::move(data), {}, host);
}
struct Player final {
    std::unique_ptr<SpawnableHost> host;
    double time = 0;
    explicit Player(const std::string& stops, std::string_view levels = kLbLevels)
    {
        LIBERAFX_CHECK(create(std::string(levels) + ",\"simulationStops\":[" + stops + "]", host) == Result::Ok);
    }
    void use(const char* renderer, unsigned level)
    {
        LIBERAFX_CHECK(host->setRenderer(renderer) == Result::Ok && host->featureLevel() == level);
    }
    void step(int count = 1)
    {
        for (; count > 0; --count) {
            LIBERAFX_CHECK(host->advance(time, time > 0 ? kLbStep : 0) == Result::Ok);
            time += kLbStep;
            for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
                if (event.kind == SpawnableHostEventKind::Spawn) instance = event.instanceId;
        }
    }
    // The running instances of the group: the host's count has the particles of the root too.
    auto instances() const -> std::size_t { return host->activeCount() - rootParticles(); }
    auto rootParticles() const -> std::size_t
    {
        auto count = std::size_t{};
        LIBERAFX_CHECK(host->cpuParticleCount(particleSystem().data(), count) == Result::Ok);
        return count;
    }
    auto childParticles() const -> std::size_t
    {
        auto scope = SpawnableScope{};
        scope.kind = SpawnableScopeKind::Instance;
        const auto container = id(42);
        std::copy(container.begin(), container.end(), scope.containerId);
        scope.instanceId = instance;
        auto count = std::size_t{};
        LIBERAFX_CHECK(host->cpuParticleCount(scope, particleSystem().data(), count) == Result::Ok);
        return count;
    }
    GeneratorInstanceId instance{};
};

void particlesOfTheRoot()
{
    const auto row = stop("cpu", {}, kLbSystem, 0, 1); // off at level 1 only
    auto wide = Player(row), narrow = Player(row), silent = Player(row);
    wide.use("wide", 3);
    narrow.use("narrow", 1);
    wide.step(3); narrow.step(3); silent.step(3);
    LIBERAFX_CHECK(wide.rootParticles() > 0 && silent.rootParticles() == wide.rootParticles());
    LIBERAFX_CHECK(narrow.rootParticles() == 0);
    // The renderer changes while the effect plays, in both directions; the same id again changes nothing.
    wide.use("narrow", 1);
    wide.use("narrow", 1);
    wide.step();
    LIBERAFX_CHECK(wide.rootParticles() == 0);
    narrow.use("wide", 3);
    narrow.step(3);
    LIBERAFX_CHECK(narrow.rootParticles() > 0);
}

void checkedRenderers()
{
    auto package = SpawnablePackage{};
    const auto with = [&](std::string_view render) { package.rootRenderConfiguration.assign(render.begin(), render.end()); };
    LIBERAFX_CHECK(!checksRenderer(package, "narrow"));
    with(R"({"type":"render_config","checkedRenderers":["wide"]})");
    LIBERAFX_CHECK(checksRenderer(package, "wide") && !checksRenderer(package, "narrow") && !checksRenderer(package, ""));
    // A package with a Screen: its values, then its control rows. It is off at level 1.
    with(R"({"type":"render_config","featureLevels":{"wide":3,"narrow":1},"simulationStops":[{"kind":"screen","system":"01000000-0000-0000-0000-000000000000","tiers":0,"offAt":1}]})");
    LIBERAFX_CHECK(!drawsScreen(package, 0));
    LIBERAFX_CHECK(systemsOffAt(package, "screen", 1).size() == 1 && systemsOffAt(package, "screen", 1)[0] == particleSystem());
    LIBERAFX_CHECK(systemsOffAt(package, "screen", 0).empty() && systemsOffAt(package, "screen", 3).empty() && systemsOffAt(package, "gpu", 1).empty());
    auto port = SpawnablePackageGameIoPort{};
    port.kind = 5; // Post Process
    port.nodeId = particleSystem();
    package.gameIoPorts.push_back(port);
    port.nodeId[0] = 2;
    package.gameIoPorts.push_back(port);
    LIBERAFX_CHECK(drawsScreen(package, 0) && drawsScreen(package, 3) && !drawsScreen(package, 1));
}

void tiersAndLevelsJoin()
{
    // Off at High (bit 2) and at level 1.
    auto player = Player(stop("gpu", {}, kLbSystem, 4, 1));
    const auto stopped = [&] { return player.host->gpuSystemStopped(nullptr, particleSystem().data()); };
    const auto tier = [&](HostQualityTier value) {
        LIBERAFX_CHECK(player.host->setHostQuality({HostQualityAvailability::Known, value, HostQualitySource::HostPolicy, 0}) == Result::Ok);
    };
    player.use("wide", 3);
    LIBERAFX_CHECK(stopped()); // no tier given: High
    tier(HostQualityTier::Low);
    LIBERAFX_CHECK(!stopped());
    player.use("narrow", 1);
    LIBERAFX_CHECK(stopped());
    tier(HostQualityTier::Cinematic);
    LIBERAFX_CHECK(stopped());
}

void groups()
{
    const auto row = stop("spawnable", kLbGroup, {}, 0, 1);
    auto wide = Player(row), narrow = Player(row);
    wide.use("wide", 3);
    narrow.use("narrow", 1);
    wide.step(2); narrow.step(2);
    LIBERAFX_CHECK(wide.instances() == 1 && narrow.instances() == 0);
    wide.use("narrow", 1);
    wide.step();
    LIBERAFX_CHECK(wide.instances() == 0); // its instance ended with the change

    // A row inside the group: a live instance follows the change too.
    auto inside = Player(stop("cpu", kLbGroup, kLbSystem, 0, 1));
    inside.use("wide", 3);
    inside.step(3);
    LIBERAFX_CHECK(inside.childParticles() > 0);
    inside.use("narrow", 1);
    inside.step();
    LIBERAFX_CHECK(inside.instances() == 1 && inside.childParticles() == 0);
}

void warnings()
{
    const auto row = stop("cpu", {}, kLbSystem, 0, 7); // off at every level
    auto player = Player(row);
    const auto known = std::string{", so nothing is switched off for a Feature Level. The effect knows: wide, narrow."};
    LIBERAFX_CHECK(player.host->rendererWarning() == "No renderer was reported" + known);
    player.use("narrow", 1);
    LIBERAFX_CHECK(player.host->rendererWarning().empty());
    player.use("SomePipeline", 0);
    LIBERAFX_CHECK(player.host->rendererWarning() == "The renderer \"SomePipeline\" is not in the effect's list" + known);
    player.step(3);
    LIBERAFX_CHECK(player.rootParticles() > 0); // never a silent stop
    LIBERAFX_CHECK(player.host->setRenderer("") == Result::InvalidArgument);
    LIBERAFX_CHECK(player.host->setRenderer(std::string(SpawnableHost::kLbMaxRendererId + 1, 'x')) == Result::InvalidArgument);

    // A package without levels does not ask and does not warn.
    auto plain = Player({}, "\"defaultQualityTier\":2");
    LIBERAFX_CHECK(plain.host->rendererWarning().empty());
    plain.use("SomePipeline", 0);
    LIBERAFX_CHECK(plain.host->rendererWarning().empty());
}

void damaged()
{
    auto host = std::unique_ptr<SpawnableHost>{};
    for (const auto* levels : {"[]", "{}", R"({"wide":0})", R"({"wide":4})", R"({"wide":"3"})", R"({"":3})"})
        LIBERAFX_CHECK(create("\"featureLevels\":" + std::string(levels), host) == Result::InvalidBinary && !host);
    for (const auto offAt : {-1, 8})
        LIBERAFX_CHECK(create(std::string(kLbLevels) + ",\"simulationStops\":[" + stop("cpu", {}, kLbSystem, 0, offAt) + "]", host) ==
            Result::InvalidBinary);
}
// An engine that reads the draws before it makes the host asks the package: the same answer as the host's.
void beforeTheHost()
{
    const auto level = [](std::string_view properties, std::string_view renderer) {
        auto data = listening();
        const auto render = "{\"type\":\"render_config\"," + std::string(properties) + "}";
        data.rootRenderConfiguration.assign(render.begin(), render.end());
        return featureLevelOf(data, renderer);
    };
    LIBERAFX_CHECK(level(kLbLevels, "wide") == 3 && level(kLbLevels, "narrow") == 1);
    LIBERAFX_CHECK(level(kLbLevels, "SomePipeline") == 0 && level(kLbLevels, "") == 0);
    LIBERAFX_CHECK(level("\"defaultQualityTier\":2", "wide") == 0);
}
} // namespace

int main()
{
    particlesOfTheRoot();
    checkedRenderers();
    tiersAndLevelsJoin();
    groups();
    beforeTheHost();
    warnings();
    damaged();
    std::cout << "PASS: renderers and Feature Levels\n";
}
