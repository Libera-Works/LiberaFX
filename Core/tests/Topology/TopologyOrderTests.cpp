// What the strips between GPU particles must not depend on: the order in which a GPU runs its threads.
// #634: the same step builds the same strips at the same places, so overlapping ribbons are drawn in the same order.
// #650: Shortest Path reaches particles more than 32 links away, as on the CPU, and gives the same links every time.
// The kernels of GpuTopology.lsl run as C++ (TopologyComputeEmulator.h) from the work lists that Core gives the engines.
#include "TopologyComputeEmulator.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <set>
#include <string>

#ifdef LIBERAFX_TOPOLOGY_CUSTOM_LINKS
namespace lfx_topology_lsl::custom {
#define LIBERA_DECLARATIONS                                                                \
    struct Context {                                                                       \
        std::vector<LiberaParticle> Particles, Drawn;                                      \
        std::vector<uint> Ranks, Segments, Counters, Places;                               \
        std::vector<float> Outputs;                                                        \
        std::vector<float4> Points, PointRows;                                             \
        uint4 Layout{0, 1, 2, 0};                                                          \
        uint Capacity = 0, PointCapacity = 0, SegmentCapacity = 0, OutputStride = 6;       \
        uint UvMode = 0;                                                                   \
        float WidthScale = 1, FilterLength = 0;                                            \
        float4 Uv, Tint{1, 1, 1, 1};                                                       \
    };                                                                                     \
    inline Context* g = nullptr;                                                           \
    inline bool LiberaGpuIsFinite(float v) { return std::isfinite(v); }                    \
    inline bool LiberaGpuIsFinite(float4 v) { return std::isfinite(v.x + v.y + v.z + v.w); } \
    inline bool LiberaGpuFiniteParticle(LiberaParticle) { return true; }
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_CONST(name) (g->name)
#define LIBERA_LOAD(resource, index) (g->resource.at(index))
#define LIBERA_STORE(resource, index, value) (g->resource.at(index) = (value))
#define LIBERA_ATOMIC_ADD(resource, index, value) lfx_topology_lsl::atomicAdd(g->resource.at(index), (value))
LIBERA_DECLARATIONS
#undef LIBERA_DECLARATIONS
#define LIBERA_DECLARATIONS // the places come before the kernels, and need the context
#include "../../Shared/Shaders/GpuShared/GpuStripPlaces.lsl"
#include "GpuTopologyCustomLinks.lsl.inl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
#undef LIBERA_ATOMIC_ADD
}
#endif

namespace topology_order_test {
namespace work = liberafx::gpu_work;
using lfx_topology_lsl::float4;

struct Random {
    std::uint64_t state;
    auto next() -> float
    {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<float>(static_cast<double>(state >> 11) / static_cast<double>(1ull << 53));
    }
};

struct Seen {
    float position[3];
    float age;
    bool alive;
};

struct Built {
    std::vector<std::array<float, 12>> segments; // in the order they are drawn: position, width and colour of both ends, and U
    std::vector<std::uint32_t> kept;             // whether each is drawn
    std::uint32_t points = 0;
};

// An engine's buffers of one topology, and its steps.
struct Ribbon {
    work::TopologyInput input;
    TopologyComputeEmulator emulator;

    explicit Ribbon(const work::TopologyInput& from, std::uint32_t order) : input(from)
    {
        emulator.reverse = order == 1;
        emulator.shuffle = order > 1 ? order : 0;
        const auto sizes = work::topologySizes(input);
        auto& c = emulator.context;
        c.History.assign(sizes.history, float4());
        c.Meta.assign(sizes.meta, lfx_topology_lsl::uint4(0, 0, 0, 0));
        c.Points.assign(sizes.points, float4());
        c.Segments.assign(sizes.segments, 0);
        c.Counters.assign(sizes.counters, 0);
        c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
        input.reset = 1;
    }

