// #376 (docs/design/limits-and-costs.md): a Spawnable Group at a limit leaves the new instance out and counts it; the
// effect plays on. Before, the first spawn past a limit made every later advance fail.
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <memory>

using namespace liberafx;
using namespace scope_life_packages;

namespace {
struct Player final {
    std::unique_ptr<SpawnableHost> host;
    double at = 0;
    std::uint32_t starts = 0, ends = 0;
    Player(SpawnablePackage data, const SpawnableHostOptions& options)
    {
        LIBERAFX_CHECK(SpawnableHost::create(std::move(data), options, host) == Result::Ok);
        step(0);
    }
    void drain()
    {
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {
            starts += event.kind == SpawnableHostEventKind::Spawn;
            ends += event.kind == SpawnableHostEventKind::Destroy;
        }
    }
    // As an engine: a full event queue is drained and the advance goes on.
    void step(double delta)
    {
        at += delta;
        auto result = host->advance(at, delta);
        for (auto again = 0; result == Result::QueueRejected && again < 100; ++again) {
            drain();
            result = host->advance(at, 0);
        }
        LIBERAFX_CHECK(result == Result::Ok);
        drain();
    }
    void fire(std::uint8_t node, int times = 1)
    {
        for (auto index = 0; index < times; ++index) {
            const auto result = host->dispatchSignal(id(node).data());
            LIBERAFX_CHECK(result == Result::Ok || result == Result::QueueRejected);
            drain();
            if (result == Result::QueueRejected) step(0);
        }
    }
    auto counter(StatisticsCounter which) const -> std::uint64_t
    {
        auto all = std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)>{};
        LIBERAFX_CHECK(host->counters(all) == Result::Ok);
        return all[static_cast<std::size_t>(which)];
    }
};
auto limited(std::size_t instances) -> SpawnableHostOptions
{
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = instances;
    return options;
}

// The game sends a Signal again and again; one instance runs from On Start.
void instances()
{
    auto play = Player(single(), limited(4));
    auto report = InstanceLimitReport{};
    LIBERAFX_CHECK(play.host->instanceLimitReport(false, report) == Result::NotReady && report.rejected == 0);
    play.fire(42, 10);
    LIBERAFX_CHECK(play.host->activeCount() == 4 && play.starts == 4);
    LIBERAFX_CHECK(play.counter(StatisticsCounter::GroupInstanceRejects) == 7 && play.counter(StatisticsCounter::GroupMemoryRejects) == 0);
    LIBERAFX_CHECK(play.host->instanceLimitReport(false, report) == Result::Ok);
    LIBERAFX_CHECK(report.containerId == id(42) && report.rejected == 7 && report.limit == 4 && !report.memory);
    const auto text = instanceLimitText(report, "Shot", "Max Active Per Template on the component");
    LIBERAFX_CHECK(text.find("the Spawnable Group 'Shot' left out 7 new instance(s), over its limit of 4 live instances. ") == 0);
    LIBERAFX_CHECK(text.find("lowered by Max Active Per Template on the component, or by maxActivePerTemplate") != std::string::npos);
    LIBERAFX_CHECK(play.host->instanceLimitReport(true, report) == Result::NotReady);
    play.step(1);
    play.step(1.5);
    LIBERAFX_CHECK(play.host->activeCount() == 0 && play.ends == 4); // those left out have no Destroy
    play.fire(42);
    LIBERAFX_CHECK(play.host->activeCount() == 1); // there is room again
}

void memory()
{
    auto options = limited(4096);
    options.memoryBudgetBytesPerTemplate = 256 * 1024;
    auto play = Player(single(), options);
    play.fire(42, 500);
    const auto running = play.host->activeCount();
    auto report = InstanceLimitReport{};
    LIBERAFX_CHECK(running > 4 && running < 500 && play.counter(StatisticsCounter::GroupMemoryRejects) == 501 - running);
    LIBERAFX_CHECK(play.host->instanceLimitReport(true, report) == Result::Ok && report.memory && report.limit == 256 * 1024);
    play.step(3);
    LIBERAFX_CHECK(play.host->activeCount() == 0 && play.ends == running);
}

// The Destroy of one group starts the next: a chain ends where there is no room, and nothing waits for what was left out.
void chains()
{
    auto data = launch();
    data.templates[1] = child(43, 78, 10);
    data.autoDestroyWhenIdle = false;
    auto play = Player(std::move(data), limited(3));
    play.fire(42, 2);
    play.step(1);
    for (auto index = 0; index < 4; ++index) {
        play.fire(42, 3);
        play.step(2.5);
    }
    LIBERAFX_CHECK(play.counter(StatisticsCounter::GroupInstanceRejects) != 0);
    LIBERAFX_CHECK(play.host->finish() == Result::Ok);
    for (auto index = 0; index < 30; ++index) play.step(1);
    LIBERAFX_CHECK(play.host->activeCount() == 0 && play.host->rootFinished());
}

