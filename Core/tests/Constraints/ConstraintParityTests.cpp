// Constraint Solver CPU/GPU parity (#108, docs/design/constraints.md). The GPU kernels are the shared shader
// source itself (Core/Shared/Shaders/GpuConstraint/GpuConstraint.lsl, which the Shader SDK turns into the
// Unreal, Unity and Godot shaders), compiled here as C++ through a small HLSL shim and dispatched one thread at a
// time like an engine does: Spawn -> Begin -> links -> Update -> Solve x (Substeps x Iterations) -> Finish. The CPU side is
// the CPU particle solver (LbCpuParticleConstraints.cpp) on the same particles. Both take their links from Topology
// (#193, #469): in every step the same pairs (neighbours inside a strand of 6, and two apart as Bend links, among
// the live particles) go to the CPU topology's link list and, on the GPU, into a link topology draw's points and
// segments, which Reset -> Gather -> Link turn into the particles' link slots. Both get the same
// Update, so any difference is the solvers'. GPU math is float, CPU math double: results agree within a tolerance.
//
// The setup (strand 6, Bend, 4 substeps x 4 iterations, Break Stretch 1.5, a Plane shape at y = -0.45, 32 slots):
//   k 0-5    a slack rope pinned at both ends (InvMass 0), sagging under gravity;
//   k 6-11   a hanging rope pinned by a non-finite InvMass (k 6) and a negative one (k 8), k 10 at InvMass 0.5;
//   k 12-17  a rope pinned at k 12 whose particles 14, 15 and 17 die at step 30, so 16 loses every link;
//   k 18-23  a rope pinned at k 18 whose end k 23 is kicked away at step 10 (in Update), so its links break;
//   k 24     alone (its partner k 25 is not born yet), drifting; it stops at step 60, when k 25 is born beside it, and both
//            hold the distance of the birth.
// The links a step breaks are compared too: the CPU's list against the Events copies the GPU Solve pass writes (#193).
// Step 45 has dt = 0 (links only bind). Each step compares positions, velocities, Tension and the link words.
// laterPair joins two particles that move while they are apart; twoConstraints runs a second Constraint below the first.
// collideShapes then drops two ropes on every kind of Constraint Shape, outside and inside, with a radius and friction.
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include "../../Source/Renderer/Ribbon/LbRibbonTopologyInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

