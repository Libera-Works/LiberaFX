// #579: a rehearsal (SpawnableHostOptions::rehearsal) shows everything of an effect at once and nobody hears it. With a folder: every package
// in it, so that no shipped sample has a system or a Spawnable Group that the graphics driver would meet first in the game.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectPrograms.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGameTags.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbStateSignals.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rehearsal_tests
{
using namespace liberafx;
using Id = std::array<std::uint8_t, 16>;
constexpr auto kLbStep = 1.0 / 30;

struct Seen final
{
    std::set<Id> groups;
    std::map<Id, std::uint64_t> systems; // the most particles that lived
    std::map<std::string, std::size_t> told; // what the game heard, by the way that it came
    std::uint64_t refused = 0; // births beyond a capacity, which an engine writes to its log
    Result result = Result::Ok;
};

// A game that fires every Input Signal of the effect (group: null) or of an instance, each with a value if it takes one.
void fireAll(SpawnableHost& host, const SpawnableHostEvent* group)
{
    auto target = SpawnableDebugTarget{};
    target.scope.kind = SpawnableScopeKind::Instance;
    if (group)
    {
        std::copy_n(group->containerId, 16, target.scope.containerId);
        target.scope.instanceId = group->instanceId;
        if (host.debugTarget(target.scope, target) != Result::Ok) return; // it is over
    }
    const double values[16]{1, 2, 3};
    const auto fire = [&](const char* name, const double* value, std::size_t width) {
        if (!value) return group ? host.fireInstanceSignal(target, name) : host.fireGameSignal(name);
        return group ? host.fireInstanceSignal(target, name, value, width) : host.fireGameSignal(name, value, width);
    };
    const auto& ports = host.package().gameIoPorts;
    for (auto index = std::size_t{}; group || index < ports.size(); ++index)
    {
        auto name = static_cast<const char*>(nullptr);
        if (!group) name = ports[index].name.c_str();
        else if (host.instancePortName(group->containerId, index, name) != Result::Ok) return;
        // Outputs and properties refuse it; of the widths only the right one is taken.
        if (fire(name, nullptr, 0) != Result::InvalidValueType) continue;
        for (const auto width : {1, 2, 3, 4, 16})
            if (fire(name, values, static_cast<std::size_t>(width)) == Result::Ok) break;
    }
}

auto play(const SpawnablePackage& package, bool rehearsal, int steps, bool fires = false) -> Seen
{
    auto seen = Seen{};
    auto options = SpawnableHostOptions{};
    options.rehearsal = rehearsal;
    auto host = std::unique_ptr<SpawnableHost>{};
    seen.result = SpawnableHost::create(package, options, host);
    auto globals = std::shared_ptr<GlobalGameIo>{};
    LIBERAFX_CHECK(GlobalGameIo::create(globals) == Result::Ok);
    if (seen.result == Result::Ok) LIBERAFX_CHECK(host->setGlobalGameIo(globals) == Result::Ok);
    const double camera[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10, 0, 0, 0, 1}, projection[4]{0, 1.5707963267948966, 1, 0.1};
    for (auto step = 0; seen.result == Result::Ok && step <= steps; ++step)
    {
        seen.result = host->advance(step * kLbStep, step == 0 ? 0 : kLbStep);
        if (fires && step == 1) fireAll(*host, nullptr);
        auto born = std::vector<SpawnableHostEvent>{};
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);)
        {
            seen.told["a Signal inside a Spawnable Group"] += event.kind == SpawnableHostEventKind::Signal;
            if (event.kind != SpawnableHostEventKind::Spawn) continue;
            auto group = Id{};
            std::copy_n(event.containerId, group.size(), group.begin());
            if (seen.groups.insert(group).second && fires) born.push_back(event); // one of each group is enough
        }
        for (const auto& event : born) fireAll(*host, &event);
        for (auto event = NamedIoEvent{}; host->popGameIoEvent(event);) ++seen.told[event.identity.instanceId ? "Game I/O of an instance" : "Game I/O of the effect"];
        for (auto event = GlobalSignalEvent{}; globals->nextSignal(event);) ++seen.told["a Global Signal"];
        auto modules = std::array<post_process::ModuleEntry, post_process::kLbModules>{};
        auto count = std::size_t{};
        LIBERAFX_CHECK(host->postProcessModules(camera, projection, modules, count) == Result::Ok);
        seen.told["a post process module"] += count;
        auto blurs = std::vector<post_process::RadialBlurPoint>{};
        LIBERAFX_CHECK(host->radialBlurPoints(camera, projection, blurs) == Result::Ok);
        seen.told["a radial blur"] += blurs.size();
        auto all = EffectStatistics{};
        auto systems = std::vector<SystemStatistics>{};
        LIBERAFX_CHECK(host->statistics(all, &systems) == Result::Ok);
        seen.refused = all.counters[static_cast<std::size_t>(StatisticsCounter::CpuSpawns)];
        for (const auto& system : systems) seen.systems[system.id] = std::max(seen.systems[system.id], system.particles);
    }
    return seen;
}

