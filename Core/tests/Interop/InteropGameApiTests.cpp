// #290 (docs/design/game-api.md): how a game controls one effect through the C ABI. Instance options, the state bits,
// reading and clearing a property, values before the start step, time that does not depend on how it is split, and the
// frames of an effect that the game advances by hand. Argument: the compiler fixture root.
#include "liberafx/LiberaFX.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::interop_game_api_tests
{
using Bytes = std::vector<std::uint8_t>;
using Id = std::array<std::uint8_t, 16>;
constexpr auto kLbNan = std::numeric_limits<double>::quiet_NaN();
constexpr auto kLbInfinity = std::numeric_limits<double>::infinity();

void require(bool condition, const std::string &message)
{
    if (!condition) throw std::runtime_error(message);
}
void check(LiberaResult result, const std::string &message)
{
    if (result != LIBERA_OK) throw std::runtime_error(message + " (" + std::to_string(result) + ")");
}
auto read(const std::filesystem::path &path) -> Bytes
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Missing compiler fixture " + path.string());
    return {std::istreambuf_iterator<char>(stream), {}};
}

struct Host final
{
    LiberaSpawnableHostHandle value = 0;
    explicit Host(const Bytes &bytes)
    {
        check(libera_spawnable_host_create(bytes.data(), bytes.size(), 32, 64 * 1024 * 1024, 4096, 10000, &value), "create");
    }
    ~Host() { (void)libera_spawnable_host_release(value); }
    Host(const Host &) = delete;
    Host &operator=(const Host &) = delete;
};
struct World final
{
    LiberaEffectWorldHandle value = 0;
    World() { check(libera_effect_world_create(8, 0, &value), "create world"); }
    ~World() { (void)libera_effect_world_release(value); }
    World(const World &) = delete;
    World &operator=(const World &) = delete;
};

auto stateOf(LiberaSpawnableHostHandle host) -> std::uint32_t
{
    auto flags = std::uint32_t{};
    check(libera_spawnable_host_game_state(host, &flags), "state");
    return flags;
}
auto timeOf(LiberaSpawnableHostHandle host) -> LiberaEffectTimeSnapshot
{
    auto snapshot = LiberaEffectTimeSnapshot{};
    check(libera_spawnable_host_time_snapshot(host, &snapshot), "time");
    return snapshot;
}
auto stepsOf(LiberaSpawnableHostHandle host) -> LiberaFixedStepInfo
{
    auto info = LiberaFixedStepInfo{};
    check(libera_spawnable_host_fixed_step_info(host, &info), "fixed step");
    return info;
}

// ---- options (GameIo.h, LiberaInstanceOptions) ----

void options(const Bytes &bytes)
{
    auto pool = LiberaSpawnableHostPoolHandle{};
    check(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool), "pool");
    const char *tags[] = {"Crowd"};
    const auto acquire = [&](const void *given, LiberaResult expected, const char *what) {
        auto host = LiberaSpawnableHostHandle{};
        const auto result = libera_spawnable_host_pool_acquire_with_options(pool, static_cast<const LiberaInstanceOptions *>(given), &host);
        require(result == expected && (host != 0) == (expected == LIBERA_OK), std::string(what) + ": " + std::to_string(result));
        return host;
    };
    const auto defaults = [&](LiberaSpawnableHostHandle host, const char *what) {
        auto budget = LiberaBudgetReport{};
        check(libera_spawnable_host_budget(host, &budget), "budget");
        auto count = std::uint32_t{};
        check(libera_spawnable_host_game_tag_count(host, &count), "tags");
        require(count == 1 && stateOf(host) == 0 && timeOf(host).timeScale == 1 && budget.priority == 0, what);
        check(libera_spawnable_host_release(host), "release");
    };
    auto all = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {tags, 1}};
    defaults(acquire(&all, LIBERA_OK, "no flag"), "Without a flag every option keeps its default.");
    // Fields without their flag are not read.
    all.seed = 9;
    all.timeScale = kLbNan;
    all.budgetPriority = 2000000;
    defaults(acquire(&all, LIBERA_OK, "values without flags"), "A value without its flag is not read.");
    // A caller compiled before the new fields: its size ends after gameTags, and whatever follows in memory is not its own.
    all.size = offsetof(LiberaInstanceOptions, flags);
    all.flags = 0xFFFFFFFFu;
    all.reserved = 77;
    defaults(acquire(&all, LIBERA_OK, "the first size"), "The first size keeps every default, garbage after it included.");
    // A caller compiled with a later, longer struct: what this library does not know is not read.
    struct Longer final
    {
        LiberaInstanceOptions known;
        std::uint64_t later[4];
    } longer{};
    longer.known = LiberaInstanceOptions{sizeof(Longer), {tags, 1}};
    std::memset(longer.later, 0xCD, sizeof(longer.later));
    defaults(acquire(&longer, LIBERA_OK, "a longer size"), "A longer struct works, garbage after the known fields included.");
    for (const auto size : {std::size_t{0}, std::size_t{4}, offsetof(LiberaInstanceOptions, flags) + 4, sizeof(LiberaInstanceOptions) - 4})
    {
        auto wrong = LiberaInstanceOptions{static_cast<std::uint32_t>(size), {tags, 1}};
        acquire(&wrong, LIBERA_INVALID_ARGUMENT, "a size between the known ones");
    }

    auto set = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {tags, 1}};
    set.flags = LIBERA_INSTANCE_SEED | LIBERA_INSTANCE_TIME_SCALE | LIBERA_INSTANCE_BUDGET_PRIORITY | LIBERA_INSTANCE_HIDDEN |
                LIBERA_INSTANCE_FROZEN;
    set.seed = 1234;
    set.timeScale = 0.5;
    set.budgetPriority = -7;
    const auto host = acquire(&set, LIBERA_OK, "every option");
    auto budget = LiberaBudgetReport{};
    check(libera_spawnable_host_budget(host, &budget), "budget");
    require(timeOf(host).timeScale == 0.5 && budget.priority == -7 &&
                stateOf(host) == (LIBERA_GAME_STATE_HIDDEN | LIBERA_GAME_STATE_FROZEN | LIBERA_GAME_STATE_DISPLAY_HIDDEN),
            "Every option is applied.");
    check(libera_spawnable_host_release(host), "release");
    defaults(acquire(&all, LIBERA_OK, "after a reuse"), "The next user of the instance starts from the defaults.");

    // A time scale of 0 stands still; a negative or not finite one is refused, and the pool loses no instance by it.
    set.flags = LIBERA_INSTANCE_TIME_SCALE;
    set.timeScale = 0;
    const auto still = acquire(&set, LIBERA_OK, "a time scale of 0");
    check(libera_spawnable_host_advance(still, 0, 0), "start");
    check(libera_spawnable_host_advance(still, 1, 1), "advance");
    require(timeOf(still).effectTime == 0 && timeOf(still).realTime == 1, "At a time scale of 0 effect time stands still.");
    check(libera_spawnable_host_release(still), "release");
    for (const auto scale : {-1.0, kLbNan, kLbInfinity})
    {
        set.timeScale = scale;
        for (auto attempt = 0; attempt < 100; ++attempt) acquire(&set, LIBERA_INVALID_ARGUMENT, "a time scale that is not one");
    }
    set.timeScale = 1;
    set.flags = 32;
    acquire(&set, LIBERA_INVALID_ARGUMENT, "an unknown flag");
    set.flags = 0;
    set.reserved = 1;
    acquire(&set, LIBERA_INVALID_ARGUMENT, "a reserved field");
    acquire(nullptr, LIBERA_INVALID_ARGUMENT, "no options");
    auto stats = LiberaSpawnableHostPoolStats{};
    check(libera_spawnable_host_pool_stats(pool, &stats), "stats");
    require(stats.active == 0, "A refused option gives its instance back.");
    check(libera_spawnable_host_pool_release(pool), "release pool");
}

