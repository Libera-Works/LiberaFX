// #225 (docs/design/particle-layout.md §3.3): the particle kernel (Core/Shared/Shaders/GpuParticle/GpuParticle.lsl) as C++
// over the stored record, whose dead particles have a Lifetime of 0 and no word for Alive. Each case runs with every layout,
// and the values, the births, the deaths and the event copies are the same with all of them.
#include "../../Source/Math/LbFloatPolicy.h"
#include "../../Source/Gpu/LbLslCpp.h"
#include "../../Source/Collision/LbSceneDepthCollide.h"
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace record = liberafx::gpu;

namespace liberafx::gpu_reference
{
inline float2 operator/(float s, const float2& a) { return {s / a.x, s / a.y}; }
inline float2 min(const float2& a, const float2& b) { return {min(a.x, b.x), min(a.y, b.y)}; }
inline float2 saturate(const float2& v) { return {saturate(v.x), saturate(v.y)}; }

template <class T> struct Rows
{
    std::vector<T> values;
    auto operator[](uint index) -> T&
    {
        LIBERAFX_CHECK(index < values.size()); // no kernel leaves its buffer
        return values[index];
    }
};
Rows<uint4> gParticles, gEvents, gInstructions;
Rows<uint> gRegisters, gSpawnState;
Rows<float4> gFieldMappings, gInstances;
uint cCapacity, cSpawnStart, cSpawnCount, cEmitterSeed, cSpawnTotal, cSpawnRange, cRemember, cQualityTier, cParticleBase;
float cDeltaTime, cTime;
float4 cEmitterPosition, cEmitterRows[4];

#define LIBERA_DECLARATIONS
#define LIBERA_KERNELS
#define LIBERA_LOOP
#define LIBERA_CONST(name) c##name
#define LIBERA_LOAD(buffer, index) load##buffer(index)
#define LIBERA_STORE(buffer, index, value) store##buffer(index, value)
// The only picture that a case reads is a Scene Depth.
liberafx::scene_depth::Image gScene;
inline auto sampleScene(const float2& uv) -> float4
{
    if (!gScene.valid()) return {};
    return float4(gScene.depth[static_cast<uint>(uv.y * gScene.height) * gScene.width + static_cast<uint>(uv.x * gScene.width)], 0, 0, 0);
}
#define LIBERA_SAMPLE_LEVEL(texture, uv, level) sampleScene(uv)
#include "LiberaMath.lsl.inl"
#include "Random.lsl.inl"
#include "VmFormulas.generated.lsl.inl"
#include "GradientNoise.lsl.inl"
#include "GpuSupport.lsl.inl"
#include "GpuLayout.generated.lsl.inl"
inline auto loadInstructions(uint index) -> uint4 { return gInstructions[index]; }
inline auto loadRegisters(uint index) -> uint { return gRegisters[index]; }
inline void storeRegisters(uint index, uint value) { gRegisters[index] = value; }
inline auto loadSpawnState(uint index) -> uint { return gSpawnState[index]; }
inline void storeSpawnState(uint index, uint value) { gSpawnState[index] = value; }
inline auto loadFieldMappings(uint index) -> float4 { return gFieldMappings[index]; }
inline auto loadInstances(uint index) -> float4 { return gInstances[index]; }
inline auto loadParticles(uint index) -> LiberaParticle { LiberaParticle_LOAD(gParticles, index, gInstructions[3u].y); }
inline void storeParticles(uint index, const LiberaParticle& p) { LiberaParticle_STORE(gParticles, index, p, gInstructions[3u].y); }
inline auto loadEvents(uint index) -> LiberaParticle { LiberaParticle_LOAD(gEvents, index, LiberaParticle_FULL_LAYOUT); }
inline void storeEvents(uint index, const LiberaParticle& p) { LiberaParticle_STORE(gEvents, index, p, LiberaParticle_FULL_LAYOUT); }
#include "GpuOperations.generated.lsl.inl"
#include "GpuInterpreterCore.lsl.inl"
#define LIBERA_LAYOUT(buffer) (gInstructions[3u].y)
#define LIBERA_LOAD_ROW(buffer, index, row) (g##buffer[(index) * LiberaParticle_ROWS(LIBERA_LAYOUT(buffer)) + (row)])
#define LIBERA_STORE_ROW(buffer, index, row, value) (g##buffer[(index) * LiberaParticle_ROWS(LIBERA_LAYOUT(buffer)) + (row)] = (value))
// A Field whose every output is the number of its search, or 0.5 where none ran: the cases count the searches (#521, #523).
struct LiberaWorldFieldSample { float number = 0; };
inline auto gSearches = 0u;
inline auto LiberaWorldFieldEmptySample() -> LiberaWorldFieldSample { return {}; }
inline auto LiberaWorldFieldNothingNear(uint, const float3&) -> LiberaWorldFieldSample { return {0.5f}; }
inline auto LiberaWorldFieldSearch(uint, const float3&) -> LiberaWorldFieldSample { return {static_cast<float>(++gSearches)}; }
inline auto LiberaWorldFieldOutput(uint, uint selector, const LiberaWorldFieldSample& sample) -> float4
{
    auto result = float4{};
    result.x = sample.number + 100.0f * static_cast<float>(selector);
    return result;
}
// No case reads a Point Set.
inline auto LiberaPointSetCurvePick(uint, uint, float, float, float, float, uint, uint) -> float4 { return {}; }
inline auto LiberaPointSetSample(uint, uint, float, uint, float) -> float4 { return {}; }
inline auto LiberaPointSetRead(const float4&, uint) -> float4 { return {}; }
inline auto LiberaPointSetCount(uint, uint) -> float { return 0; }
#include "GpuParticle.lsl.inl"
} // namespace liberafx::gpu_reference