void small()
{
    auto package = scope_life_packages::launch(); // the second stage starts at the end of the first, after 2 s
    package.cpuPrograms = scope_life_packages::particlesOf(0, 0);
    LIBERAFX_CHECK(host::unpreparedText(host::EffectPlan{package}, 0, "Silent", "Prepare()").empty()); // it draws nothing
    for (auto& group : package.templates) group.cpuPrograms = scope_life_packages::particlesOf(0, 0);
    const auto played = play(package, false, 2), shown = play(package, true, 2);
    LIBERAFX_CHECK(played.result == Result::Ok && played.groups.size() == 1);
    for (const auto& system : played.systems) LIBERAFX_CHECK(system.second == 0);
    LIBERAFX_CHECK(shown.result == Result::Ok && shown.groups.size() == 2 && !shown.systems.empty());
    for (const auto& system : shown.systems) LIBERAFX_CHECK(system.second >= kLbRehearsalBirths);

    package.warmupTime = 5;
    package.warmupRate = 30;
    auto options = SpawnableHostOptions{};
    options.rehearsal = true;
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(package, options, host) == Result::Ok && host->advance(0, 0) == Result::Ok);
    LIBERAFX_CHECK(host->timeSnapshot().effectTime == 0); // without the warm-up

    package.warmupTime = package.warmupRate = 0; // a play would be over after it
    // What the game could find or hear of a play, and of a rehearsal.
    for (const auto rehearsal : {false, true})
    {
        options.rehearsal = rehearsal;
        LIBERAFX_CHECK(SpawnableHost::create(package, options, host) == Result::Ok);
        const char* tag = "Battle";
        auto query = GameTagQuery{};
        LIBERAFX_CHECK(host->setGameTags(&tag, 1) == Result::Ok && host->matchesGameTags(query) == !rehearsal);
        query.tags = &tag;
        query.tagCount = 1;
        LIBERAFX_CHECK(host->matchesGameTags(query) == !rehearsal);
        auto signals = std::shared_ptr<StateSignals>{};
        LIBERAFX_CHECK(StateSignals::create(signals) == Result::Ok);
        signals->setHeard(true);
        LIBERAFX_CHECK(host->setStateSignals(signals) == Result::Ok && host->advance(0, 0) == Result::Ok);
        LIBERAFX_CHECK((signals->find(host->effectId()) != nullptr) == !rehearsal);
        host->endPlay(GoneReason::Stopped);
        LIBERAFX_CHECK(signals->collect() == Result::Ok);
        auto said = StateSignal{};
        LIBERAFX_CHECK(signals->nextGone(said) == !rehearsal);
    }
}

// The game would feel the World Fields of a rehearsal and count it in its limits, so no world takes both.
void worlds()
{
    const auto package = scope_life_packages::launch();
    for (const auto rehearsalFirst : {false, true})
    {
        auto world = std::unique_ptr<EffectWorld>{};
        LIBERAFX_CHECK(EffectWorld::create({}, world) == Result::Ok);
        auto hosts = std::array<std::unique_ptr<SpawnableHost>, 2>{};
        auto frames = std::array<EffectFrame, 2>{};
        for (auto index = std::size_t{}; index < 2; ++index)
        {
            auto options = SpawnableHostOptions{};
            options.rehearsal = (index == 0) == rehearsalFirst;
            LIBERAFX_CHECK(SpawnableHost::create(package, options, hosts[index]) == Result::Ok);
            frames[index].host = hosts[index].get();
        }
        LIBERAFX_CHECK(world->advance(frames.data(), 2, 0) == Result::InvalidArgument && world->instanceCount() == 0);
        LIBERAFX_CHECK(world->advance(frames.data(), 1, 0) == Result::Ok && world->instanceCount() == 1);
        LIBERAFX_CHECK(world->advance(frames.data() + 1, 1, 0) == Result::InvalidArgument && world->instanceCount() == 1);
        LIBERAFX_CHECK(world->advance(frames.data(), 1, 0) == Result::Ok);
    }
}

