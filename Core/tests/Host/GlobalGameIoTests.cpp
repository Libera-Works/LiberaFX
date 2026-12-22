// #290 (docs/design/global-game-io.md §8): what the game sets once reaches every effect. The packages and their list come
// from Tests/GlobalGameIoTests.cs (WriteNativeFixtures).
#include "liberafx/LiberaFX.h"
#include "../../Source/Host/LbNamedIoEventRing.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using Id = std::array<std::uint8_t, 16>;
using Vector = std::array<double, 3>;
constexpr auto kLbNumeric = LIBERA_SIGNAL_VALUE_NUMERIC;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
auto read(const std::filesystem::path& path) -> Bytes
{
    auto file = std::ifstream(path, std::ios::binary);
    require(file.good(), "Missing fixture " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
// The ids of the fixtures differ in their first byte.
auto id(std::uint8_t first) -> Id
{
    return {first, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x47, 0x89, 0x8a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56, 0x78};
}
const auto kLbWind = id(0xa1), kLbStrike = id(0xb1), kLbSound = id(0xc1), kLbHit = id(0xd1), kLbTarget = id(0xe1);

struct Fixtures final { Bytes effect, small, list, positions; };

struct Globals final {
    LiberaGlobalIoHandle value = 0;
    Globals() { require(libera_global_io_create(&value) == LIBERA_OK, "create"); }
    explicit Globals(const Bytes& list) : Globals() { load(list); }
    ~Globals() { libera_global_io_release(value); }
    Globals(const Globals&) = delete;
    Globals& operator=(const Globals&) = delete;
    void load(const Bytes& list) { require(libera_global_io_load_list(value, list.data(), list.size()) == LIBERA_OK, "list"); }
    auto set(const Id& id, const Vector& to) -> LiberaResult
    {
        return libera_global_io_set_property(value, id.data(), kLbNumeric, to.data(), 3);
    }
    auto fire(const Id& id) -> LiberaResult { return libera_global_io_fire_signal(value, id.data(), kLbNumeric, nullptr, 0); }
    auto fire(const Id& id, double with) -> LiberaResult
    {
        return libera_global_io_fire_signal(value, id.data(), kLbNumeric, &with, 1);
    }
    auto take() -> std::vector<LiberaGlobalSignal>
    {
        auto out = std::vector<LiberaGlobalSignal>{};
        for (;;)
        {
            auto signal = LiberaGlobalSignal{};
            signal.structSize = sizeof(signal);
            auto has = std::uint32_t{};
            require(libera_global_io_next_signal(value, &signal, &has) == LIBERA_OK, "next signal");
            if (!has) return out;
            out.push_back(signal);
        }
    }
    auto statistics() -> LiberaGlobalIoStatistics
    {
        auto out = LiberaGlobalIoStatistics{};
        out.structSize = sizeof(out);
        require(libera_global_io_statistics(value, &out) == LIBERA_OK, "statistics");
        return out;
    }
};

struct Event final {
    std::string name;
    std::vector<double> values, position;
};

struct Host final {
    LiberaSpawnableHostHandle value = 0;
    explicit Host(const Bytes& bytes)
    {
        require(libera_spawnable_host_create(bytes.data(), bytes.size(), 8, 4 * 1024 * 1024, 64, 10000, &value) == LIBERA_OK,
                "Cannot load the package.");
    }
    ~Host() { release(); }
    Host(Host&& other) noexcept : value(std::exchange(other.value, 0)) {}
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    void release()
    {
        if (value) libera_spawnable_host_release(std::exchange(value, 0));
    }
    auto events() -> std::vector<Event>
    {
        auto out = std::vector<Event>{};
        auto event = LiberaGameIoEvent{};
        auto has = std::uint32_t{};
        while (libera_spawnable_host_next_game_io_event(value, &event, &has) == LIBERA_OK && has)
        {
            auto text = std::array<char, 128>{};
            auto size = std::uint64_t{};
            require(libera_spawnable_host_copy_game_io_port_name(value, event.portIndex,
                        reinterpret_cast<std::uint8_t*>(text.data()), text.size(), &size) == LIBERA_OK, "port name");
            out.push_back({std::string(text.data(), size), {event.values, event.values + event.width},
                           {event.position, event.position + 3}});
        }
        return out;
    }
};

// The last value of a name, or nothing.
auto last(const std::vector<Event>& events, const std::string& name) -> std::vector<double>
{
    auto out = std::vector<double>{};
    for (const auto& event : events)
        if (event.name == name) out = event.values;
    return out;
}
auto count(const std::vector<Event>& events, const std::string& name) -> int
{
    auto out = 0;
    for (const auto& event : events) out += event.name == name;
    return out;
}
auto vec(double x, double y, double z) -> std::vector<double> { return {x, y, z}; }

struct World final {
    LiberaEffectWorldHandle value = 0;
    double time = 0;
    explicit World(std::uint64_t threads = 0, LiberaGlobalIoHandle globals = 0)
    {
        require(libera_effect_world_create(4096, threads, &value) == LIBERA_OK, "world");
        use(globals);
    }
    ~World() { libera_effect_world_release(value); }
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    void use(LiberaGlobalIoHandle globals) { require(libera_effect_world_set_global_io(value, globals) == LIBERA_OK, "use"); }
    void step(const std::vector<LiberaSpawnableHostHandle>& hosts, double delta = 0.25, bool mayWait = false)
    {
        auto frames = std::vector<LiberaEffectFrame>(hosts.size());
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
        {
            frames[index].host = hosts[index];
            frames[index].time = time;
            frames[index].delta = time > 0 ? delta : 0;
        }
        require(libera_effect_world_advance(value, frames.data(), static_cast<std::uint32_t>(frames.size()), 0) == LIBERA_OK, "advance");
        for (const auto& frame : frames)
            require(frame.result == LIBERA_OK || (mayWait && frame.result == LIBERA_QUEUE_REJECTED), "frame " + std::to_string(frame.result));
        time += delta;
    }
};

struct Workers final {
    LiberaWorkerThreadsHandle value = 0;
    std::vector<std::thread> threads;
    explicit Workers(std::uint32_t count)
    {
        require(libera_worker_threads_create(count, &value) == LIBERA_OK, "workers");
        for (auto index = 0u; index < count; ++index)
            threads.emplace_back([this, index] { libera_worker_threads_main(value, index); });
    }
    ~Workers()
    {
        libera_worker_threads_stop(value);
        for (auto& thread : threads) thread.join();
        libera_worker_threads_release(value);
    }
};

// A value set before an effect is born is there in its first step, and in what starts at time 0.
void valueBeforeBirth(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "set");
    auto first = Host(data.effect);
    world.step({first.value});
    auto events = first.events();
    require(count(events, "WindNow") == 1 && last(events, "WindNow") == vec(4, 5, 6), "the first step has the value");
    require(count(events, "Born") == 1 && last(events, "Born") == vec(4, 5, 6), "and the Signal at time 0");
    // Born later: the same. Set meanwhile: from the next advance on.
    require(globals.set(kLbWind, {7, 8, 9}) == LIBERA_OK, "set again");
    auto second = Host(data.effect);
    world.step({first.value, second.value});
    require(last(first.events(), "WindNow") == vec(7, 8, 9) && last(second.events(), "Born") == vec(7, 8, 9), "both have the new value");
    // The initial value of the list, and back to it.
    double now[16]{};
    auto width = std::uint32_t{};
    require(libera_global_io_clear_property(globals.value, kLbWind.data()) == LIBERA_OK &&
            libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) == LIBERA_OK && width == 3 && now[2] == 3,
            "clear gives the initial value");
    world.step({first.value, second.value});
    require(last(first.events(), "WindNow") == vec(1, 2, 3), "the effects too");
    // Without a store an effect has its package's values.
    require(globals.set(kLbWind, {7, 8, 9}) == LIBERA_OK, "set");
    world.step({first.value});
    require(last(first.events(), "WindNow") == vec(7, 8, 9), "set");
    world.use(0);
    world.step({first.value});
    require(last(first.events(), "WindNow") == vec(1, 2, 3), "no store: the package's value");
}