    auto step(const std::vector<Seen>& particles, float time) -> Built
    {
        using namespace lfx_topology_lsl;
        auto& c = emulator.context;
        c.Particles.assign(input.capacity, LiberaParticleEmpty());
        for (auto slot = 0u; slot < input.capacity; ++slot)
        {
            const auto& from = particles[slot];
            auto& p = c.Particles[slot];
            LiberaParticleSetPosition(p, float3(from.position[0], from.position[1], from.position[2]));
            LiberaParticleSetAge(p, from.age);
            LiberaParticleSetLifetime(p, 100);
            LiberaParticleSetAlive(p, from.alive);
            LiberaParticleSetSize(p, float2(0.1, 0.1));
            LiberaParticleSetSeed(p, slot + 1);
            LiberaParticleSetColor(p, float4((slot % 7) / 7.0, (slot % 5) / 5.0, (slot % 3) / 3.0, 0.5));
        }
        c.Drawn = c.Particles;
        std::fill(c.Counters.begin(), c.Counters.end(), 0u);
        c.Places.assign(work::stripPlaceWords(input.capacity), 0);
        input.time = time;
        auto builder = work::Builder{};
        work::addTopology(builder, input, {});
        const auto list = builder.view();
        for (auto index = 0u; index < list.dispatchCount; ++index)
        {
            const auto& entry = list.dispatches[index];
            auto k = LiberaTopologyComputeConstants{};
            c.Joined = entry.module == static_cast<std::uint32_t>(work::Module::TopologyJoined); // #524
            LIBERAFX_CHECK((c.Joined ? entry.kernel < 4 : entry.module == static_cast<std::uint32_t>(work::Module::Topology)) && entry.constantsSize == sizeof k);
            constexpr std::uint32_t joined[]{LIBERA_TOPOLOGY_KERNEL_NEIGHBORS, LIBERA_TOPOLOGY_KERNEL_RELAX, LIBERA_TOPOLOGY_KERNEL_COUNT, LIBERA_TOPOLOGY_KERNEL_BUILD};
            const auto kernel = c.Joined ? joined[entry.kernel] : entry.kernel;
            std::memcpy(&k, list.data + entry.constants, sizeof k);
            c.Capacity = k.capacity; c.TrailPoints = k.trailPoints; c.PointCapacity = k.pointCapacity; c.SegmentCapacity = k.segmentCapacity;
            c.Planes = k.planes; c.UvMode = k.uvMode; c.Reset = k.reset; c.Time = k.time; c.MaxAge = k.maxAge; c.MinDistance = k.minDistance;
            c.MaxSegment = k.maxSegment; c.TailWidth = k.tailWidth; c.TailAlpha = k.tailAlpha; c.WidthScale = k.widthScale;
            c.Uv = float4(k.uv[0], k.uv[1], k.uv[2], k.uv[3]);
            c.Tint = float4(k.tint[0], k.tint[1], k.tint[2], k.tint[3]);
            c.Center = float4(k.center[0], k.center[1], k.center[2], k.center[3]);
            c.Neighbors = float4(k.neighbors[0], k.neighbors[1], k.neighbors[2], k.neighbors[3]);
            if (index + 1 == list.dispatchCount) ArgsMain(uint3{0, 0, 0});
            else LIBERAFX_CHECK(emulator.dispatch(kernel, k.rule));
        }
        input.reset = 0;
        auto out = Built{};
        out.points = c.Counters[0];
        LIBERAFX_CHECK(c.Counters[4] == c.Counters[1] * 6 && c.Counters[1] <= c.Segments.size() && out.points <= input.builtCapacity);
        for (auto segment = 0u; segment < c.Counters[1]; ++segment)
        {
            const auto first = c.Segments[segment];
            out.kept.push_back(first < 0x80000000u);
            out.segments.emplace_back();
            if (!out.kept.back()) continue;
            for (auto end = 0u; end < 2; ++end)
            {
                const auto& place = c.Points.at((first + end) * 3);
                const auto& color = c.Points.at((first + end) * 3 + 1);
                const float values[6] = {place.x, place.y, place.z, color.x, color.w, c.Points.at((first + end) * 3 + 2).x};
                std::copy_n(values, 6, out.segments.back().begin() + end * 6);
            }
        }
        return out;
    }
};

auto settings(std::uint32_t rule, std::uint32_t capacity, std::uint32_t builtCapacity) -> work::TopologyInput
{
    auto input = work::TopologyInput{};
    input.capacity = capacity;
    input.builtCapacity = builtCapacity;
    input.rule = rule;
    input.passes = 3;
    input.trailPoints = 6;
    input.maxAge = 10;
    input.maxNeighbors = 4;
    input.radius = 1.5f;
    input.blendWeight = 0.5f;
    input.tailWidth = input.tailAlpha = 0.5f;
    input.width = 1;
    for (auto& lane : input.tint) lane = 1;
    return input;
}

void sameStripsInEveryOrder()
{
    constexpr auto capacity = 600u; // three levels of Places
    for (const auto rule : {0u, 1u, 2u, 3u, 4u, 5u, 6u})
        for (const auto variant : {0, 1, 2})
        {
            auto input = settings(rule, capacity, capacity * 12);
            if (variant == 1) input.filterLength = 1;
            if (variant == 2) input.loop = 1;
            if (rule == 0) input.maxSegment = variant == 1 ? 0.0f : 3.0f;
            auto results = std::vector<std::vector<Built>>{};
            for (const auto order : {0u, 1u, 2u, 3u, 4u})
            {
                auto ribbon = Ribbon(input, order);
                auto random = Random{rule + 77};
                auto particles = std::vector<Seen>(capacity);
                for (auto slot = 0u; slot < capacity; ++slot)
                    particles[slot] = {{random.next() * 6, random.next() * 6, random.next() * 6}, 50 - slot * 0.01f, random.next() < 0.8f};
                results.emplace_back();
                for (auto step = 0; step < 4; ++step)
                {
                    for (auto& p : particles) p.position[step % 3] += random.next() * 0.3f;
                    results.back().push_back(ribbon.step(particles, static_cast<float>(step)));
                }
                LIBERAFX_CHECK(results.back().back().segments.size() > 20);
                for (auto step = 0u; step < 4; ++step)
                {
                    const auto &a = results.front()[step], &b = results.back()[step];
                    if (a.points != b.points || a.kept != b.kept || a.segments != b.segments)
                    {
                        std::fprintf(stderr, "rule %u variant %d step %u: thread order %u draws other segments\n", rule, variant, step, order);
                        LIBERAFX_CHECK(false);
                    }
                }
            }
        }
}

#ifdef LIBERAFX_TOPOLOGY_CUSTOM_LINKS
// Custom Topology: the strips stand in the order of the particles that link, the oldest first, as on the CPU.
void customStripsInEveryOrder()
{
    using namespace lfx_topology_lsl;
    constexpr auto capacity = 320u;
    for (const auto cut : {0.0f, 60.0f})
        for (const auto order : {0u, 1u, 2u, 3u})
        {
            auto context = custom::Context{};
            custom::g = &context;
            auto& c = context;
            c.Capacity = c.SegmentCapacity = capacity;
            c.PointCapacity = capacity * 2;
            c.FilterLength = cut;
            c.Ranks.assign(capacity * 2 + 1, 0);
            c.Outputs.assign(capacity * c.OutputStride, 1);
            c.Points.assign(c.PointCapacity * 3, float4());
            c.Segments.assign(capacity, 0);
            c.Counters.assign(8, 0);
            c.Places.assign(work::stripPlaceWords(capacity), 0);
            c.PointRows = {float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0)};
            auto random = Random{5};
            for (auto slot = 0u; slot < capacity; ++slot)
            {
                auto p = LiberaParticleEmpty();
                LiberaParticleSetPosition(p, float3(random.next() * 4, random.next() * 4, slot));
                LiberaParticleSetAge(p, static_cast<float>((slot * 37) % capacity));
                LiberaParticleSetLifetime(p, 1000);
                LiberaParticleSetAlive(p, slot % 9 != 4);
                LiberaParticleSetSize(p, float2(1, 1));
                c.Particles.push_back(p);
                c.Outputs[slot * c.OutputStride] = random.next() < 0.1f ? -1.0f : std::floor(random.next() * 250);
            }
            c.Drawn = c.Particles;
            const auto run = [&](void (*kernel)(uint3)) {
                for (auto t = 0u; t < capacity; ++t)
                    kernel({order == 0 ? t : order == 1 ? capacity - 1 - t : (t * (order == 2 ? 77 : 133) + order) % capacity, 0, 0});
            };
            run(custom::RankMain);
            run(custom::CountMain);
            run(custom::BuildMain);

            auto expected = std::vector<std::array<uint, 2>>{}; // the older and the younger end
            const auto count = c.Ranks[capacity * 2];
            const auto link = [&](uint rank) { return static_cast<int>(c.Outputs[c.Ranks[capacity + rank] * c.OutputStride]); };
            for (auto rank = 0u; rank < count; ++rank)
            {
                const auto to = link(rank);
                if (to < 0 || to == static_cast<int>(rank) || to >= static_cast<int>(count)) continue;
                if (to < static_cast<int>(rank) && link(static_cast<uint>(to)) == static_cast<int>(rank)) continue;
                const auto older = c.Ranks[capacity + std::min(rank, static_cast<uint>(to))], younger = c.Ranks[capacity + std::max(rank, static_cast<uint>(to))];
                if (cut > 0 && distance(LiberaParticleGetPosition(c.Particles[older]), LiberaParticleGetPosition(c.Particles[younger])) > cut) continue;
                expected.push_back({older, younger});
            }
            LIBERAFX_CHECK(expected.size() > (cut > 0 ? 50u : 100u) && c.Counters[1] == expected.size() && c.Counters[0] == expected.size() * 2);
            for (auto segment = 0u; segment < expected.size(); ++segment)
                for (auto end = 0u; end < 2; ++end) // z is the slot
                    LIBERAFX_CHECK(c.Points.at((c.Segments[segment] + end) * 3).z == static_cast<float>(expected[segment][end]));
        }
}
#endif

