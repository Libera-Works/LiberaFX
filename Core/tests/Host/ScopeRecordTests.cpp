// #369 R0 (docs/design/root-as-spawnable.md §6): locks what the root and its instances do over their lives. Every case
// plays a small package through one script and writes each event, value, particle and end with its time; the text must
// equal ScopeRecord.expected.txt, with 1, 2 and 8 lanes, and again on a host that a pool gives out a second time.
//   liberafx_scope_record_tests                     compares
//   liberafx_scope_record_tests --write             records again (only for a change of behaviour that is meant)
//   liberafx_scope_record_tests --packages <folder> <out>  one hash per package and script, to compare two builds
#include "../Package/ScopedPackageFixture.h"
#include "../TestCheck.h"
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace liberafx;
using namespace scoped_package_fixture;

constexpr auto kLbSmallCapacity = std::uint32_t{64};
constexpr auto kLbReadCapacity = std::size_t{256};

// ---- the record ----

struct Trace final {
    std::string text;
    template <typename... Args> void add(const char* format, Args... args)
    {
        char line[512];
        const auto length = std::snprintf(line, sizeof(line), format, args...);
        LIBERAFX_CHECK(length >= 0 && static_cast<std::size_t>(length) < sizeof(line));
        text.append(line, static_cast<std::size_t>(length));
    }
};

auto hash(const std::string& text) -> std::uint64_t
{
    auto value = std::uint64_t{14695981039346656037u};
    for (const auto character : text) value = (value ^ static_cast<std::uint8_t>(character)) * 1099511628211u;
    return value;
}
// The last byte names the ids of this file; a converted package's ids are written whole.
auto name(const std::uint8_t* bytes) -> std::string
{
    auto out = std::string{};
    char part[4];
    auto small = true;
    for (auto index = 0; index < 15; ++index) small = small && !bytes[index];
    for (auto index = small ? 15 : 0; index < 16; ++index) {
        std::snprintf(part, sizeof(part), small ? "%u" : "%02x", static_cast<unsigned>(bytes[index]));
        out += part;
    }
    return out;
}

struct Live final { SpawnableScope scope{}; std::uint64_t seed = 0; };

auto systemsOf(const std::vector<std::uint8_t>& programs) -> std::vector<Id>
{
    auto out = std::vector<Id>{};
    if (programs.size() < 24 || !(programs[4] | programs[5])) return out;
    out.emplace_back();
    std::copy_n(programs.data() + 8, 16, out.back().data()); // the first system stands for its world
    return out;
}

void particles(Trace& trace, SpawnableHost& host, const SpawnableScope& scope, const std::vector<std::uint8_t>& programs)
{
    static thread_local auto snapshots = std::vector<CpuParticleSnapshot>(kLbReadCapacity);
    static thread_local auto timings = std::vector<CpuParticleTiming>(kLbReadCapacity);
    for (const auto& system : systemsOf(programs)) {
        auto written = std::size_t{};
        const auto result = host.cpuParticleRead(scope, system.data(), 0, snapshots.data(), timings.data(), kLbReadCapacity, written);
        if (result != Result::Ok || !written) continue;
        auto all = Trace{};
        for (auto index = std::size_t{}; index < written; ++index) {
            const auto& at = snapshots[index];
            all.add(" %llu@%.17g/%.17g", static_cast<unsigned long long>(at.id), timings[index].age, timings[index].life);
            if (at.position[0] != 0 || at.position[1] != 0 || at.position[2] != 0)
                all.add("(%.9g,%.9g,%.9g)", static_cast<double>(at.position[0]), static_cast<double>(at.position[1]),
                    static_cast<double>(at.position[2]));
        }
        // The first one in words, all of them as a hash.
        trace.add("  particles %zu:%s all %016llx", written, all.text.substr(0, all.text.find(' ', 1)).c_str(),
            static_cast<unsigned long long>(hash(all.text)));
        trace.add("\n");
    }
}