namespace lsl = liberafx::gpu_reference;

// Value types of a packet, and "no operand".
constexpr std::uint32_t kFloat = 0, kBool = 3, kFloat2 = 4, kFloat3 = 5, kFloat4 = 6, kNone = 0xffffffffu;

// One kernel, written by hand.
struct Kernel
{
    std::vector<std::uint32_t> code, constants;
    std::uint32_t registers = 0;

    auto constant(std::uint32_t type, std::initializer_list<float> lanes) -> std::uint32_t
    {
        const auto first = static_cast<std::uint32_t>(constants.size());
        for (const auto lane : lanes) constants.push_back(type == kBool ? lane != 0 : lsl::asuint(lane));
        return 0x80000000u | type << 24 | first;
    }
    auto constant(float value) -> std::uint32_t { return constant(kFloat, {value}); }
    auto add(std::uint32_t op, std::uint32_t type, std::uint32_t a, std::uint32_t b = kNone, std::uint32_t slot = 0) -> std::uint32_t
    {
        const auto to = registers;
        registers += type >= kFloat2 ? type - 2 : 1;
        code.insert(code.end(), {op | type << 16, to, a, b, kNone, kNone, slot, 0u});
        return type << 24 | to;
    }
    auto read(std::uint32_t slot, std::uint32_t type = kFloat) -> std::uint32_t { return add(1, type, kNone, kNone, slot); }
    void write(std::uint32_t slot, std::uint32_t type, std::uint32_t value)
    {
        code.insert(code.end(), {18u | type << 16, kNone, value, kNone, kNone, kNone, slot, 0u});
    }
    auto packet(std::uint32_t stage, std::uint32_t layout) const -> std::vector<lsl::uint4>
    {
        auto words = std::vector<std::uint32_t>{0x4b50474c, 1, 32, static_cast<std::uint32_t>(code.size() / 8), registers, stage, 0,
            static_cast<std::uint32_t>(constants.size()), 0, 0, 0, 0, stage, layout, 1, 5};
        words.insert(words.end(), code.begin(), code.end());
        words.insert(words.end(), constants.begin(), constants.end());
        while (words.size() % 4 != 0) words.push_back(0);
        auto rows = std::vector<lsl::uint4>{};
        for (std::size_t at = 0; at < words.size(); at += 4) rows.emplace_back(words[at], words[at + 1], words[at + 2], words[at + 3]);
        return rows;
    }
};