using Link = std::array<float, 2>;

// `count` particles in a row 1 apart, the oldest first, in slots of no order. The x of both ends of each link that is drawn.
auto row(std::uint32_t count, std::uint32_t order) -> std::set<Link>
{
    auto input = settings(4, count, count * 2);
    auto particles = std::vector<Seen>(count);
    for (auto index = 0u; index < count; ++index)
        particles[(index * 37) % count] = {{static_cast<float>(index), 0, 0}, 50 - static_cast<float>(index) * 0.01f, true};
    const auto built = Ribbon(input, order).step(particles, 0);
    auto links = std::set<Link>{};
    for (const auto& segment : built.segments) links.insert({segment[0], segment[6]});
    return links;
}

// The same row on the CPU.
auto cpuRow(std::uint32_t count) -> std::set<Link>
{
    auto desc = LiberaRibbonTopologyDesc{};
    desc.rule = LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH;
    desc.maxParticles = count;
    desc.subdivisions = 1;
    desc.tailWidth = desc.tailAlpha = 1;
    desc.radius = 1.5f;
    desc.maxNeighbors = 4;
    auto particles = std::vector<LiberaCpuParticleSnapshot>(count);
    for (auto index = 0u; index < count; ++index)
    {
        particles[index].id = index + 1;
        particles[index].position[0] = index;
        particles[index].size[0] = particles[index].color[3] = 1;
    }
    auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
    LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
    LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), count) == LIBERA_OK);
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t* starts = nullptr;
    auto pointCount = 0u, stripCount = 0u;
    LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &points, &pointCount, &starts, &stripCount) == LIBERA_OK);
    auto links = std::set<Link>{};
    for (auto strip = 0u; strip < stripCount; ++strip) links.insert({points[starts[strip]].x, points[starts[strip] + 1].x});
    libera_ribbon_topology_destroy(topology);
    return links;
}

