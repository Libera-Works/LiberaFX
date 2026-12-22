// Stop ends the effect in the call, whatever it is doing (docs/design/game-api.md §6.1): no end Signal, nothing left,
// and the next Play starts from nothing. It once answered Busy and played on while a group that was over still had
// particles. The same for a Stop by game tag, a full event queue and an effect that failed.
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace {
using namespace liberafx;
using namespace scope_life_packages;

constexpr auto kLbGroupOver = 2.5; // the group's Life Time is 2 s, its particles live on
constexpr auto kLbStep = 0.25;

struct Seen final { std::size_t spawns = 0, stops = 0, others = 0; };
auto drain(SpawnableHost& host) -> Seen
{
    auto seen = Seen{};
    auto event = SpawnableHostEvent{};
    while (host.popEvent(event)) {
        seen.spawns += event.kind == SpawnableHostEventKind::Spawn;
        seen.stops += event.kind == SpawnableHostEventKind::Stop;
        seen.others += event.kind != SpawnableHostEventKind::Spawn && event.kind != SpawnableHostEventKind::Stop;
    }
    return seen;
}
auto play(SpawnableHost& host, double until) -> std::string
{
    auto text = std::string{};
    char line[256];
    for (auto time = 0.0; time <= until; time += kLbStep) {
        LIBERAFX_CHECK(host.advance(time, time > 0 ? kLbStep : 0) == Result::Ok);
        auto event = SpawnableHostEvent{};
        while (host.popEvent(event)) {
            std::snprintf(line, sizeof(line), "%u %llu %.17g %llu\n", static_cast<unsigned>(event.kind),
                static_cast<unsigned long long>(event.instanceId), event.time, static_cast<unsigned long long>(event.seed));
            text += line;
        }
        std::snprintf(line, sizeof(line), "%.17g: %zu\n", time, host.activeCount());
        text += line;
    }
    return text;
}
auto options(const Threads& threads) -> SpawnableHostOptions
{
    auto out = SpawnableHostOptions{};
    out.threads = threads;
    out.cpuParticlesPerLane = out.instanceGroupParticlesPerTask = 1;
    return out;
}
void stopped(SpawnableHost& host, std::size_t groups)
{
    LIBERAFX_CHECK(host.stopped() && host.activeCount() == 0 && !host.finishState().active);
    const auto seen = drain(host);
    LIBERAFX_CHECK(seen.stops == groups && seen.spawns == 0 && seen.others == 0); // no Destroy, no Signal, nothing started
    LIBERAFX_CHECK(host.advance(10, 1) == Result::NotReady && host.activeCount() == 0);
}

enum class Way { Stop, NoSignalName, UnknownSignal, GameTag, Force };

void whileGroupsDrain(const Threads& threads, bool isNested, int rate, double at, Way way)
{
    auto data = isNested ? nested() : listening();
    data.fixedStepRate = static_cast<std::uint16_t>(rate);
    data.fixedStepMaxSteps = rate ? kLbFixedStepMaxStepsLimit : 0;
    if (isNested) data.templates[1].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}}); // both are over
    auto settings = SpawnableHostPoolOptions{};
    settings.capacity = settings.maximumCapacity = 1;
    settings.host = options(threads);
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(data, settings, pool) == Result::Ok);
    const auto acquire = [&](SpawnableHostLease& lease) {
        auto* host = static_cast<SpawnableHost*>(nullptr);
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok && host->setSeed(7) == Result::Ok);
        return host;
    };
    auto lease = SpawnableHostLease{};
    auto* host = acquire(lease);
    const auto first = play(*host, at);
    auto outcome = StopOutcome::Signalled;
    if (way == Way::Stop) LIBERAFX_CHECK(host->stop() == Result::Ok);
    if (way == Way::NoSignalName) LIBERAFX_CHECK(host->stopWithSignal("", outcome) == Result::Ok && outcome == StopOutcome::Killed);
    if (way == Way::UnknownSignal) LIBERAFX_CHECK(host->stopWithSignal("no such", outcome) == Result::Ok && outcome == StopOutcome::Killed);
    if (way == Way::GameTag)
        LIBERAFX_CHECK(host->applyGameTagOperation(GameTagOperation::Stop, nullptr, outcome) == Result::Ok && outcome == StopOutcome::Killed);
    if (way == Way::Force) {
        LIBERAFX_CHECK(host->forceTerminate({}) == Result::Ok && host->stopped() && host->activeCount() == 0);
        const auto seen = drain(*host);
        LIBERAFX_CHECK(seen.others == 1 && !seen.stops && !seen.spawns); // ForceTerminated of the effect alone
    }
    else stopped(*host, isNested ? 2 : 1);
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    host = acquire(lease);
    LIBERAFX_CHECK(!host->stopped() && play(*host, at) == first); // Play again
    LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
}

// More groups than the event queue holds: a Stop, and a Finish whose time is over, still end in the call.
void withFullEventQueue(bool finish)
{
    constexpr auto kLbGroups = std::size_t{6};
    auto settings = options({});
    settings.eventCapacity = 2;
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(finish ? single() : listening(), settings, host) == Result::Ok);
    auto time = 0.0;
    auto spawned = std::size_t{};
    LIBERAFX_CHECK(host->advance(time, 0) == Result::Ok);
    spawned += drain(*host).spawns;
    while (spawned < kLbGroups) {
        LIBERAFX_CHECK(host->dispatchSignal(id(42).data()) == Result::Ok);
        spawned += drain(*host).spawns;
    }
    if (finish) {
        LIBERAFX_CHECK(host->finish(0) == Result::Ok && host->rootFinished() && host->activeCount() == 0);
        LIBERAFX_CHECK(drain(*host).stops == kLbGroups);
        return;
    }
    // Two more whose Spawn events fill the queue.
    LIBERAFX_CHECK(host->dispatchSignal(id(42).data()) == Result::Ok && host->dispatchSignal(id(42).data()) == Result::Ok);
    LIBERAFX_CHECK(host->stop() == Result::Ok && host->stopped() && host->activeCount() == 0);
    const auto seen = drain(*host);
    LIBERAFX_CHECK(seen.spawns == 2 && seen.stops == kLbGroups + 2 && seen.others == 0); // every one is told, in order
}

// Prepared and never advanced: nothing to end, and Stop still stops it.
void beforeTheStart()
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(nested(), options({}), host) == Result::Ok);
    LIBERAFX_CHECK(host->stop() == Result::Ok);
    stopped(*host, 0);
}
} // namespace

auto main() -> int
{
    auto two = test_threads::TestWorkerThreads(1), eight = test_threads::TestWorkerThreads(7);
    two.waitReady();
    eight.waitReady();
    for (const auto& threads : {Threads{}, two.threads(), eight.threads()})
        for (const auto isNested : {false, true})
            for (const auto rate : {0, 60})
                for (const auto at : {1.0, 2.0, kLbGroupOver}) // running, in the step it is over, later
                    for (const auto way : {Way::Stop, Way::NoSignalName, Way::UnknownSignal, Way::GameTag, Way::Force})
                        whileGroupsDrain(threads, isNested, rate, at, way);
    withFullEventQueue(false);
    withFullEventQueue(true);
    beforeTheStart();
    return EXIT_SUCCESS;
}
