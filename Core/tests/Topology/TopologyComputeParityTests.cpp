// #88 Topology backend parity (docs/design/topology-backend.md): a CPU particle topology built by the gpu-topology
// kernels (ComputeOnly) gives the same strips as the CPU rules (Parent). Every rule runs two handles on the same
// particles over many updates (moves, births, deaths, time going back); one through libera_ribbon_topology_update,
// one through libera_ribbon_topology_compute_prepare -> the emulated kernels -> _complete. Then the fallbacks.
#include "TopologyComputeEmulator.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool condition, const std::string& message)
{
    if (condition) return;
    if (++failures <= 30) std::fprintf(stderr, "FAIL: %s\n", message.c_str());
}

// A small deterministic generator (no std distributions: same numbers on every platform).
struct Random {
    std::uint64_t state;
    double next()
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state >> 11) / static_cast<double>(1ull << 53);
    }
};

struct Particle {
    LiberaCpuParticleSnapshot snapshot{};
    double velocity[3]{};
    int dies = 0;
};

// A system: some particles at the start, a few born and some dying every step.
struct System {
    Random random;
    std::vector<Particle> live;
    std::uint64_t nextId = 1;
    double spread;
    explicit System(std::uint64_t seed, double spread = 4) : random{seed}, spread(spread) {}
    void spawn(int step)
    {
        auto p = Particle{};
        p.snapshot.id = nextId;
        nextId += 1 + static_cast<std::uint64_t>(random.next() * 3); // ids increase with gaps
        for (auto axis = 0; axis < 3; ++axis)
        {
            p.snapshot.position[axis] = (random.next() - 0.5) * spread;
            p.velocity[axis] = (random.next() - 0.5) * 2;
        }
        for (auto c = 0; c < 4; ++c) p.snapshot.color[c] = 0.1 + random.next() * 0.9;
        p.snapshot.size[0] = p.snapshot.size[1] = 0.05 + random.next() * 0.2;
        p.dies = step + 5 + static_cast<int>(random.next() * 40);
        live.push_back(p);
    }
    void step(int step, double dt, int births)
    {
        for (auto& p : live)
            for (auto axis = 0; axis < 3; ++axis) p.snapshot.position[axis] += p.velocity[axis] * dt;
        live.erase(std::remove_if(live.begin(), live.end(), [step](const Particle& p) { return p.dies <= step; }), live.end());
        for (auto b = 0; b < births; ++b) spawn(step);
    }
    // Any order: the engines read pool order, not spawn order.
    auto snapshots() -> std::vector<LiberaCpuParticleSnapshot>
    {
        auto out = std::vector<LiberaCpuParticleSnapshot>{};
        for (const auto& p : live) out.push_back(p.snapshot);
        for (auto index = out.size(); index > 1; --index)
            std::swap(out[index - 1], out[static_cast<std::size_t>(random.next() * static_cast<double>(index))]);
        return out;
    }
};

struct Strips {
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t* starts = nullptr;
    std::uint32_t pointCount = 0, stripCount = 0;
};

auto strips(LiberaRibbonTopologyHandle topology) -> Strips
{
    auto s = Strips{};
    if (libera_ribbon_topology_strips(topology, &s.points, &s.pointCount, &s.starts, &s.stripCount) != LIBERA_OK) std::abort();
    return s;
}

auto close(float a, float b, float tolerance) -> bool
{
    return std::fabs(a - b) <= tolerance * std::max(1.0f, std::max(std::fabs(a), std::fabs(b)));
}