// Every node of a scope's program that has a value (the root's, or an instance's).
void values(Trace& trace, SpawnableHost& host, const SpawnableScope& scope, const std::vector<std::uint8_t>& bytecode)
{
    if (bytecode.empty()) return;
    // The NODE block of a program: a header of 8 bytes (tag, size), then one id of 16 bytes per node.
    const auto first = runtime_test_fixture::blockPayloadOffset(bytecode, "NODE");
    auto size = std::uint32_t{};
    std::memcpy(&size, bytecode.data() + first - sizeof(size), sizeof(size));
    trace.add("  values");
    for (auto offset = std::size_t{}; offset + 16 <= size; offset += 16) {
        const auto* node = bytecode.data() + first + offset;
        double value[4]{};
        auto width = std::uint8_t{};
        const auto result = scope.kind == SpawnableScopeKind::Effect ? host.rootValue(node, value, width)
            : host.childValue(scope.containerId, scope.instanceId, node, value, width);
        if (result != Result::Ok) continue;
        trace.add(" %s=%.17g", name(node).c_str(), value[0]);
        for (auto lane = 1u; lane < width && lane < 4; ++lane) trace.add(",%.17g", value[lane]);
    }
    trace.add("\n");
}

// Everything a game or an engine can see of the root and of each instance after an operation.
struct Player final {
    SpawnableHost& host;
    const SpawnablePackage& data; // the host drops the programs it has loaded
    Trace trace{};
    std::vector<Live> live{};
    double time = 0;

    auto container(const std::uint8_t* id) const -> const SpawnablePackageTemplate*
    {
        for (const auto& item : data.templates)
            if (std::memcmp(item.containerId.data(), id, 16) == 0) return &item;
        return nullptr;
    }
    void state(const char* operation, Result result)
    {
        const auto finish = host.finishState();
        auto end = 0.0;
        const auto endResult = host.scopeEmissionEnd({}, end);
        trace.add("%s =%u finished %d stopped %d active %zu ending %d%d %.17g %.17g emits until %u %.17g\n", operation,
            static_cast<unsigned>(result), host.rootFinished(), host.stopped(), host.activeCount(), finish.active,
            finish.requested, finish.time, finish.progress, static_cast<unsigned>(endResult), end);
        auto event = SpawnableHostEvent{};
        while (host.popEvent(event)) {
            trace.add("  event %u %s/%llu at %.17g seed %llu signal %s parent %llu\n", static_cast<unsigned>(event.kind),
                name(event.containerId).c_str(), static_cast<unsigned long long>(event.instanceId), event.time,
                static_cast<unsigned long long>(event.seed), name(event.signalNodeId).c_str(),
                static_cast<unsigned long long>(event.parentInstanceId));
            if (event.kind == SpawnableHostEventKind::Spawn) {
                auto item = Live{{SpawnableScopeKind::Instance, {}, event.instanceId}, event.seed};
                std::copy_n(event.containerId, 16, item.scope.containerId);
                live.push_back(item);
            }
        }
        auto io = NamedIoEvent{};
        while (host.popGameIoEvent(io))
            trace.add("  game %u kind %u %.17g\n", io.portIndex, static_cast<unsigned>(io.kind), io.values[0]);
        values(trace, host, {}, data.parentBytecode);
        particles(trace, host, {}, data.cpuPrograms);
        auto kept = std::vector<Live>{};
        for (const auto& item : live) {
            const auto status = host.scopeEmissionEnd(item.scope, end);
            if (status == Result::InvalidHandle) continue; // gone
            trace.add("  instance %s/%llu emits until %u %.17g\n", name(item.scope.containerId).c_str(),
                static_cast<unsigned long long>(item.scope.instanceId), static_cast<unsigned>(status), end);
            if (const auto* group = container(item.scope.containerId)) {
                values(trace, host, item.scope, group->bytecode);
                particles(trace, host, item.scope, group->cpuPrograms);
            }
            kept.push_back(item);
        }
        live = std::move(kept);
    }
    void advance(double delta)
    {
        time += delta;
        char title[64];
        std::snprintf(title, sizeof(title), "advance %.17g", time);
        state(title, host.advance(time, delta));
    }
    void run(double until, double delta) { while (time < until - 1e-9) advance(delta); }
    void finish(double seconds) { state("finish", host.finish(seconds)); }
    void stop() { state("stop", host.stop()); }
    void force(std::size_t index = SIZE_MAX)
    {
        if (index != SIZE_MAX && index >= live.size()) return;
        state("force", host.forceTerminate(index == SIZE_MAX ? SpawnableScope{} : live[index].scope));
    }
    void signal(const Id& node) { state("signal", host.dispatchSignal(node.data())); }
    void end(std::size_t index, const Id& node)
    {
        if (index < live.size()) state("end request", host.notifyEndRequest(live[index].scope, node.data()));
    }
};

