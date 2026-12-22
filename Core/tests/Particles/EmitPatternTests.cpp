// #257 (docs/site/emit-without-new-effects.md): effects placed once and driven by signals or points, instead of one
// effect per shot. With the batch fixtures (ElementHits, BulletHell from the samples):
// - ElementHits: two HitFire firings in one frame start two Fire instances, each at its own position; the root waits
//   with nothing alive (End automatically when idle is off) and is not finished by idleness.
// - BulletHell: particle n follows the game's point n; particles past the point count have size 0.
// - Timings, milliseconds per frame (steady state after warm-up), printed for the docs: N idle launchers in one effect
//   world; one launcher taking K hits a frame (signal -> Spawnable instance); K hosts a frame from a prepared pool (one
//   effect per shot); one BulletHell effect following P game points.
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbSpawnableHostPool.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "../../Source/Host/LbPhaseTimers.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <malloc.h>
#endif

// Allocation count while enabled (the host-pool test pattern): a launcher's steady frames allocate nothing (#257).
namespace allocation_check {
std::atomic<bool> enabled{false};
std::atomic<std::size_t> count{0};
void note() noexcept { if (enabled.load(std::memory_order_relaxed)) count.fetch_add(1, std::memory_order_relaxed); }
} // namespace allocation_check
void* operator new(std::size_t bytes)
{
    allocation_check::note();
    if (auto* pointer = std::malloc(bytes ? bytes : 1)) return pointer;
    throw std::bad_alloc{};
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }
void* operator new(std::size_t bytes, std::align_val_t alignment)
{
    allocation_check::note();
#ifdef _WIN32
    auto* pointer = _aligned_malloc(bytes ? bytes : 1, static_cast<std::size_t>(alignment));
#else
    auto* pointer = static_cast<void*>(nullptr);
    if (posix_memalign(&pointer, static_cast<std::size_t>(alignment), bytes ? bytes : 1) != 0) pointer = nullptr;
#endif
    if (pointer) return pointer;
    throw std::bad_alloc{};
}
void* operator new[](std::size_t bytes, std::align_val_t alignment) { return ::operator new(bytes, alignment); }
void operator delete(void* pointer, std::align_val_t) noexcept
{
#ifdef _WIN32
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}
void operator delete[](void* pointer, std::align_val_t alignment) noexcept { ::operator delete(pointer, alignment); }
void operator delete(void* pointer, std::size_t, std::align_val_t alignment) noexcept { ::operator delete(pointer, alignment); }
void operator delete[](void* pointer, std::size_t, std::align_val_t alignment) noexcept { ::operator delete(pointer, alignment); }

namespace liberafx::emit_pattern_tests {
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
auto package(const std::string& path) -> SpawnablePackage
{
    const auto data = bytes(path);
    auto out = SpawnablePackage{};
    check(loadSpawnablePackage(data.data(), data.size(), out));
    return out;
}
auto host(const SpawnablePackage& package, std::size_t maxActive = 32, bool batching = true) -> std::unique_ptr<SpawnableHost>
{
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = maxActive;
    // A launcher firing 64 hits a frame starts and ends about 22 instances a template a frame (44 events), with the
    // signal events of the frame on top: 1024 leaves room for a frame's burst. Every queued event is budgeted from the
    // template's memory (4 MiB by default): 8192 took 1.3 MiB of it and left too few instance slots for 64 hits a frame
    // (22 a frame x 0.6 s = about 790 live instances a template, 3.8 KiB each).
    options.eventCapacity = 1024;
    options.cpuParticleBatching = batching;
    auto out = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(package, options, out));
    return out;
}

struct Hits final {
    SpawnablePackage package;
    Id group{}, sparks{};
};