// The list decides over the package; without a list the package's value holds and a value can still be set.
void listAndPackage(const Fixtures& data)
{
    auto text = std::string(data.list.begin(), data.list.end());
    const auto swap = [&](std::string from, const std::string& to) {
        const auto at = text.find(from);
        require(at != std::string::npos, "the list has " + from);
        text.replace(at, from.size(), to);
    };
    auto globals = Globals();
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_NODE_NOT_FOUND, "nobody knows the id yet");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(1, 2, 3), "the package's value");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "the effect brought the entry");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(4, 5, 6), "set without a list");
    auto found = Id{};
    require(libera_global_io_find(globals.value, "WindDirection", LIBERA_GLOBAL_INPUT_PROPERTY, found.data()) == LIBERA_NODE_NOT_FOUND, "no list, no names");
    globals.load(data.list);
    require(libera_global_io_find(globals.value, "winddirection", LIBERA_GLOBAL_INPUT_PROPERTY, found.data()) == LIBERA_OK && found == kLbWind, "a name of the list");
    world.step({host.value});
    require(last(host.events(), "WindNow").empty(), "the game's value survives the list");
    // Another type now: the effect keeps its package's value, hears nothing, and can be asked.
    swap("\"Vector3\"", "\"Vector4\"");
    const auto start = text.find("\"initial\"");
    const auto end = text.find(']', start);
    text.replace(start, end + 1 - start, "\"initial\": [9, 9, 9, 9]");
    globals.load({text.begin(), text.end()});
    world.step({host.value});
    auto mismatches = std::uint32_t{};
    require(last(host.events(), "WindNow") == vec(1, 2, 3), "another type: the package's value");
    require(libera_spawnable_host_global_io_mismatches(host.value, &mismatches) == LIBERA_OK && mismatches == 1 &&
            globals.statistics().typeMismatches == 1, "and it is counted");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_INVALID_VALUE_TYPE, "the width is the list's");
    globals.load(data.list);
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "the old type is back");
    world.step({host.value});
    require(last(host.events(), "WindNow") == vec(4, 5, 6) &&
            libera_spawnable_host_global_io_mismatches(host.value, &mismatches) == LIBERA_OK && mismatches == 0, "the effect reads it again");
    // A broken list changes nothing.
    const auto broken = std::string("{\"globalGameIo\":[{\"id\":\"x\"}]}");
    require(libera_global_io_load_list(globals.value, reinterpret_cast<const std::uint8_t*>(broken.data()), broken.size()) == LIBERA_INVALID_ARGUMENT, "a broken list");
    world.step({host.value});
    require(last(host.events(), "WindNow").empty(), "nothing changed");
}