// ---- the packages ----

struct Constant final { std::uint8_t node; double value; };
struct Signal final { std::uint8_t node; Id type; };

// A scope's program: its constants and Signals, and four values every scope reads: the effect time (90), the instance's
// real age (91), Time Since Finish (92) and the Progress of Finish (93).
auto program(const std::vector<Constant>& constants, const std::vector<Signal>& signals) -> std::vector<std::uint8_t>
{
    constexpr auto kLbTime = Id{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28, 0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe6};
    constexpr auto kLbRealAge = Id{0xc9, 0x82, 0xe1, 0xbe, 0x8f, 0x78, 0x4d, 0x28, 0x9a, 0x65, 0x4f, 0x4a, 0xa4, 0x52, 0x49, 0xe9};
    constexpr auto kLbFinishTime = Id{0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0, 0x54};
    constexpr auto kLbFinishProgress = Id{0x4a, 0x94, 0xe8, 0x82, 0x39, 0xe8, 0x4e, 0xfb, 0x92, 0xc7, 0x18, 0, 0, 0, 0, 0x55};
    const auto values = std::array<Id, 4>{kLbTime, kLbRealAge, kLbFinishTime, kLbFinishProgress};
    auto bytes = binary(constants.size() + signals.size() + values.size());
    auto index = std::size_t{};
    for (const auto& item : constants) constant(bytes, index++, id(item.node), item.value);
    for (const auto& item : signals) signal(bytes, index++, id(item.node), item.type);
    for (auto value = std::size_t{}; value < values.size(); ++value, ++index) {
        const auto offset = 16 + index * 256;
        const auto node = id(static_cast<std::uint8_t>(90 + value));
        std::copy(node.begin(), node.end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset));
        bytes[offset + 16] = 40;
        bytes[offset + 17] = 1;
        std::copy(values[value].begin(), values[value].end(), bytes.begin() + static_cast<std::ptrdiff_t>(offset + 24));
        write32(bytes, offset + 40, 1);
        for (auto input = 0u; input < 4; ++input) write32(bytes, offset + 48 + input * 8, UINT32_MAX);
    }
    return runtime_test_fixture::promoteSimpleProgram(bytes);
}
auto particlesOf(std::uint32_t burst, double rate) -> std::vector<std::uint8_t>
{
    auto bytes = cpuParticlePayload();
    constexpr auto kLbCapacityOffset = std::size_t{24}, kLbRateOffset = std::size_t{36}, kLbBurstOffset = std::size_t{44};
    write32(bytes, kLbCapacityOffset, kLbSmallCapacity);
    write32(bytes, kLbBurstOffset, burst);
    std::memcpy(bytes.data() + kLbRateOffset, &rate, sizeof(rate));
    return bytes;
}
auto child(std::uint8_t container, std::uint8_t type, double life) -> SpawnablePackageTemplate
{
    auto stage = package().templates[0];
    stage.containerId = id(container);
    stage.signalTypeId = id(type);
    stage.bytecode = program({{1, life}}, {{2, kLbSignalPassthroughTypeId}});
    return stage;
}
// On Start spawns a child of 2 s (42).
auto single(bool delayedRoute = false) -> SpawnablePackage
{
    constexpr auto kLbDelay = 0.75;
    auto data = package(delayedRoute, kLbDelay);
    data.parentBytecode = program(delayedRoute ? std::vector<Constant>{{5, kLbDelay}} : std::vector<Constant>{}, {{42, id(77)}});
    data.templates[0] = child(42, 77, 2);
    return data;
}
// Particles in both scopes; the child answers Owner Destroy with a Signal, and On Destroy spawns another child.
auto listening(bool delayedRoute = false) -> SpawnablePackage
{
    auto data = single(delayedRoute);
    data.templates[0].lifecycle->ownerDestroyNodeId = id(2);
    data.templates[0].cpuPrograms = particlesOf(1, 5);
    data.cpuPrograms = particlesOf(2, 4);
    data.onDestroyNodeId = id(42);
    return data;
}
// A launch of 2 s whose Destroy starts a second stage of 1 s; ends by itself.
auto launch() -> SpawnablePackage
{
    auto data = single();
    data.autoDestroyWhenIdle = true;
    data.templates[0].cpuPrograms = particlesOf(1, 5);
    data.templates.push_back(child(43, 78, 1));
    data.parentBytecode = program({}, {{42, id(77)}, {43, id(78)}});
    auto route = SpawnablePackageDestroyRoute{};
    route.sourceContainerId = id(42);
    route.targetContainerId = id(43);
    data.destroyRoutes.push_back(route);
    return data;
}
// A group in a group: the outer one lives 2 s, its On Start spawns an inner one of 5 s (Owner Destroy: its Signal).
auto nested() -> SpawnablePackage
{
    auto data = listening();
    data.templates[0].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}, {50, id(79)}});
    data.templates[0].lifecycle->onStartNodeId = id(50);
    auto inner = child(50, 79, 5);
    inner.parentContainerId = id(42);
    inner.lifecycle->ownerDestroyNodeId = id(2);
    inner.cpuPrograms = particlesOf(1, 3);
    data.templates.push_back(std::move(inner));
    return data;
}
// GPU particles the CPU only knows a bound of, ending by itself or not.
auto gpu(bool automatic) -> SpawnablePackage
{
    auto data = single();
    data.autoDestroyWhenIdle = automatic;
    data.rootGpuLifetime = 2.5;
    data.rootGpuFinishLifetime = 1.25;
    data.rootGpu = data.rootGpuLifetimeKnown = data.rootGpuFinishLifetimeKnown = true;
    return data;
}
// An Effect node: an instance without a Life Time that ends once nothing in it is left.
auto effectNode() -> SpawnablePackage
{
    auto data = nested();
    data.templates[0].lifecycle->lifeNodeId.reset();
    data.templates[0].endWhenIdle = true;
    data.templates[0].cpuPrograms.clear();
    data.autoDestroyWhenIdle = true;
    data.onDestroyNodeId.reset();
    data.cpuPrograms.clear();
    return data;
}

