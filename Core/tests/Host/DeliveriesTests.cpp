// #394: SpawnableHost::deliveries() says what the queues then give, in every frame and after every call of the game. An
// engine does not visit an effect without a mark, so a mark that is missing would lose events.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace liberafx;
using namespace scope_life_packages;

struct Seen final { std::size_t events = 0, gameIo = 0, globals = 0, nothing = 0; };

// Takes everything, as an engine does after an advance. A mark must be there exactly when its queue gives something; an open
// step of Signal properties has the mark without an event, which only costs a visit.
void drain(SpawnableHost& host, Seen& seen)
{
    const auto marks = host.deliveries();
    LIBERAFX_CHECK((marks & ~(kLbDeliveryEvents | kLbDeliveryGameIo | kLbDeliveryGlobals)) == 0);
    auto events = std::size_t{}, gameIo = std::size_t{};
    auto event = SpawnableHostEvent{};
    while (host.popEvent(event)) ++events;
    LIBERAFX_CHECK((events != 0) == ((marks & kLbDeliveryEvents) != 0));
    if (marks & kLbDeliveryGlobals) ++seen.globals;
    const auto handed = host.handOverGlobalSignals();
    LIBERAFX_CHECK(handed == Result::Ok && (host.deliveries() & kLbDeliveryGlobals) == 0);
    auto named = NamedIoEvent{};
    while (host.popGameIoEvent(named)) ++gameIo;
    LIBERAFX_CHECK(gameIo == 0 || (marks & kLbDeliveryGameIo) != 0);
    LIBERAFX_CHECK(host.deliveries() == 0);
    seen.events += events;
    seen.gameIo += gameIo;
    if (marks == 0) ++seen.nothing;
}

// False: the host refuses the package (a custom node that is not registered here).
auto play(SpawnablePackage package, const std::shared_ptr<GlobalGameIo>& globals, Seen& seen) -> bool
{
    auto signals = std::vector<std::string>{};
    for (const auto& port : package.gameIoPorts)
        if (port.kind == static_cast<std::uint8_t>(NamedIoKind::InputSignal)) signals.push_back(port.name);
    auto host = std::unique_ptr<SpawnableHost>{};
    if (SpawnableHost::create(std::move(package), {}, host) != Result::Ok) return false;
    if (globals && host->usesGlobalGameIo()) LIBERAFX_CHECK(host->setGlobalGameIo(globals) == Result::Ok);
    drain(*host, seen);
    for (auto frame = 0; frame < 90; ++frame)
    {
        (void)host->advance(frame / 30.0, frame ? 1 / 30.0 : 0);
        drain(*host, seen);
        // Between two advances: what a call of the game causes waits as well.
        if (frame % 10 == 3)
            for (const auto& name : signals)
            {
                (void)host->fireGameSignal(name.c_str());
                drain(*host, seen);
            }
        if (frame == 60) { (void)host->finish(); drain(*host, seen); }
    }
    const auto force = host->forceTerminate({});
    LIBERAFX_CHECK(force != Result::Ok || (host->deliveries() & kLbDeliveryEvents) != 0 || host->rootFinished());
    drain(*host, seen);
    return true;
}