// The seed of the options is the seed of set_seed.
void seedOption(const Bytes &bytes, const std::function<Bytes(LiberaSpawnableHostHandle)> &particles)
{
    auto pool = LiberaSpawnableHostPoolHandle{};
    check(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool), "pool");
    const auto play = [&](std::uint32_t seed, bool byOption) {
        auto given = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {nullptr, 0}};
        given.flags = byOption ? LIBERA_INSTANCE_SEED : 0;
        given.seed = seed;
        auto host = LiberaSpawnableHostHandle{};
        check(libera_spawnable_host_pool_acquire_with_options(pool, &given, &host), "acquire");
        if (!byOption) check(libera_spawnable_host_set_seed(host, seed), "seed");
        for (auto frame = 0; frame <= 60; ++frame)
            check(libera_spawnable_host_advance(host, frame / 60.0, frame ? 1 / 60.0 : 0), "advance");
        auto seen = particles(host);
        check(libera_spawnable_host_release(host), "release");
        return seen;
    };
    const auto five = play(5, true);
    require(!five.empty() && five == play(5, false) && five != play(6, true), "The seed option is the instance's seed.");
    check(libera_spawnable_host_pool_release(pool), "release pool");
}

// ---- states ----

void states(const Bytes &bytes)
{
    const auto over = [](LiberaSpawnableHostHandle host, std::uint32_t state, const char *what) {
        auto outcome = std::uint32_t{99};
        require(libera_spawnable_host_finish(host, -1) == LIBERA_OK &&
                    libera_spawnable_host_stop_with_signal(host, "", &outcome) == LIBERA_OK &&
                    outcome == LIBERA_STOP_ALREADY_SIGNALLED && stateOf(host) == state, what);
    };
    auto host = Host(bytes);
    require(stateOf(host.value) == 0 && libera_spawnable_host_finish(host.value, -1) == LIBERA_NOT_READY,
            "Nothing is over before the start, and there is nothing to finish.");
    auto frame = 0;
    const auto advance = [&] { check(libera_spawnable_host_advance(host.value, frame / 60.0, frame ? 1 / 60.0 : 0), "advance"); ++frame; };
    while (frame < 60) advance();
    require(stateOf(host.value) == 0, "It plays.");
    check(libera_spawnable_host_finish(host.value, -1), "finish");
    require(stateOf(host.value) == LIBERA_GAME_STATE_ENDING, "With particles alive a Finish is ending.");
    advance();
    require(stateOf(host.value) == LIBERA_GAME_STATE_ENDING, "It is ending until they are gone.");
    while (stateOf(host.value) == LIBERA_GAME_STATE_ENDING && frame < 60 * 60) advance();
    require(stateOf(host.value) == LIBERA_GAME_STATE_FINISHED, "Then it has finished.");
    over(host.value, LIBERA_GAME_STATE_FINISHED, "Ending a finished effect again does nothing.");
    advance(); // and an advance is accepted
    require(stateOf(host.value) == LIBERA_GAME_STATE_FINISHED, "It stays finished.");
    check(libera_spawnable_host_stop(host.value), "stop");
    require(stateOf(host.value) == LIBERA_GAME_STATE_STOPPED, "Only one of the three bits is set.");
    over(host.value, LIBERA_GAME_STATE_STOPPED, "Ending a stopped effect again does nothing.");
    require(libera_spawnable_host_stop(host.value) == LIBERA_OK, "Stop may be repeated.");
    auto ending = Host(bytes);
    check(libera_spawnable_host_advance(ending.value, 0, 0), "start");
    check(libera_spawnable_host_advance(ending.value, 0.5, 0.5), "advance");
    check(libera_spawnable_host_finish(ending.value, -1), "finish");
    check(libera_spawnable_host_stop(ending.value), "stop");
    require(stateOf(ending.value) == LIBERA_GAME_STATE_STOPPED, "A Stop while it ends is a Stop.");
}

// ---- properties (WorldPosition.lfxp: Input Property target; Output Properties echo = target, relative) ----

struct Property final
{
    double values[16]{};
    std::uint32_t width = 99;
    LiberaResult result = LIBERA_OK;
};
auto idOf(const char *name) -> std::uint64_t { return libera_name_id(name, std::strlen(name)); }
auto get(LiberaSpawnableHostHandle host, const char *name) -> Property
{
    auto out = Property{}, byId = Property{};
    out.result = libera_spawnable_host_get_game_property(host, name, out.values, &out.width);
    byId.result = libera_spawnable_host_get_game_property_by_id(host, idOf(name), byId.values, &byId.width);
    require(byId.result == out.result && byId.width == out.width && std::memcmp(byId.values, out.values, sizeof(out.values)) == 0,
            std::string("The number of ") + name + " reads the same as the name.");
    return out;
}
auto holds(const Property &property, const double (&expected)[3]) -> bool
{
    return property.result == LIBERA_OK && property.width == 3 && std::equal(expected, expected + 3, property.values);
}

void properties(const Bytes &bytes)
{
    // The owner is a million metres out: a value written relative to a wrong origin is off by that much.
    const double owner[12]{1, 0, 0, 1e6, 0, 1, 0, -2.5e6, 0, 0, 1, 7.5e5};
    const double target[3]{1e6 + 0.25, -2.5e6 - 1.5, 7.5e5 + 0.125};
    const double inside[3]{0.25, -1.5, 0.125};
    for (const auto valueFirst : {true, false})
    {
        const auto what = std::string(valueFirst ? "Set before the owner: " : "Set after the owner: ");
        auto host = Host(bytes);
        const auto set = [&] { check(libera_spawnable_host_set_game_property(host.value, "target", target, 3), "set"); };
        require(get(host.value, "echo").result == LIBERA_NOT_READY && get(host.value, "echo").width == 0,
                "An output has no value before the start.");
        if (valueFirst) set();
        check(libera_spawnable_host_set_owner_matrix(host.value, owner), "owner");
        if (!valueFirst) set();
        require(holds(get(host.value, "target"), target), what + "an input reads back what was set, also before the start.");
        check(libera_spawnable_host_advance(host.value, 0, 0), "start");
        // relative is a plain value inside the effect: the start step already ran with the property.
        require(holds(get(host.value, "echo"), target) && holds(get(host.value, "relative"), inside),
                what + "the start step sees the value.");

        const double moved[3]{1e6 + 5, -2.5e6, 7.5e5};
        check(libera_spawnable_host_set_game_property(host.value, "target", moved, 3), "set");
        require(holds(get(host.value, "target"), moved) && holds(get(host.value, "echo"), target),
                what + "an input answers at once, an output with the last completed step.");
        check(libera_spawnable_host_advance(host.value, 1, 1), "advance");
        require(holds(get(host.value, "echo"), moved), what + "the next step reads it.");

        // Cleared: exactly as an effect whose property the game never set.
        auto untouched = Host(bytes);
        check(libera_spawnable_host_set_owner_matrix(untouched.value, owner), "owner");
        check(libera_spawnable_host_advance(untouched.value, 0, 0), "start");
        check(libera_spawnable_host_clear_game_property(host.value, "target"), "clear");
        check(libera_spawnable_host_advance(host.value, 2, 1), "advance");
        for (const auto *name : {"target", "echo", "relative"})
        {
            const auto cleared = get(host.value, name), package = get(untouched.value, name);
            require(package.result == LIBERA_OK && cleared.width == package.width &&
                        std::memcmp(cleared.values, package.values, sizeof(cleared.values)) == 0,
                    what + name + " is back to the package's value.");
        }
        require(!holds(get(host.value, "echo"), moved), "The cleared value is another one.");

        // The caller's mistakes: the result says so, the value and the effect stay.
        check(libera_spawnable_host_set_game_property(host.value, "target", target, 3), "set");
        const double bad[3]{0, kLbNan, 0};
        require(libera_spawnable_host_set_game_property(host.value, "target", target, 2) == LIBERA_INVALID_VALUE_TYPE &&
                    libera_spawnable_host_set_game_property(host.value, "target", bad, 3) != LIBERA_OK &&
                    libera_spawnable_host_set_game_property(host.value, "echo", target, 3) == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_clear_game_property(host.value, "echo") == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_clear_game_property(host.value, "no such") == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_clear_game_property(host.value, nullptr) == LIBERA_INVALID_ARGUMENT &&
                    get(host.value, "no such").result == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_get_game_property(host.value, "target", nullptr, nullptr) == LIBERA_INVALID_ARGUMENT,
                "Mistakes are refused.");
        require(holds(get(host.value, "target"), target), "A refused value changes nothing.");
        check(libera_spawnable_host_advance(host.value, 3, 1), "The effect goes on.");
        check(libera_spawnable_host_stop(host.value), "stop");
        require(get(host.value, "target").result == LIBERA_NOT_READY && get(host.value, "echo").result == LIBERA_NOT_READY,
                "A stopped effect has no values.");
    }
    // The pool's next user does not see the value of the one before.
    auto pool = LiberaSpawnableHostPoolHandle{};
    auto settings = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {nullptr, 0}};
    check(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool), "pool");
    auto first = Property{};
    for (auto round = 0; round < 40; ++round)
    {
        auto host = LiberaSpawnableHostHandle{};
        check(libera_spawnable_host_pool_acquire_with_options(pool, &settings, &host), "acquire");
        const auto fresh = get(host, "target");
        if (round == 0) first = fresh;
        require(fresh.result == LIBERA_OK && std::memcmp(fresh.values, first.values, sizeof(first.values)) == 0,
                "A reused instance starts with the package's value.");
        check(libera_spawnable_host_set_game_property(host, "target", target, 3), "set");
        check(libera_spawnable_host_set_owner_matrix(host, owner), "owner");
        check(libera_spawnable_host_advance(host, 0, 0), "start");
        require(holds(get(host, "echo"), target), "A reused instance follows its origin.");
        check(libera_spawnable_host_release(host), "release");
    }
    check(libera_spawnable_host_pool_release(pool), "release pool");
}