struct Named final { const char* name; std::function<SpawnablePackage()> make; };
struct Script final { const char* name; std::function<void(Player&)> play; bool fixedStep = false; };

auto packages() -> std::vector<Named>
{
    return {{"listening", [] { return listening(); }}, {"delayed", [] { return listening(true); }}, {"launch", launch},
        {"nested", nested}, {"gpu", [] { return gpu(false); }}, {"gpu-automatic", [] { return gpu(true); }},
        {"effect-node", effectNode}};
}
auto scripts() -> std::vector<Script>
{
    const auto spawn = id(42), answer = id(2);
    return {
        {"play", [](Player& at) { at.run(4, 0.5); }, true},
        {"long-frame", [](Player& at) { at.advance(6); at.advance(1); }, true},
        {"finish", [](Player& at) { at.run(0.5, 0.25); at.finish(kLbFinishWithoutTime); at.run(7, 0.5); }},
        {"finish-now", [](Player& at) { at.run(0.5, 0.25); at.finish(0); at.finish(0); at.advance(0.25); }},
        {"finish-time", [](Player& at) { at.run(0.5, 0.25); at.finish(1); at.run(1.25, 0.25); at.finish(50); at.advance(3); at.advance(1); }, true},
        {"finish-stop", [](Player& at) { at.run(0.5, 0.25); at.finish(2); at.advance(0.25); at.stop(); at.advance(0.25); }},
        {"stop", [](Player& at) { at.run(0.5, 0.25); at.stop(); at.stop(); at.finish(1); at.advance(0.25); }},
        {"force", [](Player& at) { at.run(0.5, 0.25); at.force(); at.force(); at.finish(1); at.advance(0.25); }},
        {"force-instance", [](Player& at) { at.run(0.5, 0.25); at.force(0); at.run(2, 0.5); }},
        {"force-ending", [](Player& at) { at.run(0.5, 0.25); at.finish(2); at.force(); at.advance(1); }},
        {"signals", [spawn, answer](Player& at) {
            at.signal(spawn); // before the start
            at.run(0.5, 0.25); at.signal(spawn); at.end(0, answer);
            at.run(2, 0.5); at.signal(spawn); at.run(6, 0.5); at.signal(spawn);
        }},
        // Signals in the step the end is in, and in the step the instance's Life Time is over.
        {"signals-ending", [spawn, answer](Player& at) {
            at.run(0.5, 0.25); at.finish(1.5); at.signal(spawn); at.end(0, answer);
            at.run(1.75, 0.25); at.signal(spawn); at.end(0, answer); at.advance(0.25); at.signal(spawn); at.end(0, answer);
            at.advance(0.25);
        }, true},
        {"time-scale", [](Player& at) {
            at.run(0.5, 0.25); at.state("scale", at.host.setTimeScale(0.5)); at.finish(1); at.advance(1);
            at.state("scale", at.host.setTimeScale(0)); at.advance(10); at.state("scale", at.host.setTimeScale(1)); at.run(14, 0.5);
        }},
    };
}