// Two hits in one frame keep their own positions; nothing alive, the launcher still waits.
void elementHits(const Hits& hits)
{
    require(!hits.package.autoDestroyWhenIdle, "ElementHits must keep End automatically when idle off.");
    auto launcher = host(hits.package);
    check(launcher->advance(0, 0));
    const double first[3] = {5, 0, 0}, second[3] = {-5, 0, 2};
    check(launcher->fireGameSignal("HitFire", first, 3));
    check(launcher->fireGameSignal("HitFire", second, 3));
    check(launcher->advance(1.0 / 60, 1.0 / 60));
    auto instances = std::vector<GeneratorInstanceId>{};
    for (auto event = SpawnableHostEvent{}; launcher->popEvent(event);)
        if (event.kind == SpawnableHostEventKind::Spawn && std::equal(hits.group.begin(), hits.group.end(), event.containerId))
            instances.push_back(event.instanceId);
    require(instances.size() == 2, "Two HitFire firings did not start two Fire hit instances.");
    const double* expected[2] = {first, second};
    for (auto index = 0u; index < 2; ++index)
    {
        auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, instances[index]};
        std::copy(hits.group.begin(), hits.group.end(), scope.containerId);
        auto snapshots = std::vector<CpuParticleSnapshot>(64);
        auto timings = std::vector<CpuParticleTiming>(64);
        auto written = std::size_t{};
        check(launcher->cpuParticleRead(scope, hits.sparks.data(), 0, snapshots.data(), timings.data(), 64, written));
        require(written == 48, "A Fire hit did not burst its 48 sparks (" + std::to_string(written) + ").");
        double mean[3] = {};
        for (auto particle = std::size_t{}; particle < written; ++particle)
            for (auto axis = 0; axis < 3; ++axis) mean[axis] += snapshots[particle].position[axis] / written;
        for (auto axis = 0; axis < 3; ++axis)
            require(std::abs(mean[axis] - expected[index][axis]) < .25, "A hit's sparks are not at its own position.");
    }
    // Long after the sparks and instances ended, the launcher is still there and takes the next hit.
    for (auto frame = 2; frame <= 180; ++frame) check(launcher->advance(frame / 60.0, 1.0 / 60));
    require(!launcher->rootFinished(), "The launcher ended by itself with End automatically when idle off.");
    check(launcher->fireGameSignal("HitIce", first, 3));
    check(launcher->advance(181 / 60.0, 1.0 / 60));
    auto spawned = false;
    for (auto event = SpawnableHostEvent{}; launcher->popEvent(event);) spawned |= event.kind == SpawnableHostEventKind::Spawn;
    require(spawned, "The waiting launcher did not take a hit three seconds later.");
}

auto points(std::size_t count, double offset) -> std::vector<LiberaProceduralModelVertex>
{
    auto out = std::vector<LiberaProceduralModelVertex>(count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        out[index].position[0] = static_cast<float>(index) * .1f;
        out[index].position[1] = static_cast<float>(offset);
        out[index].normal[1] = 1;
        out[index].color[0] = out[index].color[1] = out[index].color[2] = out[index].color[3] = 1;
    }
    return out;
}

// Particle n (IDs start at 1) follows the game's point n − 1; the rest shrink to nothing.
// Point Set Count reads the published count in a particle stage too, batched and interpreted (#257).
void bulletHell(const SpawnablePackage& package, const Id& system, bool batching)
{
    auto effect = host(package, 32, batching);
    auto bullets = points(100, 0);
    check(effect->setPointSetPoints("Bullets", bullets.data(), static_cast<std::uint32_t>(bullets.size())));
    for (auto frame = 0; frame < 3; ++frame)
    {
        bullets = points(100, frame);
        check(effect->setPointSetPoints("Bullets", bullets.data(), static_cast<std::uint32_t>(bullets.size())));
        check(effect->advance(frame / 60.0, frame == 0 ? 0 : 1.0 / 60));
    }
    auto count = std::size_t{};
    check(effect->cpuParticleCount(system.data(), count));
    require(count == 2048, "BulletHell did not keep its 2048 particles (" + std::to_string(count) + ").");
    auto following = 0, hidden = 0;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        auto particle = CpuParticleSnapshot{};
        check(effect->cpuParticleAt(system.data(), index, particle));
        if (particle.id >= 1 && particle.id <= 100)
        {
            require(std::abs(particle.position[0] - (particle.id - 1) * .1f) < 1e-4f && std::abs(particle.position[1] - 2) < 1e-4f &&
                        particle.size[0] > 0,
                    "Particle " + std::to_string(particle.id) + " does not sit on its bullet: (" +
                        std::to_string(particle.position[0]) + ", " + std::to_string(particle.position[1]) + ", " +
                        std::to_string(particle.position[2]) + ") size " + std::to_string(particle.size[0]) + ".");
            ++following;
        }
        else
        {
            require(particle.size[0] == 0 && particle.size[1] == 0, "A particle past the bullet count is drawn.");
            ++hidden;
        }
    }
    require(following == 100 && hidden == 1948, "BulletHell's particles do not map one to one onto the bullets (" +
        std::to_string(following) + " following, " + std::to_string(hidden) + " hidden).");
}