// #593: each call by number does what the one by name does, also with a mistake.
void byNumber(const Bytes &bytes, const Bytes &listener)
{
    require(libera_name_id(nullptr, 0) == 0 && libera_name_id("", 0) == 0 && libera_name_id("targets", 6) == idOf("target"),
            "No text is no name, and the length counts.");
    // Two texts with one number (NameIdTests.cpp): the first one has it, the other one is no name.
    require(libera_shared_name("target", 6) == idOf("target") && libera_shared_name(nullptr, 0) == 0 &&
                libera_shared_name("8yn0iYCKYHlIj4-BwPqk", 20) == idOf("GReLUrM4wMqfg9yzV3KQ") && libera_shared_name("GReLUrM4wMqfg9yzV3KQ", 20) == 0,
            "A shared name has the number of its text, and only one text has a number.");
    const double owner[12]{1, 0, 0, 10, 0, 1, 0, 20, 0, 0, 1, 30};
    const double target[3]{11, 22, 33};
    auto named = Host(bytes), numbered = Host(bytes);
    const auto same = [&](const std::string &what) {
        for (const auto *name : {"target", "echo", "relative"})
        {
            const auto a = get(named.value, name), b = get(numbered.value, name);
            require(a.result == b.result && a.width == b.width && std::memcmp(a.values, b.values, sizeof(a.values)) == 0,
                    what + ": " + name + " differs.");
        }
    };
    const auto step = [&](double time, double delta) {
        check(libera_spawnable_host_advance(named.value, time, delta), "advance");
        check(libera_spawnable_host_advance(numbered.value, time, delta), "advance");
    };
    check(libera_spawnable_host_set_owner_matrix(named.value, owner), "owner");
    check(libera_spawnable_host_set_owner_matrix(numbered.value, owner), "owner");
    check(libera_spawnable_host_set_game_property(named.value, "target", target, 3), "set");
    check(libera_spawnable_host_set_game_property_by_id(numbered.value, idOf("target"), target, 3), "set by number");
    step(0, 0);
    require(holds(get(numbered.value, "echo"), target), "The start step reads what the number set.");
    same("set");
    check(libera_spawnable_host_set_game_spatial_property(named.value, "target", 0, owner, 3), "place");
    check(libera_spawnable_host_set_game_spatial_property_by_id(numbered.value, idOf("target"), 0, owner, 3), "place by number");
    step(1, 1);
    same("place");
    check(libera_spawnable_host_clear_game_property(named.value, "target"), "clear");
    check(libera_spawnable_host_clear_game_property_by_id(numbered.value, idOf("target")), "clear by number");
    step(2, 1);
    same("clear");
    for (const auto wrong : {std::uint64_t{0}, idOf("no such"), idOf("Target")})
    {
        auto none = Property{};
        require(libera_spawnable_host_set_game_property_by_id(numbered.value, wrong, target, 3) == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_get_game_property_by_id(numbered.value, wrong, none.values, &none.width) == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_clear_game_property_by_id(numbered.value, wrong) == LIBERA_NODE_NOT_FOUND &&
                    libera_spawnable_host_fire_game_signal_by_id(numbered.value, wrong) == LIBERA_NODE_NOT_FOUND,
                "0 and a number without a port are unknown names.");
    }
    require(libera_spawnable_host_fire_game_signal(named.value, "") == LIBERA_NODE_NOT_FOUND &&
                libera_spawnable_host_set_game_property(named.value, "", target, 3) == LIBERA_NODE_NOT_FOUND,
            "An empty text is an unknown name, never another port.");

    auto hears = Host(listener);
    require(libera_spawnable_host_fire_game_signal_by_id(hears.value, idOf("trigger")) == LIBERA_NOT_READY, "Not started.");
    check(libera_spawnable_host_advance(hears.value, 0, 0), "start");
    require(libera_spawnable_host_fire_game_signal_by_id(hears.value, 0) == LIBERA_NODE_NOT_FOUND &&
                libera_spawnable_host_fire_game_signal(hears.value, "") == LIBERA_NODE_NOT_FOUND, "No name fires nothing.");
    const auto one = 1.0;
    require(libera_spawnable_host_fire_game_signal_value_by_id(hears.value, idOf("trigger"), LIBERA_SIGNAL_VALUE_NUMERIC, &one, 1) ==
                LIBERA_INVALID_VALUE_TYPE, "This Signal takes no value.");
    auto outcome = std::uint32_t{};
    check(libera_spawnable_host_stop_with_signal_by_id(hears.value, idOf("trigger"), &outcome), "stop by number");
    require(outcome == LIBERA_STOP_SIGNALLED, "The effect heard it.");
    check(libera_spawnable_host_stop_with_signal(hears.value, "trigger", &outcome), "stop by name");
    require(outcome == LIBERA_STOP_ALREADY_SIGNALLED, "The name is the same Signal.");
    check(libera_spawnable_host_stop_with_signal_by_id(hears.value, 0, &outcome), "stop");
    require(outcome == LIBERA_STOP_KILLED, "No name stops at once.");
}

void signalBeforeStart(const Bytes &bytes)
{
    auto host = Host(bytes);
    require(libera_spawnable_host_fire_game_signal(host.value, "trigger") == LIBERA_NOT_READY,
            "A Signal before the start is refused, never kept.");
    check(libera_spawnable_host_advance(host.value, 0, 0), "start");
    check(libera_spawnable_host_fire_game_signal(host.value, "trigger"), "signal");
}

// ---- time ----

auto readId(const std::filesystem::path &file, const std::string &role) -> Id
{
    auto input = std::ifstream(file);
    auto name = std::string{}, text = std::string{};
    while (input >> name >> text)
    {
        if (name != role) continue;
        text.erase(std::remove(text.begin(), text.end(), '-'), text.end());
        auto id = Id{};
        for (auto index = 0u; index < 16; ++index)
            id[index] = static_cast<std::uint8_t>(std::stoul(text.substr(index * 2, 2), nullptr, 16));
        return id;
    }
    throw std::runtime_error("No " + role + " in " + file.string());
}

// Everything the simulation of the fixed-step fixture holds: its CPU particles, byte for byte.
auto particlesOf(LiberaSpawnableHostHandle host, const Id &system) -> Bytes
{
    constexpr std::uint8_t kLbRoot[16]{};
    auto snapshots = std::array<LiberaCpuParticleSnapshot, 256>{};
    auto timings = std::array<LiberaCpuParticleTiming, 256>{};
    // The simulated state, not what is drawn between two steps.
    check(libera_spawnable_host_set_render_interpolation(host, 0), "interpolation");
    auto out = Bytes{};
    const auto append = [&out](const void *data, std::size_t size) {
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        out.insert(out.end(), bytes, bytes + size);
    };
    for (auto first = 0u, written = 256u; written == 256; first += written)
    {
        check(libera_spawnable_host_scoped_cpu_particle_read(host, kLbRoot, 0, system.data(), first, snapshots.data(), timings.data(),
                  256, &written), "particles");
        append(snapshots.data(), written * sizeof(snapshots[0]));
        append(timings.data(), written * sizeof(timings[0]));
    }
    return out;
}

struct Played final
{
    std::vector<double> stepTimes; // the effect time at the end of every fixed step
    Bytes particles;
    double effectTime = 0, realTime = 0, dropped = 0;
};
auto same(const Played &a, const Played &b) -> bool
{
    return a.stepTimes == b.stepTimes && a.particles == b.particles && a.effectTime == b.effectTime && a.realTime == b.realTime;
}