void refusals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    double now[16]{};
    auto width = std::uint32_t{};
    require(globals.set(id(0x77), {}) == LIBERA_NODE_NOT_FOUND && globals.fire(id(0x77)) == LIBERA_NODE_NOT_FOUND, "an unknown id");
    require(globals.set(kLbStrike, {}) == LIBERA_NODE_NOT_FOUND && globals.fire(kLbWind) == LIBERA_NODE_NOT_FOUND, "another kind");
    require(globals.set(kLbWind, {1, nan, 1}) == LIBERA_NON_FINITE && globals.fire(kLbHit, nan) == LIBERA_NON_FINITE, "not a number");
    require(libera_global_io_set_property(globals.value, kLbWind.data(), kLbNumeric, now, 4) == LIBERA_INVALID_VALUE_TYPE, "another width");
    require(globals.fire(kLbHit) == LIBERA_INVALID_VALUE_TYPE && globals.fire(kLbStrike, 1) == LIBERA_INVALID_VALUE_TYPE, "a Signal's value");
    require(libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) == LIBERA_OK && now[0] == 1, "nothing changed");
    require(libera_global_io_clear_property(12345, kLbWind.data()) == LIBERA_INVALID_HANDLE, "a wrong handle");
}

// Each Signal once to every effect, in call order, with the values set before the advance.
void signals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto first = Host(data.effect), second = Host(data.effect);
    // Fired before anything was born: the effects of the next advance hear it, also in their first step.
    require(globals.fire(kLbHit, 0.5) == LIBERA_OK, "fire");
    world.step({first.value});
    require(last(first.events(), "HitEcho") == std::vector<double>{0.5} && globals.take().size() == 1, "born in the advance");
    world.step({first.value, second.value});
    require(count(first.events(), "HitEcho") == 0 && count(second.events(), "HitEcho") == 0, "once, and never later");
    require(globals.fire(kLbHit, 1) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK && globals.fire(kLbHit, 2) == LIBERA_OK, "fire");
    world.step({second.value, first.value});
    for (auto* host : {&first, &second})
    {
        auto order = std::vector<std::string>{};
        for (const auto& event : host->events())
            if (event.name != "WindNow" && event.name != "TargetNow") order.push_back(event.name + (event.values.empty() ? "" : std::to_string(static_cast<int>(event.values[0]))));
        require(order == std::vector<std::string>{"HitEcho1", "Struck", "HitEcho2"}, "call order");
    }
    // What they sent: in the order of the frames.
    const auto sent = globals.take();
    require(sent.size() == 4 && sent[0].host == second.value && sent[1].host == second.value && sent[2].host == first.value, "frame order");
    require(sent[0].values[0] == 1 && sent[1].values[0] == 2 && sent[0].width == 1 && std::memcmp(sent[0].id, kLbSound.data(), 16) == 0 &&
            sent[0].effectTime > 0, "id, value and time");
    require(globals.statistics().waitingSignals == 0 && globals.statistics().mostWaitingSignals == 4, "statistics");
    // An advance without the effect: it does not hear it later.
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({second.value});
    world.step({second.value, first.value});
    require(count(second.events(), "Struck") == 1 && count(first.events(), "Struck") == 0, "not in the advance, not heard");
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({});
    world.step({second.value});
    require(count(second.events(), "Struck") == 0, "an advance of nobody takes it too");
    // A released effect is no longer there to answer.
    require(globals.fire(kLbHit, 3) == LIBERA_OK, "fire");
    world.step({second.value, first.value});
    second.release();
    const auto after = globals.take();
    require(after.size() == 2 && after[0].host == 0 && after[1].host == first.value, "the sender is gone, its Signal is not");
}