// Compares the strips of both handles: same starts, same points (float positions exact up to rounding of sums).
auto same(const std::string& name, int step, LiberaRibbonTopologyHandle cpu, LiberaRibbonTopologyHandle gpu,
    float tolerance) -> bool
{
    const auto a = strips(cpu), b = strips(gpu);
    const auto where = name + " step " + std::to_string(step);
    if (a.stripCount != b.stripCount || a.pointCount != b.pointCount)
    {
        check(false, where + ": " + std::to_string(a.stripCount) + "/" + std::to_string(a.pointCount) + " CPU strips/points, " +
            std::to_string(b.stripCount) + "/" + std::to_string(b.pointCount) + " compute");
        return false;
    }
    for (auto s = 0u; s < a.stripCount; ++s)
        if (a.starts[s] != b.starts[s]) { check(false, where + ": strip " + std::to_string(s) + " starts differ"); return false; }
    for (auto i = 0u; i < a.pointCount; ++i)
    {
        const auto& p = a.points[i];
        const auto& q = b.points[i];
        const float pv[8] = {p.x, p.y, p.z, p.width, p.r, p.g, p.b, p.a};
        const float qv[8] = {q.x, q.y, q.z, q.width, q.r, q.g, q.b, q.a};
        for (auto lane = 0; lane < 8; ++lane)
            if (!close(pv[lane], qv[lane], tolerance))
            {
                check(false, where + ": point " + std::to_string(i) + " lane " + std::to_string(lane) + " CPU " +
                    std::to_string(pv[lane]) + " compute " + std::to_string(qv[lane]));
                return false;
            }
    }
    return true;
}

auto computeUpdate(LiberaRibbonTopologyHandle topology, TopologyComputeEmulator& emulator, double time,
    const std::vector<LiberaCpuParticleSnapshot>& particles, std::uint32_t& fallback) -> LiberaResult
{
    const LiberaTopologyComputeFrame* frame = nullptr;
    auto result = libera_ribbon_topology_compute_prepare(topology, time, particles.data(),
        static_cast<std::uint32_t>(particles.size()), &frame, &fallback);
    if (result != LIBERA_OK) return result;
    if (!frame) return libera_ribbon_topology_update(topology, time, particles.data(), static_cast<std::uint32_t>(particles.size()));
    auto readback = LiberaTopologyComputeReadback{};
    if (frame->dispatchCount)
    {
        result = emulator.execute(*frame, readback);
        if (result != LIBERA_OK) return result;
    }
    return libera_ribbon_topology_compute_complete(topology, &readback);
}

auto baseDesc(std::uint32_t rule) -> LiberaRibbonTopologyDesc
{
    auto d = LiberaRibbonTopologyDesc{};
    d.rule = rule;
    d.maxParticles = 400;
    d.tailWidth = 1;
    d.tailAlpha = 1;
    d.subdivisions = 1;
    return d;
}

struct Case {
    std::string name;
    LiberaRibbonTopologyDesc desc;
    int steps = 90, births = 3, initial = 40;
    double spread = 4;
    float tolerance = 1e-6f;
    bool backInTime = false;
    bool sameTimeTwice = false;
    bool worldUv = false; // #149: also compare the Tile (World) U of the generated vertices
};

// #149: both handles' ribbons under Tile (World) carry the same U (the compute path's origin comes back as the first
// point's U, in float).
auto sameWorldU(const std::string& where, LiberaRibbonTopologyHandle cpu, LiberaRibbonTopologyHandle gpu) -> bool
{
    auto options = LiberaRibbonOptions{};
    options.upZ = 1;
    options.uvMode = LIBERA_RIBBON_UV_TILE_WORLD;
    options.repeatLength = 0.7f;
    const float tint[4] = {1, 1, 1, 1};
    auto ca = LiberaRibbonCounts{}, cb = LiberaRibbonCounts{};
    libera_ribbon_topology_generate(cpu, &options, 0, 1, tint, nullptr, 0, nullptr, 0, &ca);
    libera_ribbon_topology_generate(gpu, &options, 0, 1, tint, nullptr, 0, nullptr, 0, &cb);
    if (ca.vertices != cb.vertices) { check(false, where + ": world U vertex counts differ"); return false; }
    auto va = std::vector<LiberaSpriteVertex>(ca.vertices), vb = std::vector<LiberaSpriteVertex>(cb.vertices);
    auto ia = std::vector<std::uint32_t>(ca.indices), ib = std::vector<std::uint32_t>(cb.indices);
    if (ca.vertices && (libera_ribbon_topology_generate(cpu, &options, 0, 1, tint, va.data(), ca.vertices, ia.data(),
            ca.indices, &ca) != LIBERA_OK || libera_ribbon_topology_generate(gpu, &options, 0, 1, tint, vb.data(),
            cb.vertices, ib.data(), cb.indices, &cb) != LIBERA_OK))
    {
        check(false, where + ": world U generate");
        return false;
    }
    for (auto i = 0u; i < ca.vertices; ++i)
        if (std::fabs(va[i].u - vb[i].u) > 1e-3f)
        {
            check(false, where + ": vertex " + std::to_string(i) + " world U CPU " + std::to_string(va[i].u) + " compute " +
                std::to_string(vb[i].u));
            return false;
        }
    return true;
}