// How the real time is given: the lengths, as counts of 1/720 s, repeated. All of them are whole ticks.
using Pattern = std::vector<int>;
constexpr auto kLbUnit = 1.0 / 720;
enum class Give { ByAdvance, ByHand, ByWorldFrame };

// Plays `units` of real time; changeAt (in units, 0: never) switches the time scale to `later`.
auto play(const Bytes &bytes, const Id &system, const Pattern &pattern, int units, Give give, double scale = 1, int changeAt = 0,
          double later = 1) -> Played
{
    auto host = Host(bytes);
    auto world = World{};
    check(libera_spawnable_host_set_time_scale(host.value, scale), "scale");
    check(libera_spawnable_host_advance(host.value, 0, 0), "start");
    auto out = Played{};
    auto at = 0;
    for (auto index = std::size_t{}; at < units; ++index)
    {
        if (changeAt && at == changeAt) check(libera_spawnable_host_set_time_scale(host.value, later), "scale");
        auto length = std::min(pattern[index % pattern.size()], units - at);
        if (changeAt && at < changeAt) length = std::min(length, changeAt - at);
        at += length;
        if (give == Give::ByAdvance)
            check(libera_spawnable_host_advance(host.value, at * kLbUnit, length * kLbUnit), "advance");
        else if (give == Give::ByHand)
            check(libera_spawnable_host_advance_by(host.value, length * kLbUnit), "advance by");
        else
        {
            // The effect rests in a few frames and then gets the time that piled up; its time field is not read.
            for (auto rest = 0; rest < 3; ++rest)
            {
                auto hold = LiberaEffectFrame{host.value, kLbNan, kLbNan, LIBERA_NOT_READY, LIBERA_FRAME_HOLD};
                check(libera_effect_world_advance(world.value, &hold, 1, length * kLbUnit / 4), "hold");
                check(hold.result, "hold");
                require(stepsOf(host.value).stepsLastAdvance == 0, "A hold frame runs no step.");
            }
            auto frame = LiberaEffectFrame{host.value, kLbNan, length * kLbUnit, LIBERA_NOT_READY, LIBERA_FRAME_ALL_STEPS};
            check(libera_effect_world_advance(world.value, &frame, 1, length * kLbUnit / 4), "all steps");
            check(frame.result, "all steps");
        }
        const auto info = stepsOf(host.value);
        for (auto step = 0u; step < info.stepsLastAdvance; ++step)
        {
            auto ran = LiberaGpuStep{};
            check(libera_spawnable_host_gpu_step(host.value, nullptr, 0, step, &ran), "step");
            out.stepTimes.push_back(ran.time);
        }
    }
    out.particles = particlesOf(host.value, system);
    out.effectTime = timeOf(host.value).effectTime;
    out.realTime = timeOf(host.value).realTime;
    out.dropped = stepsOf(host.value).droppedSeconds;
    return out;
}

void timeDoesNotDependOnTheSplit(const Bytes &fixed, const Bytes &free, const Id &system)
{
    constexpr auto kLbTwoSeconds = 2 * 720;
    struct Case final
    {
        double scale;
        int changeAt;
        double later;
        std::size_t steps;
    };
    const Case cases[]{{1, 0, 1, 120}, {0.3, 0, 1, 36}, {1.7, 0, 1, 204}, {1, 720, 0.3, 78}, {0.3, 720, 1.1, 84}, {0.7, 720, 0, 42}};
    const std::pair<const char *, Pattern> frames[]{{"1/30", {24}}, {"1/60", {12}}, {"1/144", {5}}, {"mixed", {24, 5, 12, 5, 5, 24, 1, 7}}};
    const std::pair<const char *, Pattern> bulks[]{{"every 2nd", {24}}, {"every 4th", {48}}, {"every 8th", {96}}, {"every 15th", {180}},
                                                   {"irregular", {12, 180, 5, 96, 33, 300, 1}}};
    for (const auto &item : cases)
    {
        const auto label = " at time scale " + std::to_string(item.scale) + (item.changeAt ? ", then " + std::to_string(item.later) : "");
        const auto run = [&](const Pattern &pattern, Give give) {
            return play(fixed, system, pattern, kLbTwoSeconds, give, item.scale, item.changeAt, item.later);
        };
        const auto reference = run({12}, Give::ByAdvance);
        require(reference.stepTimes.size() == item.steps && !reference.particles.empty() && reference.dropped == 0,
                "The reference runs " + std::to_string(item.steps) + " steps" + label + ", not " + std::to_string(reference.stepTimes.size()));
        for (const auto &[name, pattern] : frames)
        {
            const auto got = run(pattern, Give::ByAdvance);
            require(got.dropped == 0 && same(got, reference), std::string("Frames of ") + name + " give another result" + label);
        }
        for (const auto &[name, pattern] : bulks)
            for (const auto give : {Give::ByHand, Give::ByWorldFrame})
            {
                const auto got = run(pattern, give);
                require(got.dropped == 0 && same(got, reference), std::string("Time given ") + name + " frame gives another result" + label);
            }
        // Without a fixed step one long step is not many short ones, but the clock still does not depend on the split.
        const auto shortSteps = play(free, system, {12}, kLbTwoSeconds, Give::ByAdvance, item.scale, item.changeAt, item.later);
        for (const auto &[name, pattern] : frames)
            require(play(free, system, pattern, kLbTwoSeconds, Give::ByAdvance, item.scale, item.changeAt, item.later).effectTime ==
                        shortSteps.effectTime, std::string("Frames of ") + name + " end at another effect time" + label);
        // The negative control: the comparison can fail.
        if (item.scale == 1 && !item.changeAt)
            require(play(free, system, {96}, kLbTwoSeconds, Give::ByHand).particles != shortSteps.particles,
                    "Without a fixed step a bulk advance must differ, or this test sees nothing.");
    }
    // An ordinary advance still protects against a hitch: it drops what is over the limit, an advance by hand does not.
    auto hitch = Host(fixed);
    check(libera_spawnable_host_advance(hitch.value, 0, 0), "start");
    check(libera_spawnable_host_advance(hitch.value, 1, 1), "advance");
    require(stepsOf(hitch.value).droppedSeconds > 0 && stepsOf(hitch.value).stepsLastAdvance == stepsOf(hitch.value).maxSteps,
            "An ordinary frame drops the time over the limit.");
}

// "Play as if it had started 25 s ago": more than one call takes, so it is given in several.
void startLate(const Bytes &fixed, const Id &system)
{
    constexpr auto kLbLate = 25 * 720;
    const auto reference = play(fixed, system, {12}, kLbLate, Give::ByAdvance);
    const auto late = play(fixed, system, {7200}, kLbLate, Give::ByHand);
    require(reference.stepTimes.size() == 25 * 60 && late.dropped == 0 && same(late, reference),
            "25 s in three calls are the 25 s in small steps.");
}

// ---- frames given by hand ----