// What the readers of particles and events see after one step.
struct Step
{
    std::vector<record::LbGpuParticleValues> particles;
    std::vector<record::LbGpuParticleValues> deaths; // Age: the part of its life that has gone
    std::vector<std::uint32_t> names;
};
constexpr std::uint32_t kCapacity = 3;

// Two particles are born in the first step and none later.
static auto play(const Kernel& spawn, const Kernel& update, std::uint32_t layout, const std::vector<float>& steps, const std::vector<lsl::float4>& way = {}, const std::vector<lsl::float4>& birthWay = {}) -> std::vector<Step>
{
    LIBERAFX_CHECK(record::gpuParticleLayoutKnown(layout));
    lsl::gParticles.values.assign(kCapacity * record::gpuParticleRows(layout), {});
    lsl::gRegisters.values.assign(kCapacity * 16, 0);
    lsl::gSpawnState.values.assign(16, 0);
    lsl::gFieldMappings.values.assign(record::kLbGpuFieldMappingRowCount, {});
    std::copy(way.begin(), way.end(), lsl::gFieldMappings.values.begin() + record::kLbGpuEmitterDeltaRow); // of the emitter in each step
    std::copy(birthWay.begin(), birthWay.end(), lsl::gFieldMappings.values.begin() + record::kLbGpuSpawnDeltaRow); // the part of it that Spawn reads
    lsl::gInstances.values.assign(8, {});
    lsl::cCapacity = kCapacity;
    lsl::cSpawnStart = lsl::cSpawnTotal = lsl::cSpawnRange = lsl::cQualityTier = lsl::cParticleBase = 0;
    lsl::cEmitterSeed = 7;
    lsl::cSpawnCount = 2;
    lsl::cTime = 0;
    auto out = std::vector<Step>{};
    for (const auto delta : steps)
    {
        lsl::gEvents.values.assign(kCapacity * 2 * record::kLbGpuFullParticleRows, {}); // each step's events are read before the next
        lsl::cDeltaTime = delta;
        lsl::cTime += delta;
        for (auto stage = 0u; stage < 2; ++stage)
        {
            lsl::gInstructions.values = (stage == 0 ? spawn : update).packet(stage, layout);
            for (auto thread = 0u; thread < kCapacity; ++thread) lsl::SimulateMain({thread, 0, 0});
        }
        lsl::cSpawnTotal += lsl::cSpawnCount;
        lsl::cSpawnStart = lsl::cSpawnTotal % kCapacity;
        lsl::cSpawnCount = 0;
        auto& step = out.emplace_back();
        for (auto index = 0u; index < kCapacity; ++index)
        {
            step.particles.push_back(record::readGpuParticle(lsl::gParticles.values.data(), index, layout));
            step.deaths.push_back(record::readGpuParticle(lsl::gEvents.values.data(), kCapacity + index));
            step.names.push_back(record::gpuEventNames(lsl::gEvents.values.data(), kCapacity + index));
        }
        // A slot that has died is free: its Lifetime is 0.
        for (auto index = 0u; index < kCapacity; ++index)
            LIBERAFX_CHECK(step.particles[index].alive || step.particles[index].lifetime == 0);
    }
    return out;
}

static auto same(const record::LbGpuParticleValues& a, const record::LbGpuParticleValues& b) -> bool
{
    const auto equal = [](const auto& x, const auto& y) { return std::memcmp(&x, &y, sizeof x) == 0; };
    return a.alive == b.alive && (!a.alive || (equal(a.position, b.position) && equal(a.velocity, b.velocity) && equal(a.color, b.color) &&
        equal(a.size, b.size) && equal(a.rotation, b.rotation) && equal(a.age, b.age) && equal(a.lifetime, b.lifetime) && a.seed == b.seed));
}