constexpr auto kWarmupFrames = 30, kFrames = 150;
// #264: with LIBERAFX_PHASE_TIMERS (benchmarks only), the CPU particle phases of the timed frames, ms per frame.
void printPhases()
{
#if defined(LIBERAFX_PHASE_TIMERS)
    const auto& all = liberafx::phase_timers::totals();
    const auto callsPerFrame = [&](liberafx::phase_timers::Phase phase) {
        return double(all.calls[static_cast<std::size_t>(phase)]) / (kFrames - kWarmupFrames);
    };
    std::printf("  phases, ms per frame:");
    for (auto phase = std::size_t{}; phase < liberafx::phase_timers::kLbPhaseCount; ++phase)
        std::printf(" %s %.3f", liberafx::phase_timers::phaseName(phase), all.nanoseconds[phase] / 1e6 / (kFrames - kWarmupFrames));
    std::printf("\n  calls per frame: instance_evaluate %.1f evaluate_nodes %.1f instance_pump %.1f\n",
                callsPerFrame(liberafx::phase_timers::Phase::InstanceEvaluate),
                callsPerFrame(liberafx::phase_timers::Phase::EvaluateNodes),
                callsPerFrame(liberafx::phase_timers::Phase::InstancePump));
#endif
}
template <typename Frame> double millisecondsPerFrame(Frame frame)
{
    auto start = std::chrono::steady_clock::now();
    for (auto index = 0; index < kFrames; ++index)
    {
        if (index == kWarmupFrames)
        {
            start = std::chrono::steady_clock::now();
            liberafx::phase_timers::totals() = {}; // #264: a LIBERAFX_PHASE_TIMERS build prints where the timed frames went
        }
        frame(index);
    }
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / (kFrames - kWarmupFrames);
    printPhases();
    return ms;
}

auto world(std::size_t effects) -> std::unique_ptr<EffectWorld>
{
    auto options = EffectWorldOptions{};
    options.maximumEffects = effects;
    auto out = std::unique_ptr<EffectWorld>{};
    check(EffectWorld::create(options, out));
    return out;
}

const char* const kElements[] = {"HitFire", "HitIce", "HitThunder"};
double hitPosition(int frame, int shot, int axis) { return axis == 1 ? 0 : std::sin(frame * .37 + shot * 1.7 + axis) * 20; }

