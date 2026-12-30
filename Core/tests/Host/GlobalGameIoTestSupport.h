// What GlobalGameIoTests.cpp and GlobalGameIoEndTests.cpp share. The packages and their list come from
// Tests/GlobalGameIoTests.cs (WriteNativeFixtures).
#pragma once
#include "liberafx/LiberaFX.h"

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
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace global_game_io_tests {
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

} // namespace
struct Fixtures final { Bytes effect, small, list, positions, forced, engine; };
enum class EndedBy { OwnSignal, GlobalAlone, GlobalAtBirth, GlobalInWorld };
void endsItself(const Fixtures& data, EndedBy by);
void forcedAfterRefusal(const Fixtures& data);
void endedInAHandler(const Fixtures& data);
void oneWorldEnds(const Fixtures& data);
void typeChanges(const Fixtures& data);
void farBehind(const Fixtures& data);
namespace {

auto converted(const Bytes& list) -> Bytes
{
    char message[256]{};
    auto size = std::uint64_t{};
    require(libera_global_io_convert_list(list.data(), list.size(), nullptr, 0, &size, message, sizeof message) == LIBERA_INSUFFICIENT_WORK, message);
    auto block = Bytes(size);
    require(libera_global_io_convert_list(list.data(), list.size(), block.data(), size, &size, message, sizeof message) == LIBERA_OK, message);
    return block;
}

struct Globals final {
    LiberaGlobalIoHandle value = 0;
    Globals() { require(libera_global_io_create(&value) == LIBERA_OK, "create"); }
    explicit Globals(const Bytes& list) : Globals() { load(list); }
    ~Globals() { libera_global_io_release(value); }
    Globals(const Globals&) = delete;
    Globals& operator=(const Globals&) = delete;
    // The JSON of project.lfxsettings, as a tool of an engine converts it for the game.
    void load(const Bytes& list)
    {
        const auto block = converted(list);
        require(libera_global_io_load_list(value, block.data(), block.size(), nullptr, 0) == LIBERA_OK, "list");
    }
    auto set(const Id& id, const Vector& to) -> LiberaResult
    {
        return libera_global_io_set_property(value, id.data(), kLbNumeric, to.data(), 3);
    }
    auto fire(const Id& id) -> LiberaResult { return libera_global_io_fire_signal(value, id.data(), kLbNumeric, nullptr, 0); }
    auto fire(const Id& id, double with) -> LiberaResult
    {
        return libera_global_io_fire_signal(value, id.data(), kLbNumeric, &with, 1);
    }
    // The next Signal, as a game's handler gets it.
    auto next(LiberaGlobalSignal& signal) -> bool
    {
        signal = {};
        signal.structSize = sizeof(signal);
        auto has = std::uint32_t{};
        require(libera_global_io_next_signal(value, &signal, &has) == LIBERA_OK, "next signal");
        return has != 0;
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
    explicit Host(LiberaSpawnableHostHandle leased) : value(leased) {}
    ~Host() { release(); }
    Host(Host&& other) noexcept : value(std::exchange(other.value, 0)) {}
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host& operator=(Host&& other) noexcept
    {
        std::swap(value, other.value);
        return *this;
    }
    void release()
    {
        if (value) libera_spawnable_host_release(std::exchange(value, 0));
    }
    auto advance(double time, double delta) -> LiberaResult { return libera_spawnable_host_advance(value, time, delta); }
    auto force() -> LiberaResult { return libera_spawnable_host_force_terminate(value, 0, nullptr, 0); }
    void use(const Globals& globals)
    {
        require(libera_spawnable_host_set_global_io(value, globals.value) == LIBERA_OK, "use");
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
}
} // namespace global_game_io_tests