void run(const Case& c, bool reverse, bool torn = false)
{
    auto* cpu = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    auto* gpu = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    if (libera_ribbon_topology_create(&c.desc, &cpu) != LIBERA_OK || libera_ribbon_topology_create(&c.desc, &gpu) != LIBERA_OK)
    {
        check(false, c.name + ": create");
        return;
    }
    auto emulator = TopologyComputeEmulator{};
    emulator.reverse = reverse;
    emulator.poison = true;
    auto system = System{0x88 + c.name.size() * 131, c.spread};
    for (auto i = 0; i < c.initial; ++i) system.spawn(0);
    auto time = 0.0;
    const auto dt = 1.0 / 60.0;
    auto computed = 0;
    for (auto step = 0; step < c.steps; ++step)
    {
        system.step(step, dt, c.births);
        time += dt;
        if (c.backInTime && step == c.steps / 2) time = 0.25;
        const auto particles = system.snapshots();
        const auto count = static_cast<std::uint32_t>(particles.size());
        if (torn) // #193: every third particle's link to one of the two born after it is broken
        {
            auto pairs = std::vector<std::uint64_t>{};
            for (const auto& p : particles)
                if (p.id % 3 == 0) pairs.insert(pairs.end(), {p.id + 1 + p.id % 2, p.id});
            for (auto* topology : {cpu, gpu})
                check(libera_ribbon_topology_set_broken_links(topology, pairs.data(), static_cast<std::uint32_t>(pairs.size() / 2)) == LIBERA_OK, c.name + ": broken links");
        }
        if (c.desc.joinGroup != 0) // #524: three groups by the id, 0 with both signs
        {
            auto groups = std::vector<float>{};
            for (const auto& p : particles) groups.push_back(p.id % 3 ? 0.25f * static_cast<float>(p.id % 3) : p.id % 2 ? -0.0f : 0.0f);
            for (auto* topology : {cpu, gpu})
                check(libera_ribbon_topology_set_groups(topology, groups.data(), count) == LIBERA_OK, c.name + ": groups");
        }
        for (auto again = 0; again < (c.sameTimeTwice && step % 7 == 3 ? 2 : 1); ++again)
        {
            auto fallback = std::uint32_t{};
            const auto a = libera_ribbon_topology_update(cpu, time, particles.data(), count);
            const auto b = computeUpdate(gpu, emulator, time, particles, fallback);
            check(a == LIBERA_OK && b == LIBERA_OK, c.name + ": update result " + std::to_string(a) + "/" + std::to_string(b));
            check(fallback == LIBERA_TOPOLOGY_FALLBACK_NONE, c.name + ": unexpected fallback " + std::to_string(fallback));
            // #301: every built point is finite and no width is negative, whatever the memory held before.
            for (auto p = std::size_t{0}; p + 11 < emulator.points.size(); p += 12)
                for (auto lane = std::size_t{0}; lane < 9; ++lane)
                    check(std::isfinite(emulator.points[p + lane]) && emulator.points[p + 3] >= 0,
                        c.name + " step " + std::to_string(step) + ": built point " + std::to_string(p / 12) + " lane " +
                        std::to_string(lane) + " is " + std::to_string(emulator.points[p + lane]));
            if (!same(c.name + (reverse ? " (reverse)" : ""), step, cpu, gpu, c.tolerance)) step = c.steps;
            else if (c.worldUv && !sameWorldU(c.name + " step " + std::to_string(step), cpu, gpu)) step = c.steps;
        }
        computed = emulator.frames;
    }
    check(computed > 0, c.name + ": the kernels never ran");
    if (c.desc.maxLength > 0 && c.desc.subdivisions == 1)
    {
        // #149: no strip is longer than Max Length, and the cut was reached (strips at the length).
        const auto s = strips(cpu);
        auto longest = 0.0;
        for (auto strip = 0u; strip < s.stripCount; ++strip)
        {
            const auto end = strip + 1 < s.stripCount ? s.starts[strip + 1] : s.pointCount;
            auto length = 0.0;
            for (auto i = s.starts[strip] + 1; i < end; ++i)
            {
                const auto& a = s.points[i - 1];
                const auto& b = s.points[i];
                length += std::sqrt(double(a.x - b.x) * (a.x - b.x) + double(a.y - b.y) * (a.y - b.y) + double(a.z - b.z) * (a.z - b.z));
            }
            longest = std::max(longest, length);
        }
        check(longest <= c.desc.maxLength * 1.0001 && longest >= c.desc.maxLength * 0.999,
            c.name + ": longest strip " + std::to_string(longest) + " for Max Length " + std::to_string(c.desc.maxLength));
    }
    libera_ribbon_topology_destroy(cpu);
    libera_ribbon_topology_destroy(gpu);
}