// The events of a shared world in the frame in which the game gets them, visited one effect after another as an engine does it. What
// an effect sends makes the game call the next one, so something also starts to wait between two visits.
using Log = std::vector<std::string>;
auto world(const std::vector<SpawnablePackage>& packages, bool asksFirst, const Threads& threads) -> Log
{
    constexpr auto kCopies = std::size_t{4};
    auto hosts = std::vector<std::unique_ptr<SpawnableHost>>{};
    for (auto copy = std::size_t{}; copy < kCopies; ++copy)
        for (const auto& package : packages)
            if (auto host = std::unique_ptr<SpawnableHost>{}; SpawnableHost::create(package, {}, host) == Result::Ok)
                hosts.push_back(std::move(host));
    auto options = EffectWorldOptions{};
    options.threads = threads;
    options.minimumParallelWork = 0;
    auto shared = std::unique_ptr<EffectWorld>{};
    LIBERAFX_CHECK(!hosts.empty() && EffectWorld::create(options, shared) == Result::Ok);
    auto log = Log{};
    auto parallel = std::size_t{};
    auto frames = std::vector<EffectFrame>(hosts.size());
    for (auto frame = 0; frame < 60; ++frame)
    {
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
        {
            frames[index] = {};
            frames[index].host = hosts[index].get();
            frames[index].time = frame / 30.0;
            frames[index].delta = frame ? 1 / 30.0 : 0;
        }
        LIBERAFX_CHECK(shared->advance(frames.data(), frames.size(), 1 / 30.0) == Result::Ok);
        parallel = std::max<std::size_t>(parallel, shared->stats().lastParallelEffects);
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
        {
            auto& host = *hosts[index];
            if (asksFirst && !host.deliveries()) continue;
            const auto place = std::to_string(frame) + " " + std::to_string(index) + " ";
            auto sent = false;
            for (auto event = SpawnableHostEvent{}; host.popEvent(event); sent = true)
                log.push_back(place + "event " + std::to_string(static_cast<int>(event.kind)) + " " + std::to_string(event.instanceId) + " " +
                              std::to_string(event.time));
            for (auto event = NamedIoEvent{}; host.popGameIoEvent(event); sent = true)
                log.push_back(place + "Game I/O " + std::to_string(event.portIndex) + " " + std::to_string(event.identity.instanceId) + " " +
                              std::to_string(event.values[0]));
            if (!sent) continue;
            auto& next = *hosts[(index + 1) % hosts.size()];
            for (const auto& port : next.package().gameIoPorts)
                if (port.kind == static_cast<std::uint8_t>(NamedIoKind::InputSignal)) (void)next.fireGameSignal(port.name.c_str());
        }
    }
    if (threads.parallel()) LIBERAFX_CHECK(parallel > 1); // else the marks of the lanes are not tested
    return log;
}

void noFrameLater(const std::vector<SpawnablePackage>& packages)
{
    test_threads::TestWorkerThreads workers(3);
    workers.waitReady();
    const auto always = world(packages, false, {});
    LIBERAFX_CHECK(!always.empty());
    LIBERAFX_CHECK(world(packages, true, {}) == always);
    LIBERAFX_CHECK(world(packages, true, workers.threads()) == always);
}
}

int main(int count, char** arguments)
{
    auto seen = Seen{};
    LIBERAFX_CHECK(play(single(), nullptr, seen));
    LIBERAFX_CHECK(play(single(true), nullptr, seen));
    LIBERAFX_CHECK(play(launch(), nullptr, seen));
    LIBERAFX_CHECK(play(nested(), nullptr, seen));
    LIBERAFX_CHECK(play(effectNode(), nullptr, seen));
    LIBERAFX_CHECK(play(groupOnDestroy(), nullptr, seen));
    LIBERAFX_CHECK(seen.events != 0 && seen.nothing != 0);

    auto together = std::vector<SpawnablePackage>{single(), single(true), launch(), nested(), effectNode(), groupOnDestroy()};
    auto folders = std::vector<std::filesystem::path>{};
    for (auto index = 1; index < count; ++index) folders.emplace_back(arguments[index]);
    auto played = 0;
    auto globals = std::shared_ptr<GlobalGameIo>{};
    LIBERAFX_CHECK(GlobalGameIo::create(globals) == Result::Ok);
    for (const auto& folder : folders)
        if (auto file = std::ifstream(folder / "list.lfxsettings", std::ios::binary); file.good())
        {
            const auto text = std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            auto block = std::vector<std::uint8_t>{};
            auto error = std::string{};
            LIBERAFX_CHECK(convertGlobalList(text, block, error) && globals->loadList(block.data(), block.size()) == Result::Ok);
        }
    for (const auto& folder : folders)
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
        {
            if (entry.path().extension() != ".lfxp") continue;
            auto file = std::ifstream(entry.path(), std::ios::binary);
            const auto bytes = std::vector<std::uint8_t>{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            auto package = SpawnablePackage{};
            if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) continue;
            if (package.globals.empty()) together.push_back(package);
            if (play(std::move(package), globals, seen)) ++played;
        }
    noFrameLater(together);
    if (!folders.empty()) LIBERAFX_CHECK(played != 0 && seen.gameIo != 0);
    std::cout << "Deliveries: " << played << " packages, " << seen.events << " events, " << seen.gameIo << " Game I/O events, "
              << seen.globals << " hand-overs of global Signals, " << seen.nothing << " reads without a mark.\n";
    return 0;
}
