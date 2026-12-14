// Constraint Solver CPU/GPU parity (#108, docs/design/constraints.md). The GPU kernels are the shared shader
// source itself (Runtime/Shared/Shaders/GpuConstraint/GpuConstraint.lsl, which the Shader SDK turns into the
// Unreal, Unity and Godot shaders), compiled here as C++ through a small HLSL shim and dispatched one thread at a
// time like an engine does: Spawn -> Begin -> Update -> Solve x (Substeps x Iterations) -> Finish. The CPU side is
// the CPU particle solver (LbCpuParticleConstraints.cpp) on the same particles, its links (#193: a topology's link
// list) set to the pairs the GPU kernel's Chain pattern joins (the GPU moves to topology links in #193 stage C). Both get the same Update, so any
// difference is the solvers'. GPU math is float, CPU math double: results agree within a tolerance.
//
// The setup (Chain, strand 6, Bend, 4 substeps x 4 iterations, Break Stretch 1.5, 32 slots):
//   k 0-5    a slack rope pinned at both ends (InvMass 0), sagging under gravity;
//   k 6-11   a hanging rope pinned by a non-finite InvMass (k 6) and a negative one (k 8), k 10 at InvMass 0.5;
//   k 12-17  a rope pinned at k 12 whose particles 14, 15 and 17 die at step 30, so 16 loses every link;
//   k 18-23  a rope pinned at k 18 whose end k 23 is kicked away at step 10 (in Update), so its links break;
//   k 24     alone (its partner k 25 is not born yet), falling freely; k 25 is born at step 60 below it and links.
// Step 45 has dt = 0 (links only bind). Each step compares positions, velocities and the link words.
#include "../Core/CpuParticles/LbCpuParticlesInternal.h"
#include "../Core/LbRibbonTopologyInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <memory>
#include <vector>