auto cases() -> std::vector<Case>
{
    auto out = std::vector<Case>{};
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_CHAIN);
        out.push_back({"chain", d});
        d.maxSegment = 1.2f;
        d.subdivisions = 3;
        d.tailWidth = 0.2f;
        d.tailAlpha = 0.5f;
        out.push_back({"chain max segment + style", d});
        d = baseDesc(LIBERA_RIBBON_TOPOLOGY_CHAIN);
        d.filterLength = 0.9f;
        out.push_back({"chain filter", d});
        d = baseDesc(LIBERA_RIBBON_TOPOLOGY_CHAIN);
        d.maxParticles = 6000;
        auto big = Case{"chain over 4096 points", d, 4, 0, 5000};
        out.push_back(big);
    }
    out.push_back({"sequential", baseDesc(LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL), 90, 3, 40, 4, 1e-6f});
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_RADIAL);
        d.centerX = 0.5f; d.centerY = -1; d.centerZ = 2;
        d.tailWidth = 0;
        out.push_back({"radial", d});
    }
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_TRAIL);
        d.trailPoints = 12;
        d.maxAge = 0.3;
        out.push_back({"trail", d});
        d.minDistance = 0.04f;
        d.subdivisions = 2;
        d.tailAlpha = 0;
        auto c = Case{"trail min distance, same time twice", d};
        c.sameTimeTwice = true;
        out.push_back(c);
        d = baseDesc(LIBERA_RIBBON_TOPOLOGY_TRAIL);
        d.trailPoints = 40;
        d.maxAge = 0.5;
        auto back = Case{"trail back in time", d, 120, 4, 30};
        back.backInTime = true;
        back.worldUv = true;
        out.push_back(back);
        // #149 Max Length (interpolated tail cut) with Max Age, Min Distance and smoothing; Tile (World) U.
        d = baseDesc(LIBERA_RIBBON_TOPOLOGY_TRAIL);
        d.trailPoints = 24;
        d.maxAge = 0.6;
        d.maxLength = 0.35f;
        auto length = Case{"trail max length", d, 120, 3, 30, 4, 1e-5f};
        length.worldUv = true;
        out.push_back(length);
        d.minDistance = 0.03f;
        d.subdivisions = 3;
        d.tailWidth = 0.1f;
        length = Case{"trail max length, min distance, same time twice", d, 120, 3, 30, 4, 1e-5f};
        length.worldUv = true;
        length.sameTimeTwice = true;
        out.push_back(length);
    }
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL);
        d.radius = 1.1f;
        d.maxNeighbors = 4;
        out.push_back({"spatial", d, 40});
        d.maxNeighbors = 64;
        d.filterLength = 0.8f;
        out.push_back({"spatial 64 + filter", d, 20});
    }
    // #524: Min Distance and Join Group, alone and together, for each rule that looks for neighbours.
    for (const auto rule : {LIBERA_RIBBON_TOPOLOGY_SPATIAL, LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH, LIBERA_RIBBON_TOPOLOGY_PROPAGATION})
        for (const auto join : {LIBERA_RIBBON_JOIN_ALL, LIBERA_RIBBON_JOIN_OTHER_GROUP, LIBERA_RIBBON_JOIN_SAME_GROUP})
            for (const auto nearest : {0.0f, 0.5f})
            {
                if (join == LIBERA_RIBBON_JOIN_ALL && nearest == 0) continue; // the cases above and below
                auto d = baseDesc(rule);
                d.radius = 1.3f;
                d.maxNeighbors = 3;
                d.minDistance = nearest;
                d.joinGroup = join;
                if (rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION)
                {
                    d.passes = 2;
                    d.blendWeight = 0.5f;
                    d.includeSelf = 1;
                }
                out.push_back({"rule " + std::to_string(rule) + " join " + std::to_string(join) + " from " + std::to_string(nearest), d, 30, 3, 40, 4, 1e-5f});
            }
    for (auto metric = 0u; metric < 2; ++metric)
        for (auto falloff = 0u; falloff < 3; ++falloff)
        {
            auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH);
            d.radius = 1.0f;
            d.maxNeighbors = 6;
            d.metric = metric;
            d.falloff = falloff;
            d.maxDistance = falloff == 2 ? 3.5f : 0.0f;
            out.push_back({"shortest path m" + std::to_string(metric) + " f" + std::to_string(falloff), d, 25, 3, 60, 4, 2e-5f});
        }
    for (auto aggregate = 0u; aggregate < 4; ++aggregate)
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_PROPAGATION);
        d.radius = 1.0f;
        d.maxNeighbors = 5;
        d.aggregate = aggregate;
        d.passes = 1 + aggregate;
        d.blendWeight = 0.6f;
        d.includeSelf = aggregate & 1u;
        out.push_back({"propagation a" + std::to_string(aggregate), d, 25, 3, 60, 4, 1e-5f});
    }
    return out;
}