// A group that never ends, spawned at every step.
void endless()
{
    auto data = single();
    data.templates[0].lifecycle->lifeNodeId.reset();
    auto play = Player(std::move(data), limited(64));
    for (auto index = 0; index < 200; ++index) {
        play.fire(42);
        play.step(1.0 / 60);
    }
    LIBERAFX_CHECK(play.host->activeCount() == 64 && play.counter(StatisticsCounter::GroupInstanceRejects) == 137);
    LIBERAFX_CHECK(play.host->stop() == Result::Ok);
}

// More instances start and end in one step than a queue or the cuts of a frame hold (128 each).
void many()
{
    auto play = Player(launch(), limited(2000));
    for (auto index = 0; index < 600; ++index) {
        play.fire(42);
        play.step(1.0 / 480);
    }
    LIBERAFX_CHECK(play.host->activeCount() == 601);
    play.step(2); // every one ends at another time, and each starts one of the second group
    play.step(5);
    LIBERAFX_CHECK(play.ends == 1202 && play.host->activeCount() == 0 && play.counter(StatisticsCounter::GroupInstanceRejects) == 0);
}

// #647: the game reads nothing while far more events come than eventCapacity (128, the default) says: none is lost. The next advance
// asks the game to read them, by its result, and after that the effect goes on.
void unread()
{
    auto play = Player(single(), limited(2000));
    for (auto index = 0; index < 1000; ++index) LIBERAFX_CHECK(play.host->dispatchSignal(id(42).data()) == Result::Ok);
    LIBERAFX_CHECK(play.host->advance(1.0 / 60, 1.0 / 60) == Result::QueueRejected);
    play.drain();
    LIBERAFX_CHECK(play.starts == 1001);
    play.step(5);
    LIBERAFX_CHECK(play.ends == 1001);
}

// More Destroys whose next group waits for a Delay than the effect's list of waiting work held (128).
void delayed()
{
    auto play = Player(single(true), limited(2000));
    play.fire(42, 300);
    play.step(2.1);
    play.step(0.5);
    LIBERAFX_CHECK(play.ends == 301 && play.host->activeCount() == 0);
    play.step(0.2);
    LIBERAFX_CHECK(play.host->activeCount() == 301);
}

// #290: the Destroy of each group starts the next one, and all have a Life Time of 0: one step runs the whole chain. It
// stopped with an error after 128 groups, and the effect stood still from then on, when the package holds the groups in the
// opposite order: then each round of the host reaches only one more of them.
void longChain(bool reversed)
{
    constexpr auto kLbLinks = std::size_t{180};
    auto nodes = std::vector<std::uint8_t>{};
    for (auto node = std::uint8_t{42}; nodes.size() < kLbLinks; ++node)
        if (node < 90 || node > 93) nodes.push_back(node); // 90 to 93: the values that every program reads
    auto data = single();
    data.templates.clear();
    data.autoDestroyWhenIdle = true;
    auto signals = std::vector<Signal>{};
    for (auto index = std::size_t{}; index < nodes.size(); ++index) {
        data.templates.push_back(child(nodes[index], nodes[index], 0));
        signals.push_back({nodes[index], id(nodes[index])});
        if (index == 0) continue;
        auto route = SpawnablePackageDestroyRoute{};
        route.sourceContainerId = id(nodes[index - 1]);
        route.targetContainerId = id(nodes[index]);
        data.destroyRoutes.push_back(route);
    }
    data.parentBytecode = program({}, signals);
    if (reversed) std::reverse(data.templates.begin(), data.templates.end());
    auto play = Player(std::move(data), limited(4));
    play.step(1.0 / 60);
    LIBERAFX_CHECK(play.starts == kLbLinks && play.ends == kLbLinks && play.host->activeCount() == 0);
    play.step(1.0 / 60);
    LIBERAFX_CHECK(play.host->rootFinished());
}

// Two groups that start each other without end, which no graph can say: each step drops the rest of the chain and the effect
// goes on (#581), in short time.
void endlessChain()
{
    auto data = launch();
    data.templates[0] = child(42, 77, 0);
    data.templates[1] = child(43, 78, 0);
    auto back = SpawnablePackageDestroyRoute{};
    back.sourceContainerId = id(43);
    back.targetContainerId = id(42);
    data.destroyRoutes.push_back(back);
    auto host = std::unique_ptr<SpawnableHost>{};
    const auto created = SpawnableHost::create(std::move(data), limited(4), host);
    if (created != Result::Ok) {
        std::cout << "a package whose groups start each other is refused: " << static_cast<int>(created) << "\n";
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    auto result = Result::Ok;
    for (auto step = 0; step < 100 && result == Result::Ok; ++step) {
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {}
        result = host->advance(step / 60.0, step ? 1 / 60.0 : 0);
    }
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "a hundred steps of an endless chain: " << static_cast<int>(result) << " after " << seconds << " s\n";
    LIBERAFX_CHECK(result == Result::Ok && seconds < 10);
}
} // namespace

int main()
{
    instances();
    memory();
    chains();
    endless();
    many();
    unread();
    delayed();
    longChain(false);
    longChain(true);
    endlessChain();
    std::cout << "Instance limit tests passed.\n";
}