// ---- comparing ----

auto options(const Threads& threads) -> SpawnableHostOptions
{
    auto out = SpawnableHostOptions{};
    out.threads = threads;
    out.cpuParticlesPerLane = 1; // these systems are small; let them use the lanes
    out.instanceGroupParticlesPerTask = 1;
    return out;
}
auto play(SpawnableHost& host, const SpawnablePackage& data, const Script& script) -> std::string
{
    LIBERAFX_CHECK(host.setSeed(7) == Result::Ok);
    auto player = Player{host, data};
    script.play(player);
    return std::move(player.trace.text);
}
auto record(const SpawnablePackage& data, const Script& script, const Threads& threads) -> std::string
{
    auto host = std::unique_ptr<SpawnableHost>{};
    LIBERAFX_CHECK(SpawnableHost::create(data, options(threads), host) == Result::Ok);
    return play(*host, data, script);
}
// The second life of a pooled host starts from nothing the first one left.
auto recordAgain(const SpawnablePackage& data, const Script& script) -> std::string
{
    auto settings = SpawnableHostPoolOptions{};
    settings.capacity = settings.maximumCapacity = 1;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    LIBERAFX_CHECK(SpawnableHostPool::create(data, settings, pool) == Result::Ok);
    auto text = std::string{};
    for (auto round = 0; round < 2; ++round) {
        auto lease = SpawnableHostLease{};
        auto* host = static_cast<SpawnableHost*>(nullptr);
        LIBERAFX_CHECK(pool->acquire(lease, host) == Result::Ok);
        text = play(*host, data, script);
        LIBERAFX_CHECK(pool->release(lease) == Result::Ok);
    }
    return text;
}

auto readText(const std::filesystem::path& path) -> std::string
{
    auto input = std::ifstream(path, std::ios::binary);
    auto text = std::string(std::istreambuf_iterator<char>(input), {});
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

void same(const std::string& expected, const std::string& actual, const std::string& what)
{
    if (expected == actual) return;
    const auto at = static_cast<std::size_t>(std::distance(expected.begin(),
        std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end()).first));
    const auto line = [at](const std::string& text) {
        const auto from = std::min(at, text.size());
        const auto start = from ? text.rfind('\n', from - 1) + 1 : 0; // npos + 1 is 0
        return text.substr(start, text.find('\n', from) - start);
    };
    std::fprintf(stderr, "%s differs.\n  expected: %s\n  actual:   %s\n", what.c_str(), line(expected).c_str(), line(actual).c_str());
    LIBERAFX_CHECK(expected == actual);
}

// Finish(seconds) whose time runs out while a group is over but its particles still live: in the step its Life Time
// ends, or later. The effect ends then (game-api.md §6.2): the groups leave as Stop, without a Destroy (natural), and
// On Destroy of the root still fires. It once left the host with Busy for good.
void timeRunsOutWhileGroupsDrain(const Threads& threads)
{
    struct Seen final { int stops = 0, destroys = 0, spawns = 0; double last = 0; };
    for (const auto isNested : {false, true})
        for (const auto rate : {0, 60})
            for (const auto end : {2.0, 2.5}) { // the group's Life Time is 2 s
                auto data = isNested ? nested() : listening();
                data.fixedStepRate = static_cast<std::uint16_t>(rate);
                data.fixedStepMaxSteps = rate ? kLbFixedStepMaxStepsLimit : 0;
                if (isNested) data.templates[1].bytecode = program({{1, 2}}, {{2, kLbSignalPassthroughTypeId}}); // both end at 2 s
                auto host = std::unique_ptr<SpawnableHost>{};
                LIBERAFX_CHECK(SpawnableHost::create(data, options(threads), host) == Result::Ok);
                auto seen = Seen{};
                const auto advance = [&](double time) {
                    LIBERAFX_CHECK(host->advance(time, time ? 0.25 : 0) == Result::Ok);
                    auto event = SpawnableHostEvent{};
                    while (host->popEvent(event)) {
                        seen.stops += event.kind == SpawnableHostEventKind::Stop;
                        seen.destroys += event.kind == SpawnableHostEventKind::Destroy;
                        seen.spawns += event.kind == SpawnableHostEventKind::Spawn;
                        seen.last = event.time;
                    }
                };
                for (auto time = 0.0; time <= 0.5; time += 0.25) advance(time);
                const auto groups = isNested ? 2 : 1;
                LIBERAFX_CHECK(seen.spawns == groups && host->finish(end - 0.5) == Result::Ok);
                for (auto time = 0.75; time < end; time += 0.25) advance(time);
                LIBERAFX_CHECK(!host->rootFinished() && seen.stops == 0);
                advance(end);
                LIBERAFX_CHECK(host->rootFinished() && host->activeCount() == 0 && host->finishState().progress == 1);
                // On Destroy started one more group (with its inner one), which the same step cut off as well.
                LIBERAFX_CHECK(seen.spawns == 2 * groups && seen.stops == seen.spawns && seen.destroys == 0 && seen.last == end);
                advance(end + 0.25);
                LIBERAFX_CHECK(seen.spawns == 2 * groups);
            }
}