// More Signals than an effect can hear at once (its events wait to be read, 256 values a frame): it hears all, in order.
void manySignals(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    world.step({host.value});
    (void)host.events();
    for (auto index = 0; index < 400; ++index) require(globals.fire(kLbHit, index) == LIBERA_OK, "fire");
    auto heard = std::vector<double>{};
    for (auto step = 0; step < 40 && heard.size() < 400; ++step)
    {
        auto frame = LiberaEffectFrame{};
        frame.host = host.value;
        frame.time = 1 + step;
        frame.delta = 1;
        require(libera_effect_world_advance(world.value, &frame, 1, 0) == LIBERA_OK, "advance");
        require(frame.result == LIBERA_OK || frame.result == LIBERA_QUEUE_REJECTED, "frame " + std::to_string(frame.result));
        for (const auto& event : host.events())
            if (event.name == "HitEcho") heard.push_back(event.values[0]);
    }
    require(heard.size() == 400, "heard " + std::to_string(heard.size()));
    for (auto index = std::size_t{}; index < heard.size(); ++index) require(heard[index] == static_cast<double>(index), "in order");
    require(globals.take().size() == 400, "and sent as many");
}

void pausedAndFrozen(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto paused = Host(data.effect), frozen = Host(data.effect);
    world.step({paused.value, frozen.value});
    (void)paused.events();
    (void)frozen.events();
    require(libera_spawnable_host_apply_game_tag_operation(frozen.value, LIBERA_GAME_TAG_HIDE_AND_FREEZE, nullptr, nullptr) == LIBERA_OK, "freeze");
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "set and fire");
    world.step({frozen.value});
    auto seen = frozen.events();
    require(last(seen, "WindNow").empty() && count(seen, "Struck") == 0, "frozen: nothing");
    require(libera_spawnable_host_apply_game_tag_operation(frozen.value, LIBERA_GAME_TAG_SHOW, nullptr, nullptr) == LIBERA_OK, "show");
    world.step({frozen.value, paused.value});
    seen = frozen.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "goes on with the value that holds now");
    seen = paused.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "as the paused one");
}

// #290: a held frame changes nothing in its effect: no value and no Signal reaches it.
void held(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto resting = Host(data.effect), running = Host(data.effect);
    world.step({resting.value, running.value});
    (void)resting.events();
    (void)running.events();
    require(globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK && globals.fire(kLbStrike) == LIBERA_OK, "set and fire");
    auto frames = std::array<LiberaEffectFrame, 2>{};
    frames[0].host = resting.value;
    frames[0].flags = LIBERA_FRAME_HOLD;
    frames[1].host = running.value;
    for (auto& frame : frames) frame.time = world.time;
    frames[1].delta = 0.25;
    require(libera_effect_world_advance(world.value, frames.data(), 2, 0.25) == LIBERA_OK, "advance");
    require(frames[0].result == LIBERA_OK && frames[1].result == LIBERA_OK, "results");
    require(resting.events().empty(), "held: nothing");
    auto seen = running.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 1, "the other one hears it");
    world.time += 0.25;
    world.step({resting.value, running.value});
    seen = resting.events();
    require(last(seen, "WindNow") == vec(4, 5, 6) && count(seen, "Struck") == 0, "goes on with the value that holds now");
}

