// #376 (docs/design/limits-and-costs.md): one long frame in which more is due at different times than a frame is cut for.
// Everything still happens, what is left at the end of the frame, and the effect plays on. Before, it stood still for good.
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>

using namespace liberafx;
using namespace scope_life_packages;

namespace {
constexpr auto kLbMany = 1500; // more than the cuts of a frame (SpawnableHost::Impl::advanceFrames)
constexpr auto kLbSpacing = 1.0 / 2048;

struct Event final { SpawnableHostEventKind kind; std::uint8_t node; double time; };
struct Player final {
    std::unique_ptr<SpawnableHost> host;
    std::vector<Event> events;
    double at = 0;
    explicit Player(SpawnablePackage data)
    {
        auto options = SpawnableHostOptions{};
        options.maxActivePerTemplate = 4096;
        options.eventCapacity = 4096;
        LIBERAFX_CHECK(SpawnableHost::create(std::move(data), options, host) == Result::Ok);
        step(0);
    }
    void step(double delta)
    {
        at += delta;
        auto result = host->advance(at, delta);
        for (auto again = 0; result == Result::QueueRejected && again < 100; ++again) {
            drain();
            result = host->advance(at, 0);
        }
        if (result != Result::Ok) std::cerr << "advance to " << at << ": " << static_cast<int>(result) << "\n";
        LIBERAFX_CHECK(result == Result::Ok);
        drain();
    }
    void drain()
    {
        for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {
            events.push_back({event.kind, event.containerId[15], event.time});
        }
    }
    void fire(std::uint8_t node) { LIBERAFX_CHECK(host->dispatchSignal(id(node).data()) == Result::Ok); }
    auto count(SpawnableHostEventKind kind) const -> int
    {
        return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const auto& item) { return item.kind == kind; }));
    }
};

// A Signal that goes through a Delay: node `delay` waits for the constant at `seconds` and goes on to `next`.
void delaySignal(std::vector<std::uint8_t>& bytes, std::size_t index, std::uint8_t node, std::uint32_t seconds, std::uint32_t next)
{
    constexpr auto kLbDelay = Id{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28, 0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe4};
    signal(bytes, index, id(node), kLbDelay);
    const auto offset = 16 + index * 256;
    bytes[offset + 18] = 1;
    write32(bytes, offset + 48, seconds);
    bytes[offset + 52] = 1;
    write32(bytes, offset + 208, next);
}

// The root's Signals 70 and 71 start the groups 42 and 43 after 4 s and 3.75 s.
auto delayedAtRoot() -> SpawnablePackage
{
    auto data = single();
    data.templates.push_back(child(43, 78, 2));
    auto bytes = binary(6);
    constant(bytes, 0, id(5), 4);
    constant(bytes, 1, id(6), 3.75);
    delaySignal(bytes, 2, 70, 0, 4);
    delaySignal(bytes, 3, 71, 1, 5);
    signal(bytes, 4, id(42), id(77));
    signal(bytes, 5, id(43), id(78));
    data.parentBytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
    data.hasDeferredSignals = true;
    return data;
}
// Each group of `life` s sends its output Signal `delay` s after its start.
auto delayedInside(double life, double delay) -> SpawnablePackage
{
    auto data = single();
    auto bytes = binary(4);
    constant(bytes, 0, id(1), life);
    constant(bytes, 1, id(3), delay);
    delaySignal(bytes, 2, 4, 1, 3);
    signal(bytes, 3, id(2), kLbSignalPassthroughTypeId);
    data.templates[0].bytecode = runtime_test_fixture::promoteSimpleProgram(bytes);
    data.templates[0].lifecycle->onStartNodeId = id(4);
    data.hasChildDeferredSignals = true;
    return data;
}

// Signals at different times wait at Delays of the effect: all come, and in the order in which they were due.
void rootDelays()
{
    const auto play = [](int steps) {
        auto player = Player(delayedAtRoot());
        for (auto index = 0; index < kLbMany; ++index) {
            player.fire(index % 2 ? 71 : 70);
            player.step(kLbSpacing);
        }
        player.events.clear();
        for (auto index = 0; index < steps; ++index) player.step(5.0 / steps);
        auto starts = std::vector<Event>{};
        for (const auto& event : player.events) if (event.kind == SpawnableHostEventKind::Spawn) starts.push_back(event);
        LIBERAFX_CHECK(starts.size() == kLbMany);
        player.step(3);
        LIBERAFX_CHECK(player.host->activeCount() == 0);
        player.fire(70);
        player.step(4.5);
        LIBERAFX_CHECK(player.host->activeCount() == 1); // it plays on
        return starts;
    };
    const auto one = play(1), smooth = play(100);
    auto late = 0;
    for (auto index = std::size_t{}; index < one.size(); ++index) {
        LIBERAFX_CHECK(one[index].node == smooth[index].node && one[index].time >= smooth[index].time);
        late += one[index].time > smooth[index].time;
    }
    std::cout << late << " of " << kLbMany << " delayed Signals came at the end of the frame\n";
}

// Groups without particles that end at different times.
void groupEnds()
{
    auto play = Player(single());
    for (auto index = 0; index < kLbMany; ++index) {
        play.fire(42);
        play.step(kLbSpacing);
    }
    const auto start = std::chrono::steady_clock::now();
    play.step(4);
    const auto milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::cout << "a frame with " << kLbMany << " different ends takes " << milliseconds << " ms\n";
    LIBERAFX_CHECK(play.count(SpawnableHostEventKind::Destroy) == kLbMany + 1 && play.host->activeCount() == 0);
    play.fire(42);
    play.step(1);
    LIBERAFX_CHECK(play.host->activeCount() == 1);
}

// Their Destroys start the next groups after a Delay that is over in the same frame.
void routeDelays()
{
    auto data = single(true);
    data.destroyRoutes[0].targetContainerId = id(43);
    data.templates.push_back(child(43, 78, 20));
    data.parentBytecode = program({{5, 0.75}}, {{42, id(77)}, {43, id(78)}});
    auto play = Player(std::move(data));
    for (auto index = 0; index < kLbMany; ++index) {
        play.fire(42);
        play.step(kLbSpacing);
    }
    play.step(4);
    play.step(1);
    LIBERAFX_CHECK(play.count(SpawnableHostEventKind::Destroy) == kLbMany + 1 && play.host->activeCount() == kLbMany + 1);
}

// Signals behind a Delay inside the groups, due before and after the group's Life Time is over.
void delaysInside(double life, double delay)
{
    auto play = Player(delayedInside(life, delay));
    for (auto index = 0; index < kLbMany; ++index) {
        play.fire(42);
        play.step(kLbSpacing);
    }
    play.step(5);
    play.step(1.0 / 60);
    LIBERAFX_CHECK(play.count(SpawnableHostEventKind::Signal) == kLbMany + 1);
    LIBERAFX_CHECK(play.count(SpawnableHostEventKind::Destroy) == kLbMany + 1 && play.host->activeCount() == 0);
    play.fire(42);
    play.step(1);
    LIBERAFX_CHECK(play.host->activeCount() == 1);
}
} // namespace

int main(int argc, char** argv)
{
    // With a number only that test: before the repair each of them failed by itself.
    const auto only = argc > 1 ? std::atoi(argv[1]) : 0;
    if (!only || only == 1) rootDelays();
    if (!only || only == 2) groupEnds();
    if (!only || only == 3) routeDelays();
    if (!only || only == 4) delaysInside(2, 1.5);
    if (!only || only == 5) delaysInside(2, 3);
    std::cout << "Late work tests passed.\n";
}