void timings(const Hits& hits, const SpawnablePackage& bullets)
{
    // Idle launchers: N placed effects, nothing fired, nothing alive.
    for (const auto count : {100u, 1000u})
    {
        auto hosts = std::vector<std::unique_ptr<SpawnableHost>>{};
        for (auto index = 0u; index < count; ++index) hosts.push_back(host(hits.package));
        auto effects = world(count);
        auto frames = std::vector<EffectFrame>(count);
        const auto ms = millisecondsPerFrame([&](int frame) {
            for (auto index = 0u; index < count; ++index) frames[index] = {hosts[index].get(), frame / 60.0, frame ? 1.0 / 60 : 0};
            check(effects->advance(frames.data(), frames.size(), 1.0 / 60));
        });
        std::printf("Idle launchers: %u effects, nothing alive: %.3f ms per frame (%.2f us per effect)\n", count, ms,
                    ms * 1000 / count);
    }
    for (const auto shots : {4, 8, 16, 64})
    {
        // One launcher, `shots` hits a frame: each a Spawnable instance of 48 sparks living 0.6 s.
        auto launcher = host(hits.package, 4096);
        auto effects = world(1);
        auto live = std::size_t{};
        check(launcher->advance(0, 0)); // started: frame n below runs at (n + 1) / 60
        auto fireSeconds = 0.0;
        const auto signal = millisecondsPerFrame([&](int frame) {
            const auto fireStart = std::chrono::steady_clock::now();
            for (auto shot = 0; shot < shots; ++shot)
            {
                const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
                check(launcher->fireGameSignal(kElements[shot % 3], at, 3));
            }
            if (frame >= kWarmupFrames)
                fireSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - fireStart).count();
            auto entry = EffectFrame{launcher.get(), (frame + 1) / 60.0, 1.0 / 60};
            check(effects->advance(&entry, 1, 1.0 / 60));
            check(entry.result);
            for (auto event = SpawnableHostEvent{}; launcher->popEvent(event);) {}
            live = launcher->activeCount();
        });
        // One effect a shot: `shots` prepared hosts a frame from a pool, each given back when its hit is over (its
        // only instance ended). The same package, so the two ways run the same sparks.
        const auto& perShot = hits.package;
        auto poolOptions = SpawnableHostPoolOptions{};
        poolOptions.capacity = static_cast<std::size_t>(shots) * 48;
        poolOptions.maximumCapacity = poolOptions.capacity;
        auto pool = std::unique_ptr<SpawnableHostPool>{};
        check(SpawnableHostPool::create(perShot, poolOptions, pool));
        struct Playing final {
            SpawnableHostLease lease;
            SpawnableHost* host;
        };
        auto playing = std::vector<Playing>{};
        auto many = world(poolOptions.capacity);
        auto frames = std::vector<EffectFrame>{};
        auto peak = std::size_t{};
        const auto perEffect = millisecondsPerFrame([&](int frame) {
            for (auto shot = 0; shot < shots; ++shot)
            {
                auto item = Playing{};
                check(pool->acquire(item.lease, item.host));
                const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
                check(item.host->advance(frame / 60.0, 0)); // starts a frame before the world step below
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
            peak = std::max(peak, playing.size());
        });
        std::printf("%d hits a frame: one launcher (signal -> instance, %zu instances live) %.3f ms per frame; "
                    "one pooled effect per hit (%zu effects live) %.3f ms per frame\n",
                    shots, live, signal, peak, perEffect);
        std::printf("  (of the launcher's %.3f ms, firing the signals: %.3f ms)\n", signal, fireSeconds * 1000 / (kFrames - kWarmupFrames));
    }
    // BulletHell: one effect following P game points a frame.
    for (const auto count : {256u, 2048u})
    {
        auto effect = host(bullets);
        auto effects = world(1);
        auto moving = points(count, 0);
        const auto ms = millisecondsPerFrame([&](int frame) {
            for (auto& point : moving) point.position[1] = static_cast<float>(frame) * .01f;
            check(effect->setPointSetPoints("Bullets", moving.data(), count));
            auto entry = EffectFrame{effect.get(), frame / 60.0, frame ? 1.0 / 60 : 0};
            check(effects->advance(&entry, 1, 1.0 / 60));
            check(entry.result);
        });
        std::printf("BulletHell: %u bullets from the game, one effect: %.3f ms per frame\n", count, ms);
    }
}