// The HLSL subset GpuConstraint.lsl uses, in C++. LIBERA_* intrinsics read one global dispatch context.
namespace lfx_lsl {
using uint = std::uint32_t;
struct uint3 {
    uint x, y, z;
};
struct uint4 {
    uint x, y, z, w;
    uint4() = default;
    uint4(uint a, uint b, uint c, uint d) : x(a), y(b), z(c), w(d) {}
};
struct float2 {
    float x, y;
    float2() = default;
    float2(float a, float b) : x(a), y(b) {}
};
struct float3 {
    float x, y, z;
    float3() = default;
    float3(float a, float b, float c) : x(a), y(b), z(c) {}
};
inline float3 operator+(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline float3 operator-(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float3 operator*(float3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float3 operator*(float s, float3 a) { return {s * a.x, s * a.y, s * a.z}; }
inline float3 operator/(float3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline float3& operator+=(float3& a, float3 b) { return a = a + b; }
inline float3& operator-=(float3& a, float3 b) { return a = a - b; }
struct float4 {
    union {
        float3 xyz;
        float2 xy;
        struct {
            float x, y, z, w;
        };
    };
    float4() = default;
    float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    float4(float3 v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
    float4(float2 v, float c, float d) : x(v.x), y(v.y), z(c), w(d) {}
};
inline float4 operator+(float4 a, float4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline float4 operator*(float4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline bool isfinite(float v) { return std::isfinite(v); }
inline float length(float3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline uint max(uint a, uint b) { return a > b ? a : b; }
inline uint min(uint a, uint b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float min(float a, float b) { return a < b ? a : b; }
inline float3 max(float3 a, float3 b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline float3 min(float3 a, float3 b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
inline float clamp(float v, float low, float high) { return min(max(v, low), high); }
inline float abs(float v) { return std::fabs(v); }
inline float3 abs(float3 v) { return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}; }
inline float dot(float3 a, float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float saturate(float v) { return v < 0 ? 0.0f : (v > 1 ? 1.0f : v); }
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }
inline uint4 asuint(float4 v) { return {asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)}; }
inline uint liberaAtomicAdd(uint& word, uint value) { const auto old = word; word += value; return old; }

#include "../Gpu/GpuLayoutShader.generated.h"
#define LIBERA_DECLARATIONS                                                                                 \
    struct Context {                                                                                        \
        std::vector<LiberaParticle> Particles;                                                              \
        std::vector<uint4> Named;                                                                           \
        std::vector<float4> Positions;                                                                      \
        std::vector<uint> Links;                                                                            \
        std::vector<float4> TopologyPoints;                                                                 \
        std::vector<uint> TopologySegments, TopologyCounters;                                               \
        std::vector<LiberaParticle> Events;                                                                 \
        uint Capacity = 0, SpawnTotal = 0, IdOffset = 0, PrevOffset = 0, RestOffset = 0;                    \
        uint InvMassOffset = 0, LinkOffset = 0, RestScaleOffset = 0, TensionOffset = 0, Pass = 0;           \
        uint Iterations = 1, Substeps = 1, LinkClass = 0, SegmentCapacity = 0, PointCapacity = 0;           \
        float DeltaTime = 0, SubstepTime = 0, Compliance = 0, BendCompliance = 0, Damping = 0;              \
        float BreakStretch = 0, Relaxation = 0;                                                             \
        uint ShapeCount = 0, BreakEvents = 0, FirstNew = 0, Further = 0;                                    \
        float CollideRadius = 0, CollideFriction = 0, TetherLength = 1;                                     \
    };                                                                                                      \
    inline Context* g = nullptr;
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_UNROLL
#define LIBERA_CONST(name) (g->name)
#define LIBERA_ATOMIC_ADD(resource, index, value) liberaAtomicAdd(g->resource[index], (value))
#define LIBERA_ATOMIC_OR(resource, index, value) (g->resource[index] |= (value))
#define LIBERA_LOAD(resource, index) (g->resource[index])
#define LIBERA_STORE(resource, index, value) (g->resource[index] = (value))
// The rows of the named attributes alone: the fixed ones are Particles, whose words the solver reads with their names.
constexpr uint kNamedRows = 10;
#define LIBERA_LOAD_ROW(resource, index, row) (g->Named[(index) * kNamedRows + (row)])
#define LIBERA_STORE_ROW(resource, index, row, value) (g->Named[(index) * kNamedRows + (row)] = (value))
#include "../../Shared/Shaders/GpuShared/ConstraintFormulas.generated.lsl"
#include "../../Shared/Shaders/GpuConstraint/GpuConstraint.lsl"
#undef LIBERA_LOAD_ROW
#undef LIBERA_STORE_ROW
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_LOOP
#undef LIBERA_UNROLL
#undef LIBERA_ATOMIC_ADD
#undef LIBERA_ATOMIC_OR
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
}

namespace {
using liberafx::collide_node_detail::CollideShape;
using liberafx::cpu_particle_detail::ConstraintLinkState;
using liberafx::cpu_particle_detail::ConstraintShape;
using liberafx::cpu_particle_detail::ConstraintSolver;
using liberafx::cpu_particle_detail::ParticleConstraint;
using liberafx::cpu_particle_detail::ParticleStorage;
using liberafx::cpu_particle_detail::PointSetLibrary;
using liberafx::cpu_particle_detail::PointSetSource;

constexpr std::uint32_t kCapacity = 32, kStrand = 6, kIterations = 4, kSubsteps = 4, kSteps = 120;
constexpr double kCompliance = 0, kBendCompliance = 0.001, kDamping = 0.02, kBreakStretch = 1.5, kGravity = -9.81;
// The Plane shape: y >= kFloor (normal +Y).
constexpr double kFloor = -0.45;
// Named words of a GPU particle: step start (3), id, eight link words, eight rest lengths, InvMass, Tension, RestScale
// (read only where a check turns it on); then the link words and rest lengths of a second Constraint.
constexpr std::uint32_t kIdOffset = 3, kPrevOffset = 0, kLinkOffset = 4, kRestOffset = 12, kInvMassOffset = 20, kTensionOffset = 21,
    kRestScaleOffset = 22, kSecondLinkOffset = 24, kSecondRestOffset = 32;
const double kNaN = std::numeric_limits<double>::quiet_NaN();

int failures = 0;
void check(bool condition, const char* message, int step, std::uint32_t k)
{
    if (condition) return;
    if (++failures <= 20) std::fprintf(stderr, "step %d, particle %u: %s\n", step, k, message);
}

struct Particle {
    double position[3], velocity[3];
    double invMass;
    bool driven; // Update applies gravity
};

// The topology's pairs among the live particles (strand kStrand): slots k and k+reach inside a strand (reach 1
// stretch, 2 bend). Particle ids are k + 1. tethered: one long strand, and in the place of the bend links all others with its first.
std::vector<std::array<std::uint32_t, 2>> pairs(const std::vector<bool>& alive, std::uint32_t reach, bool tethered = false)
{
    auto result = std::vector<std::array<std::uint32_t, 2>>{};
    for (auto k = 1u; tethered && k < kCapacity; ++k)
        if (alive[k]) result.push_back({reach == 1 ? k - 1 : 0u, k});
    if (tethered) return result;
    for (auto k = 0u; k + reach < kCapacity; ++k)
        if (k / kStrand == (k + reach) / kStrand && alive[k] && alive[k + reach]) result.push_back({k, k + reach});
    return result;
}

struct Cpu {
    ParticleStorage storage;
    ConstraintSolver solver;
    PointSetLibrary library;
    std::uint64_t nextId = 1;
    bool tethered = false; // the bend source has tethers
    double tetherLength = 1;
    // scaled: the particles have a RestScale channel (0, before the solver's own).
    explicit Cpu(bool scaled = false, std::size_t cards = 1)
    {
        const auto channels = ConstraintSolver::channels + (scaled ? 1 : 0);
        storage.initialize(kCapacity, channels);
        for (auto reach = 1u; reach <= 2; ++reach) {
            auto source = std::make_unique<PointSetSource>();
            auto desc = LiberaRibbonTopologyDesc{};
            desc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
            desc.maxParticles = kCapacity;
            desc.subdivisions = 1;
            desc.tailWidth = desc.tailAlpha = 1;
            if (libera_ribbon_topology_create(&desc, &source->topology) != LIBERA_OK) std::abort();
            library.sources.push_back(std::move(source));
        }
        solver.scaled = scaled;
        solver.cards.resize(cards);
        core().recordBreaks = true;
        solver.reserve(kCapacity);
        if (solver.bind(storage, channels, {}, &library) != liberafx::Result::Ok) std::abort();
    }
    liberafx::cpu_particle_detail::ConstraintCore& core() { return solver.cards[0].core; }
    const liberafx::cpu_particle_detail::ConstraintCore& core() const { return solver.cards[0].core; }
    // {stretch source, bend source (-1 none), stretch sets + 256 x bend sets, 0}, {iterations, substeps, compliance,
    // bend compliance}, {damping, break stretch, 0, 0}, {collide radius, collide friction, 0, 0}.
    void configure(const double (&values)[16], std::size_t index = 0)
    {
        auto& card = solver.cards[index];
        const auto counts = static_cast<std::uint32_t>(values[2]);
        card.stretchSource = static_cast<std::uint32_t>(values[0]);
        card.stretchCount = counts % 256;
        card.bendCount = counts / 256;
        card.bendSource = card.bendCount == 0 ? ParticleConstraint::kNoSource : static_cast<std::uint32_t>(values[1]);
        if (tethered) {
            card.tetherSource = std::exchange(card.bendSource, ParticleConstraint::kNoSource);
            card.tetherCount = std::exchange(card.bendCount, 0u);
        }
        card.core.settings = {static_cast<std::uint32_t>(values[4]), static_cast<std::uint32_t>(values[5]), values[6], values[7],
            values[8], values[9], values[12], values[13], tetherLength};
    }
    // The topologies of a step: their link lists (stretch source 0, bend source 1).
    void topology(const std::vector<bool>& alive)
    {
        for (auto reach = 1u; reach <= 2; ++reach) {
            auto& links = library.sources[reach - 1]->topology->links;
            links.clear();
            for (const auto& pair : pairs(alive, reach, tethered)) liberafx::ribbon_topology::addLink(*library.sources[reach - 1]->topology, pair[0] + 1, pair[1] + 1);
        }
    }
    // The link's state, or null when the solver holds none (never linked, or an end died).
    const ConstraintLinkState* link(std::uint64_t a, std::uint64_t b) const
    {
        for (const auto& item : core().state)
            if (item.a == std::min(a, b) && item.b == std::max(a, b)) return &item;
        return nullptr;
    }
    void spawn(std::uint32_t k, const Particle& particle)
    {
        storage.reset(k, k + 1);
        for (auto axis = 0u; axis < 3; ++axis) {
            storage.position[axis][k] = particle.position[axis];
            storage.velocity[axis][k] = particle.velocity[axis];
        }
        storage.custom[solver.base + 3][k] = particle.invMass;
        storage.active[k] = 1;
        nextId = k + 2;
    }
};

struct Gpu {
    lfx_lsl::Context context;
    std::vector<lfx_lsl::float4> shapes;
    bool tethered = false; // as Cpu's
    Gpu()
    {
        context.Particles.resize(kCapacity);
        context.Named.assign(kCapacity * lfx_lsl::kNamedRows, {});
        context.Positions.resize(5 * kCapacity);
        context.Links.assign(4 + 9 * kCapacity, 0);
        context.Capacity = kCapacity;
        context.IdOffset = kIdOffset;
        context.PrevOffset = kPrevOffset;
        context.LinkOffset = kLinkOffset;
        context.RestOffset = kRestOffset;
        context.InvMassOffset = kInvMassOffset;
        context.RestScaleOffset = 0xffffffffu;
        context.TensionOffset = kTensionOffset;
        context.Compliance = static_cast<float>(kCompliance);
        context.BendCompliance = static_cast<float>(kBendCompliance);
        context.Damping = static_cast<float>(kDamping);
        context.BreakStretch = static_cast<float>(kBreakStretch);
        context.Relaxation = 1.5f;
        context.Iterations = kIterations;
        context.Substeps = kSubsteps;
        context.BreakEvents = 2 * kCapacity; // after the Emit Events and deaths
        context.FirstNew = 1;
    }
    // A word of a particle's named attributes.
    auto named(std::uint32_t particle, std::uint32_t word) -> lfx_lsl::uint&
    {
        auto& row = context.Named[particle * lfx_lsl::kNamedRows + word / 4];
        return word % 4 == 0 ? row.x : word % 4 == 1 ? row.y : word % 4 == 2 ? row.z : row.w;
    }
    // A GPU Spawn: zeroed named words, InvMass written, the ring cursor's absolute count advanced.
    void spawn(std::uint32_t k, const Particle& particle)
    {
        auto& p = context.Particles[k];
        p = {};
        LiberaParticleSetPosition(p, lfx_lsl::float3(static_cast<float>(particle.position[0]), static_cast<float>(particle.position[1]),
            static_cast<float>(particle.position[2])));
        LiberaParticleSetVelocity(p, lfx_lsl::float3(static_cast<float>(particle.velocity[0]), static_cast<float>(particle.velocity[1]),
            static_cast<float>(particle.velocity[2])));
        LiberaParticleSetLifetime(p, 1000.0f);
        LiberaParticleSetAlive(p, true);
        for (auto word = 0u; word < lfx_lsl::kNamedRows * 4; ++word) named(k, word) = 0;
        named(k, kInvMassOffset) = lfx_lsl::asuint(static_cast<float>(particle.invMass));
        context.SpawnTotal = k + 1;
    }
    template <class Kernel> void dispatch(Kernel kernel)
    {
        lfx_lsl::g = &context;
        for (auto i = 0u; i < kCapacity; ++i) kernel(lfx_lsl::uint3{i, 0, 0});
    }
    void begin()
    {
        context.Pass = 0;
        context.Events.assign(10 * kCapacity, lfx_lsl::LiberaParticleEmpty()); // an engine clears them every step
        dispatch(lfx_lsl::BeginMain);
    }
    // The Constraint that the next passes work for: 0, or 1 with link words of its own.
    void select(std::uint32_t constraint)
    {
        context.Further = constraint;
        context.LinkOffset = constraint == 0 ? kLinkOffset : kSecondLinkOffset;
        context.RestOffset = constraint == 0 ? kRestOffset : kSecondRestOffset;
    }
    // The links of a Constraint, before it solves (the first one's before Update): the link topology draws (one a class), built with the identify bit, as two-point strips whose
    // third vector's lane y is the source slot; then Reset, Gather a draw, Link.
    // from: the reach of its Stretch links (Bend links have a longer one).
    void topology(const std::vector<bool>& alive, std::uint32_t from = 1)
    {
        lfx_lsl::g = &context;
        context.Pass = 0;
        dispatch(lfx_lsl::ResetMain);
        for (auto reach = from; reach <= 2; ++reach) {
            const auto list = pairs(alive, reach, tethered);
            context.TopologyPoints.assign(std::max<std::size_t>(list.size() * 6, 3), lfx_lsl::float4(0, 0, 0, 0));
            context.TopologySegments.assign(std::max<std::size_t>(list.size(), 1), 0);
            context.TopologyCounters.assign(16, 0);
            for (auto index = std::size_t{}; index < list.size(); ++index) {
                // The build order of a GPU topology is not fixed: the pairs go in backwards.
                const auto& pair = list[list.size() - 1 - index];
                const auto first = static_cast<std::uint32_t>(index * 2);
                context.TopologyPoints[first * 3 + 2] = lfx_lsl::float4(0, static_cast<float>(pair[0]), 0, 0);
                context.TopologyPoints[(first + 1) * 3 + 2] = lfx_lsl::float4(0, static_cast<float>(pair[1]), 0, 0);
                context.TopologySegments[index] = first;
            }
            context.TopologyCounters[0] = static_cast<std::uint32_t>(list.size() * 2);
            context.TopologyCounters[1] = static_cast<std::uint32_t>(list.size());
            context.SegmentCapacity = static_cast<std::uint32_t>(context.TopologySegments.size());
            context.PointCapacity = static_cast<std::uint32_t>(context.TopologyPoints.size() / 3);
            context.LinkClass = reach == from ? 0 : tethered ? 2 : 1;
            for (auto s = 0u; s < list.size(); ++s) lfx_lsl::GatherMain(lfx_lsl::uint3{s, 0, 0});
        }
        dispatch(lfx_lsl::LinkMain);
    }
    // The link slot of k that names partner slot `partner` (its spawn id + 1), or -1.
    int slot(std::uint32_t k, std::uint32_t partner)
    {
        for (auto link = 0u; link < 8; ++link)
            if ((named(k, kLinkOffset + link) & 0x3fffffffu) == partner + 1) return static_cast<int>(link);
        return -1;
    }
    void solve(double dt)
    {
        context.DeltaTime = static_cast<float>(dt);
        context.SubstepTime = static_cast<float>(dt / kSubsteps);
        const auto passes = kSubsteps * kIterations;
        context.TopologyPoints = shapes; // an engine binds them in the place of the topology's points
        for (auto pass = 0u; pass < passes; ++pass) {
            context.Pass = pass;
            dispatch(lfx_lsl::SolveMain);
        }
        context.Pass = passes;
        dispatch(lfx_lsl::FinishMain);
    }
};

// The same Constraint Shapes for both: the CPU takes them from the Stretch link set, the GPU in TopologyPoints while it solves.
void shapes(Cpu& cpu, Gpu& gpu, const std::vector<ConstraintShape>& list, double radius = 0, double friction = 0)
{
    cpu.core().shapes = list;
    gpu.shapes.clear();
    for (const auto& shape : list) {
        gpu.shapes.push_back(lfx_lsl::float4(static_cast<float>(shape.center.x), static_cast<float>(shape.center.y), static_cast<float>(shape.center.z),
            static_cast<float>(static_cast<int>(shape.shape) + (shape.inside ? 4 : 0))));
        gpu.shapes.push_back(lfx_lsl::float4(static_cast<float>(shape.size.x), static_cast<float>(shape.size.y), static_cast<float>(shape.size.z), 0));
    }
    gpu.context.ShapeCount = static_cast<std::uint32_t>(list.size());
    gpu.context.CollideRadius = static_cast<float>(radius);
    gpu.context.CollideFriction = static_cast<float>(1 - std::pow(1 - friction, 1.0 / kSubsteps)); // GpuConstraints.Compile
}

// The shared Update: gravity on driven particles (and at step 10 a kick on k 23), then x += v dt. Newborns of this
// step are not updated (the CPU runs their birth Update with dt 0), so both solvers see the same inputs. Pinned
// particles have no velocity, so Update leaves them in place.
template <class Get, class Set>
void update(int step, double dt, const std::vector<bool>& driven, const std::vector<bool>& newborn, Get get, Set set)
{
    for (auto k = 0u; k < kCapacity; ++k) {
        double x[3], v[3];
        if (newborn[k] || !get(k, x, v)) continue;
        if (step == 10 && k == 23) v[0] += 60;
        if (driven[k]) v[1] += kGravity * dt;
        for (auto axis = 0u; axis < 3; ++axis) x[axis] += v[axis] * dt;
        set(k, x, v);
    }
}

double distance(const double* a, const double* b)
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// The links this step broke: the same pairs on both sides, each once, owned by its lower spawn id, with the same values.
std::size_t compareBreaks(const Cpu& cpu, const Gpu& gpu, int step)
{
    auto found = std::size_t{};
    for (auto index = 0u; index < 10 * kCapacity; ++index) {
        const auto& p = gpu.context.Events[index];
        if (!LiberaParticleGetAlive(p)) continue;
        const auto owner = index < 2 * kCapacity ? kCapacity : (index - 2 * kCapacity) / 8;
        check(owner < kCapacity, "a broken link is in the particle events", step, index);
        const auto a = static_cast<std::uint64_t>(LiberaParticleGetLifetime(p)), b = static_cast<std::uint64_t>(LiberaParticleGetRotation(p));
        check(a == owner + 1 && a < b, "the lower spawn id does not own the broken link", step, owner);
        ++found;
        const auto& breaks = cpu.core().breaks;
        const auto same = std::count_if(breaks.begin(), breaks.end(), [&](const auto& item) { return item.a == a && item.b == b; });
        check(same == 1, "the GPU broke a link the CPU did not", step, owner);
        if (same != 1) continue;
        const auto& item = *std::find_if(breaks.begin(), breaks.end(), [&](const auto& value) { return value.a == a && value.b == b; });
        const lfx_lsl::float3 middle = LiberaParticleGetPosition(p), direction = LiberaParticleGetVelocity(p);
        const double at[3] = {middle.x, middle.y, middle.z}, to[3] = {direction.x, direction.y, direction.z};
        check(distance(item.middle, at) < 2e-3 && distance(item.direction, to) < 1e-2, "a broken link's middle or direction differs", step, owner);
        check(std::abs(item.rest - LiberaParticleGetSize(p).x) < 1e-4 && std::abs(item.stretch - LiberaParticleGetAge(p)) < 2e-2,
            "a broken link's rest length or stretch differs", step, owner);
    }
    check(found == cpu.core().breaks.size(), "the CPU broke a link the GPU did not", step, 0);
    return found;
}

// One step of particles that are all older, on both sides: the topology, Update, the solvers.
void step(Cpu& cpu, Gpu& gpu, const double (&settings)[16], int index, double dt, const std::vector<bool>& driven, const std::vector<bool>& alive)
{
    const auto newborn = std::vector<bool>(kCapacity, false);
    cpu.topology(alive);
    cpu.configure(settings);
    if (cpu.solver.begin(cpu.storage, kCapacity) != liberafx::Result::Ok) std::abort();
    update(index, dt, driven, newborn,
        [&](std::uint32_t k, double* x, double* v) {
            for (auto axis = 0u; axis < 3 && alive[k]; ++axis) { x[axis] = cpu.storage.position[axis][k]; v[axis] = cpu.storage.velocity[axis][k]; }
            return static_cast<bool>(alive[k]);
        },
        [&](std::uint32_t k, const double* x, const double* v) {
            for (auto axis = 0u; axis < 3; ++axis) { cpu.storage.position[axis][k] = x[axis]; cpu.storage.velocity[axis][k] = v[axis]; }
        });
    if (cpu.solver.solve(0, cpu.storage, kCapacity, dt, cpu.nextId, &cpu.library) != liberafx::Result::Ok) std::abort();
    gpu.context.FirstNew = gpu.context.SpawnTotal + 1;
    gpu.begin();
    gpu.topology(alive);
    update(index, dt, driven, newborn,
        [&](std::uint32_t k, double* x, double* v) {
            const lfx_lsl::float3 position = LiberaParticleGetPosition(gpu.context.Particles[k]), velocity = LiberaParticleGetVelocity(gpu.context.Particles[k]);
            x[0] = position.x; x[1] = position.y; x[2] = position.z;
            v[0] = velocity.x; v[1] = velocity.y; v[2] = velocity.z;
            return static_cast<bool>(alive[k]);
        },
        [&](std::uint32_t k, const double* x, const double* v) {
            auto& p = gpu.context.Particles[k];
            LiberaParticleSetPosition(p, lfx_lsl::float3(static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2])));
            LiberaParticleSetVelocity(p, lfx_lsl::float3(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])));
        });
    gpu.solve(dt);
}

// The distance between particle k of the two solvers.
double apart(const Cpu& cpu, const Gpu& gpu, std::uint32_t k)
{
    const lfx_lsl::float3 position = LiberaParticleGetPosition(gpu.context.Particles[k]);
    const double at[3] = {cpu.storage.position[0][k], cpu.storage.position[1][k], cpu.storage.position[2][k]};
    const double other[3] = {position.x, position.y, position.z};
    return distance(at, other);
}

// RestScale on both sides: one link of 0.4 between two free particles, solved for a second. The link's length ends at
// 0.4 x the mean of what both values count as: a negative one is 0, a non-finite one is 1. The last case leaves the CPU
// channel at its start value (the GPU compiler writes 1 in Spawn).
void restScales()
{
    constexpr auto kRest = 0.4, kStep = 1.0 / 60;
    const double scales[][2] = {{1, 1}, {0.5, 1}, {0, 1}, {-1, 1}, {-3, 0.5}, {0.5, -3}, {kNaN, 1}, {1.5, -0.25}, {1, 1}};
    for (const auto& scale : scales) {
        const auto unwritten = &scale == &scales[std::size(scales) - 1];
        auto cpu = Cpu{true};
        auto gpu = Gpu{};
        gpu.context.RestScaleOffset = kRestScaleOffset;
        gpu.context.Damping = 0.5f;
        gpu.context.BreakStretch = 0;
        shapes(cpu, gpu, {});
        auto alive = std::vector<bool>(kCapacity, false);
        for (auto k = 0u; k < 2; ++k) {
            auto particle = Particle{};
            particle.position[0] = k * kRest;
            particle.invMass = 1;
            cpu.spawn(k, particle);
            if (!unwritten) cpu.storage.custom[0][k] = static_cast<float>(scale[k]);
            gpu.spawn(k, particle);
            gpu.named(k, kRestScaleOffset) = lfx_lsl::asuint(static_cast<float>(scale[k]));
            alive[k] = true;
        }
        const double settings[16] = {0, 1, 1 + 256, 1, kIterations, kSubsteps, kCompliance, kBendCompliance, 0.5, 0, 0, 0, 0, 0, 0, 0};
        const auto still = std::vector<bool>(kCapacity, false);
        for (auto index = 0; index < 60; ++index) {
            step(cpu, gpu, settings, index, kStep, still, alive);
            for (auto k = 0u; k < 2; ++k) check(apart(cpu, gpu, k) < 1e-4, "CPU and GPU positions differ with RestScale", index, k);
        }
        const auto counts = [](double value) { return std::isfinite(value) ? std::max(value, 0.0) : 1.0; };
        const auto length = std::abs(cpu.storage.position[0][0] - cpu.storage.position[0][1]);
        check(std::abs(length - kRest * .5 * (counts(scale[0]) + counts(scale[1]))) < 2e-3, "a link does not take its ends' mean RestScale", 60, 0);
    }
}

// Two older particles that come nearer are joined in step 5: the rest length is their distance after that step's Update.
void laterPair()
{
    constexpr auto kStep = 1.0 / 60;
    auto cpu = Cpu{};
    auto gpu = Gpu{};
    shapes(cpu, gpu, {});
    const auto still = std::vector<bool>(kCapacity, false);
    auto alive = still;
    for (auto k = 0u; k < 2; ++k) {
        auto particle = Particle{};
        particle.position[0] = k * 0.4;
        particle.velocity[0] = k == 0 ? 1 : 0;
        particle.invMass = 1;
        cpu.spawn(k, particle);
        gpu.spawn(k, particle);
        alive[k] = true;
    }
    const double settings[16] = {0, 1, 1 + 256, 0, kIterations, kSubsteps, kCompliance, kBendCompliance, kDamping, 0, 0, 0, 0, 0, 0, 0};
    // Without its links a step has no pairs: both particles look dead to the topology.
    const auto advance = [&](int index, bool joined) {
        cpu.topology(joined ? alive : still);
        cpu.configure(settings);
        if (cpu.solver.begin(cpu.storage, kCapacity) != liberafx::Result::Ok) std::abort();
        cpu.storage.position[0][0] += cpu.storage.velocity[0][0] * kStep;
        cpu.storage.position[0][1] += cpu.storage.velocity[0][1] * kStep;
        if (cpu.solver.solve(0, cpu.storage, kCapacity, kStep, cpu.nextId, &cpu.library) != liberafx::Result::Ok) std::abort();
        gpu.context.FirstNew = gpu.context.SpawnTotal + 1;
        gpu.begin();
        gpu.topology(joined ? alive : still);
        for (auto k = 0u; k < 2; ++k) {
            auto& p = gpu.context.Particles[k];
            auto position = LiberaParticleGetPosition(p);
            position.x += LiberaParticleGetVelocity(p).x * static_cast<float>(kStep);
            LiberaParticleSetPosition(p, position);
        }
        gpu.solve(kStep);
        for (auto k = 0u; k < 2; ++k) check(apart(cpu, gpu, k) < 1e-4, "CPU and GPU positions differ for a later pair", index, k);
    };
    for (auto index = 0; index < 5; ++index) advance(index, false);
    advance(5, true);
    const auto* state = cpu.link(1, 2);
    const auto slot = gpu.slot(0, 1);
    check(state && slot >= 0 && std::abs(state->rest - 0.3) < 1e-5 &&
        std::abs(lfx_lsl::asfloat(gpu.named(0, kRestOffset + static_cast<std::uint32_t>(slot))) - 0.3f) < 1e-5f,
        "a pair of older particles does not rest at the distance after Update", 5, 0);
}

// Tethers (#174): a rope as long as the capacity, in few iterations, goes no farther from its pinned first particle than it was
// born, and that particle keeps its links although all others hang on it. A tether never breaks and gives no Tension.
void tethers()
{
    constexpr auto kStep = 1.0 / 60, kGap = 0.1;
    const auto reach = [&](bool tethered) {
        auto cpu = Cpu{};
        auto gpu = Gpu{};
        cpu.tethered = gpu.tethered = true;
        gpu.context.BreakStretch = 0;
        gpu.context.TetherLength = tethered ? 1.0f : 1000.0f;
        shapes(cpu, gpu, {});
        auto alive = std::vector<bool>(kCapacity, true), driven = alive;
        driven[0] = false;
        for (auto k = 0u; k < kCapacity; ++k) {
            auto particle = Particle{};
            particle.position[0] = k * kGap;
            particle.invMass = k == 0 ? 0 : 1;
            cpu.spawn(k, particle);
            gpu.spawn(k, particle);
        }
        const double settings[16] = {0, 1, 1 + 256, 0, kIterations, kSubsteps, 0, 0, kDamping, 0, 0, 0, 0, 0, 0, 0};
        auto farthest = 0.0;
        cpu.tetherLength = gpu.context.TetherLength;
        for (auto index = 0; index < 120; ++index) {
            step(cpu, gpu, settings, index + 100, kStep, driven, alive);
            for (auto k = 1u; k < kCapacity; ++k) {
                check(apart(cpu, gpu, k) < 5e-3, "CPU and GPU positions differ with tethers", index, k);
                const double root[3] = {}, at[3] = {cpu.storage.position[0][k], cpu.storage.position[1][k], cpu.storage.position[2][k]};
                if (index == 119) farthest = std::max(farthest, distance(root, at) / (k * kGap));
            }
        }
        check(cpu.core().ignored == 0 && cpu.link(1, 2) && cpu.link(1, 2)->kind == liberafx::cpu_particle_detail::ConstraintLinkKind::Stretch && gpu.slot(0, 1) == 0 &&
            gpu.slot(0, 2) < 0 && gpu.slot(5, 0) == 0, "the first particle of the rope lost its links to the tethers", 120, 0);
        return farthest;
    };
    const auto with = reach(true), without = reach(false);
    std::printf("tethered rope: %.3f of its length from the first particle, %.3f with tethers that are too long\n", with, without);
    check(with < 1.03 && without > with + 0.02, "tethers do not hold the rope", 120, 0);
}

// A second Constraint below the first: pairs of its own (two apart), softer, with a floor of its own that is higher. Both sides
// agree, the lower floor wins, and Tension is the largest of the two.
void twoConstraints()
{
    constexpr auto kStep = 1.0 / 60, kHigh = -0.2;
    auto cpu = Cpu{false, 2};
    auto gpu = Gpu{};
    gpu.context.BreakStretch = 0;
    const auto low = ConstraintShape{CollideShape::Plane, false, {0, -0.3, 0}, {0, 1, 0}};
    const auto high = ConstraintShape{CollideShape::Plane, false, {0, kHigh, 0}, {0, 1, 0}};
    auto alive = std::vector<bool>(kCapacity, false), driven = alive;
    for (auto k = 0u; k < kStrand; ++k) {
        auto particle = Particle{};
        particle.position[0] = k * 0.12;
        particle.invMass = k == 0 ? 0 : 1;
        cpu.spawn(k, particle);
        gpu.spawn(k, particle);
        alive[k] = true;
        driven[k] = k != 0;
    }
    const double settings[2][16] = {{0, 1, 1 + 256, 0, kIterations, kSubsteps, 0, kBendCompliance, kDamping, 0, 0, 0, 0, 0, 0, 0},
        {1, 0, 1, 0, kIterations, kSubsteps, 1e-4, 0, kDamping, 0, 0, 0, 0, 0, 0, 0}};
    const auto newborn = std::vector<bool>(kCapacity, false);
    auto largest = 0.0, lowest = 0.0, most = 0.0;
    for (auto index = 0; index < 90; ++index) {
        cpu.topology(alive);
        cpu.configure(settings[0], 0);
        cpu.configure(settings[1], 1);
        cpu.solver.cards[1].core.shapes = {high};
        if (cpu.solver.begin(cpu.storage, kCapacity) != liberafx::Result::Ok) std::abort();
        update(index + 100, kStep, driven, newborn,
            [&](std::uint32_t k, double* x, double* v) {
                for (auto axis = 0u; axis < 3 && alive[k]; ++axis) { x[axis] = cpu.storage.position[axis][k]; v[axis] = cpu.storage.velocity[axis][k]; }
                return static_cast<bool>(alive[k]);
            },
            [&](std::uint32_t k, const double* x, const double* v) {
                for (auto axis = 0u; axis < 3; ++axis) { cpu.storage.position[axis][k] = x[axis]; cpu.storage.velocity[axis][k] = v[axis]; }
            });
        shapes(cpu, gpu, {low});
        gpu.context.FirstNew = gpu.context.SpawnTotal + 1;
        gpu.select(0);
        gpu.begin();
        gpu.topology(alive);
        update(index + 100, kStep, driven, newborn,
            [&](std::uint32_t k, double* x, double* v) {
                const lfx_lsl::float3 position = LiberaParticleGetPosition(gpu.context.Particles[k]), velocity = LiberaParticleGetVelocity(gpu.context.Particles[k]);
                x[0] = position.x; x[1] = position.y; x[2] = position.z;
                v[0] = velocity.x; v[1] = velocity.y; v[2] = velocity.z;
                return static_cast<bool>(alive[k]);
            },
            [&](std::uint32_t k, const double* x, const double* v) {
                auto& p = gpu.context.Particles[k];
                LiberaParticleSetPosition(p, lfx_lsl::float3(static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2])));
                LiberaParticleSetVelocity(p, lfx_lsl::float3(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])));
            });
        gpu.context.Compliance = 0;
        for (auto card = std::size_t{}; card < 2; ++card)
            if (cpu.solver.solve(card, cpu.storage, kCapacity, kStep, cpu.nextId, &cpu.library) != liberafx::Result::Ok) std::abort();
        gpu.solve(kStep);
        gpu.select(1);
        gpu.context.Compliance = 1e-4f;
        gpu.shapes[0].y = static_cast<float>(kHigh);
        gpu.topology(alive, 2);
        gpu.solve(kStep);
        for (auto k = 0u; k < kStrand; ++k) {
            const auto error = apart(cpu, gpu, k);
            largest = std::max(largest, error);
            lowest = std::min(lowest, static_cast<double>(cpu.storage.position[1][k]));
            const auto tension = static_cast<double>(cpu.storage.custom[4][k]);
            most = std::max(most, tension);
            check(error < 2e-3, "CPU and GPU positions differ with two Constraints", index, k);
            check(std::abs(tension - lfx_lsl::asfloat(gpu.named(k, kTensionOffset))) < 2e-2, "Tension of two Constraints differs", index, k);
            check(tension + 1e-6 >= cpu.solver.cards[0].core.tension[k] && tension + 1e-6 >= cpu.solver.cards[1].core.tension[k], "Tension is not the largest", index, k);
        }
    }
    check(lowest > kHigh - 1e-3 && lowest < kHigh + 1e-3, "the floor of the lower Constraint does not win", 90, 0);
    check(gpu.slot(0, 1) >= 0 && most > 0, "the first Constraint has no links", 90, 0);
    std::printf("two constraints parity: max position error %.3g m\n", largest);
}

// Two ropes fall on (or inside) each kind of shape: one pinned at its first particle, one free. Both sides agree, and every
// linked particle that can move keeps the radius from a single shape.
void collideShapes()
{
    constexpr auto kStep = 1.0 / 60;
    const auto plane = ConstraintShape{CollideShape::Plane, false, {0, -0.3, 0}, {0.6, 0.8, 0}};
    const auto ball = ConstraintShape{CollideShape::Sphere, false, {0.31, -0.35, 0.02}, {0.25, 0, 0}};
    const auto box = ConstraintShape{CollideShape::Box, false, {0.3, -0.4, 0.05}, {0.2, 0.15, 0.3}};
    const auto room = ConstraintShape{CollideShape::Box, true, {0.35, 0, 0.1}, {0.5, 0.25, 0.4}};
    const auto bowl = ConstraintShape{CollideShape::Sphere, true, {0.35, 0.1, 0.1}, {0.55, 0, 0}};
    struct Case {
        const char* name;
        std::vector<ConstraintShape> shapes;
        double radius, friction;
    };
    const Case cases[] = {{"plane", {plane}, 0, 0}, {"plane with friction", {plane}, 0, 0.5}, {"sphere", {ball}, 0, 0},
        {"sphere with radius and friction", {ball}, 0.05, 0.3}, {"box", {box}, 0, 0}, {"box with radius and friction", {box}, 0.03, 1},
        {"inside a box", {room}, 0.02, 0.2}, {"inside a sphere", {bowl}, 0.02, 0}, {"two shapes", {ball, plane}, 0.01, 0.1}};
    for (const auto& item : cases) {
        auto cpu = Cpu{};
        auto gpu = Gpu{};
        gpu.context.BreakStretch = 0;
        shapes(cpu, gpu, item.shapes, item.radius, item.friction);
        auto alive = std::vector<bool>(kCapacity, false), driven = alive;
        for (auto k = 0u; k < 2 * kStrand; ++k) {
            auto particle = Particle{};
            particle.position[0] = (k % kStrand) * 0.12 + 0.01;
            particle.position[1] = 0.02;
            particle.position[2] = k < kStrand ? 0 : 0.15;
            particle.invMass = k == 0 ? 0 : 1;
            cpu.spawn(k, particle);
            gpu.spawn(k, particle);
            alive[k] = true;
            driven[k] = k != 0;
        }
        const double settings[16] = {0, 1, 1 + 256, 0, kIterations, kSubsteps, kCompliance, kBendCompliance, kDamping, 0, 0, 0,
            item.radius, item.friction, 0, 0};
        auto largest = 0.0;
        auto touched = false;
        const auto before = failures;
        for (auto index = 0; index < 60; ++index) {
            step(cpu, gpu, settings, index, kStep, driven, alive);
            for (auto k = 0u; k < 2 * kStrand; ++k) {
                const auto error = apart(cpu, gpu, k);
                largest = std::max(largest, error);
                check(error < 2e-3, "CPU and GPU positions differ on a Constraint Shape", index, k);
                if (k == 0 || index < 2 || item.shapes.size() != 1) continue;
                const auto& shape = item.shapes[0];
                const auto contact = liberafx::collide_node_detail::collideContact<double>(shape.shape, shape.inside,
                    {cpu.storage.position[0][k], cpu.storage.position[1][k], cpu.storage.position[2][k]}, shape.center, shape.size);
                check(contact.distance > item.radius - 1e-4, "a linked particle passed a Constraint Shape", index, k);
                touched = touched || contact.distance < item.radius + 1e-3;
            }
        }
        check(touched || item.shapes.size() != 1, "no particle reached the Constraint Shape", 60, 0);
        if (failures != before) std::fprintf(stderr, "... on: %s\n", item.name);
        std::printf("constraint shape parity, %s: max position error %.3g m\n", item.name, largest);
    }
}
// Compares the shared formulas of Core/Shared/Vm/ConstraintFormulas.lsl in double and in float over edge cases,
// and verifies that the C++ float instantiation matches the generated .lsl text bit for bit.
void sharedFormulaEdgeCases()
{
    namespace cf = liberafx::constraint_formula;
    using D3 = liberafx::gpu_reference::Float3<double>;
    using D4 = liberafx::gpu_reference::Float4<double>;
    using F3 = liberafx::gpu_reference::Float3<float>;
    using F4 = liberafx::gpu_reference::Float4<float>;
    // Tolerance in metres: float has 24-bit mantissa (~1.19e-7 relative). Over coordinates and sizes around 1 m,
    // cancellation in (x - start), (len - rest) and normal division differs from double by at most a few ULPs (< 1e-6 m).
    // 1e-5 m (0.01 mm) is 10x tighter than the 0.1 mm contact skin and 200x tighter than the solver parity bound.
    constexpr double kToleranceMetres = 1e-5;
    auto sameBits = [](const auto& a, const auto& b) {
        static_assert(sizeof(a) == sizeof(b));
        return std::memcmp(&a, &b, sizeof(a)) == 0;
    };
    auto toF3 = [](const D3& v) { return F3{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; };
    auto toF4 = [](const D4& v) { return F4{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z), static_cast<float>(v.w)}; };
    auto toLsl3 = [](const F3& v) { return lfx_lsl::float3{v.x, v.y, v.z}; };
    auto toLsl4 = [](const F4& v) { return lfx_lsl::float4{v.x, v.y, v.z, v.w}; };
    auto near3 = [&](const D3& a, const F3& b, const char* what) {
        const double da[3] = {a.x, a.y, a.z}, db[3] = {b.x, b.y, b.z};
        check(distance(da, db) < kToleranceMetres, what, -1, 0);
    };

    // Zero length and near-zero vectors in Direction.
    for (const D3& v : {D3{0, 0, 0}, D3{1e-7, -2e-7, 1e-7}, D3{0, 2, 0}, D3{0.6, 0.8, 0.0}}) {
        const auto dRes = cf::LiberaConstraintDirection<double>(v);
        const auto fRes = cf::LiberaConstraintDirection<float>(toF3(v));
        const auto gRes = lfx_lsl::LiberaConstraintDirection(toLsl3(toF3(v)));
        check(sameBits(fRes, gRes), "Direction float differs from .lsl", -1, 0);
        near3(dRes, fRes, "Direction double/float edge mismatch");
    }

    // Contact: zero-length sphere center, zero-normal plane, inside and outside a box near an edge.
    struct ContactCase {
        std::uint32_t kind;
        bool inside;
        D3 pos, center, size;
    };
    const ContactCase contacts[] = {
        {0u, false, {1.0, -0.2, 3.0}, {1.0, 0.0, 3.0}, {0.0, 0.0, 0.0}},
        {0u, false, {0.5, 0.25, -0.5}, {0.0, -0.3, 0.0}, {0.6, 0.8, 0.0}},
        {1u, false, {2.0, 3.0, 4.0}, {2.0, 3.0, 4.0}, {0.5, 0.0, 0.0}},
        {1u, true, {2.0, 3.0, 4.0}, {2.0, 3.0, 4.0}, {0.5, 0.0, 0.0}},
        {1u, false, {0.31, -0.15, 0.02}, {0.31, -0.35, 0.02}, {0.25, 0.0, 0.0}},
        {2u, true, {0.499, 0.498, 0.1}, {0.0, 0.0, 0.0}, {0.5, 0.5, 0.5}},
        {2u, true, {-0.498, -0.499, 0.1}, {0.0, 0.0, 0.0}, {0.5, 0.5, 0.5}},
        {2u, false, {0.499, 0.498, 0.1}, {0.0, 0.0, 0.0}, {0.5, 0.5, 0.5}},
        {2u, false, {0.502, 0.503, 0.1}, {0.0, 0.0, 0.0}, {0.5, 0.5, 0.5}},
    };
    for (const auto& c : contacts) {
        const auto dRes = cf::LiberaConstraintContact<double>(c.kind, c.inside, c.pos, c.center, c.size);
        const auto fRes = cf::LiberaConstraintContact<float>(c.kind, c.inside, toF3(c.pos), toF3(c.center), toF3(c.size));
        const auto gRes = lfx_lsl::LiberaConstraintContact(c.kind, c.inside, toLsl3(toF3(c.pos)), toLsl3(toF3(c.center)), toLsl3(toF3(c.size)));
        check(sameBits(fRes, gRes), "Contact float differs from .lsl", -1, c.kind);
        near3({dRes.x, dRes.y, dRes.z}, {fRes.x, fRes.y, fRes.z}, "Contact normal double/float mismatch");
        check(std::abs(dRes.w - fRes.w) < kToleranceMetres, "Contact distance double/float mismatch", -1, c.kind);

        for (const double radius : {0.0, 0.05}) {
            const auto dPush = cf::LiberaConstraintPushOut<double>(c.pos, dRes, radius);
            const auto fPush = cf::LiberaConstraintPushOut<float>(toF3(c.pos), fRes, static_cast<float>(radius));
            const auto gPush = lfx_lsl::LiberaConstraintPushOut(toLsl3(toF3(c.pos)), toLsl4(fRes), static_cast<float>(radius));
            check(sameBits(fPush, gPush), "PushOut float differs from .lsl", -1, c.kind);
            near3(dPush, fPush, "PushOut double/float mismatch");
        }
    }

    // Friction: zero friction, partial friction, full friction, moving and still surfaces.
    for (const double share : {0.0, 0.5, 1.0}) {
        for (const D3& carried : {D3{0.0, 0.0, 0.0}, D3{0.05, 0.0, -0.02}}) {
            const D3 start{0.0, 0.0, 0.0}, x{0.3, 0.05, -0.2}, normal{0.6, 0.8, 0.0};
            const auto dRes = cf::LiberaConstraintFriction<double>(start, x, carried, normal, share);
            const auto fRes = cf::LiberaConstraintFriction<float>(toF3(start), toF3(x), toF3(carried), toF3(normal), static_cast<float>(share));
            const auto gRes = lfx_lsl::LiberaConstraintFriction(toLsl3(toF3(start)), toLsl3(toF3(x)), toLsl3(toF3(carried)), toLsl3(toF3(normal)),
                static_cast<float>(share));
            check(sameBits(fRes, gRes), "Friction float differs from .lsl", -1, 0);
            near3(dRes, fRes, "Friction double/float mismatch");
            if (share == 0.0) {
                check(sameBits(dRes, x), "Zero friction moved double particle", -1, 0);
                check(sameBits(fRes, toF3(x)), "Zero friction moved float particle", -1, 0);
            }
        }
    }

    // Link step: zero length, pinned both ends, pinned i, zero compliance, large compliance.
    struct LinkCase {
        D3 d;
        double len, rest, wi, wj, alpha, relaxation, multiplier;
    };
    const LinkCase links[] = {
        {{0.0, 0.0, 0.0}, 0.0, 0.5, 1.0, 1.0, 0.0, 1.5, 0.0},
        {{0.6, 0.8, 0.0}, 1.0, 0.5, 0.0, 0.0, 0.0, 1.5, 0.0},
        {{0.6, 0.8, 0.0}, 1.0, 0.5, 0.0, 1.0, 0.0, 1.5, 0.0},
        {{0.6, 0.8, 0.0}, 1.0, 0.5, 1.0, 0.5, 0.0, 1.5, 0.0},
        {{0.6, 0.8, 0.0}, 1.0, 0.5, 1.0, 0.5, 1.0e6, 1.5, -0.1},
        {{0.3, -0.4, 0.5}, std::sqrt(0.5), 0.7, 1.0, 1.0, 1.0e6, 0.75, 0.05},
    };
    for (const auto& l : links) {
        const auto dRes = cf::LiberaConstraintLinkStep<double>(l.d, l.len, l.rest, l.wi, l.wj, l.alpha, l.relaxation, l.multiplier);
        const auto fRes = cf::LiberaConstraintLinkStep<float>(toF3(l.d), static_cast<float>(l.len), static_cast<float>(l.rest),
            static_cast<float>(l.wi), static_cast<float>(l.wj), static_cast<float>(l.alpha), static_cast<float>(l.relaxation),
            static_cast<float>(l.multiplier));
        const auto gRes = lfx_lsl::LiberaConstraintLinkStep(toLsl3(toF3(l.d)), static_cast<float>(l.len), static_cast<float>(l.rest),
            static_cast<float>(l.wi), static_cast<float>(l.wj), static_cast<float>(l.alpha), static_cast<float>(l.relaxation),
            static_cast<float>(l.multiplier));
        check(sameBits(fRes, gRes), "LinkStep float differs from .lsl", -1, 0);
        near3({dRes.x, dRes.y, dRes.z}, {fRes.x, fRes.y, fRes.z}, "LinkStep correction double/float mismatch");
        check(std::abs(dRes.w - fRes.w) < kToleranceMetres, "LinkStep multiplier double/float mismatch", -1, 0);
    }
}
}

int main()
{
    sharedFormulaEdgeCases();
    restScales();
    laterPair();
    tethers();
    twoConstraints();
    collideShapes();
    auto cpu = Cpu{};
    auto gpu = Gpu{};
    shapes(cpu, gpu, {{CollideShape::Plane, false, {0, kFloor, 0}, {0, 1, 0}}});
    auto particles = std::vector<Particle>(kCapacity);
    auto driven = std::vector<bool>(kCapacity, false);
    auto alive = std::vector<bool>(kCapacity, false);
    // The initial burst (k 0-24).
    for (auto k = 0u; k < 25; ++k) {
        const auto strand = k / kStrand, along = k % kStrand;
        auto particle = Particle{};
        particle.position[0] = along * 0.15;
        particle.position[1] = strand == 0 ? (along % 2) * 0.1 : 0.0; // a zig-zag gives the pinned rope slack
        particle.position[2] = strand * 0.5;
        particle.invMass = 1;
        if (k == 0 || k == 5 || k == 12 || k == 18) particle.invMass = 0;
        if (k == 6) particle.invMass = kNaN;
        if (k == 8) particle.invMass = -1;
        if (k == 10) particle.invMass = 0.5;
        particle.driven = particle.invMass > 0 && k != 24;
        if (k == 24) particle.velocity[0] = 1; // drifts at a constant velocity, without gravity
        particles[k] = particle;
        driven[k] = particle.driven;
        alive[k] = true;
    }
    for (auto k = 0u; k < 25; ++k) {
        cpu.spawn(k, particles[k]);
        gpu.spawn(k, particles[k]);
    }
    auto firstNew = std::uint64_t{1};
    auto newborn = std::vector<bool>(kCapacity, false);
    for (auto k = 0u; k < 25; ++k) newborn[k] = true;
    auto maxPositionError = 0.0, maxVelocityError = 0.0;
    auto velocity16 = 0.0;
    auto broken = std::size_t{};
    for (auto step = 0; step < static_cast<int>(kSteps); ++step) {
        const auto dt = step == 45 ? 0.0 : 1.0 / 60;
        if (step == 30) {
            for (const auto k : {14u, 15u, 17u}) {
                alive[k] = false;
                cpu.storage.active[k] = 0;
                LiberaParticleSetAlive(gpu.context.Particles[k], false);
            }
        }
        if (step == 60) {
            // k 25 is born 0.2 ahead of k 24, which stands still from now on: the GPU measures the distance of the birth at the
            // start of the step, the CPU at its end (its particles do not move in the step of their birth).
            cpu.storage.velocity[0][24] = 0;
            LiberaParticleSetVelocity(gpu.context.Particles[24], lfx_lsl::float3(0, 0, 0));
            auto particle = Particle{};
            for (auto axis = 0u; axis < 3; ++axis) particle.position[axis] = cpu.storage.position[axis][24];
            particle.position[0] += 0.2;
            particle.invMass = 1;
            particle.driven = true;
            particles[25] = particle;
            driven[25] = true;
            alive[25] = true;
            newborn[25] = true;
            firstNew = cpu.nextId;
            gpu.spawn(25, particle);
        }
        // CPU: begin (before Update), Update, the newborn's Spawn, solve.
        const double settings[16] = {0, 1, 1 + 256, 0, kIterations, kSubsteps, kCompliance, kBendCompliance, kDamping, kBreakStretch, 0, 0,
            0, 0, 0, 0};
        cpu.topology(alive);
        cpu.configure(settings);
        if (cpu.solver.begin(cpu.storage, kCapacity) != liberafx::Result::Ok) std::abort();
        update(step, dt, driven, newborn,
            [&](std::uint32_t k, double* x, double* v) {
                if (!cpu.storage.active[k]) return false;
                for (auto axis = 0u; axis < 3; ++axis) {
                    x[axis] = cpu.storage.position[axis][k];
                    v[axis] = cpu.storage.velocity[axis][k];
                }
                return true;
            },
            [&](std::uint32_t k, const double* x, const double* v) {
                for (auto axis = 0u; axis < 3; ++axis) {
                    cpu.storage.position[axis][k] = x[axis];
                    cpu.storage.velocity[axis][k] = v[axis];
                }
            });
        if (step == 60) cpu.spawn(25, particles[25]);
        if (cpu.solver.solve(0, cpu.storage, kCapacity, dt, firstNew, &cpu.library) != liberafx::Result::Ok) std::abort();
        // GPU: Begin (after Spawn), the links, Update, Solve, Finish.
        gpu.context.FirstNew = static_cast<std::uint32_t>(firstNew);
        firstNew = cpu.nextId;
        gpu.begin();
        gpu.topology(alive);
        update(step, dt, driven, newborn,
            [&](std::uint32_t k, double* x, double* v) {
                const auto& p = gpu.context.Particles[k];
                if (!LiberaParticleGetAlive(p)) return false;
                const lfx_lsl::float3 position = LiberaParticleGetPosition(p), velocity = LiberaParticleGetVelocity(p);
                x[0] = position.x; x[1] = position.y; x[2] = position.z;
                v[0] = velocity.x; v[1] = velocity.y; v[2] = velocity.z;
                return true;
            },
            [&](std::uint32_t k, const double* x, const double* v) {
                auto& p = gpu.context.Particles[k];
                LiberaParticleSetPosition(p, lfx_lsl::float3(static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2])));
                LiberaParticleSetVelocity(p, lfx_lsl::float3(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])));
            });
        gpu.solve(dt);
        broken += compareBreaks(cpu, gpu, step);
        std::fill(newborn.begin(), newborn.end(), false);

        // Compare every live particle and its links.
        for (auto k = 0u; k < kCapacity; ++k) {
            check(static_cast<bool>(cpu.storage.active[k]) == alive[k] && LiberaParticleGetAlive(gpu.context.Particles[k]) == alive[k],
                "liveness", step, k);
            if (!alive[k]) continue;
            const auto& p = gpu.context.Particles[k];
            const lfx_lsl::float3 position = LiberaParticleGetPosition(p), velocity = LiberaParticleGetVelocity(p);
            const double gx[3] = {position.x, position.y, position.z};
            const double gv[3] = {velocity.x, velocity.y, velocity.z};
            double cx[3], cv[3];
            for (auto axis = 0u; axis < 3; ++axis) {
                cx[axis] = cpu.storage.position[axis][k];
                cv[axis] = cpu.storage.velocity[axis][k];
            }
            const auto positionError = distance(cx, gx), velocityError = distance(cv, gv);
            maxPositionError = std::max(maxPositionError, positionError);
            maxVelocityError = std::max(maxVelocityError, velocityError);
            check(positionError < 2e-3, "CPU and GPU positions differ", step, k);
            check(velocityError < 5e-2, "CPU and GPU velocities differ", step, k);
            // The links of k: neighbours (reach 1) and Bend links (reach 2) inside k's strand. The GPU keeps them in
            // link slots sorted by partner. Both carry rest and broken state; a link the CPU dropped because an end
            // died has no GPU slot either.
            for (const auto reach : {1, 2}) {
                for (const auto sign : {-1, 1}) {
                    const auto partner = static_cast<std::int64_t>(k) + sign * reach;
                    if (partner < 0 || partner / kStrand != static_cast<std::int64_t>(k) / kStrand) continue;
                    const auto slot = gpu.slot(k, static_cast<std::uint32_t>(partner));
                    const auto gpuRest = slot < 0 ? -1.0
                        : static_cast<double>(lfx_lsl::asfloat(gpu.named(k, kRestOffset + slot)));
                    const auto* state = cpu.link(k + 1, static_cast<std::uint64_t>(partner) + 1);
                    // CPU: no state = not linked (an end is dead or not born yet); broken; or a captured rest length.
                    const auto same = !state ? gpuRest < -0.5 || !alive[static_cast<std::size_t>(partner)]
                        : state->broken ? gpuRest < -1.5 : std::abs(state->rest - gpuRest) < 1e-4;
                    check(same, "CPU and GPU link state differs", step, k);
                    if (slot >= 0) {
                        const auto bend = (gpu.named(k, kLinkOffset + slot) >> 30) == 1;
                        check(bend == (reach == 2), "the GPU link has the wrong class", step, k);
                    }
                }
            }
            if (dt > 0) {
                const auto gpuTension = static_cast<double>(lfx_lsl::asfloat(gpu.named(k, kTensionOffset)));
                check(std::abs(gpuTension - cpu.storage.custom[4][k]) < 2e-2, "CPU and GPU Tension differ", step, k);
            }
            if (dt > 0 && gx[1] < kFloor - 1e-4) {
                // Only a particle without live links may pass the plane (Update alone moves it).
                auto linked = false;
                for (auto link = 0u; link < 8; ++link) {
                    const auto rest = lfx_lsl::asfloat(gpu.named(k, kRestOffset + link));
                    linked = linked || (gpu.named(k, kLinkOffset + link) != 0 && rest > 0);
                }
                check(!linked || particles[k].invMass <= 0 || !std::isfinite(particles[k].invMass), "a linked particle passed the Plane shape", step, k);
            }
        }
        // Semantics both share (checked on CPU; the comparison above carries them to GPU).
        for (const auto k : {0u, 5u, 6u, 8u, 12u, 18u}) {
            // The CPU stores float positions (#144 stage 4): a pinned particle keeps its spawn position rounded once.
            const double spawned[3] = {static_cast<float>(particles[k].position[0]), static_cast<float>(particles[k].position[1]),
                static_cast<float>(particles[k].position[2])};
            check(distance(spawned, std::array<double, 3>{cpu.storage.position[0][k], cpu.storage.position[1][k],
                cpu.storage.position[2][k]}.data()) == 0, "a pinned particle (InvMass 0, negative or NaN) moved", step, k);
        }
        if (step < 60) {
            // k 24 has no live link: Update alone moves it (no solver velocity, no damping).
            check(cpu.storage.velocity[0][24] == 1 && LiberaParticleGetVelocity(gpu.context.Particles[24]).x == 1.0f,
                "an unlinked particle was solved or damped", step, 24);
        }
        if (step >= 60) {
            const auto* state = cpu.link(25, 26);
            check(state && gpu.slot(24, 25) >= 0 && std::abs(state->rest - 0.2) < 1e-6, "the newborn is not linked at the distance of its birth", step, 25);
        }
        if (step >= 30) {
            // k 16's partners 14, 15 and 17 died: the solver drops those links and k 16 moves with Update only.
            for (const auto partner : {14u, 15u, 17u})
                check(!cpu.link(17, partner + 1), "a link to a dead partner is kept", step, 16);
            if (step > 30 && dt > 0)
                check(cpu.storage.velocity[1][16] == static_cast<float>(velocity16 + kGravity * dt), "a particle without links was solved", step, 16);
        }
        if (step >= 10) {
            const auto* near = cpu.link(23, 24);
            const auto* far = cpu.link(22, 24);
            check(near && near->broken && far && far->broken, "the kicked links did not break", step, 23);
        }
        velocity16 = cpu.storage.velocity[1][16];
    }
    // The rope hanging from the NaN and negative pins really swings down; the plane holds the long rope's end.
    check(cpu.storage.position[1][11] < -0.1, "the hanging rope does not swing down", kSteps, 11);
    check(std::abs(cpu.storage.position[1][22] - kFloor) < 0.2 && cpu.storage.position[1][22] >= kFloor - 1e-6, "the plane does not hold the rope", kSteps, 22);
    check(broken == cpu.core().broke && broken >= 2, "the links broken in all steps differ", kSteps, 23);
    std::printf("constraint parity: %zu broken links\n", broken);
    std::printf("constraint parity: %u steps, max position error %.3g m, max velocity error %.3g m/s\n", kSteps, maxPositionError, maxVelocityError);
    if (failures != 0) {
        std::fprintf(stderr, "%d constraint parity checks failed\n", failures);
        return 1;
    }
    return 0;
}