// The HLSL subset GpuConstraint.lsl uses, in C++. LIBERA_* intrinsics read one global dispatch context.
namespace lfx_lsl {
using uint = std::uint32_t;
struct uint3 {
    uint x, y, z;
};
struct uint4 {
    uint x, y, z, w;
};
struct float3 {
    float x, y, z;
    float3() = default;
    float3(float a, float b, float c) : x(a), y(b), z(c) {}
};
inline float3 operator+(float3 a, float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline float3 operator-(float3 a, float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float3 operator*(float3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float3 operator/(float3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline float3& operator+=(float3& a, float3 b) { return a = a + b; }
struct float4 {
    union {
        float3 xyz;
        struct {
            float x, y, z, w;
        };
    };
    float4() = default;
    float4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    float4(float3 v, float d) : x(v.x), y(v.y), z(v.z), w(d) {}
};
inline bool isfinite(float v) { return std::isfinite(v); }
inline float length(float3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
inline uint max(uint a, uint b) { return a > b ? a : b; }
inline float saturate(float v) { return v < 0 ? 0.0f : (v > 1 ? 1.0f : v); }
inline float asfloat(uint v) { float f; std::memcpy(&f, &v, sizeof f); return f; }
inline uint asuint(float v) { uint u; std::memcpy(&u, &v, sizeof u); return u; }

#define LIBERA_DECLARATIONS                                                                                 \
    struct Context {                                                                                        \
        std::vector<LiberaConstraintParticle> Particles;                                                    \
        std::vector<uint> CustomData;                                                                       \
        std::vector<float4> Positions;                                                                      \
        uint Capacity = 0, SpawnTotal = 0, CustomStride = 0, IdOffset = 0, PrevOffset = 0, RestOffset = 0;  \
        uint InvMassOffset = 0, Pattern = 0, Strand = 0, Width = 0, Bend = 0, Pass = 0;                     \
        float DeltaTime = 0, SubstepTime = 0, Compliance = 0, BendCompliance = 0, Damping = 0;              \
        float BreakStretch = 0, Relaxation = 0;                                                             \
        uint Iterations = 1, Substeps = 1;                                                                  \
    };                                                                                                      \
    inline Context* g = nullptr;
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_CONST(name) (g->name)
#define LIBERA_LOAD(resource, index) (g->resource[index])
#define LIBERA_STORE(resource, index, value) (g->resource[index] = (value))
#include "../Shared/Shaders/GpuConstraint/GpuConstraint.lsl"
#undef LIBERA_DECLARATIONS
#undef LIBERA_KERNELS
#undef LIBERA_LOOP
#undef LIBERA_CONST
#undef LIBERA_LOAD
#undef LIBERA_STORE
}

namespace {
using liberafx::cpu_particle_detail::ConstraintLinkState;
using liberafx::cpu_particle_detail::ConstraintSolver;
using liberafx::cpu_particle_detail::ParticleStorage;
using liberafx::cpu_particle_detail::PointSetLibrary;
using liberafx::cpu_particle_detail::PointSetSource;

constexpr std::uint32_t kCapacity = 32, kStrand = 6, kIterations = 4, kSubsteps = 4, kSteps = 120;
constexpr double kCompliance = 0, kBendCompliance = 0.001, kDamping = 0.02, kBreakStretch = 1.5, kGravity = -9.81;
// Custom words of a GPU particle: id, step start (3), eight rest lengths, InvMass.
constexpr std::uint32_t kIdOffset = 0, kPrevOffset = 1, kRestOffset = 4, kInvMassOffset = 12, kStride = 13;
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

// The Chain pattern's pairs (strand kStrand): ids k+1 and k+1+reach inside a strand (reach 1 stretch, 2 bend).
void addPattern(LiberaRibbonTopology& topology, std::uint32_t reach)
{
    for (auto k = 0u; k + reach < kCapacity; ++k)
        if (k / kStrand == (k + reach) / kStrand) liberafx::ribbon_topology::addLink(topology, k + 1, k + 1 + reach);
}

struct Cpu {
    ParticleStorage storage;
    ConstraintSolver solver;
    PointSetLibrary library;
    std::uint64_t nextId = 1;
    Cpu()
    {
        storage.initialize(kCapacity, ConstraintSolver::channels);
        solver.reserve(kCapacity);
        if (solver.bind(storage, ConstraintSolver::channels) != liberafx::Result::Ok) std::abort();
        for (auto reach = 1u; reach <= 2; ++reach) {
            auto source = std::make_unique<PointSetSource>();
            auto desc = LiberaRibbonTopologyDesc{};
            desc.rule = LIBERA_RIBBON_TOPOLOGY_CHAIN;
            desc.maxParticles = kCapacity;
            desc.subdivisions = 1;
            desc.tailWidth = desc.tailAlpha = 1;
            if (libera_ribbon_topology_create(&desc, &source->topology) != LIBERA_OK) std::abort();
            addPattern(*source->topology, reach);
            library.sources.push_back(std::move(source));
        }
    }
    // The link's state, or null when the solver holds none (never linked, or an end died).
    const ConstraintLinkState* link(std::uint64_t a, std::uint64_t b) const
    {
        for (const auto& item : solver.core.state)
            if (item.a == std::min(a, b) && item.b == std::max(a, b)) return &item;
        return nullptr;
    }
    void spawn(std::uint32_t k, const Particle& particle)
    {
        storage.reset(k, k + 1, 0);
        for (auto axis = 0u; axis < 3; ++axis) {
            storage.position[axis][k] = particle.position[axis];
            storage.velocity[axis][k] = particle.velocity[axis];
        }
        storage.custom[3][k] = particle.invMass;
        storage.active[k] = 1;
        nextId = k + 2;
    }
};

struct Gpu {
    lfx_lsl::Context context;
    Gpu()
    {
        context.Particles.resize(kCapacity);
        context.CustomData.assign(kCapacity * kStride, 0);
        context.Positions.resize(5 * kCapacity);
        context.Capacity = kCapacity;
        context.CustomStride = kStride;
        context.IdOffset = kIdOffset;
        context.PrevOffset = kPrevOffset;
        context.RestOffset = kRestOffset;
        context.InvMassOffset = kInvMassOffset;
        context.Pattern = 0;
        context.Strand = kStrand;
        context.Width = 0;
        context.Bend = 1;
        context.Compliance = static_cast<float>(kCompliance);
        context.BendCompliance = static_cast<float>(kBendCompliance);
        context.Damping = static_cast<float>(kDamping);
        context.BreakStretch = static_cast<float>(kBreakStretch);
        context.Relaxation = 1.5f;
        context.Iterations = kIterations;
        context.Substeps = kSubsteps;
    }
    // A GPU Spawn: zeroed custom words, InvMass written, the ring cursor's absolute count advanced.
    void spawn(std::uint32_t k, const Particle& particle)
    {
        auto& p = context.Particles[k];
        p = {};
        p.positionAge = lfx_lsl::float4(static_cast<float>(particle.position[0]), static_cast<float>(particle.position[1]),
            static_cast<float>(particle.position[2]), 0.0f);
        p.velocityLifetime = lfx_lsl::float4(static_cast<float>(particle.velocity[0]), static_cast<float>(particle.velocity[1]),
            static_cast<float>(particle.velocity[2]), 1000.0f);
        p.seedAlive.y = 1;
        for (auto word = 0u; word < kStride; ++word) context.CustomData[k * kStride + word] = 0;
        context.CustomData[k * kStride + kInvMassOffset] = lfx_lsl::asuint(static_cast<float>(particle.invMass));
        context.SpawnTotal = k + 1;
    }
    template <class Kernel> void dispatch(Kernel kernel)
    {
        lfx_lsl::g = &context;
        for (auto i = 0u; i < kCapacity; ++i) kernel(lfx_lsl::uint3{i, 0, 0});
    }
    void begin() { context.Pass = 0; dispatch(lfx_lsl::BeginMain); }
    void solve(double dt)
    {
        context.DeltaTime = static_cast<float>(dt);
        context.SubstepTime = static_cast<float>(dt / kSubsteps);
        const auto passes = kSubsteps * kIterations;
        for (auto pass = 0u; pass < passes; ++pass) {
            context.Pass = pass;
            dispatch(lfx_lsl::SolveMain);
        }
        context.Pass = passes;
        dispatch(lfx_lsl::FinishMain);
    }
};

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
}

int main()
{
    auto cpu = Cpu{};
    auto gpu = Gpu{};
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
    for (auto step = 0; step < static_cast<int>(kSteps); ++step) {
        const auto dt = step == 45 ? 0.0 : 1.0 / 60;
        if (step == 30) {
            for (const auto k : {14u, 15u, 17u}) {
                alive[k] = false;
                cpu.storage.active[k] = 0;
                gpu.context.Particles[k].seedAlive.y = 0;
            }
        }
        if (step == 60) {
            // k 25 is born 0.2 ahead of k 24's step-start position (CPU and GPU spawn before binding); k 24 drifts toward it.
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
        cpu.solver.begin(cpu.storage, kCapacity);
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
        double updated24[3] = {cpu.storage.position[0][24], cpu.storage.position[1][24], cpu.storage.position[2][24]};
        if (step == 60) cpu.spawn(25, particles[25]);
        const double settings[16] = {0, 1, 1 + 256, 0, kIterations, kSubsteps, kCompliance, kBendCompliance, kDamping, kBreakStretch, 0, 0,
            0, 0, 0, 0};
        if (cpu.solver.configure(settings) != liberafx::Result::Ok) std::abort();
        if (cpu.solver.solve(cpu.storage, kCapacity, dt, firstNew, &cpu.library) != liberafx::Result::Ok) std::abort();
        firstNew = cpu.nextId;
        // GPU: Begin (after Spawn), Update, Solve, Finish.
        gpu.begin();
        update(step, dt, driven, newborn,
            [&](std::uint32_t k, double* x, double* v) {
                const auto& p = gpu.context.Particles[k];
                if (p.seedAlive.y == 0) return false;
                x[0] = p.positionAge.x; x[1] = p.positionAge.y; x[2] = p.positionAge.z;
                v[0] = p.velocityLifetime.x; v[1] = p.velocityLifetime.y; v[2] = p.velocityLifetime.z;
                return true;
            },
            [&](std::uint32_t k, const double* x, const double* v) {
                auto& p = gpu.context.Particles[k];
                p.positionAge.xyz = lfx_lsl::float3(static_cast<float>(x[0]), static_cast<float>(x[1]), static_cast<float>(x[2]));
                p.velocityLifetime.xyz = lfx_lsl::float3(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]));
            });
        gpu.solve(dt);
        std::fill(newborn.begin(), newborn.end(), false);

        // Compare every live particle and its links.
        for (auto k = 0u; k < kCapacity; ++k) {
            check(static_cast<bool>(cpu.storage.active[k]) == alive[k] && (gpu.context.Particles[k].seedAlive.y != 0) == alive[k],
                "liveness", step, k);
            if (!alive[k]) continue;
            const auto& p = gpu.context.Particles[k];
            const double gx[3] = {p.positionAge.x, p.positionAge.y, p.positionAge.z};
            const double gv[3] = {p.velocityLifetime.x, p.velocityLifetime.y, p.velocityLifetime.z};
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
            // GPU link l of k (Chain): 0 k-1, 1 k+1, 4 k-2, 5 k+2 inside k's strand.
            for (const auto link : {0u, 1u, 4u, 5u}) {
                const auto reach = link >= 4 ? 2 : 1;
                const auto partner = static_cast<std::int64_t>(k) + (link % 2 == 0 ? -reach : reach);
                if (partner < 0 || partner / kStrand != static_cast<std::int64_t>(k) / kStrand) continue;
                const auto gpuRest = static_cast<double>(lfx_lsl::asfloat(gpu.context.CustomData[k * kStride + kRestOffset + link]));
                const auto* state = cpu.link(k + 1, static_cast<std::uint64_t>(partner) + 1);
                // CPU: no state = not linked (an end is dead or not born yet); broken; or a captured rest length.
                const auto same = !state ? gpuRest < -0.5 : state->broken ? gpuRest < -1.5 : std::abs(state->rest - gpuRest) < 1e-4;
                check(same, "CPU and GPU link state differs", step, k);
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
            check(cpu.storage.velocity[0][24] == 1 && gpu.context.Particles[24].velocityLifetime.x == 1.0f,
                "an unlinked particle was solved or damped", step, 24);
        }
        if (step == 60) {
            // The newborn's link captures its rest length from both ends' positions after Update (not a substep prediction).
            const auto expected = distance(updated24, particles[25].position);
            // Positions and rest lengths are float (#144 stage 4).
            const auto* state = cpu.link(25, 26);
            check(expected < 0.19 && state && std::abs(state->rest - expected) < 1e-6, "the rest length is not the Update distance", step, 25);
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
    // The rope hanging from the NaN and negative pins really swings down.
    check(cpu.storage.position[1][11] < -0.1, "the hanging rope does not swing down", kSteps, 11);
    std::printf("constraint parity: %u steps, max position error %.3g m, max velocity error %.3g m/s\n", kSteps, maxPositionError, maxVelocityError);
    if (failures != 0) {
        std::fprintf(stderr, "%d constraint parity checks failed\n", failures);
        return 1;
    }
    return 0;
}
