// #264 (docs/design/cpu-particle-speed.md, "Instance groups"): the CPU particle worlds of one Spawnable template's
// instances advance together, after the template's instances are evaluated, on the game's threads when they have enough
// particles. With the batch fixture ElementHits (a launcher whose HitFire / HitIce / HitThunder signals start
// 48-spark instances):
// - Bit identity: launchers with groups off (the reference), on with one thread, on with 2 and 8 lanes, fire the same
//   hits; every frame every live instance's particles (position, color, size, age, life) and the host's event stream
//   match the reference. Instances end mid-frame (their life), and every 23 frames one is force-terminated between
//   advances. Again with a fixed step (#147), and with the host's time scale changing every frame.
// - Statistics: the group path and its reason (threads, oneThread, small, disabled).
// - With --timings: milliseconds per frame for 1 / 4 / 16 / 64 hits a frame (groups off, on with one thread, on with
//   8 lanes), and the same hits as pooled effects or four launchers at one speed and at mixed speeds (0.25 to 2x).
#include "../TestThreads.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Host/LbStatistics.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace liberafx::instance_group_tests {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
void checkAt(Result value, int line)
{
    if (value != Result::Ok)
        throw std::runtime_error("Unexpected status " + std::to_string(static_cast<int>(value)) + " at line " +
                                 std::to_string(line));
}
#define check(value) checkAt((value), __LINE__)

using Id = std::array<std::uint8_t, 16>;
auto bytes(const std::string& path) -> std::vector<std::uint8_t>
{
    auto stream = std::ifstream(path, std::ios::binary);
    require(stream.good(), "Missing fixture " + path);
    return {std::istreambuf_iterator<char>(stream), {}};
}

struct Hits final {
    SpawnablePackage package;
    Id group{}, sparks{};
};

const char* const kElements[] = {"HitFire", "HitIce", "HitThunder"};
double hitPosition(int frame, int shot, int axis) { return axis == 1 ? 0 : std::sin(frame * .37 + shot * 1.7 + axis) * 20; }

struct Variant final {
    const char* name;
    bool groups;
    Threads threads;
    bool batching = true;
};

auto launcher(const SpawnablePackage& package, const Variant& variant) -> std::unique_ptr<SpawnableHost>
{
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = 4096;
    options.eventCapacity = 8192;
    options.instanceGroups = variant.groups;
    options.threads = variant.threads;
    options.cpuParticleBatching = variant.batching;
    options.instanceGroupParticlesPerTask = 32; // tests: threads from the second instance on
    auto out = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(package, options, out));
    // The frames compare the simulation: read the last fixed step, not the drawing between the previous and the
    // last one (#250 render interpolation, on by default), so the digest stays comparable across builds.
    check(out->setRenderInterpolation(false));
    return out;
}

// What one frame of a launcher left: its events, then every live hit's sparks in id order.
struct Frame final {
    std::vector<std::uint8_t> bytes;
    std::size_t particles = 0;
};

auto record(SpawnableHost& host, const Hits& hits, std::vector<GeneratorInstanceId>& live) -> Frame
{
    auto out = Frame{};
    const auto put = [&](const void* data, std::size_t size) {
        const auto* first = static_cast<const std::uint8_t*>(data);
        out.bytes.insert(out.bytes.end(), first, first + size);
    };
    for (auto event = SpawnableHostEvent{}; host.popEvent(event);)
    {
        put(&event.kind, sizeof(event.kind));
        put(&event.instanceId, sizeof(event.instanceId));
        put(&event.time, sizeof(event.time));
        if (!std::equal(hits.group.begin(), hits.group.end(), event.containerId)) continue;
        if (event.kind == SpawnableHostEventKind::Spawn) live.push_back(event.instanceId);
        else if (event.kind == SpawnableHostEventKind::Stop || event.kind == SpawnableHostEventKind::ForceTerminated)
            live.erase(std::remove(live.begin(), live.end(), event.instanceId), live.end());
    }
    auto snapshots = std::vector<CpuParticleSnapshot>(64);
    auto timings = std::vector<CpuParticleTiming>(64);
    for (const auto id : live)
    {
        auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, id};
        std::copy(hits.group.begin(), hits.group.end(), scope.containerId);
        auto written = std::size_t{};
        check(host.cpuParticleRead(scope, hits.sparks.data(), 0, snapshots.data(), timings.data(), snapshots.size(), written));
        put(&id, sizeof(id));
        put(snapshots.data(), written * sizeof(CpuParticleSnapshot));
        put(timings.data(), written * sizeof(CpuParticleTiming));
        out.particles += written;
    }
    return out;
}