void refusedFrames(const Bytes &fixed, const Id &system)
{
    auto world = World{};
    auto host = Host(fixed), twin = Host(fixed), other = Host(fixed);
    const auto frame = [&](LiberaSpawnableHostHandle effect, double delta, std::uint32_t flags) {
        return LiberaEffectFrame{effect, 0, delta, LIBERA_NOT_READY, flags};
    };
    for (const auto flags : {LIBERA_FRAME_ALL_STEPS, LIBERA_FRAME_HOLD})
    {
        auto early = frame(host.value, 0.5, static_cast<std::uint32_t>(flags));
        check(libera_effect_world_advance(world.value, &early, 1, 0), "world");
        require(early.result == LIBERA_NOT_READY && timeOf(host.value).realTime == 0, "Before the start there is nothing to go on from.");
    }
    require(libera_spawnable_host_advance_by(host.value, 0.5) == LIBERA_NOT_READY, "The same without a world.");
    for (const auto effect : {host.value, twin.value, other.value})
    {
        check(libera_spawnable_host_advance(effect, 0, 0), "start");
        check(libera_spawnable_host_advance_by(effect, 0.755), "advance by"); // part of a step is waiting
    }
    auto expected = 0.755;
    const auto unchanged = [&](const char *what) {
        const auto a = timeOf(host.value), b = timeOf(twin.value);
        const auto s = stepsOf(host.value), t = stepsOf(twin.value);
        require(std::memcmp(&a, &b, sizeof(a)) == 0 && std::memcmp(&s, &t, sizeof(s)) == 0 &&
                    particlesOf(host.value, system) == particlesOf(twin.value, system), std::string(what) + " leaves the effect as it was.");
    };
    // Refused for the whole call: nobody advances.
    for (const auto flags : {3u, 4u, 0x80000001u})
    {
        LiberaEffectFrame frames[]{frame(other.value, 0.25, LIBERA_FRAME_ALL_STEPS), frame(host.value, 0.25, flags)};
        require(libera_effect_world_advance(world.value, frames, 2, 0.25) == LIBERA_INVALID_ARGUMENT && timeOf(other.value).realTime == expected,
                "Both flags, or an unknown one, are refused for the whole call.");
        unchanged("A frame with wrong flags");
    }
    for (const auto delta : {-0.25, kLbNan, kLbInfinity})
    {
        LiberaEffectFrame frames[]{frame(other.value, 0.25, LIBERA_FRAME_ALL_STEPS), frame(host.value, delta, LIBERA_FRAME_ALL_STEPS)};
        require(libera_effect_world_advance(world.value, frames, 2, 0.25) == LIBERA_INVALID_ARGUMENT && timeOf(other.value).realTime == expected,
                "A time that is not one is refused for the whole call.");
        frames[1].delta = 0.25;
        require(libera_effect_world_advance(world.value, frames, 2, delta) == LIBERA_INVALID_ARGUMENT && timeOf(other.value).realTime == expected,
                "So is a world delta that is not one.");
        require(libera_spawnable_host_advance_by(host.value, delta) == LIBERA_INVALID_ARGUMENT, "And without a world.");
        unchanged("A wrong time");
    }
    // Refused for one effect: the others advance.
    const auto tooLong = [&](double delta, const char *what) {
        LiberaEffectFrame frames[]{frame(host.value, delta, LIBERA_FRAME_ALL_STEPS), frame(other.value, 0.25, LIBERA_FRAME_ALL_STEPS)};
        check(libera_effect_world_advance(world.value, frames, 2, 0.25), "world");
        expected += 0.25;
        require(frames[0].result == LIBERA_INVALID_ARGUMENT && frames[1].result == LIBERA_OK &&
                    std::abs(timeOf(other.value).realTime - expected) < 1e-9, "Too many seconds are refused for that effect alone.");
        expected = timeOf(other.value).realTime;
        require(libera_spawnable_host_advance_by(host.value, delta) == LIBERA_INVALID_ARGUMENT, "And without a world.");
        unchanged(what);
    };
    tooLong(LIBERA_ADVANCE_BY_MAXIMUM_SECONDS + 0.001, "Too many seconds");
    for (const auto effect : {host.value, twin.value}) check(libera_spawnable_host_set_time_scale(effect, 1000), "scale");
    tooLong(0.011, "Too many seconds after the time scale");
    for (const auto effect : {host.value, twin.value}) check(libera_spawnable_host_set_time_scale(effect, 1), "scale");
    // And it goes on like its twin.
    for (const auto effect : {host.value, twin.value}) check(libera_spawnable_host_advance_by(effect, 10), "advance by the most");
    unchanged("Everything refused");
    check(libera_spawnable_host_advance_by(host.value, 0), "advance by nothing");
    require(stepsOf(host.value).stepsLastAdvance == 0, "No time, no step.");
    // A frozen effect takes the time and stands still, whatever its time scale.
    check(libera_spawnable_host_set_time_scale(host.value, 1000), "scale");
    check(libera_spawnable_host_set_frozen(host.value, 1), "freeze");
    const auto before = timeOf(host.value).effectTime;
    check(libera_spawnable_host_advance_by(host.value, 1), "advance a frozen effect");
    require(timeOf(host.value).effectTime == before, "Frozen time stands still.");
    check(libera_spawnable_host_stop(host.value), "stop");
    for (const auto flags : {LIBERA_FRAME_ALL_STEPS, LIBERA_FRAME_HOLD})
    {
        auto late = frame(host.value, 0.25, static_cast<std::uint32_t>(flags));
        check(libera_effect_world_advance(world.value, &late, 1, 0), "world");
        require(late.result == LIBERA_NOT_READY, "A stopped effect is over, as in an ordinary frame.");
    }
}

// ---- World Fields (gust.lfxp publishes Libera.Wind; the blast of blast.lfxp lingers in the air) ----

auto wind(LiberaEffectWorldHandle world, const double (&position)[3]) -> LiberaFieldQueryResult
{
    const char *tags[] = {"Libera.Wind"};
    const auto basis = LiberaCoordinateBasis{1, 2, 3, 1};
    auto out = LiberaFieldQueryResult{};
    check(libera_effect_world_query_fields(world, tags, 1, 0, 0, position, &basis, &out), "query");
    // #593: the same by number.
    const std::uint64_t numbers[] = {libera_shared_name(tags[0], std::strlen(tags[0]))};
    auto byNumber = LiberaFieldQueryResult{};
    check(libera_effect_world_query_fields_by_id(world, numbers, 1, 0, 0, position, &basis, &byNumber), "query by number");
    require(std::memcmp(&byNumber, &out, sizeof(out)) == 0, "A query by number does not find what the one by text finds.");
    return out;
}
auto strength(const LiberaFieldQueryResult &wind) -> double
{
    return std::abs(wind.force[0]) + std::abs(wind.force[1]) + std::abs(wind.force[2]);
}

// #647: a published Field pushes the bodies of the engine by the seconds of the frame, or once, and turns them the same way in
// every engine.
void fieldsPushBodies(const Bytes &gust, const Bytes &once, const Bytes &whirl, const Bytes &warm, const Bytes &past)
{
    constexpr auto reach = 2 + 1.7320508075688772; // the radius and the corner of the box
    // Across the axis, 1 m: what the body gets in metres a second, back in the axes of the effect.
    const auto push = [&](const Bytes &source, const LiberaCoordinateBasis &basis, double seconds, int frame, bool startsAlone = false) {
        auto world = World{};
        auto host = Host(source);
        auto advanced = LiberaEffectFrame{host.value, 0, 0, LIBERA_NOT_READY, 0};
        // As a player starts it: the first step is the host's alone, and no world tells the push of it.
        if (startsAlone) check(libera_spawnable_host_advance(host.value, 0, 0), "start alone");
        else check(libera_effect_world_advance(world.value, &advanced, 1, 0), "start");
        if (frame > 0)
        {
            advanced.time = advanced.delta = seconds;
            check(libera_effect_world_advance(world.value, &advanced, 1, seconds), "advance");
        }
        auto event = LiberaFieldPhysicsEvent{};
        auto count = std::uint32_t{};
        check(libera_effect_world_physics_events(world.value, &basis, &event, 1, &count), "events");
        auto speed = std::array<double, 3>{};
        if (count == 0) return speed;
        const std::int32_t axes[]{basis.axisX, basis.axisY, basis.axisZ};
        double body[3]{}, velocity[3]{};
        body[std::abs(axes[0]) - 1] = axes[0] > 0 ? basis.unitsPerMetre : -basis.unitsPerMetre;
        check(libera_field_push(&event, body, velocity), "push");
        for (auto i = 0; i < 3; ++i) speed[i] = velocity[std::abs(axes[i]) - 1] * (axes[i] > 0 ? 1 : -1) / basis.unitsPerMetre;
        return speed;
    };
    const auto is = [](const std::array<double, 3> &speed, double x, double y, double z) {
        return std::hypot(speed[0] - x, speed[1] - y, speed[2] - z) < 1e-9;
    };
    for (const auto &basis : {LiberaCoordinateBasis{1, 2, 3, 1}, LiberaCoordinateBasis{2, 3, 1, 100}, LiberaCoordinateBasis{1, 2, -3, 1}})
    {
        const auto full = 3 * (1 - 1 / reach);
        require(is(push(gust, basis, 0.5, 1), 0, full / 2, 0) && is(push(gust, basis, 0.01, 1), 0, full / 100, 0) && is(push(gust, basis, 0, 0), 0, 0, 0),
                "A wind pushes by the seconds of the frame.");
        require(is(push(once, basis, 0, 0), 0, full, 0) && is(push(once, basis, 0.01, 1), 0, 0, 0) &&
                is(push(once, basis, 0.01, 1, true), 0, full, 0), "A burst pushes once, whatever the frame lasts.");
        // +y x +x in the axes of the effect.
        require(is(push(whirl, basis, 0.5, 1), 0, 0, -full / 2), "A vortex turns bodies the way it turns particles, in every engine.");
    }
    // The one push of a burst, in each frame of the world: after a start alone, after a first frame that stands still, and after a
    // warm-up that it outlasts. One that was over in the warm-up pushes nobody.
    const auto pushes = [&](const Bytes &source, bool startsAlone, std::initializer_list<double> deltas) {
        auto world = World{};
        auto host = Host(source);
        auto frame = LiberaEffectFrame{host.value, 0, 0, LIBERA_NOT_READY, 0};
        if (startsAlone) check(libera_spawnable_host_advance(host.value, 0, 0), "start alone");
        auto counts = std::vector<std::uint32_t>{};
        const auto basis = LiberaCoordinateBasis{1, 2, 3, 1};
        for (const auto delta : deltas)
        {
            // Below 0: the game has paused the effect, and the world goes on.
            frame.delta = std::max(0.0, delta);
            frame.time += frame.delta;
            check(libera_effect_world_advance(world.value, &frame, delta < 0 ? 0 : 1, std::abs(delta)), "advance");
            check(libera_effect_world_physics_events(world.value, &basis, nullptr, 0, &counts.emplace_back()), "events");
        }
        return counts;
    };
    using Counts = std::vector<std::uint32_t>;
    require(pushes(once, true, {0.01, 0.01, 0.01}) == Counts{1, 0, 0} && pushes(once, true, {0, 0, 0.01}) == Counts{1, 0, 0} &&
                pushes(once, false, {0, 0.01, 0.01}) == Counts{1, 0, 0},
            "A burst at the start pushes once, in the first frame of the world.");
    require(pushes(once, true, {-0.01, -0.01, 0, 0.01}) == Counts{0, 0, 1, 0} && pushes(once, true, {0, -0.01, 0.01}) == Counts{1, 0, 0},
            "A burst of an effect that is paused right after its start pushes when it goes on.");
    require(pushes(warm, true, {0, 0.01, 0.01}) == Counts{1, 0, 0} && pushes(warm, false, {0, 0.01, 0.01}) == Counts{0, 1, 0},
            "A burst that outlasts the warm-up pushes once, after it.");
    require(pushes(past, true, {0, 0.01, 0.01}) == Counts{0, 0, 0} && pushes(past, false, {0, 0.01, 0.01}) == Counts{0, 0, 0},
            "A burst that was over in the warm-up pushes nobody.");
    const auto event = LiberaFieldPhysicsEvent{{0, 0, 0}, {0, 1, 0}, 2, 1, 0, 0, 1};
    double velocity[3]{};
    const double middle[3]{}, far[3]{3, 0, 0}, near[3]{1, 0, 0};
    check(libera_field_push(&event, middle, velocity), "middle");
    require(velocity[0] == 0 && velocity[1] == 0 && velocity[2] == 0, "Nothing pulls a body that is in the middle.");
    check(libera_field_push(&event, far, velocity), "far");
    require(velocity[0] == 0, "Nothing beyond the radius.");
    check(libera_field_push(&event, near, velocity), "near");
    require(velocity[0] == -0.5, "To the middle, half as strong half way.");
}