// #524: the same particles on the GPU, where the group is a named attribute of theirs, and on the CPU: the same are joined, whatever
// the type of the attribute, with and without a Min Distance.
void groupsAsOnTheCpu()
{
    constexpr auto count = 96u;
    auto random = Random{524};
    auto seen = std::vector<Seen>(count);
    for (auto slot = 0u; slot < count; ++slot)
        seen[slot] = {{random.next() * 3, random.next() * 3, random.next() * 3}, 50 - static_cast<float>((slot * 37) % count) * 0.01f, true};
    const auto oldest = [&](std::uint32_t slot) { return (slot * 37) % count + 1u; }; // its id on the CPU
    for (const auto rule : {3u, 4u, 5u})
        for (const auto nearest : {0.0f, 0.6f})
        {
            auto byMode = std::vector<std::set<Link>>{};
            for (const auto mode : {0u, 1u, 2u})
            {
                auto desc = LiberaRibbonTopologyDesc{};
                desc.rule = rule;
                desc.maxParticles = count;
                desc.subdivisions = 1;
                desc.tailWidth = desc.tailAlpha = 1;
                desc.radius = 1.5f;
                desc.maxNeighbors = 4;
                desc.minDistance = nearest;
                desc.joinGroup = mode;
                if (rule == 5) desc.passes = 3, desc.blendWeight = 0.5f;
                auto particles = std::vector<LiberaCpuParticleSnapshot>(count);
                auto groups = std::vector<float>(count);
                for (auto slot = 0u; slot < count; ++slot)
                {
                    particles[slot].id = oldest(slot);
                    for (auto axis = 0; axis < 3; ++axis) particles[slot].position[axis] = seen[slot].position[axis];
                    particles[slot].size[0] = particles[slot].color[3] = 1;
                    groups[slot] = static_cast<float>(slot % 3);
                }
                auto* topology = static_cast<LiberaRibbonTopologyHandle>(nullptr);
                LIBERAFX_CHECK(libera_ribbon_topology_create(&desc, &topology) == LIBERA_OK);
                if (mode) LIBERAFX_CHECK(libera_ribbon_topology_set_groups(topology, groups.data(), count) == LIBERA_OK);
                LIBERAFX_CHECK(libera_ribbon_topology_update(topology, 0, particles.data(), count) == LIBERA_OK);
                const LiberaRibbonPoint* points = nullptr;
                const std::uint32_t* starts = nullptr;
                auto pointCount = 0u, stripCount = 0u;
                LIBERAFX_CHECK(libera_ribbon_topology_strips(topology, &points, &pointCount, &starts, &stripCount) == LIBERA_OK);
                const auto link = [](float a, float b) { return Link{std::min(a, b), std::max(a, b)}; };
                auto cpu = std::set<Link>{};
                for (auto strip = 0u; strip < stripCount; ++strip) cpu.insert(link(points[starts[strip]].x, points[starts[strip] + 1].x));
                libera_ribbon_topology_destroy(topology);
                LIBERAFX_CHECK(cpu.size() > 10);

                for (const auto type : {0u, 1u}) // Float, Int
                {
                    if (mode == 0 && type != 0) continue;
                    auto input = settings(rule, count, count * 12);
                    input.minDistance = nearest;
                    input.joinGroup = liberafx::gpu::gpuJoinGroup(mode, LIBERA_PARTICLE_NAMED_SLOT + lfx_topology_lsl::kFirstNamed + 2, type);
                    for (const auto order : {0u, 1u, 2u})
                    {
                        auto ribbon = Ribbon(input, order);
                        ribbon.emulator.context.Named.assign(count, {});
                        for (auto slot = 0u; slot < count; ++slot)
                        {
                            const auto group = slot % 3;
                            const auto zero = slot % 2 ? -0.0f : 0.0f; // both are the group 0
                            ribbon.emulator.context.Named[slot] = lfx_topology_lsl::uint4(slot, slot, type ? group : lfx_topology_lsl::asuint(group ? float(group) : zero), slot);
                        }
                        auto gpu = std::set<Link>{};
                        for (const auto& segment : ribbon.step(seen, 0).segments) gpu.insert(link(segment[0], segment[6]));
                        if (gpu != cpu)
                            std::fprintf(stderr, "rule %u join %u type %u from %.1f order %u: %zu links, on the CPU %zu\n", rule, mode, type, nearest, order, gpu.size(), cpu.size());
                        LIBERAFX_CHECK(gpu == cpu);
                    }
                }
                byMode.push_back(cpu);
            }
            LIBERAFX_CHECK(byMode[0] != byMode[1] && byMode[1] != byMode[2] && byMode[0] != byMode[2]);
        }
}