// The same hits in every variant; frames compared with the first variant's.
void identity(const Hits& hits, const SpawnablePackage& package, const char* label, bool scaleEachFrame)
{
    auto spawn2 = test_threads::SpawnParallelFor{};
    spawn2.lanes = 2;
    auto workers7 = test_threads::TestWorkerThreads{7};
    auto workers15 = test_threads::TestWorkerThreads{15};
    const Variant variants[] = {
        {"groups off", false, {}},
        {"groups on, one thread", true, {}},
        {"groups on, 2 lanes", true, spawn2.threads()},
        {"groups on, 8 lanes", true, workers7.threads()},
        {"groups on, 16 lanes", true, workers15.threads()},
        {"interpreter", true, {}, false}, // #384: no working columns that the hits share
    };
    constexpr auto kCount = sizeof(variants) / sizeof(variants[0]);
    auto hosts = std::array<std::unique_ptr<SpawnableHost>, kCount>{};
    auto live = std::array<std::vector<GeneratorInstanceId>, kCount>{};
    for (auto which = std::size_t{}; which < kCount; ++which)
    {
        hosts[which] = launcher(package, variants[which]);
        check(hosts[which]->advance(0, 0));
    }
    auto compared = std::size_t{};
    // #276: a digest of every frame, so two builds (before and after a host change) can be compared bit for bit.
    auto digest = UINT64_C(14695981039346656037);
    for (auto frame = 0; frame < 120; ++frame)
    {
        auto reference = Frame{};
        for (auto which = std::size_t{}; which < kCount; ++which)
        {
            auto& host = *hosts[which];
            if (frame % 23 == 22 && !live[which].empty())
            {
                // An instance ended by the game between two advances.
                auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, live[which][live[which].size() / 2]};
                std::copy(hits.group.begin(), hits.group.end(), scope.containerId);
                check(host.forceTerminate(scope));
            }
            if (scaleEachFrame) check(host.setTimeScale(0.25 + 1.75 * (0.5 + 0.5 * std::sin(frame * 0.9))));
            for (auto shot = 0; shot < 12; ++shot)
            {
                const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
                check(host.fireGameSignal(kElements[(shot + frame) % 3], at, 3));
            }
            check(host.advance((frame + 1) / 60.0, 1.0 / 60));
            auto now = record(host, hits, live[which]);
            if (which == 0)
            {
                reference = std::move(now);
                compared += reference.particles;
                for (const auto byte : reference.bytes) digest = (digest ^ byte) * UINT64_C(1099511628211);
                continue;
            }
            require(now.bytes == reference.bytes, std::string(label) + ": " + variants[which].name +
                                                      " differs from groups off at frame " + std::to_string(frame) + ".");
        }
    }
    require(compared > 50000, std::string(label) + ": too few sparks were compared (" + std::to_string(compared) + ").");
    // Statistics: the path and reason of the last frame.
    const CpuGroupFallback expected[] = {CpuGroupFallback::Disabled, CpuGroupFallback::OneThread, CpuGroupFallback::None,
                                         CpuGroupFallback::None, CpuGroupFallback::None, CpuGroupFallback::OneThread};
    static_assert(sizeof(expected) / sizeof(expected[0]) == kCount);
    for (auto which = std::size_t{}; which < kCount; ++which)
    {
        auto statistics = EffectStatistics{};
        check(hosts[which]->statistics(statistics));
        const auto& path = statistics.instanceGroups;
        require(path.fallback == expected[which],
                std::string(label) + ": " + variants[which].name + " reports " + cpuGroupFallbackName(path.fallback) +
                    ", not " + cpuGroupFallbackName(expected[which]) + ".");
        if (which == 0) continue;
        require(path.worlds >= 2 && path.groups > 0, std::string(label) + ": " + variants[which].name + " ran no group.");
        require(variants[which].threads.parallel() ? path.lanes >= 2 && path.serialGroups < path.groups : path.lanes == 1 && path.serialGroups == path.groups,
                std::string(label) + ": " + variants[which].name + " reports " + std::to_string(path.lanes) + " lanes.");
    }
    std::cout << label << ": " << compared << " sparks matched in every variant (digest " << std::hex << digest
              << std::dec << ").\n";
}