// The per-frame limit of valued firings comes from the options (the profile's signalValuesPerFrame); the firing past it
// is rejected, runs nothing and is counted, and the next advance accepts firings again.
void signalLimit(const Hits& hits)
{
    auto options = SpawnableHostOptions{};
    options.maxActivePerTemplate = 64;
    options.valuedSignalFiringsPerFrame = 4;
    auto launcher = std::unique_ptr<SpawnableHost>{};
    check(SpawnableHost::create(hits.package, options, launcher));
    check(launcher->advance(0, 0));
    const double at[3] = {1, 0, 0};
    for (auto index = 0; index < 4; ++index) check(launcher->fireGameSignal("HitFire", at, 3));
    require(launcher->fireGameSignal("HitFire", at, 3) == Result::QueueRejected, "The fifth firing past a limit of 4 ran.");
    auto statistics = EffectStatistics{};
    check(launcher->statistics(statistics));
    require(statistics.counters[static_cast<std::size_t>(StatisticsCounter::SignalValueRejects)] == 1,
        "The rejected firing is not counted.");
    auto counters = decltype(EffectStatistics::counters){};
    check(launcher->counters(counters));
    require(counters == statistics.counters, "counters() differs from statistics().counters."); // #257 engines' per-frame read
    require(launcher->valuedSignalFiringsPerFrame() == 4, "The limit in use is not the options' 4."); // #263
    check(launcher->setValuedSignalFiringsPerFrame(8));
    require(launcher->valuedSignalFiringsPerFrame() == 8, "The limit in use is not the raised 8.");
    for (auto index = 0; index < 4; ++index) check(launcher->fireGameSignal("HitFire", at, 3));
    require(launcher->fireGameSignal("HitFire", at, 3) == Result::QueueRejected, "A raised limit of 8 took a ninth firing.");
    require(launcher->setValuedSignalFiringsPerFrame(0) == Result::InvalidArgument, "A limit of 0 was accepted.");
    check(launcher->advance(1.0 / 60, 1.0 / 60));
    check(launcher->fireGameSignal("HitFire", at, 3));
    options.valuedSignalFiringsPerFrame = 0;
    auto invalid = std::unique_ptr<SpawnableHost>{};
    require(SpawnableHost::create(hits.package, options, invalid) == Result::InvalidArgument, "A host took a limit of 0.");
}
// #271: the editor's cost timing. Off (the default) it counts nothing. On, over a launcher that fires hits every frame
// (direct advances, then effect-world advances): every advance is counted, the particles and the children have time,
// and the three sections never exceed the total. Turning it on again starts from zero; off gives zeros.
void costTiming(const Hits& hits)
{
    auto launcher = host(hits.package);
    const double at[3] = {1, 0, 0};
    const auto fire = [&](int frame) {
        check(launcher->fireGameSignal(kElements[frame % 3], at, 3));
    };
    check(launcher->advance(0, 0));
    for (auto frame = 1; frame <= 10; ++frame) { fire(frame); check(launcher->advance(frame / 60.0, 1.0 / 60)); }
    require(launcher->costTiming().frames == 0 && launcher->costTiming().totalNs == 0, "Cost timing counted while off.");
    require(launcher->costTimingSink() == nullptr, "Cost timing has a sink while off.");
    launcher->setCostTiming(true);
    for (auto frame = 11; frame <= 40; ++frame) { fire(frame); check(launcher->advance(frame / 60.0, 1.0 / 60)); }
    auto effects = world(1);
    for (auto frame = 41; frame <= 70; ++frame)
    {
        fire(frame);
        auto entry = EffectFrame{launcher.get(), frame / 60.0, 1.0 / 60};
        check(effects->advance(&entry, 1, 1.0 / 60));
        check(entry.result);
    }
    const auto timing = launcher->costTiming();
    require(timing.frames == 60, "Cost timing did not count 60 advances (" + std::to_string(timing.frames) + ").");
    require(timing.particlesNs > 0, "Cost timing gave the hits' sparks no particle time.");
    require(timing.childrenNs > 0, "Cost timing gave the hit instances no children time.");
    require(timing.particlesNs + timing.childrenNs + timing.fieldTopologyNs <= timing.totalNs,
        "The cost sections exceed the total.");
    launcher->setCostTiming(true);
    require(launcher->costTiming().frames == 0, "Turning cost timing on again did not start from zero.");
    launcher->setCostTiming(false);
    fire(71);
    check(launcher->advance(71 / 60.0, 1.0 / 60));
    require(launcher->costTiming().frames == 0, "Cost timing counted after it was turned off.");
}
// #257: a launcher keeps the CPU particle worlds of ended hits for the next ones, and skips captures that did not
// change. 8 Fire hits a frame for 2.5 s (each lives 0.6 s, so worlds are reused many times): every live hit's sparks
// match, bit for bit, a host that makes every world anew. Afterwards the steady frames (firing included) allocate
// nothing, and neither do idle frames.
void recycledWorlds(const Hits& hits)
{
    auto make = [&](bool recycle) {
        auto options = SpawnableHostOptions{};
        options.maxActivePerTemplate = 512;
        options.eventCapacity = 8192;
        options.recycleInstanceWorlds = recycle;
        auto out = std::unique_ptr<SpawnableHost>{};
        check(SpawnableHost::create(hits.package, options, out));
        check(out->advance(0, 0));
        return out;
    };
    auto hosts = std::array<std::unique_ptr<SpawnableHost>, 2>{make(true), make(false)};
    auto live = std::array<std::vector<GeneratorInstanceId>, 2>{};
    auto snapshots = std::array<std::vector<CpuParticleSnapshot>, 2>{std::vector<CpuParticleSnapshot>(64),
                                                                     std::vector<CpuParticleSnapshot>(64)};
    auto timings = std::vector<CpuParticleTiming>(64);
    auto compared = std::size_t{};
    const auto frameOf = [&](int frame, bool compare) {
        for (auto which = 0; which < 2; ++which)
        {
            for (auto shot = 0; shot < 8; ++shot)
            {
                const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
                check(hosts[which]->fireGameSignal("HitFire", at, 3));
            }
            check(hosts[which]->advance((frame + 1) / 60.0, 1.0 / 60));
            for (auto event = SpawnableHostEvent{}; hosts[which]->popEvent(event);)
            {
                if (!std::equal(hits.group.begin(), hits.group.end(), event.containerId)) continue;
                auto& ids = live[which];
                if (event.kind == SpawnableHostEventKind::Spawn) ids.push_back(event.instanceId);
                else if (event.kind == SpawnableHostEventKind::Stop)
                    ids.erase(std::remove(ids.begin(), ids.end(), event.instanceId), ids.end());
            }
        }
        if (!compare) return;
        require(live[0] == live[1], "The two launchers' live hits differ at frame " + std::to_string(frame) + ".");
        for (const auto id : live[0])
        {
            std::size_t written[2] = {};
            for (auto which = 0; which < 2; ++which)
            {
                auto scope = SpawnableScope{SpawnableScopeKind::Instance, {}, id};
                std::copy(hits.group.begin(), hits.group.end(), scope.containerId);
                check(hosts[which]->cpuParticleRead(scope, hits.sparks.data(), 0, snapshots[which].data(), timings.data(),
                                                    snapshots[which].size(), written[which]));
            }
            require(written[0] == written[1] &&
                        std::memcmp(snapshots[0].data(), snapshots[1].data(), written[0] * sizeof(CpuParticleSnapshot)) == 0,
                    "A hit in a reused world differs from one in a new world (frame " + std::to_string(frame) + ", instance " +
                        std::to_string(id) + ").");
            compared += written[0];
        }
    };
    for (auto frame = 0; frame < 150; ++frame) frameOf(frame, true);
    require(compared > 100000, "Too few sparks were compared (" + std::to_string(compared) + ").");
    // Steady state: the recycling launcher only, firing and idle.
    allocation_check::count = 0;
    allocation_check::enabled = true;
    for (auto frame = 150; frame < 210; ++frame)
    {
        for (auto shot = 0; shot < 8; ++shot)
        {
            const double at[3] = {hitPosition(frame, shot, 0), 0, hitPosition(frame, shot, 2)};
            check(hosts[0]->fireGameSignal("HitFire", at, 3));
        }
        check(hosts[0]->advance((frame + 1) / 60.0, 1.0 / 60));
        for (auto event = SpawnableHostEvent{}; hosts[0]->popEvent(event);) {}
    }
    const auto firing = allocation_check::count.exchange(0);
    for (auto frame = 210; frame < 300; ++frame)
    {
        check(hosts[0]->advance((frame + 1) / 60.0, 1.0 / 60));
        for (auto event = SpawnableHostEvent{}; hosts[0]->popEvent(event);) {}
    }
    allocation_check::enabled = false;
    const auto idle = allocation_check::count.exchange(0);
    require(firing == 0 && idle == 0, "A launcher's steady frames allocated (" + std::to_string(firing) + " while firing, " +
                                          std::to_string(idle) + " idle).");
}

} // namespace liberafx::emit_pattern_tests

int main(int argc, char** argv)
{
    using namespace liberafx;
    using namespace liberafx::emit_pattern_tests;
    try
    {
        require(argc >= 2, "Usage: liberafx_emit_pattern_tests <fixtures>/batch [--timings]");
        const auto root = std::string(argv[1]);
        auto hits = Hits{package(root + "/ElementHits.lfxp")};
        const auto ids = bytes(root + "/ElementHits.ids");
        require(ids.size() == 32, "ElementHits.ids must hold two ids.");
        std::copy_n(ids.begin(), 16, hits.group.begin());
        std::copy_n(ids.begin() + 16, 16, hits.sparks.begin());
        const auto bullets = package(root + "/BulletHell.lfxp");
        auto system = Id{};
        const auto bulletId = bytes(root + "/BulletHell.id");
        require(bulletId.size() == 16, "BulletHell.id must hold one id.");
        std::copy_n(bulletId.begin(), 16, system.begin());
        elementHits(hits);
        signalLimit(hits);
        recycledWorlds(hits);
        costTiming(hits);
        bulletHell(bullets, system, true);
        bulletHell(bullets, system, false);
        if (argc >= 3 && std::string(argv[2]) == "--timings") timings(hits, bullets);
        std::cout << "Emit pattern checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