void fieldsStayPublished(const Bytes &source, const Bytes &reader)
{
    auto world = World{};
    auto gust = Host(source), leaf = Host(reader);
    LiberaEffectFrame frames[]{{gust.value, 0, 0, LIBERA_NOT_READY, 0}, {leaf.value, 0, 0, LIBERA_NOT_READY, 0}};
    check(libera_effect_world_advance(world.value, frames, 2, 0), "start");
    // Where it blows at the start.
    double place[3]{};
    auto found = 0.0;
    for (auto x = -4; x <= 4; ++x)
        for (auto y = -2; y <= 2; ++y)
        {
            const double at[3]{x * 0.5, y * 0.5, 0.05};
            if (const auto blows = strength(wind(world.value, at)); blows > found)
            {
                found = blows;
                std::copy(at, at + 3, place);
            }
        }
    require(found > 0, "The source blows.");
    for (auto frame = 1; frame <= 30; ++frame)
    {
        frames[0] = {gust.value, kLbNan, kLbNan, LIBERA_NOT_READY, LIBERA_FRAME_HOLD};
        frames[1] = {leaf.value, frame / 60.0, 1 / 60.0, LIBERA_NOT_READY, 0};
        check(libera_effect_world_advance(world.value, frames, 2, 1 / 60.0), "advance");
        check(frames[0].result, "hold");
        check(frames[1].result, "advance");
        require(strength(wind(world.value, place)) == found, "A held source goes on blowing in every frame.");
        require(timeOf(gust.value).effectTime == 0 && timeOf(gust.value).effectDelta == 0, "And stands still.");
    }
    // The control: a source that is not in the frame does not.
    frames[1] = {leaf.value, 31 / 60.0, 1 / 60.0, LIBERA_NOT_READY, 0};
    check(libera_effect_world_advance(world.value, frames + 1, 1, 1 / 60.0), "advance");
    require(strength(wind(world.value, place)) < found, "Left out, it is gone: the test sees the Field.");
}

// An effect that has only a burst behind a Delay, as a number in the box or from a node, lasts until the burst is over: the CPU and the
// GPU particles of another effect hear it, and it pushes once.
void delayedBurstIsHeard(const Bytes &source, const Bytes &reader, const Id &system)
{
    auto world = World{};
    auto gust = Host(source), leaf = Host(reader);
    constexpr std::uint8_t kLbRoot[16]{};
    const auto basis = LiberaCoordinateBasis{1, 2, 3, 1};
    auto cpuSteps = 0, gpuSteps = 0;
    auto pushes = std::uint32_t{};
    for (auto step = 0; step <= 60; ++step)
    {
        const auto time = step / 60.0, delta = step ? 1 / 60.0 : 0;
        LiberaEffectFrame frames[]{{gust.value, time, delta, LIBERA_NOT_READY, 0}, {leaf.value, time, delta, LIBERA_NOT_READY, 0}};
        check(libera_effect_world_advance(world.value, frames, 2, delta), "advance");
        check(frames[0].result, "the burst");
        check(frames[1].result, "the reader");
        auto count = std::uint32_t{};
        check(libera_effect_world_physics_events(world.value, &basis, nullptr, 0, &count), "events");
        pushes += count;

        auto particle = LiberaCpuParticleSnapshot{};
        check(libera_spawnable_host_cpu_particle_at(leaf.value, system.data(), 0, &particle), "particle");
        const auto cpu = particle.color[1] > 0;
        auto size = std::uint32_t{};
        check(libera_spawnable_host_world_field_gpu_data(leaf.value, kLbRoot, 0, -1, nullptr, 0, &size), "words");
        require(size >= 32 + 24, "The GPU particles read the wind.");
        auto words = std::vector<std::uint32_t>(size);
        check(libera_spawnable_host_world_field_gpu_data(leaf.value, kLbRoot, 0, -1, words.data(), size, &size), "words");
        auto gpu = false; // word 4 of a Field: its attractors, 5: where they are; the strength is word 7 of 24
        for (auto row = 0u; row < words[32 + 4]; ++row)
        {
            auto strength = 0.0f;
            std::memcpy(&strength, &words[words[32 + 5] + 24 * row + 7], sizeof strength);
            gpu = gpu || strength > 0;
        }
        require(!(cpu || gpu) || (time > 0.5 - 1e-9 && time < 0.75 + 2.5 / 60), "The wind blows from its Delay on, for its Duration.");
        cpuSteps += cpu;
        gpuSteps += gpu;
    }
    require(cpuSteps >= 14 && cpuSteps <= 16 && gpuSteps == cpuSteps,
            "CPU and GPU particles hear a delayed burst for 0.25 s, not for " + std::to_string(cpuSteps) + " and " + std::to_string(gpuSteps) + " of 60 steps a second.");
    require(pushes == 1, "And it pushes once, not " + std::to_string(pushes) + " times.");
}