// #301: what a trail can meet and the moving systems above do not: particles that stand still (no length), that pass the
// same place again, sizes of 0, and slots whose particle is dead, too small or not a number. Straight into the kernels, as
// an engine's own particles come.
void hardTrails()
{
    constexpr auto slots = 8u, trailPoints = 6u;
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    for (const auto tail : {0.0f, 1.0f})
        for (const auto minDistance : {0.0f, 0.5f})
        {
            auto emulator = TopologyComputeEmulator{};
            emulator.poison = true;
            auto built = std::size_t{0};
            for (auto step = 0; step < 30; ++step)
            {
                constexpr auto layout = liberafx::gpu::gpuParticleLayout(1u << liberafx::gpu::kLbGpuParticleColorSlot);
                auto particles = std::vector<LiberaTopologyComputeParticle>(slots);
                for (auto slot = 0u; slot < slots; ++slot)
                {
                    auto p = liberafx::gpu::LbGpuParticleValues{};
                    p.position[0] = slot == 0 ? 0.0f : slot == 1 ? float(step % 2) : float(step) * 0.37f;
                    p.size[0] = slot == 2 ? 0.0f : 0.1f;
                    p.color[0] = p.color[3] = 1;
                    p.seed = slot * 100 + (slot == 3 ? step / 4 : 0); // slot 3 is born again every fourth step
                    p.alive = slot != 4 || step % 5 != 0;
                    p.lifetime = 1;
                    if (slot == 5 && step % 3 == 0) p.size[0] = -0.1f;
                    if (slot == 6 && step % 3 == 1) p.position[1] = nan;
                    if (slot == 7 && step % 3 == 2) p.size[0] = nan;
                    liberafx::gpu::writeGpuParticle(particles.data(), slot, p, layout);
                }
                const LiberaTopologyComputeDispatch dispatches[] = {{LIBERA_TOPOLOGY_KERNEL_TRAIL, 1, 1, 0}, {LIBERA_TOPOLOGY_KERNEL_COUNT, 1, 1, 0}, {LIBERA_TOPOLOGY_KERNEL_BUILD, 1, 1, 0}};
                auto frame = LiberaTopologyComputeFrame{};
                frame.structSize = sizeof frame;
                frame.version = LIBERA_TOPOLOGY_COMPUTE_VERSION;
                auto& k = frame.constants;
                k.capacity = slots;
                k.particleLayout = layout;
                k.rule = 1;
                k.trailPoints = trailPoints;
                k.pointCapacity = k.segmentCapacity = slots * (trailPoints + 1);
                k.planes = 1;
                k.reset = step == 0;
                k.time = float(step / 2) / 30.0f; // every time twice
                k.maxAge = 0.12f;
                k.minDistance = minDistance;
                k.tailWidth = k.tailAlpha = tail;
                k.widthScale = 1;
                for (auto& lane : k.tint) lane = 1;
                frame.pointRows[0] = frame.pointRows[5] = frame.pointRows[10] = 1;
                frame.particles = particles.data();
                frame.particleCount = frame.metaCount = slots;
                frame.historyCount = slots * trailPoints * 3;
                frame.pointCount = k.pointCapacity * 3;
                frame.segmentCount = k.segmentCapacity;
                frame.counterCount = 8;
                frame.keepState = step > 0;
                frame.dispatchCount = 3;
                frame.dispatches = dispatches;
                auto readback = LiberaTopologyComputeReadback{};
                check(emulator.execute(frame, readback) == LIBERA_OK, "hard trail runs");
                built += emulator.points.size() / 12;
                for (auto p = std::size_t{0}; p + 11 < emulator.points.size(); p += 12)
                    for (auto lane = std::size_t{0}; lane < 9; ++lane)
                        check(std::isfinite(emulator.points[p + lane]) && emulator.points[p + 3] >= 0,
                            "hard trail step " + std::to_string(step) + " point " + std::to_string(p / 12) + " lane " + std::to_string(lane) +
                            " is " + std::to_string(emulator.points[p + lane]));
            }
            check(built > 300, "hard trails are built: " + std::to_string(built));
        }
}