// Few particles: a group of two hits stays on one thread and says why.
void small(const Hits& hits)
{
    auto workers = test_threads::TestWorkerThreads{3};
    auto options = SpawnableHostOptions{};
    options.threads = workers.threads();
    auto host = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(hits.package, options, host));
    check(host->advance(0, 0));
    for (auto shot = 0; shot < 2; ++shot)
    {
        const double at[3] = {hitPosition(0, shot, 0), 0, hitPosition(0, shot, 2)};
        check(host->fireGameSignal("HitFire", at, 3));
    }
    check(host->advance(1.0 / 60, 1.0 / 60));
    check(host->advance(2.0 / 60, 1.0 / 60));
    auto statistics = EffectStatistics{};
    check(host->statistics(statistics));
    require(statistics.instanceGroups.fallback == CpuGroupFallback::Small && statistics.instanceGroups.worlds == 2,
            std::string("Two hits did not report a small group: ") + cpuGroupFallbackName(statistics.instanceGroups.fallback));
}

// #281: a template keeps where its live inputs come from. Every live hit still has the root's values of the frame while they
// change, also in a second host of a changed package (as Live edit makes one) beside the first. A game's override of the
// same input stays until a value of the root changes, as before.
void liveInputs(const Hits& hits)
{
    auto package = hits.package;
    const auto group = [&](SpawnablePackage& from) -> std::vector<SpawnablePackageCapture>& {
        for (auto& item : from.templates)
            if (item.containerId == hits.group && item.liveInputs && item.liveInputs->size() > 2) return *item.liveInputs;
        throw std::runtime_error("ElementHits has no live inputs.");
    };
    // The first input follows the position of the last hit, which every Signal changes.
    auto count = std::size_t{};
    require(!package.templates.empty() && package.templates.front().capturedInputs, "ElementHits captures nothing.");
    const auto probe = [&](const Id& node) {
        auto host = std::unique_ptr<SpawnableHost>{};
        check(SpawnableHost::create(hits.package, {}, host));
        check(host->advance(0, 0));
        const double at[3] = {5, 0, 6};
        check(host->fireGameSignal("HitFire", at, 3));
        double value[4]{};
        auto width = std::uint8_t{};
        return host->rootValue(node.data(), value, width) == Result::Ok && width == 3 && value[0] == 5 && value[2] == 6;
    };
    for (const auto& item : package.templates)
        for (const auto* inputs : {&item.capturedInputs, &item.liveInputs})
            for (const auto& input : inputs->value_or(std::vector<SpawnablePackageCapture>{}))
                if (count == 0 && probe(input.sourceNodeId))
                {
                    group(package).front().sourceNodeId = input.sourceNodeId;
                    group(package).front().sourceComponent = 0;
                    ++count;
                }
    require(count == 1, "ElementHits has no Signal with a position.");
    group(package).front().width = 3;
    auto changed = package; // other places and other lanes
    group(changed).erase(group(changed).begin() + 1);
    std::swap(group(changed).front(), group(changed).back());
    auto wide = package;
    group(wide).front().width = 4;

    const SpawnablePackage* const packages[] = {&package, &changed};
    auto hosts = std::array<std::unique_ptr<SpawnableHost>, 2>{};
    auto live = std::array<std::vector<GeneratorInstanceId>, 2>{};
    for (auto which = 0u; which < 2; ++which) check(SpawnableHost::create(*packages[which], {}, hosts[which]));
    const auto held = group(package)[2].targetNodeId; // the input that both have and the game overrides
    auto compared = std::size_t{}, moves = std::size_t{};
    auto last = 0.0;
    for (auto frame = 0; frame < 14; ++frame)
        for (auto which = std::size_t{}; which < hosts.size(); ++which)
        {
            auto& host = *hosts[which];
            const auto still = frame == 8 || frame == 9;
            const double at[3] = {hitPosition(frame, 0, 0), 0, hitPosition(frame, 0, 2)};
            if (frame > 0 && !still) check(host.fireGameSignal("HitFire", at, 3));
            if (frame == 8) check(host.setNodeParameter(hits.group.data(), held.data(), 0, 0, false, 0, 77));
            check(host.advance(frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
            for (auto event = SpawnableHostEvent{}; host.popEvent(event);)
                if (event.kind == SpawnableHostEventKind::Spawn && std::equal(hits.group.begin(), hits.group.end(), event.containerId))
                    live[which].push_back(event.instanceId);
            for (const auto id : live[which])
                for (const auto& input : *std::find_if(packages[which]->templates.begin(), packages[which]->templates.end(),
                                                      [&](const auto& item) { return item.containerId == hits.group; })->liveInputs)
                {
                    double expected[4]{}, actual[4]{};
                    auto width = std::uint8_t{}, actualWidth = std::uint8_t{};
                    check(host.rootValue(input.sourceNodeId.data(), expected, width));
                    check(host.childValue(hits.group.data(), id, input.targetNodeId.data(), actual, actualWidth));
                    if (still && input.targetNodeId == held) expected[0] = 77;
                    require(std::equal(actual, actual + input.width, expected),
                            "A hit does not have the root's value in frame " + std::to_string(frame) + ": " +
                                std::to_string(actual[0]) + " for " + std::to_string(expected[0]) + ".");
                    if (input.width == 3 && which == 0 && id == live[0].front())
                    {
                        if (actual[0] != last) ++moves;
                        last = actual[0];
                    }
                    ++compared;
                }
        }
    require(live[0].size() == 11 && live[1].size() == 11 && compared > 400 && moves == 11,
            "The live inputs were not compared while the root changed: " + std::to_string(live[0].size()) + " hits, " +
                std::to_string(moves) + " moves.");

    // An input wider than its source is refused when the first hit starts.
    auto refused = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(wide, {}, refused));
    check(refused->advance(0, 0));
    const double at[3] = {1, 0, 1};
    require(refused->fireGameSignal("HitFire", at, 3) == Result::InvalidBinary, "A live input wider than its source was not refused.");
}

constexpr auto kWarmupFrames = 30, kFrames = 150;
template <typename Step>
auto millisecondsPerFrame(Step step) -> double
{
    auto start = std::chrono::steady_clock::now();
    for (auto index = 0; index < kFrames; ++index)
    {
        if (index == kWarmupFrames) start = std::chrono::steady_clock::now();
        step(index);
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
           (kFrames - kWarmupFrames);
}

auto world(std::size_t effects, Threads threads) -> std::unique_ptr<EffectWorld>
{
    auto options = EffectWorldOptions{};
    options.maximumEffects = effects;
    options.threads = threads;
    auto out = std::unique_ptr<EffectWorld>{};
    check(EffectWorld::create(options, out));
    return out;
}

// Live CPU particles after the last measured frame (statistics of every host), so runs whose particles live longer
// (slower time scales) can be compared per particle.
std::uint64_t gLive = 0;
auto liveParticles(SpawnableHost& host) -> std::uint64_t
{
    auto statistics = EffectStatistics{};
    check(host.statistics(statistics));
    return statistics.cpuParticles;
}

// Mixed: `kinds` speeds spread evenly from 0.25x to 2x.
double speed(std::size_t index, bool mixed, std::size_t kinds = 8)
{
    return mixed ? 0.25 + 1.75 * static_cast<double>(index % kinds) / static_cast<double>(kinds - 1) : 1.0;
}

// `launchers` launchers in one effect world sharing `shots` hits a frame.
auto launchers(const Hits& hits, int shots, std::size_t count, bool groups, bool mixed, Threads threads,
               std::uint32_t perTask = SpawnableHostOptions{}.instanceGroupParticlesPerTask) -> double
{
    auto hosts = std::vector<std::unique_ptr<SpawnableHost>>{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto options = SpawnableHostOptions{};
        options.maxActivePerTemplate = 4096;
        options.eventCapacity = 8192;
        options.instanceGroups = groups;
        options.instanceGroupParticlesPerTask = perTask;
        options.memoryBudgetBytesPerTemplate = std::size_t{64} << 20; // a 0.25x launcher keeps four times the hits
        hosts.push_back({});
        check(SpawnableHost::create(hits.package, options, hosts.back()));
        check(hosts.back()->setTimeScale(speed(index, mixed, std::max<std::size_t>(2, count))));
        check(hosts.back()->advance(0, 0));
    }
    auto effects = world(count, threads);
    auto frames = std::vector<EffectFrame>(count);
    const auto ms = millisecondsPerFrame([&](int frame) {
        for (auto shot = 0; shot < shots; ++shot)
        {
            const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
            const auto fired = hosts[static_cast<std::size_t>(shot) % count]->fireGameSignal(kElements[shot % 3], at, 3);
            if (fired != Result::Ok)
                throw std::runtime_error("Launcher " + std::to_string(shot % count) + " refused hit " + std::to_string(shot) +
                                         " at frame " + std::to_string(frame) + " with status " +
                                         std::to_string(static_cast<int>(fired)) + ".");
        }
        for (auto index = std::size_t{}; index < count; ++index) frames[index] = {hosts[index].get(), (frame + 1) / 60.0, 1.0 / 60};
        check(effects->advance(frames.data(), frames.size(), 1.0 / 60));
        for (const auto& entry : frames) check(entry.result);
        for (auto& host : hosts)
            for (auto event = SpawnableHostEvent{}; host->popEvent(event);) {}
    });
    gLive = 0;
    for (auto& host : hosts) gLive += liveParticles(*host);
    return ms;
}

// One pooled effect per hit, in one effect world.
auto pooled(const Hits& hits, int shots, bool mixed, Threads threads) -> double
{
    auto poolOptions = SpawnableHostPoolOptions{};
    poolOptions.capacity = std::max<std::size_t>(256, static_cast<std::size_t>(shots) * (mixed ? 200 : 60));
    poolOptions.maximumCapacity = poolOptions.capacity;
    auto pool = std::unique_ptr<SpawnableHostPool>{};
    check(SpawnableHostPool::create(hits.package, poolOptions, pool));
    struct Playing final {
        SpawnableHostLease lease;
        SpawnableHost* host;
    };
    auto playing = std::vector<Playing>{};
    auto many = world(poolOptions.capacity, threads);
    auto frames = std::vector<EffectFrame>{};
    auto started = std::size_t{};
    const auto ms = millisecondsPerFrame([&](int frame) {
        for (auto shot = 0; shot < shots; ++shot)
        {
            auto item = Playing{};
            check(pool->acquire(item.lease, item.host));
            check(item.host->setTimeScale(speed(started++, mixed)));
            const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
            check(item.host->advance(frame / 60.0, 0));
            check(item.host->fireGameSignal(kElements[shot % 3], at, 3));
            playing.push_back(item);
        }
        frames.clear();
        for (const auto& item : playing) frames.push_back({item.host, (frame + 1) / 60.0, 1.0 / 60});
        check(many->advance(frames.data(), frames.size(), 1.0 / 60));
        for (auto index = playing.size(); index-- > 0;)
        {
            for (auto event = SpawnableHostEvent{}; playing[index].host->popEvent(event);) {}
            if (playing[index].host->activeCount() != 0) continue;
            check(pool->release(playing[index].lease));
            playing.erase(playing.begin() + static_cast<std::ptrdiff_t>(index));
        }
    });
    gLive = 0;
    for (const auto& item : playing) gLive += liveParticles(*item.host);
    return ms;
}

void timings(const Hits& hits, int only)
{
    auto workers = test_threads::TestWorkerThreads{7};
    const auto eight = workers.threads();
    for (const auto shots : {1, 4, 16, 64})
    {
        if (only && shots != only) continue;
        const auto off = launchers(hits, shots, 1, false, false, {});
        const auto oneThread = launchers(hits, shots, 1, true, false, {});
        const auto offEight = launchers(hits, shots, 1, false, false, eight);
        const auto onEight = launchers(hits, shots, 1, true, false, eight);
        const auto onEight512 = launchers(hits, shots, 1, true, false, eight, 512);
        std::printf("%d hits a frame, one launcher: groups off %.3f, on %.3f ms per frame (one thread); "
                    "8 lanes: off %.3f, on %.3f (%.3f with 512 sparks a task)\n", shots, off, oneThread, offEight, onEight,
                    onEight512);
        const auto per10k = [](double ms) { return gLive ? ms * 10000 / static_cast<double>(gLive) : 0.0; };
        const auto fourSame = launchers(hits, shots, 4, true, false, eight);
        const auto fourSameLive = gLive;
        const auto fourSameUnit = per10k(fourSame);
        const auto fourMixed = launchers(hits, shots, 4, true, true, eight);
        const auto fourMixedLive = gLive;
        const auto fourMixedUnit = per10k(fourMixed);
        const auto pooledSame = pooled(hits, shots, false, eight);
        const auto pooledSameLive = gLive;
        const auto pooledSameUnit = per10k(pooledSame);
        const auto pooledMixed = pooled(hits, shots, true, eight);
        std::printf("  8 lanes, one speed / mixed 0.25-2x: four launchers %.3f (%llu sparks, %.3f per 10k) / %.3f (%llu, %.3f); "
                    "one pooled effect per hit %.3f (%llu, %.3f) / %.3f (%llu, %.3f) ms per frame\n",
                    fourSame, static_cast<unsigned long long>(fourSameLive), fourSameUnit, fourMixed,
                    static_cast<unsigned long long>(fourMixedLive), fourMixedUnit, pooledSame,
                    static_cast<unsigned long long>(pooledSameLive), pooledSameUnit, pooledMixed,
                    static_cast<unsigned long long>(gLive), per10k(pooledMixed));
    }
}
} // namespace liberafx::instance_group_tests

int main(int argc, char** argv)
{
    using namespace liberafx;
    using namespace liberafx::instance_group_tests;
    try
    {
        require(argc >= 2, "Usage: liberafx_instance_group_tests <fixtures>/batch [--timings]");
        const auto root = std::string(argv[1]);
        const auto data = bytes(root + "/ElementHits.lfxp");
        auto hits = Hits{};
        check(loadSpawnablePackage(data.data(), data.size(), hits.package));
        const auto ids = bytes(root + "/ElementHits.ids");
        require(ids.size() == 32, "ElementHits.ids must hold two ids.");
        std::copy_n(ids.begin(), 16, hits.group.begin());
        std::copy_n(ids.begin() + 16, 16, hits.sparks.begin());
        if (argc >= 3 && std::string(argv[2]) == "--timings")
        {
            timings(hits, argc >= 4 ? std::atoi(argv[3]) : 0);
            return 0;
        }
        identity(hits, hits.package, "Launcher", false);
        auto fixed = hits.package;
        fixed.fixedStepRate = 30;
        fixed.fixedStepMaxSteps = 4;
        identity(hits, fixed, "Launcher, fixed step 30 Hz", false);
        identity(hits, hits.package, "Launcher, time scale changing every frame", true);
        small(hits);
        liveInputs(hits);
        std::cout << "Instance group checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