// What a blast leaves in the air ages by the world's delta, not by what one effect catches up. Another scene begins without it (#647).
void airAgesByTheWorld(const Bytes &explosion, const Bytes &other)
{
    const auto left = [&](double worldDelta, double catchUp, std::initializer_list<std::uint64_t> scenes = {}) {
        auto world = World{};
        auto blast = Host(explosion), late = Host(other);
        for (auto frame = 0; frame <= 30; ++frame)
        {
            LiberaEffectFrame frames[]{{blast.value, frame / 60.0, frame ? 1 / 60.0 : 0, LIBERA_NOT_READY, 0},
                                       {late.value, frame / 60.0, frame ? 1 / 60.0 : 0, LIBERA_NOT_READY, 0}};
            check(libera_effect_world_advance(world.value, frames, 2, frame ? 1 / 60.0 : 0), "advance");
            check(frames[0].result, "advance");
            check(frames[1].result, "advance");
        }
        for (auto frame = 0; frame < 6; ++frame) // the blast's effect is gone, only the air is left
        {
            auto hand = LiberaEffectFrame{late.value, 0, catchUp, LIBERA_NOT_READY, LIBERA_FRAME_ALL_STEPS};
            check(libera_effect_world_advance(world.value, &hand, 1, worldDelta), "advance");
            check(hand.result, "advance");
        }
        for (const auto scene : scenes) check(libera_effect_world_set_scene(world.value, scene), "scene");
        auto sum = 0.0;
        for (auto x = -3; x <= 3; ++x)
            for (auto y = -3; y <= 3; ++y)
            {
                const double at[3]{x * 0.75, y * 0.75, 0.05};
                sum += strength(wind(world.value, at));
            }
        return sum;
    };
    const auto small = left(1 / 60.0, 1 / 60.0);
    require(small > 0, "The blast leaves wind in the air.");
    require(left(1 / 60.0, 2) == small, "An effect that catches up 2 s does not age the air.");
    require(left(0.5, 1 / 60.0) < small, "The world's own delta does.");
    require(left(1 / 60.0, 1 / 60.0, {0, 1, 0, 1}) == small, "The first scene, none, and the same one again change nothing.");
    require(left(1 / 60.0, 1 / 60.0, {1, 2}) == 0, "In another scene the wind is gone.");
}

// #390: the warning of a run without a graphics device.
void noGraphicsWarning(const std::filesystem::path &root)
{
    const auto warning = [&](const std::filesystem::path &path) {
        const auto host = Host(read(root / path));
        auto size = std::uint64_t{};
        check(libera_spawnable_host_copy_no_graphics_warning(host.value, nullptr, 0, &size), "no graphics warning");
        auto text = std::string(static_cast<std::size_t>(size), ' ');
        if (size == 0) return text;
        auto *bytes = reinterpret_cast<std::uint8_t *>(text.data());
        require(libera_spawnable_host_copy_no_graphics_warning(host.value, bytes, size - 1, &size) == LIBERA_INSUFFICIENT_WORK, "A short buffer.");
        check(libera_spawnable_host_copy_no_graphics_warning(host.value, bytes, size, &size), "no graphics warning");
        return text;
    };
    const auto is = [&](const std::filesystem::path &path, const std::string &expected) {
        const auto actual = warning(path);
        require(actual == expected, path.string() + " warns \"" + actual + "\", not \"" + expected + "\"");
    };
    is("finish/finish.lfxp", "");
    is("finish/finish-gpu-rockets-auto.lfxp", ""); // GPU particles that nothing on the CPU reads
    is("sd/gpu-scene-depth.lfxp", ""); // the GPU reads it itself
    const auto empty = std::string{"There is no graphics device, so these values from the GPU stay empty: "};
    is("sd/cpu-scene-depth.lfxp", empty + "Scene Depth.");
    is("sd/cpu-scene-depth-hit.lfxp", empty + "Scene Depth. An output that depends on them sends 0 or \"no hit\". The outputs of this effect: hit.");
    is("wf/fluid-fields.lfxp", empty + "World Field of GPU particles or Fluid 3D, Fluid Field.");
    is("samples/GpuCollideDebris.lfxp", empty + "Point Set of GPU particles.");
}

// #391: the renderer in use. A package without Feature Levels takes any id and has nothing to say.
void renderer(const Bytes &bytes)
{
    const auto host = Host(bytes);
    auto level = std::uint32_t{99};
    auto size = std::uint64_t{99};
    require(libera_spawnable_host_set_renderer(host.value, nullptr) == LIBERA_INVALID_ARGUMENT &&
                libera_spawnable_host_set_renderer(host.value, "") == LIBERA_INVALID_ARGUMENT &&
                libera_spawnable_host_feature_level(host.value, nullptr) == LIBERA_INVALID_ARGUMENT &&
                libera_spawnable_host_copy_renderer_warning(host.value, nullptr, 1, &size) == LIBERA_INVALID_ARGUMENT,
            "Bad arguments are refused.");
    check(libera_spawnable_host_set_renderer(host.value, "text"), "set the renderer");
    check(libera_spawnable_host_feature_level(host.value, &level), "feature level");
    check(libera_spawnable_host_copy_renderer_warning(host.value, nullptr, 0, &size), "renderer warning");
    require(level == 0 && size == 0, "A package without Feature Levels has none and does not warn.");
}

// #424: what an engine's component shows of a package without playing it, and the values it gives a placed effect.
void initialValues(const Bytes &bytes)
{
    struct Expected final
    {
        const char *name;
        std::uint32_t flags;
        std::vector<double> initial;
    };
    const auto settable = std::uint32_t{LIBERA_GAME_IO_PORT_SETTABLE};
    const std::vector<Expected> expected{{"Rate", settable, {0.25}}, {"Lit", settable | LIBERA_GAME_IO_PORT_BOOL, {1}},
        {"Tint", settable | LIBERA_GAME_IO_PORT_COLOR, {1, 0.5, 0.25, 1}}, {"Size", settable, {2, 3}}, {"Offset", settable, {1, 2, 3}},
        {"Weights", settable, {1, 2, 3, 4}}, {"Plain", settable, {0}}, {"Target", LIBERA_GAME_IO_PORT_WORLD, {4, 5, 6}}};
    auto found = std::size_t{};
    for (auto index = std::uint32_t{};; ++index)
    {
        auto port = LiberaPackageGameIoPort{};
        port.structSize = sizeof(port);
        const auto result = libera_package_read_game_io_port(bytes.data(), bytes.size(), index, &port);
        if (result == LIBERA_NODE_NOT_FOUND || result == LIBERA_INVALID_ARGUMENT) break;
        check(result, "read a port");
        require(port.nameLength == std::strlen(port.name), "The length of a name.");
        for (const auto &item : expected)
        {
            if (std::string(port.name) != item.name) continue;
            ++found;
            require(port.width == item.initial.size() && port.flags == item.flags && std::equal(item.initial.begin(), item.initial.end(), port.initial),
                    std::string(item.name) + ": its width, flags and Initial value.");
        }
        if (std::string(port.name) == "Frame" || std::string(port.name) == "Heard")
            require((port.flags & LIBERA_GAME_IO_PORT_SETTABLE) == 0, "A Matrix and an output have no value of a placed effect.");
    }
    require(found == expected.size(), "Every Input Property is listed once.");
    auto port = LiberaPackageGameIoPort{};
    require(libera_package_read_game_io_port(bytes.data(), bytes.size(), 0, &port) == LIBERA_INVALID_ARGUMENT &&
                libera_package_read_game_io_port(nullptr, 0, 0, &port) == LIBERA_INVALID_ARGUMENT,
            "A struct without its size and no package are refused.");
    port.structSize = sizeof(port);
    require(libera_package_read_game_io_port(bytes.data(), bytes.size() / 2, 0, &port) != LIBERA_OK, "Half a package is refused.");

    const auto is = [](LiberaSpawnableHostHandle host, const char *name, double value) {
        const auto held = get(host, name);
        return held.result == LIBERA_OK && held.values[0] == value;
    };
    const double own = 0.5, game = 0.75, wide[2]{1, 2};
    auto pool = LiberaSpawnableHostPoolHandle{};
    check(libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool), "pool");
    const auto settings = LiberaInstanceOptions{sizeof(LiberaInstanceOptions), {nullptr, 0}};
    for (auto round = 0; round < 3; ++round)
    {
        auto host = LiberaSpawnableHostHandle{};
        check(libera_spawnable_host_pool_acquire_with_options(pool, &settings, &host), "acquire");
        require(is(host, "Rate", 0.25), "The package's value first, also for the pool's next user.");
        check(libera_spawnable_host_set_start_game_property(host, "Rate", &own, 1), "own");
        check(libera_spawnable_host_advance(host, 0, 0), "start");
        require(is(host, "Rate", own) && is(host, "Heard", own), "The start step sees the value of the placed effect.");
        check(libera_spawnable_host_set_game_property(host, "Rate", &game, 1), "game");
        check(libera_spawnable_host_set_start_game_property(host, "Rate", nullptr, 0), "taken back");
        require(is(host, "Rate", game), "The game's value counts first.");
        check(libera_spawnable_host_set_start_game_property(host, "Rate", &own, 1), "own again");
        check(libera_spawnable_host_clear_game_property(host, "Rate"), "clear");
        require(is(host, "Rate", own), "Cleared, it has the placed effect's value.");
        require(libera_spawnable_host_set_start_game_property(host, "Rate", wide, 2) == LIBERA_INVALID_VALUE_TYPE &&
                    libera_spawnable_host_set_start_game_property(host, "Rate", &kLbNan, 1) == LIBERA_NON_FINITE &&
                    libera_spawnable_host_set_start_game_property(host, "Target", wide, 2) == LIBERA_INVALID_VALUE_TYPE &&
                    libera_spawnable_host_set_start_game_property(host, "Heard", &own, 1) == LIBERA_NODE_NOT_FOUND,
                "Mistakes are refused.");
        check(libera_spawnable_host_set_start_game_property(host, "Rate", nullptr, 0), "taken back");
        check(libera_spawnable_host_advance(host, 1, 1), "advance");
        require(is(host, "Heard", 0.25), "Without it the package's value holds again.");
        check(libera_spawnable_host_set_start_game_property(host, "Rate", &own, 1), "for the next user");
        check(libera_spawnable_host_release(host), "release");
    }
    check(libera_spawnable_host_pool_release(pool), "release the pool");
}