// #301: a GPU's division may round either way, so x / x is not always 1; here it is always one step too large or too small.
namespace gpu_division {
using uint = std::uint32_t;
float direction = 0;
struct Float {
    float value;
    Float(double v) : value(float(v)) {}
    friend Float operator+(Float a, Float b) { return a.value + b.value; }
    friend Float operator-(Float a, Float b) { return a.value - b.value; }
    friend Float operator*(Float a, Float b) { return a.value * b.value; }
    friend Float operator/(Float a, Float b) { return std::nextafter(a.value / b.value, direction); }
    friend bool operator<(Float a, Float b) { return a.value < b.value; }
    friend bool operator>(Float a, Float b) { return a.value > b.value; }
    Float& operator*=(Float b) { return *this = *this * b; }
};
struct Float4 { Float x, y, z, w; };
Float max(Float a, Float b) { return a > b ? a : b; }
Float clamp(Float v, Float low, Float high) { return v < low ? low : v > high ? high : v; }
#define float Float
#define float4 Float4
#include "../../Shared/Shaders/GpuShared/GpuRibbonUv.lsl"
#undef float
#undef float4
}

void tailOnEveryGpu()
{
    for (const auto direction : {-10.0f, 10.0f})
    {
        gpu_division::direction = direction;
        for (const auto length : {0.0f, 1e-30f, 0.0116661023f, 1.49314189f, 191.007111f, 1e30f})
            for (const auto part : {0.0f, 0.3f, 1.0f})
            {
                const auto tail = gpu_division::LiberaRibbonTail(length * part, length, 0.5f).value;
                const auto expected = length > 0 ? 1 - part : 0.5f;
                check(tail >= 0 && tail <= 1 && std::fabs(tail - expected) < 1e-5f, "tail share of length " + std::to_string(length) +
                    " at " + std::to_string(part) + " is " + std::to_string(tail));
            }
    }
}