// Two worlds of one game read one store; another game has its own.
void worldsAndStores(const Fixtures& data)
{
    auto game = Globals(data.list), preview = Globals(data.list);
    auto one = World(0, game.value), two = World(0, game.value), other = World(0, preview.value);
    auto a = Host(data.effect), b = Host(data.effect), c = Host(data.effect);
    require(game.set(kLbWind, {4, 5, 6}) == LIBERA_OK && game.fire(kLbStrike) == LIBERA_OK, "set and fire");
    one.step({a.value});
    two.step({b.value});
    other.step({c.value});
    const auto first = a.events(), second = b.events(), third = c.events();
    require(last(first, "WindNow") == vec(4, 5, 6) && last(second, "WindNow") == vec(4, 5, 6), "both worlds");
    require(count(first, "Struck") == 1 && count(second, "Struck") == 1, "the Signal in each");
    require(last(third, "WindNow") == vec(1, 2, 3) && count(third, "Struck") == 0, "not in the other game");
    // An effect that moves takes the values of its new world.
    other.time = one.time;
    other.step({a.value});
    require(last(a.events(), "WindNow") == vec(1, 2, 3), "the other game's values");
}

void alone(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto host = Host(data.effect);
    require(libera_spawnable_host_set_global_io(host.value, globals.value) == LIBERA_OK && globals.set(kLbWind, {4, 5, 6}) == LIBERA_OK, "use");
    require(libera_spawnable_host_advance(host.value, 0, 0) == LIBERA_OK && last(host.events(), "Born") == vec(4, 5, 6), "a value");
    require(globals.fire(kLbHit, 2) == LIBERA_OK && libera_spawnable_host_advance(host.value, 0.5, 0.5) == LIBERA_OK, "fire");
    const auto sent = globals.take();
    require(sent.size() == 1 && sent[0].host == host.value && sent[0].values[0] == 2, "and a Signal back");
    // Stopped: what it sent since the last advance is taken back.
    auto world = World(0, globals.value);
    auto shared = Host(data.effect);
    world.step({shared.value});
    require(libera_spawnable_host_set_global_io(shared.value, globals.value) == LIBERA_BUSY, "its world has one");
    require(libera_spawnable_host_release(std::exchange(host.value, 0)) == LIBERA_OK, "release");
}

// World Position: absolute for the game and in the effect's answer, wherever the effect's origin is.
void worldPosition(const Fixtures& data)
{
    auto globals = Globals(data.list);
    const auto basis = LiberaCoordinateBasis{2, 3, 1, 100}; // Unreal's
    require(libera_global_io_set_coordinate_basis(globals.value, &basis) == LIBERA_OK, "basis");
    const double at[3] = {100000, 200, 300};
    double canonical[3]{}, back[16]{};
    auto width = std::uint32_t{};
    require(libera_coordinate_convert(&basis, 0, 0, at, 3, canonical) == LIBERA_OK, "convert");
    require(libera_global_io_set_property(globals.value, kLbTarget.data(), 0, at, 3) == LIBERA_OK &&
            libera_global_io_get_property(globals.value, kLbTarget.data(), 0, back, &width) == LIBERA_OK, "set a position");
    require(std::abs(back[0] - at[0]) < 1e-6 && std::abs(back[2] - at[2]) < 1e-6, "and read it in the same coordinates");
    auto world = World(0, globals.value);
    auto host = Host(data.effect);
    world.step({host.value});
    const auto seen = last(host.events(), "TargetNow");
    require(seen.size() == 3 && std::abs(seen[0] - canonical[0]) < 1e-3 && std::abs(seen[1] - canonical[1]) < 1e-3 &&
            std::abs(seen[2] - canonical[2]) < 1e-3, "the effect has the same place");
}