void compare(bool write)
{
    auto two = test_threads::TestWorkerThreads(1), eight = test_threads::TestWorkerThreads(7);
    two.waitReady();
    eight.waitReady();
    for (const auto& threads : {Threads{}, two.threads(), eight.threads()}) timeRunsOutWhileGroupsDrain(threads);
    auto all = std::string{};
    for (const auto& [packageName, make] : packages())
        for (const auto rate : {0, 60})
            for (const auto& script : scripts()) {
                if (rate && !script.fixedStep) continue;
                auto data = make();
                data.fixedStepRate = static_cast<std::uint16_t>(rate);
                data.fixedStepMaxSteps = rate ? kLbFixedStepMaxStepsLimit : 0;
                const auto title = std::string(packageName) + (rate ? " fixed step " : " ") + script.name;
                const auto text = record(data, script, {});
                same(text, record(data, script, two.threads()), title + " with 2 lanes");
                same(text, record(data, script, eight.threads()), title + " with 8 lanes");
                same(text, recordAgain(data, script), title + " on a pooled host's second life");
                all += "# " + title + '\n' + text;
            }
    if (write) {
        std::ofstream(LIBERAFX_SCOPE_RECORD_EXPECTED, std::ios::binary) << all;
        return;
    }
    same(readText(LIBERAFX_SCOPE_RECORD_EXPECTED), all, "The recording");
}

// ---- two builds over converted packages ----

void survey(const std::filesystem::path& folder, const std::filesystem::path& out)
{
    auto eight = test_threads::TestWorkerThreads(7);
    eight.waitReady();
    auto files = std::vector<std::filesystem::path>{};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder))
        if (entry.path().extension() == ".lfxp") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    auto output = std::ofstream(out, std::ios::binary);
    auto nodeCount = std::size_t{};
    const auto* nodes = cpuEmitterNodes(nodeCount);
    for (const auto& file : files) {
        auto input = std::ifstream(file, std::ios::binary);
        const auto bytes = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
        auto data = SpawnablePackage{};
        const auto loaded = loadSpawnablePackage(bytes.data(), bytes.size(), data);
        const auto title = std::filesystem::relative(file, folder).generic_string();
        if (loaded != Result::Ok) { output << title << " not loaded\n"; continue; }
        for (const auto& script : scripts())
            for (const auto lanes : {1, 8}) {
                auto host = std::unique_ptr<SpawnableHost>{};
                const auto created = SpawnableHost::create(data, options(lanes == 1 ? Threads{} : eight.threads()), nodes, nodeCount, host);
                output << title << ' ' << script.name << ' ' << lanes << ' ';
                if (created != Result::Ok) { output << "not created " << static_cast<unsigned>(created) << '\n'; continue; }
                const auto text = play(*host, data, script);
                output << std::hex << hash(text) << std::dec << ' ' << text.size() << '\n';
            }
    }
}
} // namespace

auto main(int count, char** arguments) -> int
{
    const auto mode = count > 1 ? std::string(arguments[1]) : std::string{};
    if (mode == "--packages" && count == 4) survey(arguments[2], arguments[3]);
    else compare(mode == "--write");
    return EXIT_SUCCESS;
}