void fallbacks()
{
    auto emulator = TopologyComputeEmulator{};
    auto fallback = std::uint32_t{};
    const LiberaTopologyComputeFrame* frame = nullptr;
    check(std::string(libera_topology_fallback_name(LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED)) == "ComputeFailed" &&
        std::string(libera_topology_fallback_name(99)) == "Unknown", "fallback names");
    // Custom Topology stays on the CPU.
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_CUSTOM);
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        check(libera_ribbon_topology_create(&d, &topology) == LIBERA_OK, "custom create");
        check(libera_ribbon_topology_compute_prepare(topology, 0, nullptr, 0, &frame, &fallback) == LIBERA_OK &&
            !frame && fallback == LIBERA_TOPOLOGY_FALLBACK_RULE_NOT_ON_COMPUTE, "custom falls back");
        libera_ribbon_topology_destroy(topology);
    }
    // A neighbour rule over the GPU limit runs that update on the CPU.
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_SPATIAL);
        d.radius = 0.01f;
        d.maxNeighbors = 2;
        d.maxParticles = 9000;
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        check(libera_ribbon_topology_create(&d, &topology) == LIBERA_OK, "spatial create");
        auto system = System{7, 100};
        for (auto i = 0; i < LIBERA_TOPOLOGY_COMPUTE_MAX_NEIGHBOUR_PARTICLES + 1; ++i) system.spawn(0);
        const auto particles = system.snapshots();
        check(libera_ribbon_topology_compute_prepare(topology, 0, particles.data(), static_cast<std::uint32_t>(particles.size()),
            &frame, &fallback) == LIBERA_OK && !frame && fallback == LIBERA_TOPOLOGY_FALLBACK_TOO_MANY_PARTICLES, "too many");
        check(libera_ribbon_topology_compute_prepare(topology, 0, particles.data(), 100, &frame, &fallback) == LIBERA_OK &&
            frame && fallback == LIBERA_TOPOLOGY_FALLBACK_NONE, "the next update is on compute again");
        // Malformed readback: an error, then abandon until reset.
        auto bad = LiberaTopologyComputeReadback{};
        bad.structSize = sizeof bad;
        check(libera_ribbon_topology_compute_complete(topology, &bad) == LIBERA_INVALID_ARGUMENT, "malformed readback");
        check(libera_ribbon_topology_compute_complete(topology, &bad) == LIBERA_NOT_READY, "nothing pending");
        libera_ribbon_topology_compute_abandon(topology);
        check(libera_ribbon_topology_compute_prepare(topology, 0, particles.data(), 100, &frame, &fallback) == LIBERA_OK &&
            !frame && fallback == LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED, "abandoned");
        libera_ribbon_topology_reset(topology);
        check(libera_ribbon_topology_compute_prepare(topology, 0, particles.data(), 100, &frame, &fallback) == LIBERA_OK &&
            frame, "reset clears the failure");
        // Invalid particles are the update's errors.
        auto broken = particles;
        broken[1].id = broken[0].id;
        check(libera_ribbon_topology_compute_prepare(topology, 0, broken.data(), 100, &frame, &fallback) ==
            LIBERA_INVALID_ARGUMENT, "duplicate ids");
        libera_ribbon_topology_destroy(topology);
    }
    // Trail: too large for the history budget; slots full restarts on the CPU.
    {
        auto d = baseDesc(LIBERA_RIBBON_TOPOLOGY_TRAIL);
        d.trailPoints = 4096;
        d.maxAge = 1;
        d.maxParticles = 1000;
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        check(libera_ribbon_topology_create(&d, &topology) == LIBERA_OK, "trail create");
        check(libera_ribbon_topology_compute_prepare(topology, 0, nullptr, 0, &frame, &fallback) == LIBERA_OK && !frame &&
            fallback == LIBERA_TOPOLOGY_FALLBACK_TRAIL_TOO_LARGE, "trail too large");
        libera_ribbon_topology_destroy(topology);
        d.trailPoints = 4;
        d.maxParticles = 4;
        d.maxAge = 10;
        check(libera_ribbon_topology_create(&d, &topology) == LIBERA_OK, "trail create small");
        // Four live particles per update, all new: after 8 slots the dead ones are still drawn (Max Age 10 s).
        auto id = std::uint64_t{1};
        auto full = false;
        for (auto step = 0; step < 4 && !full; ++step)
        {
            auto particles = std::vector<LiberaCpuParticleSnapshot>(4);
            for (auto& p : particles)
            {
                p.id = id++;
                p.position[0] = static_cast<double>(id);
                p.size[0] = 1;
                p.color[3] = 1;
            }
            check(libera_ribbon_topology_compute_prepare(topology, step * 0.1, particles.data(), 4, &frame, &fallback) == LIBERA_OK,
                "trail prepare");
            if (!frame) { full = fallback == LIBERA_TOPOLOGY_FALLBACK_TRAIL_SLOTS_FULL; break; }
            auto readback = LiberaTopologyComputeReadback{};
            check(emulator.execute(*frame, readback) == LIBERA_OK, "trail run");
            check(libera_ribbon_topology_compute_complete(topology, &readback) == LIBERA_OK, "trail complete");
        }
        check(full, "trail slots full");
        libera_ribbon_topology_destroy(topology);
    }
}

} // namespace