void samples(const std::filesystem::path& folder)
{
    auto count = 0, missed = 0, warned = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
    {
        if (entry.path().extension() != ".lfxp") continue;
        auto file = std::ifstream(entry.path(), std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        auto package = SpawnablePackage{};
        LIBERAFX_CHECK(loadSpawnablePackage(bytes.data(), bytes.size(), package) == Result::Ok);
        const auto name = entry.path().stem().string();
        const auto seen = play(package, true, 4);
        ++count;
        const auto warning = host::unpreparedText(host::EffectPlan{package}, 0, name, "Prepare()");
        LIBERAFX_CHECK(warning.empty() || (warning.find(name + " plays") == 0 && warning.find("Call Prepare() in") != std::string::npos));
        warned += !warning.empty();
        const auto miss = [&](const std::string& what) { std::cerr << name << ": " << what << '\n'; ++missed; };
        if (seen.result != Result::Ok) miss("ended with " + std::to_string(static_cast<int>(seen.result)));
        for (const auto& [what, times] : seen.told)
            if (times != 0) miss("told the game " + what + ", " + std::to_string(times) + " times");
        if (seen.refused != 0 && play(package, false, 4).refused == 0) miss("a warning about " + std::to_string(seen.refused) + " births that only the rehearsal asked for");
        if (seen.groups.size() != package.templates.size())
            miss("started " + std::to_string(seen.groups.size()) + " of " + std::to_string(package.templates.size()) + " groups");
        for (const auto& system : seen.systems)
            if (system.second == 0) miss("a CPU system without a particle");
    }
    std::cout << count << " samples rehearsed, " << missed << " misses.\n";
    std::cout << warned << " of them have something for the graphics driver to compile.\n";
    LIBERAFX_CHECK(count > 100 && missed == 0 && warned > 100);
}
// The packages of these folders tell the game much when they play. Their rehearsal tells nothing, in any of the ways.
void loud(const std::vector<std::filesystem::path>& folders)
{
    auto heard = std::map<std::string, std::size_t>{};
    auto wrong = 0;
    const auto both = [&](const std::string& name, const SpawnablePackage& package) {
        for (const auto& [what, times] : play(package, false, 75, true).told) heard[what] += times;
        for (const auto& [what, times] : play(package, true, 75, true).told)
            if (times != 0) std::cerr << name << ": its rehearsal told " << what << ", " << times << " times\n", ++wrong;
    };
    both("a group in a group", scope_life_packages::nested()); // the outer one is over after 2 s, and the inner one says so
    for (const auto& folder : folders)
        for (const auto& entry : std::filesystem::directory_iterator(folder))
        {
            if (entry.path().extension() != ".lfxp") continue;
            auto file = std::ifstream(entry.path(), std::ios::binary);
            const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            auto package = SpawnablePackage{};
            if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) continue; // some are wrong on purpose
            both(entry.path().stem().string(), package);
        }
    for (const auto& [what, times] : heard)
    {
        std::cout << "heard in plays: " << what << ", " << times << " times\n";
        if (times == 0) std::cerr << "No package of this test tells " << what << ".\n", ++wrong;
    }
    LIBERAFX_CHECK(heard.size() == 6 && wrong == 0);
}
} // namespace rehearsal_tests

int main(int count, char** arguments)
{
    rehearsal_tests::small();
    rehearsal_tests::worlds();
    if (count > 1) rehearsal_tests::samples(arguments[1]);
    if (count > 2) rehearsal_tests::loud({arguments + 2, arguments + count});
    std::cout << "Rehearsals passed.\n";
}