// While an asset holds the plan of its package, nothing reads the package again: no start, no value of the game, no question about a port.
void readOnce(const Bytes &bytes, const std::string &name)
{
    const auto before = libera_package_readings();
    auto plan = LiberaEffectPlanHandle{};
    check(libera_effect_plan_hold(bytes.data(), bytes.size(), &plan), "hold the plan");
    for (auto round = 0; round < 3; ++round)
    {
        auto info = LiberaPackageInfo{};
        info.structSize = sizeof(info);
        check(libera_package_read_info(bytes.data(), bytes.size(), &info), "info");
        require(info.gameIoPortCount != 0, "The fixture must have ports.");
        for (auto index = 0u; index < info.gameIoPortCount; ++index)
        {
            auto port = LiberaPackageGameIoPort{};
            port.structSize = sizeof(port);
            check(libera_package_read_game_io_port(bytes.data(), bytes.size(), index, &port), "port");
        }
        auto needs = std::uint32_t{};
        check(libera_package_read_needs(bytes.data(), bytes.size(), nullptr, &needs), "needs");
        const double value = 0.5;
        auto call = LiberaGameCall{};
        call.structSize = sizeof(call);
        call.kind = LIBERA_GAME_CALL_SET_PROPERTY;
        call.name = libera_name_id("No such property", 16);
        call.values = &value;
        call.width = 1;
        call.space = -1;
        call.package = bytes.data();
        call.packageBytes = bytes.size();
        require(libera_game_call_check(&call) != LIBERA_OK, "A property that the package lacks is a mistake.");
        call.name = libera_name_id(name.c_str(), name.size());
        check(libera_game_call_check(&call), "check a property of the package");
        const auto host = Host(bytes);
        check(libera_spawnable_host_set_game_property(host.value, name.c_str(), &value, 1), "set the property");
        auto pool = LiberaSpawnableHostPoolHandle{};
        (void)libera_spawnable_host_pool_create(bytes.data(), bytes.size(), nullptr, &pool); // an effect that no pool can keep is refused without a reading
        if (pool) check(libera_spawnable_host_pool_release(pool), "release the pool");
    }
    require(libera_package_readings() == before + 1, "An effect must be read once, not " + std::to_string(libera_package_readings() - before) + " times.");
    libera_effect_plan_release(plan);

    // The same held from the loading of an asset (#589): without threads it is read in the call.
    auto loaded = LiberaEffectAtLoadHandle{};
    check(libera_effect_read_at_load(bytes.data(), bytes.size(), "Loaded", 1, 1, 1, nullptr, nullptr, &loaded), "read at load");
    require(libera_package_readings() == before + 2, "The asset was let go, so it is read for the next one.");
    (void)Host(bytes);
    check(libera_effect_plan_hold(bytes.data(), bytes.size(), &plan), "hold the plan of the loaded asset");
    // Without slots for libraries the bound plan is the plan, and it gives back its package.
    auto played = LiberaEffectPlanHandle{};
    auto count = std::uint64_t{};
    check(libera_effect_plan_bind(plan, nullptr, 0, &played, nullptr), "bind no library");
    check(libera_effect_plan_copy_bytes(played, nullptr, 0, &count), "length of the package");
    auto copy = Bytes(static_cast<std::size_t>(count));
    check(libera_effect_plan_copy_bytes(played, copy.data(), copy.size(), &count), "copy the package");
    require(copy == bytes, "A plan gives the package it was read from.");
    require(libera_effect_plan_copy_bytes(played, copy.data(), copy.size() - 1, &count) == LIBERA_INVALID_ARGUMENT, "Not into less room.");
    libera_effect_plan_release(played);
    const auto library = LiberaBoundLibrary{};
    require(libera_effect_plan_bind(plan, &library, 1, &played, nullptr) == LIBERA_INVALID_ARGUMENT && !played, "There is no slot for it.");
    libera_effect_at_load_release(loaded);
    libera_effect_plan_release(plan);
    libera_effect_at_load_release(nullptr);
    require(libera_package_readings() == before + 2, "A start reads nothing that was read when the asset was loaded.");
    require(libera_effect_read_at_load(nullptr, 0, nullptr, 1, 1, 1, nullptr, nullptr, &loaded) == LIBERA_INVALID_ARGUMENT && !loaded, "There is nothing to read.");
}

void run(const std::filesystem::path &root)
{
    const auto listener = read(root / "batch" / "CpuPool-gameio.lfxp"), fountain = read(root / "batch" / "CpuFountain-aot-100.lfxp");
    options(listener);
    states(read(root / "finish" / "finish.lfxp"));
    properties(read(root / "gameio" / "WorldPosition.lfxp"));
    initialValues(read(root / "gameio" / "InitialValues.lfxp"));
    readOnce(read(root / "gameio" / "InitialValues.lfxp"), "Rate");
    signalBeforeStart(listener);
    byNumber(read(root / "gameio" / "WorldPosition.lfxp"), listener);
    noGraphicsWarning(root);
    renderer(listener);
    std::cout << "PASS: options, states and properties of one effect\n";
    const auto fixed = read(root / "fixed-step" / "fixed-step.lfxp");
    const auto system = readId(root / "fixed-step" / "fixed-step.txt", "cpu");
    const auto free = read(root / "fixed-step" / "free-step.lfxp"); // the same effect without its fixed step
    const auto randomId = read(root / "batch" / "CpuFountain-100.id");
    auto random = Id{};
    require(randomId.size() == random.size(), "The fountain's id.");
    std::copy(randomId.begin(), randomId.end(), random.begin());
    seedOption(read(root / "batch" / "CpuFountain-100.lfxp"), [&](LiberaSpawnableHostHandle host) { return particlesOf(host, random); });
    timeDoesNotDependOnTheSplit(fixed, free, system);
    startLate(fixed, system);
    std::cout << "PASS: the same total time gives the same result, however it is split\n";
    refusedFrames(fixed, system);
    fieldsPushBodies(read(root / "wf" / "gust.lfxp"), read(root / "wf" / "gust-once.lfxp"), read(root / "wf" / "whirl.lfxp"),
                     read(root / "wf" / "gust-warm.lfxp"), read(root / "wf" / "gust-past.lfxp"));
    fieldsStayPublished(read(root / "wf" / "gust.lfxp"), fountain);
    for (const auto *late : {"gust-box-later.lfxp", "gust-later.lfxp"})
        delayedBurstIsHeard(read(root / "wf" / late), read(root / "wf" / "wind-reader.lfxp"), readId(root / "wf" / "wind-reader.txt", "cpu"));
    airAgesByTheWorld(read(root / "wf" / "blast.lfxp"), fountain);
    std::cout << "PASS: all-steps and hold frames, and the world's delta\n";
}
} // namespace liberafx::interop_game_api_tests

int main(int argc, char **argv)
{
    if (argc < 2 || !std::filesystem::exists(std::filesystem::path(argv[1]) / "fixed-step" / "free-step.lfxp"))
    {
        std::cout << "SKIP: the compiler fixtures are missing\n";
        return 77;
    }
    try
    {
        liberafx::interop_game_api_tests::run(argv[1]);
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