// #277: a fixed-step effect builds its GPU ribbons once more per drawn frame. The strips join what they joined in the last
// step, whatever the drawn particles say (here: every age but the newborn's is moved back, which would cut a chain), and
// their points show the drawn particles; a trail's committed points stay, its newest point is the drawn particle.
void betweenSteps()
{
    for (const auto rule : {LIBERA_RIBBON_TOPOLOGY_CHAIN, LIBERA_RIBBON_TOPOLOGY_TRAIL, LIBERA_RIBBON_TOPOLOGY_SPATIAL,
             LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH})
    {
        const auto name = "between steps, rule " + std::to_string(rule);
        auto desc = baseDesc(rule);
        if (rule == LIBERA_RIBBON_TOPOLOGY_TRAIL)
        {
            desc.trailPoints = 4;
            desc.maxAge = 10;
        }
        else if (rule != LIBERA_RIBBON_TOPOLOGY_CHAIN)
        {
            desc.radius = 2;
            desc.maxNeighbors = 4;
        }
        auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
        if (libera_ribbon_topology_create(&desc, &topology) != LIBERA_OK) { check(false, name + ": create"); continue; }
        auto emulator = TopologyComputeEmulator{};
        auto system = System{0x277};
        for (auto i = 0; i < 20; ++i) system.spawn(0);
        for (auto step = 0; step < 5; ++step)
        {
            system.step(step, 1.0 / 60, 1);
            auto fallback = std::uint32_t{};
            check(computeUpdate(topology, emulator, (step + 1) / 60.0, system.snapshots(), fallback) == LIBERA_OK && !fallback, name + ": update");
        }
        auto& c = emulator.context;
        const auto points = c.Points;
        const auto segments = c.Segments;
        const auto counters = c.Counters;
        const auto history = c.History;
        const auto equal = [](const lfx_topology_lsl::float4& a, const lfx_topology_lsl::float4& b) { return std::memcmp(&a, &b, sizeof a) == 0; };
        // Drawn = the last step: the same words.
        emulator.rebuild(c.Rule);
        check(c.Counters == counters && c.Segments == segments, name + ": the same strips from the last step");
        for (auto i = 0u; i < counters[0] * 3; ++i)
            if (!equal(c.Points[i], points[i])) { check(false, name + ": vector " + std::to_string(i) + " differs without a blend"); break; }
        // Drawn = every particle 0.5 lower in x (as if it came from there), its age moved back unless it was born last.
        const auto moved = 0.5f;
        for (auto& p : c.Drawn)
        {
            auto place = lfx_topology_lsl::LiberaParticleGetPosition(p);
            place.x -= moved;
            lfx_topology_lsl::LiberaParticleSetPosition(p, place);
            const auto age = lfx_topology_lsl::LiberaParticleGetAge(p);
            if (age > 0.0f) lfx_topology_lsl::LiberaParticleSetAge(p, std::max(0.0f, age - 1.0f));
        }
        emulator.rebuild(c.Rule);
        check(c.Counters == counters && c.Segments == segments, name + ": the strips join what they joined in the last step");
        auto shifted = 0u, kept = 0u;
        for (auto i = 0u; i < counters[0]; ++i)
        {
            const auto before = points[i * 3], after = c.Points[i * 3];
            const auto shift = std::fabs(after.x - (before.x - moved)) < 1e-5f;
            const auto same = after.x == before.x && after.y == before.y && after.z == before.z;
            shifted += shift;
            kept += same;
            check(shift || same, name + ": point " + std::to_string(i) + " shows a drawn particle or a committed trail point");
        }
        check(rule == LIBERA_RIBBON_TOPOLOGY_TRAIL ? shifted > 5 && kept > shifted : counters[0] > 5 && shifted == counters[0],
            name + ": " + std::to_string(shifted) + " points moved, " + std::to_string(kept) + " kept");
        check(std::memcmp(history.data(), c.History.data(), history.size() * sizeof history[0]) == 0, name + ": the history is not written");
        libera_ribbon_topology_destroy(topology);
    }
}

int main()
{
    for (const auto& c : cases())
    {
        run(c, false);
        if (c.initial < 1000) run(c, true);
        if (c.initial < 1000 && c.desc.rule != LIBERA_RIBBON_TOPOLOGY_TRAIL) run(c, false, true);
    }
    hardTrails();
    tailOnEveryGpu();
    fallbacks();
    betweenSteps();
    if (failures)
    {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("topology compute parity: ok\n");
    return 0;
}