// 1, 2 and 8 threads: the same events in the same order, also with many effects.
void lanes(const Fixtures& data)
{
    auto expected = std::vector<double>{};
    for (const auto workers : {0u, 1u, 7u})
    {
        auto threads = workers ? std::make_unique<Workers>(workers) : nullptr;
        auto globals = Globals(data.list);
        auto world = World(threads ? threads->value : 0, globals.value);
        auto hosts = std::vector<Host>{};
        auto handles = std::vector<LiberaSpawnableHostHandle>{};
        for (auto index = 0; index < 600; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
        auto result = std::vector<double>{};
        for (auto step = 0; step < 4; ++step)
        {
            require(globals.set(kLbWind, {1.0 * step, 2, 3}) == LIBERA_OK && globals.fire(kLbHit, step) == LIBERA_OK, "set and fire");
            world.step(handles);
            for (const auto& signal : globals.take())
            {
                const auto place = std::find(handles.begin(), handles.end(), signal.host) - handles.begin();
                result.insert(result.end(), {static_cast<double>(place), signal.values[0], signal.effectTime});
            }
            for (auto& host : hosts)
                for (const auto& event : host.events()) result.insert(result.end(), event.values.begin(), event.values.end());
        }
        require(result.size() > 600 * 4 * 3, "the effects answered");
        if (expected.empty()) expected = result;
        require(result == expected, "the same with " + std::to_string(workers + 1) + " threads");
    }
}

// The game sets and reads from other threads while the effects advance; every effect of one advance has one value.
void fromOtherThreads(const Fixtures& data)
{
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto hosts = std::vector<Host>{};
    auto handles = std::vector<LiberaSpawnableHostHandle>{};
    for (auto index = 0; index < 64; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
    auto stop = std::atomic<bool>{false};
    auto failed = std::atomic<int>{0};
    auto fired = std::atomic<int>{0};
    require(globals.set(kLbWind, {1, 1, 1}) == LIBERA_OK, "set"); // the value of the list has three different numbers
    auto setter = std::thread([&] {
        for (auto value = 1.0; !stop; value += 1)
        {
            failed += globals.set(kLbWind, {value, value, value}) != LIBERA_OK;
            double now[16]{};
            auto width = std::uint32_t{};
            failed += libera_global_io_get_property(globals.value, kLbWind.data(), kLbNumeric, now, &width) != LIBERA_OK || now[0] != value;
            if (static_cast<int>(value) % 50 == 0 && fired < 200)
            {
                failed += globals.fire(kLbStrike) != LIBERA_OK;
                ++fired;
            }
        }
    });
    struct Join final {
        std::atomic<bool>& stop;
        std::thread& thread;
        ~Join()
        {
            stop = true;
            if (thread.joinable()) thread.join();
        }
    } join{stop, setter};
    auto heard = 0;
    auto mixed = false;
    for (auto step = 0; step < 310; ++step)
    {
        if (step == 290)
        {
            stop = true;
            setter.join();
        }
        world.step(handles, 0.01, true); // many Signals between two advances fill the event queue
        auto first = std::vector<double>{};
        for (auto index = std::size_t{}; index < hosts.size(); ++index)
        {
            const auto events = hosts[index].events();
            const auto value = last(events, "WindNow");
            if (index == 0) first = value;
            mixed = mixed || value != first || (value.size() == 3 && (value[0] != value[1] || value[0] != value[2]));
            if (index == 0) heard += count(events, "Struck");
        }
    }
    require(failed == 0 && !mixed, "one advance, one value");
    require(heard == fired, "no Signal lost or doubled: " + std::to_string(heard) + " of " + std::to_string(fired));
}
} // namespace

// §7: a Signal comes from the place its card is given, else from where the effect is at that moment. Places are absolute.
void positions(const Fixtures& data)
{
    const auto owner = [](const Host& host, double x, double y, double z) {
        const double matrix[12] = {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z};
        require(libera_spawnable_host_set_owner_matrix(host.value, matrix) == LIBERA_OK, "owner");
    };
    const auto placeOf = [](const std::vector<Event>& events, const std::string& name) {
        for (const auto& event : events)
            if (event.name == name) return event.position;
        throw std::runtime_error("no event " + name);
    };
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto host = Host(data.positions);
    owner(host, 10, 20, 30); // also the origin of the graph
    world.step({host.value});
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire");
    world.step({host.value});
    auto events = host.events();
    require(placeOf(events, "Here") == vec(10, 20, 30) && placeOf(events, "There") == vec(11, 22, 33), "the effect's place and one in its graph");
    auto sent = globals.take();
    require(sent.size() == 1 && sent[0].values[0] == 5 && sent[0].position[0] == 14 && sent[0].position[1] == 25 && sent[0].position[2] == 36,
            "a global Signal has its value and its place");
    // The effect moves; the origin stays, and so does a place in the graph.
    owner(host, 100, 20, 30);
    require(globals.fire(kLbStrike) == LIBERA_OK, "fire again");
    world.step({host.value});
    events = host.events();
    require(placeOf(events, "Here") == vec(100, 20, 30) && placeOf(events, "There") == vec(11, 22, 33), "the effect has moved");
}

// docs/design/game-api.md §8: a global Output Signal brings the Output Properties of its effect.
auto propertyOf(Globals& globals, const LiberaGlobalSignal& signal, const char* name) -> std::vector<double>
{
    auto values = std::array<double, 16>{};
    auto width = std::uint32_t{};
    const auto result = libera_global_io_signal_property(globals.value, &signal, name, values.data(), &width);
    if (result != LIBERA_OK)
    {
        require(width == 0, "no value without a result");
        return {-static_cast<double>(result)};
    }
    return {values.begin(), values.begin() + width};
}
void properties(const Fixtures& data)
{
    const auto failed = [](LiberaResult result) { return std::vector<double>{-static_cast<double>(result)}; };
    auto globals = Globals(data.list);
    auto world = World(0, globals.value), other = World(0, globals.value);
    auto one = Host(data.effect), two = Host(data.effect), far = Host(data.effect);
    world.step({one.value, two.value});
    other.step({far.value});
    static_cast<void>(globals.take());
    // The value set with the Signal is there, although the Signal is heard before the step. Unread ones keep theirs.
    for (const auto x : {4.0, 5.0})
    {
        require(globals.set(kLbWind, {x, 0, 0}) == LIBERA_OK && globals.fire(kLbHit, x) == LIBERA_OK, "set and fire");
        world.step({one.value, two.value});
    }
    auto sent = globals.take();
    require(sent.size() == 4, "one of each effect in each advance");
    for (const auto& signal : sent)
        require(propertyOf(globals, signal, "WindNow") == vec(signal.values[0], 0, 0), "the values of its own advance");
    require(sent[0].properties != sent[1].properties, "each effect has its own");
    require(propertyOf(globals, sent[0], "No such name") == failed(LIBERA_NODE_NOT_FOUND), "a wrong name");
    auto wrong = sent[0];
    wrong.structSize = 192;
    require(propertyOf(globals, wrong, "WindNow") == failed(LIBERA_INVALID_ARGUMENT), "a Signal of another size");
    // Neither the end of the effect nor another world takes them away; the next advance of theirs does.
    const auto kept = sent.back();
    two.release();
    other.step({far.value});
    static_cast<void>(globals.take());
    require(propertyOf(globals, kept, "WindNow") == vec(5, 0, 0), "the effect is gone");
    world.step({one.value});
    require(propertyOf(globals, kept, "WindNow") == failed(LIBERA_NOT_READY), "the world has advanced");
    // The effect's own Signals of that step have the same values.
    require(globals.set(kLbWind, {6, 0, 0}) == LIBERA_OK && globals.fire(kLbHit, 6) == LIBERA_OK, "once more");
    static_cast<void>(one.events());
    world.step({one.value});
    auto event = LiberaGameIoEvent{};
    auto has = std::uint32_t{};
    auto found = false;
    while (libera_spawnable_host_next_game_io_event(one.value, &event, &has) == LIBERA_OK && has)
    {
        auto values = std::array<double, 16>{};
        auto width = std::uint32_t{};
        const auto result = libera_spawnable_host_game_io_event_property(one.value, &event, "WindNow", values.data(), &width);
        if (event.kind != 3)
        {
            require(result == LIBERA_INVALID_ARGUMENT, "the event of a property has none");
            continue;
        }
        found = true;
        require(result == LIBERA_OK && width == 3 && values[0] == 6, "the effect's own Signal");
    }
    require(found && globals.statistics().droppedProperties == 0, "none was lost");
    // Taken before their world ends, readable after it.
    auto last = LiberaGlobalSignal{};
    {
        auto brief = World(0, globals.value);
        auto host = Host(data.effect);
        brief.step({host.value});
        static_cast<void>(globals.take());
        require(globals.fire(kLbHit, 7) == LIBERA_OK, "in a world that ends");
        brief.step({host.value});
        last = globals.take().at(0);
    }
    require(propertyOf(globals, last, "WindNow") == vec(6, 0, 0), "the world is gone");
}

// More than a store keeps: the Signals arrive, without properties, and are counted.
void propertyLimit(const Fixtures& data)
{
    constexpr auto kLbEffects = std::size_t{500}, kLbNumbers = std::size_t{6}; // WindNow and TargetNow
    constexpr auto kLbFrames = (std::size_t{1} << 20) / kLbNumbers / kLbEffects; // as many as fit
    auto globals = Globals(data.list);
    auto world = World(0, globals.value);
    auto hosts = std::vector<Host>{};
    auto handles = std::vector<LiberaSpawnableHostHandle>{};
    hosts.reserve(kLbEffects);
    for (auto index = std::size_t{}; index < kLbEffects; ++index) handles.push_back(hosts.emplace_back(data.effect).value);
    const auto step = [&] {
        require(globals.fire(kLbHit, 1) == LIBERA_OK, "fire");
        world.step(handles, 0.001);
        auto event = LiberaGameIoEvent{};
        auto has = std::uint32_t{};
        for (const auto host : handles)
            while (libera_spawnable_host_next_game_io_event(host, &event, &has) == LIBERA_OK && has) {}
    };
    world.step(handles, 0.001);
    for (auto frame = std::size_t{}; frame < kLbFrames; ++frame) step();
    require(globals.statistics().droppedProperties == 0, "all fit");
    step();
    require(globals.statistics().droppedProperties == kLbEffects, "and no more");
    const auto sent = globals.take();
    require(sent.size() == (kLbFrames + 1) * kLbEffects, "every Signal arrives");
    require(propertyOf(globals, sent[sent.size() - kLbEffects - 1], "WindNow") == vec(1, 2, 3), "the last that fits");
    require(propertyOf(globals, sent.back(), "WindNow") == std::vector<double>{-static_cast<double>(LIBERA_QUEUE_REJECTED)}, "one too many");
    step();
    require(propertyOf(globals, globals.take().back(), "WindNow") == vec(1, 2, 3), "there is room again");
}

// #376: a queue that grows keeps the order and what is stored beside an event, also when its first one is not at the start.
void growingEvents(const Fixtures&)
{
    for (const auto matrices : {false, true})
    {
        auto ring = liberafx::named_io_detail::NamedIoEventRing{};
        ring.resize(4, matrices);
        const auto push = [&](std::uint32_t number) {
            auto event = liberafx::NamedIoEvent{};
            event.kind = liberafx::NamedIoKind::OutputSignal;
            event.width = matrices ? 16 : 1;
            for (auto lane = 0u; lane < event.width; ++lane) event.values[lane] = number * 100.0 + lane;
            for (auto axis = 0u; axis < 3; ++axis) event.position[axis] = number * 10.0 + axis;
            event.properties = number;
            require(ring.makeRoom(1), "room");
            ring.push(event);
        };
        const auto pop = [&](std::uint32_t number) {
            auto event = liberafx::NamedIoEvent{};
            ring.front(event);
            ring.pop();
            auto same = event.properties == number;
            for (auto lane = 0u; lane < event.width; ++lane) same = same && event.values[lane] == number * 100.0 + lane;
            for (auto axis = 0u; axis < 3; ++axis) same = same && event.position[axis] == number * 10.0 + axis;
            require(same, "event " + std::to_string(number) + (matrices ? " with a Matrix" : ""));
        };
        for (auto number = 1u; number <= 4; ++number) push(number);
        pop(1); pop(2); pop(3);
        for (auto number = 5u; number <= 40; ++number) push(number); // wraps, then grows four times
        require(ring.count() == 37 && ring.firstProperties() == 4, "count");
        for (auto number = 4u; number <= 40; ++number) pop(number);
        require(ring.empty(), "empty");
    }
}

int main()
{
    const auto* folder = std::getenv("LIBERAFX_GLOBAL_GAMEIO_FIXTURES");
    if (!folder || !*folder)
    {
        std::cout << "SKIP Global Game I/O: LIBERAFX_GLOBAL_GAMEIO_FIXTURES is not set\n";
        return 77;
    }
    try
    {
        const auto path = std::filesystem::path(folder);
        const auto data = Fixtures{read(path / "Globals.lfxp"), read(path / "SmallGlobal.lfxp"), read(path / "list.lfxsettings"),
                                   read(path / "Positions.lfxp")};
        const std::pair<const char*, void (*)(const Fixtures&)> tests[] = {
            {"valueBeforeBirth", valueBeforeBirth}, {"listAndPackage", listAndPackage}, {"refusals", refusals},
            {"signals", signals}, {"manySignals", manySignals}, {"pausedAndFrozen", pausedAndFrozen}, {"held", held}, {"worldsAndStores", worldsAndStores},
            {"alone", alone}, {"worldPosition", worldPosition}, {"positions", positions}, {"properties", properties}, {"propertyLimit", propertyLimit}, {"lanes", lanes}, {"growingEvents", growingEvents}, {"fromOtherThreads", fromOtherThreads}};
        auto failures = 0;
        for (const auto& [name, test] : tests)
        {
            try
            {
                test(data);
                std::cout << "PASS " << name << "\n";
            }
            catch (const std::exception& error)
            {
                std::cout << "FAIL " << name << ": " << error.what() << "\n";
                ++failures;
            }
        }
        return failures ? 1 : 0;
    }
    catch (const std::exception& error)
    {
        std::cout << "FAIL " << error.what() << "\n";
        return 1;
    }
}