// The steps with every row; every smaller layout gives the same bits.
static auto playAll(const Kernel& spawn, const Kernel& update, const std::vector<float>& steps) -> std::vector<Step>
{
    const auto full = play(spawn, update, record::kLbGpuFullParticleLayout, steps);
    for (const auto layout : {2u, 67u, 131u})
    {
        const auto small = play(spawn, update, layout, steps);
        for (auto step = std::size_t{0}; step < steps.size(); ++step)
            for (auto index = 0u; index < kCapacity; ++index)
                LIBERAFX_CHECK(same(full[step].particles[index], small[step].particles[index]) &&
                    same(full[step].deaths[index], small[step].deaths[index]) && full[step].names[index] == small[step].names[index]);
    }
    LIBERAFX_CHECK(!full[0].particles[2].alive && full[0].names[2] == 0); // the third slot is never filled
    return full;
}

static auto deaths(const std::vector<Step>& steps, std::uint32_t index) -> std::uint32_t
{
    auto count = 0u;
    for (const auto& step : steps) count += step.names[index] != 0;
    return count;
}

// Named attributes in the rows behind the fixed ones: each type in each lane where it fits. A birth begins with zeros, a store leaves the
// other lanes, and the values are there in the next step. The fixed attributes are the same bits as without named rows.
static void namedAttributes()
{
    constexpr std::uint32_t kNamed = static_cast<std::uint32_t>(record::kLbGpuAttributeTypes.size());
    for (const auto fixed : {2u, 67u, 131u, 196u})
        for (const auto type : {kFloat, 1u, 2u, kBool, kFloat2, kFloat3, kFloat4})
            for (auto lane = 0u, width = type >= kFloat2 ? type - 2 : 1u; lane + width <= 4; ++lane)
            {
                const auto layout = fixed + 2, word = record::gpuParticleFixedRows(layout) * 4 + 4 + lane; // in the second named row
                LIBERAFX_CHECK(record::gpuParticleLayoutKnown(layout));
                auto spawn = Kernel{}, update = Kernel{}, plain = Kernel{};
                for (auto* kernel : {&spawn, &plain}) kernel->write(record::kLbGpuParticleLifetimeSlot, kFloat, kernel->constant(9.0f));
                // The constant of the packet: bits, not numbers.
                const auto first = static_cast<std::uint32_t>(spawn.constants.size());
                for (auto at = 0u; at < width; ++at) spawn.constants.push_back(type == kBool ? 1u : 0x40000000u + at * 0x00400000u);
                spawn.write(kNamed + word, type, 0x80000000u | type << 24 | first);
                const auto seen = [&] {
                    const auto& rows = lsl::gParticles.values;
                    auto words = std::vector<std::uint32_t>{};
                    for (auto index = 0u; index < kCapacity; ++index)
                        for (auto row = record::gpuParticleFixedRows(layout); row < record::gpuParticleRows(layout); ++row)
                        {
                            const auto& at = rows[index * record::gpuParticleRows(layout) + row];
                            words.insert(words.end(), {at.x, at.y, at.z, at.w});
                        }
                    return words;
                };
                auto expected = std::vector<std::uint32_t>(kCapacity * 8);
                for (auto index = 0u; index < 2; ++index)
                    for (auto at = 0u; at < width; ++at) expected[index * 8 + 4 + lane + at] = type == kBool ? 1u : 0x40000000u + at * 0x00400000u;
                // Update stores what it reads, and one value beside it.
                update.write(kNamed + word, type, update.read(kNamed + word, type));
                const auto beside = lane != 0 ? 4u : width < 4 ? 4u + width : 0u; // a free lane of the row, or the other row
                update.write(kNamed + word - lane - 4 + beside, 2, 0x80000000u | 2u << 24 | static_cast<std::uint32_t>(update.constants.size()));
                update.constants.push_back(77);
                for (auto index = 0u; index < 2; ++index) expected[index * 8 + beside] = 77;
                const auto run = play(spawn, update, layout, {0.125f, 0.125f, 0.125f}), alone = play(plain, Kernel{}, fixed, {0.125f, 0.125f, 0.125f});
                (void)play(spawn, update, layout, {0.125f, 0.125f});
                LIBERAFX_CHECK(seen() == expected);
                for (auto step = std::size_t{}; step < run.size(); ++step)
                    for (auto index = 0u; index < kCapacity; ++index) LIBERAFX_CHECK(same(run[step].particles[index], alone[step].particles[index]));
            }
}