void farOnTheShortestPath()
{
    const auto cpu = cpuRow(100);
    LIBERAFX_CHECK(cpu.size() == 99);
    for (const auto order : {0u, 1u, 2u, 3u})
    {
        const auto gpu = row(100, order);
        if (gpu != cpu) std::fprintf(stderr, "100 in a row, thread order %u: %zu links, on the CPU %zu\n", order, gpu.size(), cpu.size());
        LIBERAFX_CHECK(gpu == cpu);
    }
    // Further than the most links that a way has: the same ones are joined every time.
    const auto far = row(300, 0);
    for (const auto order : {1u, 2u, 3u}) LIBERAFX_CHECK(row(300, order) == far);
}
}

int main(int argc, char** argv)
{
    const auto only = std::string(argc > 1 ? argv[1] : "");
    if (only.empty() || only == "order") topology_order_test::sameStripsInEveryOrder();
#ifdef LIBERAFX_TOPOLOGY_CUSTOM_LINKS
    if (only.empty() || only == "custom") topology_order_test::customStripsInEveryOrder();
#endif
    if (only.empty() || only == "path") topology_order_test::farOnTheShortestPath();
    if (only.empty() || only == "groups") topology_order_test::groupsAsOnTheCpu();
    std::puts("topology order tests passed");
}
