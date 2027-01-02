// #369 R0 (docs/design/root-as-spawnable.md §6): locks what the root and its instances do over their lives. Every case
// plays a small package through one script and writes each event, value, particle and end with its time; the text must
// equal ScopeRecord.expected.txt, with 1, 2 and 8 lanes, and again on a host that a pool gives out a second time.
//   liberafx_scope_record_tests                     compares
//   liberafx_scope_record_tests --write             records again (only for a change of behaviour that is meant)
//   liberafx_scope_record_tests --packages <folder> <out>  one hash per package and script, to compare two builds
#include "../Package/ScopeLifePackages.h"
#include "../TestCheck.h"
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace liberafx;
using namespace scoped_package_fixture;
using namespace scope_life_packages;

constexpr auto kLbReadCapacity = std::size_t{256};

// ---- the record ----

struct Trace final {
    std::string text;
    template <typename... Args> void add(const char* format, Args... args)
    {
        char line[512];
        auto length = 0;
        if constexpr (sizeof...(args) == 0) length = std::snprintf(line, sizeof(line), "%s", format); // GCC refuses a format without values
        else length = std::snprintf(line, sizeof(line), format, args...);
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

struct Live final { SpawnableScope scope{}; std::uint64_t seed = 0; double start = 0; };

auto systemsOf(const std::vector<std::uint8_t>& programs) -> std::vector<Id>
{
    // Shared by the threads, not thread_local: GCC on Windows runs the destructor of a thread_local after its memory is gone.
    static auto mutex = std::mutex{};
    static auto known = std::pair<std::vector<std::uint8_t>, std::vector<Id>>{};
    const auto lock = std::lock_guard{mutex};
    if (programs == known.first) return known.second;
    auto nodeCount = std::size_t{};
    const auto* nodes = cpuEmitterNodes(nodeCount);
    auto world = std::unique_ptr<CpuParticleWorld>{};
    auto out = std::vector<Id>{};
    if (CpuParticleWorld::create(programs.data(), programs.size(), nodes, nodeCount, world, false) == Result::Ok) out.resize(world->systemCount());
    for (auto index = std::size_t{}; index < out.size(); ++index) LIBERAFX_CHECK(world->systemIdAt(index, out[index].data()) == Result::Ok);
    known = {programs, out};
    return out;
}

void particles(Trace& trace, SpawnableHost& host, const SpawnableScope& scope, const std::vector<std::uint8_t>& programs)
{
    auto snapshots = std::vector<CpuParticleSnapshot>(kLbReadCapacity);
    auto timings = std::vector<CpuParticleTiming>(kLbReadCapacity);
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
                auto item = Live{{SpawnableScopeKind::Instance, {}, event.instanceId}, event.seed, event.time};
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
            auto clock = ScopeClock{}, effect = ScopeClock{}; // #368, #562: what Time and the ages in the scope's Render Graphs read
            const auto aged = host.scopeClock(item.scope, clock);
            if (status == Result::InvalidHandle) {
                LIBERAFX_CHECK(aged == Result::InvalidHandle && clock.age == 0);
                continue; // gone
            }
            LIBERAFX_CHECK(aged == Result::Ok && host.scopeClock({}, effect) == Result::Ok &&
                std::abs(clock.age - std::max(0.0, effect.age - item.start)) < 1e-9 && clock.effectAge == effect.age &&
                clock.realEffectAge == effect.realAge && clock.realAge <= effect.realAge + 1e-9 && clock.frameDelta == effect.frameDelta &&
                clock.normalizedAge >= 0 && clock.normalizedAge <= 1);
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

// ---- the packages and scripts ----

struct Named final { const char* name; std::function<SpawnablePackage()> make; };
struct Script final { const char* name; std::function<void(Player&)> play; bool fixedStep = false; };

auto packages() -> std::vector<Named>
{
    return {{"listening", [] { return listening(); }}, {"delayed", [] { return listening(true); }}, {"launch", launch},
        {"nested", nested}, {"gpu", [] { return gpuParticles(false); }}, {"gpu-automatic", [] { return gpuParticles(true); }},
        {"effect-node", effectNode}, {"effect-node-gpu", effectNodeGpu}, {"effect-node-launch", effectNodeLaunch},
        {"group-on-destroy", groupOnDestroy}, {"effect-node-on-destroy", effectNodeOnDestroy}};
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
// Two effects of one plan at the same time, on two threads: they read the same programs (EffectPlan::particles), and each is as it is alone.
auto recordTogether(const SpawnablePackage& data, const Script& script, const CustomNodeDescriptor* nodes = nullptr, std::size_t nodeCount = 0)
    -> std::array<std::string, 2>
{
    const auto plan = std::make_shared<const host::EffectPlan>(data);
    auto hosts = std::array<std::unique_ptr<SpawnableHost>, 2>{};
    for (auto& host : hosts) LIBERAFX_CHECK(SpawnableHost::create(plan, options({}), nodes, nodeCount, host) == Result::Ok);
    auto texts = std::array<std::string, 2>{};
    const auto second = [&] { texts[1] = play(*hosts[1], data, script); };
    if (std::thread::hardware_concurrency() > 1) {
        auto other = std::thread(second);
        texts[0] = play(*hosts[0], data, script);
        other.join();
    }
    else { // the web build has no threads
        texts[0] = play(*hosts[0], data, script);
        second();
    }
    return texts;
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
                for (const auto& together : recordTogether(data, script)) same(text, together, title + " beside another effect of its plan");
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
                if (lanes == 1)
                    for (const auto& together : recordTogether(data, script, nodes, nodeCount)) same(text, together, title + ' ' + script.name + " beside another effect of its plan");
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