// #627: the shader finds the same surface in the camera's depth as Core's formula for CPU particles, with perspective and without.
static void sceneDepth()
{
    auto& image = lsl::gScene;
    image.width = 64;
    image.height = 32;
    for (auto texel = 0u; texel < 64 * 32; ++texel) // hills, a step, and a hole
        image.depth.push_back(texel % 64 < 40 ? 6 + 0.02f * static_cast<float>(texel % 64) + 0.03f * static_cast<float>(texel / 64) : texel / 64 < 20 ? 4.5f : 0.0f);
    const auto identity = liberafx::scene_depth::Matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (const auto orthographic : {false, true})
    {
        image.p00 = orthographic ? -0.25 : 1;
        image.p11 = image.p00 * 2;
        lsl::gFieldMappings.values = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {static_cast<float>(image.p00), static_cast<float>(image.p11), 1, 1.0f / 64}};
        auto hits = 0, misses = 0;
        for (auto index = 0; index < 4000; ++index)
        {
            // In the middle of texels, so that float and double look at the same one.
            const auto part = [index](int factor) { return (index * factor % 1009) / 1009.0; };
            const auto z = 3 + part(311) * 4, wide = orthographic ? 1 : z;
            const auto column = static_cast<int>(part(17) * 70) - 3, row = static_cast<int>(part(101) * 36) - 2;
            const double place[3] = {((column + 0.5) / 32 - 1) * wide / std::fabs(image.p00), (1 - (row + 0.5) / 16) * wide / std::fabs(image.p11), z};
            const auto cpu = liberafx::scene_depth::sample(image, identity, identity, place);
            const auto gpu = lsl::LiberaGpuSceneDepthHit(0, {static_cast<float>(place[0]), static_cast<float>(place[1]), static_cast<float>(z)}, false);
            LIBERAFX_CHECK(cpu.valid == gpu.valid);
            ++(cpu.valid ? hits : misses);
            if (!cpu.valid) continue;
            const auto near = [](double a, float b) { return std::fabs(a - static_cast<double>(b)) < 2e-3; };
            LIBERAFX_CHECK(near(cpu.distance, gpu.distance) && near(cpu.surface[0], gpu.surface.x) && near(cpu.surface[1], gpu.surface.y) &&
                near(cpu.surface[2], gpu.surface.z));
            LIBERAFX_CHECK(near(cpu.normal[0], gpu.normal.x) && near(cpu.normal[1], gpu.normal.y) && near(cpu.normal[2], gpu.normal.z));
        }
        LIBERAFX_CHECK(hits > 1000 && misses > 100);
    }
    image = {};
}

// #521, #523: a World Field searches once for all the outputs of its node, each node for itself, and not at all where the node does not want it.
static void worldFields()
{
    const auto steps = std::vector<float>(3, 0.125f);
    const auto searches = [&](bool two, std::uint32_t skip, float expected) {
        auto spawn = Kernel{}, update = Kernel{};
        spawn.write(record::kLbGpuParticleLifetimeSlot, kFloat, spawn.constant(9.0f));
        const auto place = update.constant(kFloat3, {1, 2, 3});
        if (skip != kNone) skip = update.constant(kBool, {static_cast<float>(skip)});
        const auto read = [&](std::uint32_t op, std::uint32_t a, std::uint32_t b, std::uint32_t output) {
            const auto value = update.add(op, kFloat, a, b, 7);
            update.code.back() = output;
            return value;
        };
        // Outputs 1 and 2 of one node, and output 1 of another one behind it.
        const auto first = read(54, place, skip, 1), second = read(two ? 54 : 91, two ? place : first, two ? skip : kNone, 2);
        const auto other = read(54, place, kNone, 1);
        update.write(record::kLbGpuParticleRotationSlot, kFloat, update.add(3, kFloat, update.add(3, kFloat, first, second), other));
        lsl::gSearches = 0;
        const auto run = play(spawn, update, record::kLbGpuFullParticleLayout, steps);
        LIBERAFX_CHECK(run[0].particles[0].rotation == expected);
        return lsl::gSearches; // of two particles in three steps
    };
    LIBERAFX_CHECK(searches(true, kNone, 100 + 1 + 200 + 2 + 100 + 3) == 18); // three reads alone
    LIBERAFX_CHECK(searches(false, kNone, 100 + 1 + 200 + 1 + 100 + 2) == 12);
    LIBERAFX_CHECK(searches(false, 0, 100 + 1 + 200 + 1 + 100 + 2) == 12);
    LIBERAFX_CHECK(searches(false, 1, 100.5f + 200.5f + 100 + 1) == 6); // only the other node searches
}

int main()
{
    sceneDepth();
    worldFields();
    constexpr auto kPosition = record::kLbGpuParticlePositionSlot, kSize = record::kLbGpuParticleSizeSlot, kAge = record::kLbGpuParticleAgeSlot;
    constexpr auto kLifetime = record::kLbGpuParticleLifetimeSlot, kAlive = record::kLbGpuParticleAliveSlot;
    constexpr auto kInfinity = std::numeric_limits<float>::infinity(), kNan = std::numeric_limits<float>::quiet_NaN();
    const auto steps = std::vector<float>(8, 0.125f);
    const auto born = [&](float lifetime)
    {
        auto kernel = Kernel{};
        kernel.write(kPosition, kFloat3, kernel.constant(kFloat3, {1, 2, 3}));
        kernel.write(kSize, kFloat2, kernel.constant(kFloat2, {0.5f, 0.25f}));
        kernel.write(kLifetime, kFloat, kernel.constant(lifetime));
        return kernel;
    };
    const auto nothing = Kernel{};
    {
        // A whole life: 0.5 s, alive after three steps past the birth and dead in the fourth.
        const auto run = playAll(born(0.5f), nothing, steps);
        LIBERAFX_CHECK(run[0].particles[0].alive && run[0].particles[0].age == 0 && run[0].particles[0].lifetime == 0.5f && run[0].particles[0].size[1] == 0.25f);
        LIBERAFX_CHECK(run[0].particles[0].velocity[0] == 0 && run[0].particles[0].color[0] == 1 && run[0].particles[0].rotation == 0);
        LIBERAFX_CHECK(run[3].particles[1].alive && run[3].particles[1].age == 0.375f && !run[4].particles[1].alive);
        LIBERAFX_CHECK(deaths(run, 0) == 1 && run[4].names[0] == 1 && run[4].deaths[0].age == 1 && run[4].deaths[0].position[2] == 3 && run[4].deaths[0].color[3] == 1);
        LIBERAFX_CHECK(run[4].deaths[0].seed == run[0].particles[0].seed && run[0].particles[0].seed != run[0].particles[1].seed);
    }
    for (const auto lifetime : {0.0f, -1.0f, kNan, kInfinity, -kInfinity})
    {
        // Spawn writes a Lifetime that is no life: dead at the end of the first step, with one death.
        const auto run = playAll(born(lifetime), nothing, steps);
        LIBERAFX_CHECK(!run[0].particles[0].alive && run[0].names[0] == 1 && deaths(run, 0) == 1);
        LIBERAFX_CHECK(run[0].deaths[0].position[0] == 1 && run[0].deaths[0].size[0] == 0.5f && run[0].deaths[0].age == 0);
        // Update writes it to a living particle: dead in that step, with one death.
        auto update = Kernel{};
        update.write(kLifetime, kFloat, update.constant(lifetime));
        const auto later = playAll(born(1), update, steps);
        LIBERAFX_CHECK(!later[0].particles[0].alive && later[0].names[0] == 1 && deaths(later, 0) == 1 && later[0].deaths[0].position[1] == 2);
    }
    {
        // Alive = 0 with a good Lifetime, after 0.25 s of 1 s: dead, and the copy has the real part of its life.
        auto update = Kernel{};
        update.write(kAlive, kBool, update.add(43, kBool, update.read(kAge), update.constant(0.25f)));
        const auto run = playAll(born(1), update, steps);
        LIBERAFX_CHECK(run[1].particles[0].alive && !run[2].particles[0].alive && run[2].particles[0].lifetime == 0);
        LIBERAFX_CHECK(deaths(run, 0) == 1 && run[2].names[0] == 1 && run[2].deaths[0].age == 0.25f);
    }
    {
        // Alive = 0, then Alive = 1 in the same step: alive with its own Lifetime.
        auto update = Kernel{};
        update.write(kAlive, kBool, update.constant(kBool, {0}));
        update.write(kLifetime, kFloat, update.constant(2.0f));
        update.write(kAlive, kBool, update.constant(kBool, {1}));
        const auto run = playAll(born(1), update, steps);
        LIBERAFX_CHECK(run[7].particles[0].alive && run[7].particles[0].lifetime == 2 && run[7].particles[0].age == 0.875f && deaths(run, 0) == 0);
    }
    {
        // Alive follows the time: 0 in the second step and 1 from the third on. The dead slot stays dead.
        auto update = Kernel{};
        const auto time = update.add(2, kFloat, kNone, kNone, 1);
        const auto off = update.add(5, kFloat, update.add(4, kFloat, time, update.constant(0.25f)), update.add(4, kFloat, time, update.constant(0.25f)));
        update.write(kAlive, kBool, update.add(42, kBool, off, update.constant(0.0f)));
        const auto run = playAll(born(9), update, steps);
        LIBERAFX_CHECK(run[0].particles[0].alive && !run[1].particles[0].alive && run[1].names[0] == 1 && !run[7].particles[0].alive && deaths(run, 0) == 1);
    }
    {
        // Steps of 0 s, also as the first after the birth: nothing changes and nothing dies twice.
        const auto run = playAll(born(0.5f), nothing, {0, 0, 0.125f, 0, 0.5f, 0, 0});
        LIBERAFX_CHECK(same(run[0].particles[0], run[1].particles[0]) && run[1].particles[0].alive && run[1].particles[0].age == 0);
        LIBERAFX_CHECK(same(run[2].particles[0], run[3].particles[0]) && run[3].particles[0].age == 0.125f);
        LIBERAFX_CHECK(!run[4].particles[0].alive && run[4].names[0] == 1 && deaths(run, 0) == 1);
    }
    {
        // #581: a stored value that is not finite is 0, and the particle lives on.
        auto update = Kernel{};
        update.write(kPosition, kFloat3, update.constant(kFloat3, {0, kInfinity, 0}));
        const auto run = playAll(born(1), update, steps);
        const auto& particle = run[0].particles[0];
        LIBERAFX_CHECK(particle.alive && particle.position[1] == 0 && deaths(run, 0) == 0);
    }
    {
        // #632: the births have their own way of the emitter: a part of it after a rest or dropped time. The particles that live have the whole.
        auto spawn = born(9), update = Kernel{};
        const auto way = [](Kernel& kernel, std::uint32_t row, std::uint32_t type) { return kernel.add(2, type, kNone, kNone, row); };
        spawn.write(kPosition, kFloat3, way(spawn, 11, kFloat3));
        spawn.write(record::kLbGpuParticleColorSlot, kFloat4, way(spawn, 10, kFloat4));
        update.write(record::kLbGpuParticleVelocitySlot, kFloat3, way(update, 11, kFloat3));
        const auto run = play(spawn, update, record::kLbGpuFullParticleLayout, {0.125f, 0.125f}, {{1, 0, 0, 4}, {0, 1, 0, 5}, {0, 0, 1, 6}, {2, 0, 0, 1}, {4, 5, 6, 0}},
            {{1, 0, 0, 1}, {0, 1, 0, 2}, {0, 0, 1, 3}, {5, 0, 0, 1}, {1, 2, 3, 0}});
        const auto& first = run[0].particles[0];
        LIBERAFX_CHECK(first.position[0] == 1 && first.position[2] == 3 && first.color[0] == 5 && first.color[3] == 1);
        LIBERAFX_CHECK(first.velocity[0] == 0 && run[1].particles[0].velocity[0] == 4 && run[1].particles[0].velocity[2] == 6);
    }
    namedAttributes();
    std::puts("The GPU particle record: ok");
}
