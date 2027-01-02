#pragma once
#include "../Math/LbFloatPolicy.h"
#include "../Collision/LbCollideNodes.h"
#include "../Constraints/LbCpuParticleConstraints.h"
#include "../PointSets/LbPointRule.h"
#include "../Fields/LbWorldField.h"
#include "../PointSets/LbSparePointSets.h"
#include "../Topology/LbLineVelocity.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Vm/LbCustomNodePolicy.h"
#include "liberafx/engine/Fields/LbField.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "../Host/LbTicks.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "LbBirthSpread.h"
#include "LbCpuParticleSignals.h"
#include "../Math/LbRandomMath.h"
#include "../Vm/LbValueRules.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_detail {
// #153: shared, read-only bytecode (internProgramBytes in LbCpuParticlePackage.cpp).
std::shared_ptr<const std::vector<std::uint8_t>> internProgramBytes(const std::uint8_t* bytes, std::size_t count);
struct ParticleStage final {
    bool batched = false;  // whether this instance runs the stage's plan
    bool replayed = false; // #581: whether the interpreter ran a block of this step for a wrong value
    // #151: what the last step did, and how many particles it ran since the scope started (CpuStagePath, statistics).
    CpuBatchFallback fallback = CpuBatchFallback::NotRun;
    std::uint32_t lanes = 0;
    std::uint64_t batchedRuns = 0, interpretedRuns = 0;
};
// Canonical simulation storage (#144 stage 4: float columns). Every component is contiguous across particles;
// rendering snapshots are assembled only at the read boundary. Stable slot indices retain ID, retirement and
// interpreter ordering without an AoS mirror. Slots are allocated lazily: `slots` grows in chunks up to the
// system's capacity when spawning needs a free slot and never shrinks, so a steady state allocates nothing.
// Age stays double (exact accumulation; stage 5 replaces it with a tick count).
// #384: the columns are parts of one block, so that a small system is not mostly vectors and allocations.
template <class T> struct Column final {
    T* values = nullptr;
    auto operator[](std::size_t slot) noexcept -> T& { return values[slot]; }
    auto operator[](std::size_t slot) const noexcept -> const T& { return values[slot]; }
    auto data() noexcept -> T* { return values; }
    auto data() const noexcept -> const T* { return values; }
};
struct ParticleStorage final {
    std::array<Column<float>, 3> position, velocity;
    std::array<Column<float>, 4> color;
    std::array<Column<float>, 2> size;
    std::vector<Column<float>> custom;
    // The value each custom channel starts at (0 unless a feature reserves the channel, e.g. InvMass 1).
    std::vector<float> customDefaults;
    Column<double> age;
    Column<float> life;
    Column<std::uint64_t> id;
    Column<std::uint8_t> active;
    // #151: the last condition of the batched Update's Compare nodes (ParticleBatchPlan::conditionNodes).
    std::vector<Column<std::uint8_t>> conditions;
    // #151: what the batched Update's gates keep (ParticleBatchPlan::gates, gateState). A node of Previous Value has
    // 1 + width such columns: whether it was evaluated, its last input (BatchExtras::temporals).
    std::vector<Column<double>> logical;
    // #151: the seconds each branch with a Branch Time node has run (BatchExtras::clocks).
    static constexpr double kLbClockNotStarted = -1;
    std::vector<Column<double>> clocks;
    std::size_t slots = 0;
    std::unique_ptr<double[]> block; // blockBytes: every column, the widest elements first
    std::size_t blockBytes = 0;
    // May throw std::bad_alloc.
    void initialize(std::size_t slotCount, std::size_t customCount = 0)
    {
        custom.resize(customCount);
        customDefaults.assign(customCount, 0.0f);
        grow(slotCount);
    }
    // Calls visit(column, the value of a new slot) for every column, the widest elements first.
    template <class Visit> void columns(Visit&& visit)
    {
        visit(age, 0.0);
        visit(id, std::uint64_t{});
        for (auto& state : logical) visit(state, 0.0);
        for (auto& clock : clocks) visit(clock, kLbClockNotStarted);
        for (auto& channel : position) visit(channel, 0.0f);
        for (auto& channel : velocity) visit(channel, 0.0f);
        for (auto& channel : color) visit(channel, 1.0f);
        for (auto& channel : size) visit(channel, 1.0f);
        for (auto& channel : custom) visit(channel, 0.0f);
        visit(life, 2.0f);
        visit(active, std::uint8_t{});
        for (auto& condition : conditions) visit(condition, std::uint8_t{});
    }
    // Resizes every column to slotCount (never shrinks). New slots are inactive. May throw std::bad_alloc.
    void grow(std::size_t slotCount)
    {
        if (slotCount <= slots) return;
        // Long columns start a cache line apart: at the same place of their pages they would push each other out.
        const auto gap = slotCount >= 256 ? std::size_t{64} : std::size_t{};
        auto bytes = std::size_t{};
        columns([&](auto& column, auto) { bytes += slotCount * sizeof(column[0]) + gap; });
        const auto words = (bytes + sizeof(double) - 1) / sizeof(double);
        auto next = std::unique_ptr<double[]>(new double[words]);
        auto* place = reinterpret_cast<std::uint8_t*>(next.get());
        columns([&](auto& column, auto initial) {
            using Value = decltype(initial);
            auto* values = reinterpret_cast<Value*>(place);
            std::uninitialized_copy_n(column.values, slots, values);
            std::uninitialized_fill_n(values + slots, slotCount - slots, initial);
            column.values = values;
            place += slotCount * sizeof(Value) + gap;
        });
        block = std::move(next);
        blockBytes = words * sizeof(double);
        slots = slotCount;
    }
    void reset(std::uint32_t slot, std::uint64_t identity) noexcept
    {
        for (auto& channel : position) { channel[slot] = 0; }
        for (auto& channel : velocity) { channel[slot] = 0; }
        for (auto& channel : color) { channel[slot] = 1; }
        for (auto& channel : size) { channel[slot] = 1; }
        for (auto channel = std::size_t{}; channel < custom.size(); ++channel) { custom[channel][slot] = customDefaults[channel]; }
        for (auto& condition : conditions) { condition[slot] = 0; }
        for (auto& state : logical) { state[slot] = 0; }
        for (auto& clock : clocks) { clock[slot] = kLbClockNotStarted; }
        id[slot] = identity; age[slot] = 0; life[slot] = 2;
        active[slot] = 0;
    }
    CpuParticleSnapshot snapshot(std::uint32_t slot) const noexcept
    {
        auto out = CpuParticleSnapshot{};
        out.id = id[slot];
        for (auto lane = 0u; lane < 3; ++lane) { out.position[lane] = position[lane][slot]; }
        for (auto lane = 0u; lane < 4; ++lane) { out.color[lane] = color[lane][slot]; }
        for (auto lane = 0u; lane < 2; ++lane) { out.size[lane] = size[lane][slot]; }
        return out;
    }
    // Bytes held by the columns (statistics).
    auto bytes() const noexcept -> std::uint64_t { return blockBytes; }
};
struct ParticleSnapshot final {
    std::array<std::vector<float>, 3> position, velocity;
    std::array<std::vector<float>, 4> color;
    std::array<std::vector<float>, 2> size;
    std::vector<std::vector<float>> custom;
    std::vector<double> age;
    std::vector<float> life;
    std::unordered_map<std::uint64_t, std::uint32_t> idToSlot;
    void capture(const ParticleStorage& storage, std::size_t slotCount)
    {
        const auto copy = [&](auto& to, const auto& from) { to.assign(from.data(), from.data() + storage.slots); };
        for (auto c = 0u; c < 3; ++c) { copy(position[c], storage.position[c]); copy(velocity[c], storage.velocity[c]); }
        for (auto c = 0u; c < 4; ++c) { copy(color[c], storage.color[c]); }
        for (auto c = 0u; c < 2; ++c) { copy(size[c], storage.size[c]); }
        custom.resize(storage.custom.size());
        for (auto c = std::size_t{}; c < storage.custom.size(); ++c) { copy(custom[c], storage.custom[c]); }
        copy(age, storage.age);
        copy(life, storage.life);
        idToSlot.clear();
        for (std::uint32_t slot = 0; slot < slotCount; ++slot)
        {
            if (storage.active[slot]) { idToSlot.emplace(storage.id[slot], slot); }
        }
    }
};
// Particle Move (Signal 0x25) in float: v = v + a * dt, then p = p + v * dt per component. These are the operations
// Integrate Motion compiles to (Broadcast, Multiply, Add), so the Signal, the value node and the batch agree bit for bit.
inline auto moveParticle(ParticleStorage& data, std::uint32_t slot, const float* acceleration, float dt) noexcept -> Result
{
    auto status = Result::Ok;
    for (auto lane = 0u; lane < 3; ++lane)
    {
        const auto velocity = data.velocity[lane][slot] + acceleration[lane] * dt;
        const auto position = data.position[lane][slot] + velocity * dt;
        data.velocity[lane][slot] = value_rules::leaving(velocity);
        data.position[lane][slot] = value_rules::leaving(position);
        if (!std::isfinite(velocity) || !std::isfinite(position)) status = Result::ValueReplaced; // #581
    }
    return status;
}
// #384: a system starts with this many slots and doubles them up to kLbSlotGrowth, then grows by half again in whole
// kLbSlotGrowth (System::reserveSlots). A burst of ten particles does not pay for 64.
inline constexpr std::uint32_t kLbSlotChunk = 8, kLbSlotGrowth = 64;
// The most one CPU particle system may hold at full capacity (columns, per-slot VMs, neighbour/path/constraint data).
inline constexpr std::size_t kLbMaxCpuSystemBytes = std::size_t{512} * 1024 * 1024;

// #172/#213: a particle's Seed, the same number a GPU particle of the same birth order gets (LbRandomMath.h).
inline auto particleSeed(std::uint32_t systemSeed, std::uint64_t id) noexcept -> std::uint32_t
{
    return math::particleSeed(systemSeed, id);
}
// Per-slot VMs of the stages that run in the interpreter. Every growth adds one SlotBlock, which never moves, so an
// Instance keeps its work buffer; a SlotChunk points at kLbSlotChunk slots of a block. #153: only a stage without a
// shared VM has per-slot VMs (vms[stage] stays null for a stage the batch plan's shared VM runs).
struct SlotBlock final {
    std::unique_ptr<Instance[]> vms[2];
    Buffer work[2], defaults[2];
};
struct SlotChunk final {
    Instance* vms[2]{};
    std::uint8_t* work[2]{};
    double* defaults[2]{};
    std::unique_ptr<SlotBlock> block; // the first chunk of a block holds it
};
// Nearby Particles query. All queries in one CPU step read the same immutable
// start-of-step snapshot of active particles (slot order), never positions
// written earlier in the step, so results do not depend on particle order.
// Storage is reserved once at system creation; capture and lazy grid builds
// do not allocate. Unused systems neither reserve nor capture anything.
struct NeighborResult final {
    double count = 0;
    double nearestId = 0;
    double nearestDistance = 0;
    std::array<double, 3> center{};
    bool found = false;
    bool complete = true;
};
struct NeighborGridLevel final {
    int exponent = 0;
    std::vector<std::uint32_t> bucketStart;
    std::vector<std::uint32_t> order;
};
struct NeighborIndex final {
    static constexpr std::size_t maximumLevels = 4;
    static constexpr double maximumSearchLimit = 65536;
    static constexpr double maximumRadius = 1e15;
    std::vector<double> x, y, z;
    std::vector<std::uint64_t> ids;
    std::vector<std::uint32_t> cursor;
    std::array<NeighborGridLevel, maximumLevels> levels;
    std::size_t count = 0;
    std::size_t levelCount = 0;
    std::size_t tableMask = 0;
    std::uint64_t serial = 0;
    bool cacheValid = false;
    std::uint64_t cacheSerial = 0;
    std::uint64_t cacheSelf = 0;
    double cacheRadius = 0;
    double cacheLimit = 0;
    std::array<double, 3> cachePosition{};
    NeighborResult cacheResult{};

    // May throw std::bad_alloc; called only while creating the system.
    void reserve(std::size_t capacity);
    // Copies finite positions and IDs of active slots. NonFinite on failure.
    auto capture(const ParticleStorage& storage, std::size_t capacity) noexcept -> Result;
    // Others strictly within radius of position, excluding selfId. limit
    // bounds examined cells plus candidates; reaching it sets complete=false
    // and the result then covers only examined particles. Nearest ties use
    // the lower particle ID. With no neighbor, nearestDistance=radius,
    // nearestId=0 and center=position. Invalid radius/limit is an error.
    auto query(const double position[3], double radius, double limit,
        std::uint64_t selfId, NeighborResult& result) noexcept -> Result;
    void build(NeighborGridLevel& level, int exponent) noexcept;
};
// Particle Path Position: the birth-order Sequential path of one CPU Particle
// system with the Break death policy, matching topology::updateSequential fed
// with every birth and death of the system (group 0, order = spawn ID):
// - every Birth links the previous Birth (the tail) to the new particle only
//   if that tail is still alive; otherwise the new particle starts a segment;
// - a Death removes both incident links and never reconnects the neighbors.
// noteBirth records the tail at every birth, including a
// particle that dies in its birth step. A link (predecessor -> particle) thus
// exists iff the recorded predecessor is alive; because that predecessor is
// the last Birth before the particle, it is then the immediately older live
// particle. At the start of each step the active particles are ordered by
// spawn ID and split where the older neighbor is not the predecessor.
// Index, count, distance and length are segment-local. Particles spawned in
// the step are absent until the next step. Storage is reserved once; capture,
// noteBirth and query do not allocate. Unused systems neither reserve nor run.
struct PathResult final {
    bool found = false;
    double index = -1;
    double count = 0;
    double normalized = -1;
    double distance = -1;
    double length = 0;
    double previousId = 0;
    double nextId = 0;
    double segmentId = 0;
};
struct PathIndex final {
    static constexpr std::uint32_t absent = UINT32_MAX;
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> rank;
    std::vector<std::uint64_t> ids;
    // Spawn ID of the Birth immediately before the slot's current particle.
    std::vector<std::uint64_t> predecessor;
    // Segment-local distance, first rank and end rank (exclusive) per rank.
    std::vector<double> distance;
    std::vector<std::uint32_t> segmentBegin;
    std::vector<std::uint32_t> segmentEnd;
    std::uint64_t lastBorn = 0;
    std::size_t count = 0;

    // May throw std::bad_alloc; called only while creating the system.
    void reserve(std::size_t capacity);
    // Forgets lineage and the last capture, e.g. for pool reuse.
    void resetLineage() noexcept;
    // Call at every lifecycle Birth, in Birth order, with the new spawn ID.
    void noteBirth(std::size_t slot, std::uint64_t id) noexcept
    {
        if (slot < predecessor.size())
        {
            predecessor[slot] = lastBorn;
            lastBorn = id;
        }
    }
    // Orders active slots by spawn ID, splits Break segments and accumulates
    // segment arc length. NonFinite for a non-finite position or length; the
    // index is then empty.
    auto capture(const ParticleStorage& storage, std::size_t capacity) noexcept -> Result;
    // A particle is on a segment only if its slot was active at capture with
    // the same ID. Otherwise found=false, index/normalized/distance are -1,
    // count/length are 0 and the IDs are 0.
    auto query(std::size_t slot, std::uint64_t id) const noexcept -> PathResult;
};
struct System;
// The scope's Point Sets (docs/design/point-sets-attributes.md), shared by its CPU systems and
// packed for its GPU particles. Loaded from the world's "LFPS" table, in Attribute Graph order.
struct PointSetSource final {
    PointSetSource() = default;
    PointSetSource(const PointSetSource&) = delete;
    PointSetSource& operator=(const PointSetSource&) = delete;
    ~PointSetSource()
    {
        if (topology) libera_ribbon_topology_destroy(topology);
    }
    // Particle Points: the live particles of this CPU system, captured after every advance.
    bool particles = false;
    // #152 Event Points (table kind 11): the event kinds (kLbEvent* mask) of `system` this set holds instead of its
    // live particles, rebuilt after every advance from the events of that advance.
    std::uint8_t events = 0;
    // #347 the names of the Emit Events that it holds (kLbAnyEventName: all).
    std::uint8_t eventNames = kLbAnyEventName;
    bool holds(const EventPoint& event) const noexcept
    {
        return (event.kind & events) != 0 && (event.kind != kLbEventEmitted || (event.names & eventNames) != 0);
    }
    // The events this set has held so far (Point Set Count "Events so far": K × it spawns K particles per event).
    double eventTotal = 0;
    // #562: the events of the advance before, for the GPU block. GPU particles are born from the count this advance began with
    // (eventTotal), as CPU particles are, so they read the same events as those and not the ones that happened since.
    std::shared_ptr<const point_set::PointSet> eventsBefore;
    // #193 Broken links (kLbEventBroken): the user columns of PointA and PointB, and for table kind 14 the constrained set
    // (its index) whose links are meant instead of a system's.
    std::uint32_t endColumns[2] = {};
    std::uint32_t brokenOf = UINT32_MAX;
    // #347 Particle Points and Event Points: the user column that holds the particles' Velocity (kLbNoColumn: nothing reads it).
    static constexpr std::uint32_t kLbNoColumn = UINT32_MAX;
    std::uint32_t velocityColumn = kLbNoColumn;
    bool storesVelocity() const noexcept { return velocityColumn != kLbNoColumn; }
    // #193 Topology Points of a ◆ Constraints link with: their lines end at the links these broke (readBrokenLinks' mask).
    std::uint32_t tear = 0;
    std::vector<std::uint64_t> tornPairs;
    std::array<std::uint8_t, 16> system{};
    // Topology Points (#103): the strips of a topology rule over a CPU particle system
    // (topologyKind 0, `system`), a remembering Field (1) or another Point Set (2, topologyIndex),
    // rebuilt after every advance as a line set (segments are the primitives).
    LiberaRibbonTopology* topology = nullptr;
    // #469: a particle's Constraint runs this topology (ParticleConstraint::topologies). Only its links are read, so no line
    // set is built and the pass after the Constraints leaves it out.
    bool linksOnly = false;
    std::uint8_t topologyKind = 0;
    std::uint32_t topologyIndex = 0;
    std::uint32_t topologyMax = 0;
    // #524: the rule joins by this Custom slot of its particles (kind 0); without a Join Group it is not read.
    bool joinsGroups = false;
    std::uint32_t joinSlot = 0;
    std::vector<float> groups;
    std::vector<CpuParticleTiming> timing; // #98: of topologyInput, when the rule graph of a Custom Topology reads it
    // #479 Surface Edges: the set (its index) whose edges join the points of this topology, and the edges it was given.
    std::uint32_t surface = UINT32_MAX;
    std::shared_ptr<const point_set::SurfaceEdges> surfaceSet;
    // The edges of this set, for the topologies that join along them; edgesOf is the set they were taken from.
    std::shared_ptr<const point_set::SurfaceEdges> edges;
    std::shared_ptr<const point_set::PointSet> edgesOf;
    Result surfaceEdges(std::shared_ptr<const point_set::SurfaceEdges>& output) noexcept;
    std::vector<CpuParticleSnapshot> topologyInput;
    std::vector<LiberaProceduralModelVertex> topologyVertices;
    std::vector<std::uint32_t> topologyIndices;
    // #350: only when a Line Velocity Field reads the lines (table flag 0x40): what measures the points' velocities, and
    // 4 floats a line point (velocity, 0).
    std::unique_ptr<topology::LineVelocity> lineVelocity;
    std::vector<float> lineVelocities;
    // #140 GPU sources (table kinds 9 particles, 10 topology): the GPU fills a reserved region of the block
    // (gpuPoints x gpuPrimitives); `set` is the CPU copy the engine reads back while gpuReadBack (CPU readers exist).
    std::uint8_t gpuSource = 0; // 0 none, 1 particles, 2 topology
    bool gpuReadBack = false;
    bool gpuLinks = false; // #193 the broken links of a GPU Constraint: endColumns name their user columns
    std::uint32_t gpuPoints = 0, gpuPrimitives = 0;
    // Engine Mesh (#103): the asset identity the host supplies a mesh for (empty until it does).
    bool engineMesh = false;
    bool skinned = false; // a Skeletal Mesh (table kind 4)
    // Procedural Spline (#105, table kind 5): a curve built once at load.
    bool curve = false;
    // #110 Baked Points (table kind 8): built once at load from the frozen data.
    bool frozen = false;
    // #105 Engine Spline (kind 6: 1) and External Points (kind 7: 2) come from the host like a mesh, by slot;
    // the slot's name is then in `key`.
    std::uint8_t external = 0; // 3: #201 Shared Points (table kind 12), 4: #165 bones and sockets (kind 16)
    bone_points::Read bones; // external 4
    // #201 Shared Points: the shared names gathered and, per attribute read, its user column.
    std::vector<NameId> sharedNames;
    std::vector<shared_points::ReadAttribute> sharedAttributes;
    std::string slot;
    std::uint32_t slotIndex = 0, slotCount = 1;
    std::string meshIdentity; // of a mesh
    std::string name;         // of the set, for messages; the table has it when a set needs an asset of the engine
    PointSetKey key;          // of what the host supplies
    std::uint64_t meshRevision = ~std::uint64_t{};
    // Tagged sets publish their points into the World Field (effect world, ids = index + 1).
    world_field::TagList tags;
    // Point Set Weight: every rebuilt set is weighted (engine meshes through a copy of the shared mesh).
    bool weighted = false;
    point_set::Weighting weighting;
    // #479 Merge Distance: every rebuilt set is merged after it is sorted and before it is weighted; below 0 for none.
    float mergeDistance = -1;
    bool picks() const noexcept { return weighted || mergeDistance >= 0; }
    // Merges and weighs `built`; `posed`: the set with the same geometry whose choice it keeps (null: none).
    Result choose(point_set::PointSet& built, const point_set::PointSet* posed = nullptr) const noexcept
    {
        if (mergeDistance >= 0 && !(posed && built.shareMerged(*posed)))
            if (const auto status = built.merge(mergeDistance); status != Result::Ok) return status;
        if (weighted && !(posed && built.shareWeights(*posed))) return built.weight(weighting);
        return Result::Ok;
    }
    // #106 Point Attributes: a per-point value graph run on every rebuilt set before it is weighted.
    std::shared_ptr<point_rule::Rule> rule;
    // #183 Sort Points: every rebuilt set is sorted after its Point Attributes and before it is weighted.
    bool sorted = false;
    point_set::SortOrder sortOrder;
    // #193 Constrain Points: the Constraint owns this set's positions (null: none).
    std::unique_ptr<ConstrainedPoints> constrained;
    // #102: the rule reads Engine Textures; `raw` keeps the set before the rule so a texture that arrives later colours
    // it again (PointSetLibrary::refresh, textureRevision = the host's texture revision last applied).
    bool engineTextures = false;
    std::shared_ptr<const point_set::PointSet> raw;
    // The empty set a source starts with when the advances fill it (particles, events, topologies, GPU read-backs), so
    // a reused world starts with it again (PointSetLibrary::restart). Null for every other source.
    std::shared_ptr<const point_set::PointSet> unfilled;
    std::uint64_t textureRevision = 0;
    // Runs the Point Attributes rule, sorts and weighs `set` (when the source has them) and makes it the source's set.
    Result adopt(std::shared_ptr<point_set::PointSet> built, const point_rule::Textures* textures)
    {
        if (engineTextures) raw = std::make_shared<const point_set::PointSet>(*built);
        if (rule)
            if (const auto status = point_rule::apply(*rule, *built, textures); status != Result::Ok) return status;
        if (sorted)
            if (const auto status = built->sort(sortOrder); status != Result::Ok) return status;
        if (const auto status = choose(*built); status != Result::Ok) return status;
        set = std::move(built);
        return Result::Ok;
    }
    std::vector<LiberaProceduralModelVertex> captured;
    point_set::SparePointSets spare; // what an advance fills anew: particles, events, topologies, GPU read-backs
    // #153: set when the built set is the same in every host (not animated, no Engine Texture): the source's table
    // bytes, the key prepared hosts share the set under (cpu_particle_point_sets_detail::findSharedSet).
    std::string sharedKey;
    // #215: the library payload (package library block or a registered library file) this source was read from; kept
    // so the content outlives an unregister while the world runs.
    std::shared_ptr<const std::vector<std::uint8_t>> library;
    geometry_plan::Instance model;
    // #192 table kind 15: a Procedural Model that reads other sets of the table. `reader` is made again when one of them
    // is another set (an engine mesh that arrives or changes); `readSets` are those that it was made with.
    std::unique_ptr<procedural_adapter::Definition> reading;
    std::unique_ptr<procedural_adapter::Resource> reader;
    std::vector<std::shared_ptr<const point_set::PointSet>> readSets;
    std::vector<bool> followedSlots; // true for each slot that only a Sweep reads, along a spline that the game moves
    std::uint64_t vertexRevision = 0, indexRevision = 0;
    std::array<float, 3> pivot{};
    // Replaced only after a complete geometry revision has been validated.
    // Particle callbacks borrow an immutable snapshot for the complete step.
    std::shared_ptr<const point_set::PointSet> set;
};
struct PointSetLibrary final {
    std::vector<std::unique_ptr<PointSetSource>> sources;
    // #101/#152 the pick counts (two a source) and event totals (one a source) the root instance reads; sized at
    // load (at most Instance::kMaxPointSetCounts values), rewritten before each evaluation.
    std::vector<std::uint32_t> counts;
    std::vector<double> eventTotals;
    std::uint64_t droppedEvents = 0; // broken links of constrained sets past kLbMaxEventPoints a step
    // #479: gives a Surface Edges topology the edges as they are now (nothing for another rule). Before each of its updates.
    Result updateSurface(PointSetSource& source) const noexcept;
    // Fills an Event Points source with the events of its kinds and runs its rules.
    auto captureEvents(PointSetSource& source, const std::vector<EventPoint>& events) -> Result;
    bool gpu = false;            // a GPU particle of the scope reads them
    std::uint64_t revision = 0;  // increases whenever any set's geometry changes
    std::uint64_t poseRevision = 0; // increases when only a skinned set's pose changes
    double lastTime = -1;
    Result load(const std::vector<std::uint8_t>& table);
    // Evaluates every procedural source at `time` (once per time) and rebuilds the sets that changed.
    Result refresh(double time);
    // #192: the sources of kind 15, each after the ones that it reads.
    std::vector<std::uint32_t> readers;
    auto orderReaders() -> bool; // false: they read each other in a circle
    auto refreshReader(PointSetSource& source, double time) -> Result;
    auto refreshTextures(PointSetSource& source) -> Result;
    auto refreshMesh(PointSetSource& source) -> Result;
    auto refreshModel(PointSetSource& source, double time) -> Result;
    bool hasParticles = false;
    bool hasTopologies = false;
    bool hasConstrained = false; // #193: a source has Constrain Points
    // The Fields of this advance (bindWorldFields; null when none are bound) and effect space to their space.
    const std::vector<world_field::Binding>* fieldBindings = nullptr;
    world_field::Matrix fieldWorld = world_field::kLbIdentity;
    // #193: steps every Constrain Points source after refresh and before the topologies are built.
    Result constrain(double time) noexcept;
    // #461 the Constraint Shapes with a Matrix: reads where they are at `time`, before anything steps to it. Where they were at
    // the step before gives their speed; the first step of a life has none.
    // The lists that hold one: of the sources here, and of the systems' Constraints, which add theirs when they are bound.
    std::vector<std::vector<ConstraintShape>*> movingShapes;
    void addMovingShapes(std::vector<ConstraintShape>& shapes); // may throw std::bad_alloc
    double shapeTime = -1;
    void moveShapes(Instance& root, double time) noexcept;
    // Pool reuse: every set, topology, constraint and count as load left them. Meshes and points of the host stay.
    Result restart();
    const std::shared_ptr<const PointSetMeshes>* meshes = nullptr;
    PointSetMessages* messages = nullptr;
    // #581 what a step does when points or lines cannot be made of its numbers: Ok, so that the ones of the step before stay,
    // and the effect plays on; told once. Any other failure, and every one of the load, is returned as it is.
    bool loaded = false, toldPoints = false;
    Result playsOn(Result status) noexcept;
    // #102 the host's Engine Textures (null before the host gives its slot).
    const point_rule::Textures* textures() const noexcept { return meshes && *meshes ? &(*meshes)->textures : nullptr; }
    // Flags bit 2: the root Owner Matrix rows; tagged sets publish their points through `placement`.
    bool placed = false;
    std::array<std::array<std::uint8_t, 16>, 4> placementRows{};
    std::array<double, 16> placement{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};
// #250 (docs/design/time-determinism.md, "Fixed step"): what each live slot drew at the step before the last one of
// a fixed-step effect, copied just before that last step. Render readers mix it with the current step by the clock's
// alpha; the simulation never reads it. id 0 = nothing to mix with (the slot was empty).
struct RenderPrevious final {
    std::vector<std::uint64_t> id;
    std::array<std::vector<float>, 3> position;
    std::array<std::vector<float>, 4> color, orientation;
    std::array<std::vector<float>, 2> size;
    std::vector<float> rotation;
    std::vector<double> age;
};
// #384: what only some systems need is made for them (System::initialize), so that the others stay small.
// The Emitter Matrix of the last step and how it moved (ops 0x5c - 0x60).
struct EmitterMotion final {
    std::array<double, 16> previous = world_field::kLbIdentity, delta = world_field::kLbIdentity;
    std::array<double, 3> deltaPosition{};
    bool started = false;
};
// #437 (docs/design/spread-births.md): the births of this step along the way of the Emitter Matrix.
struct BirthSpreadRun {
    birth_spread::Track track;
    birth_spread::Way way;
    birth_spread::Births births;
    std::uint64_t firstId = 1; // of the step
    std::uint64_t firstStep = 0; // of the host, in which the system started
    double step = 0;           // its seconds
    bool active = false;       // this step's births are spread
};
struct BirthSpread final : BirthSpreadRun {
    birth_spread::Rates rates; // room only: read anew in each step
    bool placed = false;       // the emitter has a matrix that Spawn reads; without one it stands still (#624)
    auto places() const noexcept -> bool { return active && births.moves; } // each has an Emitter Matrix of its own
    auto part(std::uint64_t id) const noexcept -> double { return births.part(id - firstId); }
    auto lived(std::uint64_t id) const noexcept -> double { return (1 - part(id)) * step; }
};
struct DrawRows final {
    world_field::Matrix matrix = world_field::kLbIdentity;
    std::array<ValueSource, 4> sources{}; // where the scope's program has the rows, looked up once
};
// This frame's world for a system that samples World Fields or collides with the scene depth.
struct FieldSpace final {
    const world_field::View* worldView = nullptr; // &ownView, or null: nothing collected
    world_field::View ownView; // shares the world's bindings
    // #175 Collide Scene Depth (op 0x76): the frame's scene depth (null = none) and this system's space to Field
    // space and back (Draw Matrix included).
    const scene_depth::Image* sceneDepth = nullptr;
    scene_depth::Matrix sceneWorld = world_field::kLbIdentity, sceneInverse = world_field::kLbIdentity;
};
struct System;
struct SignalInput final {
    System* system;
    const Callback* input; // of its program
};
// What one play of a system changes. System::restart assigns a new one, so a member added here starts again without
// anybody thinking of it. What has room to keep (queues, columns, the parts made by initialize) is in System.
struct SystemRun {
    std::uint32_t seed = 0; // this instance's system Seed (#213: instanceSystemSeed(authoredSeed, instance seed))
    bool burstDone = false; // the burst of its first step was born, or a stop took it
    double remainder = 0, lastTotal = 0, lastTime = -1, stepDelta = 0;
    double frameDelta = 0;
    double realTime = 0, realDelta = 0;
    double ownerRealAge = 0;  // #389: Instance Age's real output, of the owner
    // #316: the phase of the effect or Spawnable instance this system belongs to and its time (#389), as of this step.
    vfx_runtime_detail::OwnerPhase ownerPhase{};
    bool updatesBirths = false; // the Update that runs now is the first one of this step's births (FirstUpdate)
    // #465: this step holds the Age of the particles (SystemProgram::staysAt, and the scope has not ended). Every death test
    // is over(): it takes a particle whose Age is held, also after its Update wrote Age or Lifetime.
    bool holdsAge = false;
    bool qualityStopped = false; // #231: stopped last advance
    std::uint64_t nextId = 1;
    // The particles spawned in this step: the first id and how many (#105 Point Set Sample "Uniform").
    std::uint64_t spawnFirstId = 1;
    std::uint32_t spawnCount = 0;
    std::size_t live = 0;
    // #109 counted drops: work that did not fit (capacity, Event Points, the signal queue) is dropped and counted, not an error.
    std::uint64_t droppedSpawns = 0, droppedEvents = 0, droppedSignals = 0;
    std::size_t runEvents = 0; // eventPoints.size() when this run began
    ParticleStage stages[2];
    // #151: per stage, which of StageTables::plans this system runs: that of its owner's phase (selectPhasePlans).
    std::array<std::int32_t, 2> planPhase{};
    std::size_t incomingCount = 0; // Signals waiting in queues->incoming
    Result failure = Result::Ok;
    // #445: where the failure came from: a node of the stage's program, or the rate that the graph gives.
    std::uint8_t failedStage = 0;
    std::uint32_t failedNode = Instance::kLbNoFailedNode;
};
struct System final : ProgramTraits, SystemSettings, SystemRun {
    ~System()
    {
        // The VMs of the slots borrow the program of the tables.
        slotChunks.clear();
        leaveTables();
    }
    // The scope's Point Sets (owned by the world); null when the package has none.
    PointSetLibrary* pointSets = nullptr;
    bool rehearsal = false; // #579: set by the host (rehearse)
    // The system as it was made, with the room it has: for the next play (CpuParticleWorld::resetForPoolReuse).
    Result restart() noexcept;
    std::unique_ptr<EmitterMotion> emitterMotion; // usesEmitterMotion
    std::unique_ptr<BirthSpread> birthSpread;     // #437: SystemProgram::spreadBirths
    // Whether updatesBirths are births of a spread step: each has its own delta (deltaOf).
    auto updatesSpreadBirths() const noexcept -> bool { return updatesBirths && birthSpread && birthSpread->active; }
    auto deltaOf(std::uint32_t slot) const noexcept -> double
    {
        return updatesSpreadBirths() ? birthSpread->lived(particleData.id[slot]) : stepDelta;
    }
    // LbCpuParticleBirths.cpp. spreadStep: decides about this step's births, `plain` of them from the plain rate.
    // fillBirths: the emitter's columns of a Spawn block. born: starts a new particle's age, false when it is over already.
    void spreadStep(Instance& root, bool emitting, bool jumped, std::uint64_t hostStep, double plain) noexcept;
    void fillBirths(BatchWork& work, const std::uint32_t* particles, std::size_t size) noexcept;
    auto born(std::uint32_t slot) noexcept -> bool;
    static constexpr double kLbLastPartOfStep = 0.05;
    void holdAge(std::uint32_t slot) noexcept
    {
        if (!holdsAge) return;
        const auto last = static_cast<double>(static_cast<float>(particleData.life[slot]) * program->staysAt);
        if (particleData.age[slot] > last) particleData.age[slot] = last;
    }
    auto over(std::uint32_t slot) noexcept -> bool
    {
        holdAge(slot);
        // #562: over in the step that ends within 1/20 of a step of the Lifetime, as in GpuParticle.lsl. Without it a life of whole
        // steps lasted one more or not by the rounding of its float. A birth has a step of 0, and a held Age stays before the end.
        const auto lastPart = holdsAge ? 0.0 : stepDelta * kLbLastPartOfStep;
        return particleData.age[slot] >= particleData.life[slot] - lastPart;
    }
    // A particle's Spawn and first Update in the interpreter, and what follows a birth on either path.
    Result bear(std::uint32_t slot, double time, const HostQualitySnapshot& quality) noexcept;
    void finishBirth(std::uint32_t slot) noexcept;
    // #231: bit t = stopped at quality tier t (CpuParticleWorld::setQualityStops).
    std::uint8_t stoppedTiers = 0;
    // Stops the system for its tier (LbCpuParticles.cpp): its particles end, its spawn state
    // and pending work restart, and its time and emission total follow the effect so it resumes without a catch-up.
    Result holdStopped(Instance& root, double time) noexcept;
    // #153: made only when the program reads them (initialize), so an ordinary system does not carry them.
    std::unique_ptr<ParticleSnapshot> readSnapshot;
    std::unique_ptr<NeighborIndex> neighborIndex;
    std::unique_ptr<PathIndex> pathIndex;
    // The Constraints of its stage Connect (#469); null without one.
    std::unique_ptr<ConstraintSolver> constraints;
    // Ribbon Field (#82): another system's particles, joined in birth order,
    // form a polyline this system samples. Every system's polyline is rebuilt
    // at frame start (before any system ticks) when any system samples one.
    std::unique_ptr<FieldSpace> fieldSpace; // usesWorldField
    // #92: the Draw Matrix (simulation space -> effect world), read from the scope's VM at each step when connected
    // (SystemProgram::hasDrawRows) and a Field gathers the system or is read by it; else null.
    std::unique_ptr<DrawRows> drawRows;
    auto drawMatrix() const noexcept -> const world_field::Matrix& { return drawRows ? drawRows->matrix : world_field::kLbIdentity; }
    const std::vector<liberafx::world_field::Definition>* worldFields = nullptr;
    // #152 Event Points: the kinds an Event Points source reads from this system (0: none, nothing is recorded), the
    // events of the current advance (in the order they happened; past kLbMaxEventPoints they count in droppedEvents).
    // The world publishes and clears them after every advance (readers see the previous frame).
    std::uint8_t eventPointKinds = 0;
    std::vector<EventPoint> eventPoints;
    // Records the particle in `slot` as an event of `kind` when a source reads that kind (LbCpuParticlePointSets.cpp).
    void recordEventPoint(std::uint8_t kind, std::uint32_t slot) noexcept;
    // An Emit Event of the running interpreter: a second one in the same run adds its name to the point of the first (#347).
    void recordEmittedEvent(std::uint32_t slot, double name) noexcept;
    // The point recordEventPoint makes of the particle; false when it has no finite point.
    bool makeEventPoint(std::uint8_t kind, std::uint32_t slot, EventPoint& out) const noexcept;
    // #151: an Emit Event of a batched block: keeps the point in `blockEvents`; recordBatchEvent records it later.
    void deferEmittedEvent(BatchEvents& blockEvents, std::uint32_t slot, double name) const noexcept;
    void recordBatchEvent(const EventPoint& event) noexcept;
    // The links the Constraint Solver broke in this step, by id pair (kLbEventBroken).
    void recordBrokenLinks() noexcept;
    // #384: the columns and VMs that the worlds of a group share, the program in them, and the columns and VMs this step
    // uses (bindWork, bindVm; null without a plan).
    std::shared_ptr<SystemTables> tables;
    const SystemProgram* program = nullptr; // tables->program
    BatchWork *spawnWork = nullptr, *updateWork = nullptr;
    std::array<StageVm*, 2> vms{};
    std::uint32_t updateWidth = kLbBatchLanes; // #270 D: how wide the Update may run; it grows with the slots
    std::uint32_t updateWidthIndex = 0;        // BatchWorks::widthIndex(updateWidth)
    ParticleStorage particleData;
    // #250: made by the first capture of a fixed-step effect that interpolates (LbCpuParticleRenderBlend.cpp).
    std::unique_ptr<RenderPrevious> renderPrevious;
    // Per-slot VMs (null chunks list when both stages have a plan and so run on the VMs of the tables).
    std::vector<SlotChunk> slotChunks;
    bool slotVms = false;
    std::vector<std::uint32_t> activeIndices;
    auto plan(std::uint32_t stage) const noexcept -> const ParticleBatchPlan&
    {
        return program->stages[stage].plans[static_cast<std::size_t>(planPhase[stage])];
    }
    // How wide this system may run an Update plan: the place in BatchWorks::Worker::Phase::update.
    auto widthIndexOf(const ParticleBatchPlan& update) const noexcept -> std::size_t
    {
        return updateWidth <= update.maxWidth ? updateWidthIndex : BatchWorks::widthIndex(update.maxWidth);
    }
    // #500: how wide it runs one in this step: no wider than its live particles need. A prepared pool host has room for all it can
    // ever hold, and each column of its widest chunk is in a page of its own.
    auto stepWidthIndexOf(const ParticleBatchPlan& update) const noexcept -> std::size_t
    {
        return std::min(BatchWorks::widthIndex(static_cast<std::uint32_t>(std::min<std::size_t>(live, kLbBatchMaxWidth))), widthIndexOf(update));
    }
    // The slot's VM of a stage without a plan.
    auto slotVm(std::uint32_t slot, std::uint32_t stage) noexcept -> Instance&
    {
        return slotChunks[slot / kLbSlotChunk].vms[stage][slot % kLbSlotChunk];
    }
    auto slotWork(std::uint32_t stage, std::uint32_t slot) noexcept -> double*
    {
        auto* base = slotChunks[slot / kLbSlotChunk].work[stage];
        return reinterpret_cast<double*>(base + std::size_t{slot % kLbSlotChunk} * program->stages[stage].workStride);
    }
    auto slotDefaults(std::uint32_t stage, std::uint32_t slot) noexcept -> double*
    {
        auto* base = slotChunks[slot / kLbSlotChunk].defaults[stage];
        return base ? base + std::size_t{slot % kLbSlotChunk} * program->stages[stage].defaultStride : nullptr;
    }
    // Makes at least `needed` (<= capacity) slots exist: grows the columns, the per-slot VMs and the active index.
    // InsufficientWork when memory runs out. A steady state never grows (LbCpuParticleSlots.cpp).
    Result reserveSlots(std::size_t needed) noexcept;
    // #270 D: widens the Update to cover `particles`, up to the plan's maxWidth. Called where storage grows.
    void widenUpdateBatch(std::size_t particles) noexcept;
    // #384: takes part in these tables: its own, or those of another world's system (the same system of the same program).
    void joinTables(std::shared_ptr<SystemTables> shared) noexcept;
    void leaveTables() noexcept;
    // Takes the columns of a stage from `worker` (this thread's, Lanes::worker), and makes them the first time.
    // InsufficientWork when memory runs out.
    Result bindWork(std::uint32_t stage, std::uint32_t worker) noexcept
    {
        if (auto& works = tables->works; worker < works.workers.size())
        {
            const auto& plan = this->plan(stage);
            auto& mine = works.workers[worker].phases[static_cast<std::size_t>(planPhase[stage])];
            const auto index = stage == 1 ? stepWidthIndexOf(plan) : std::size_t{};
            auto* work = (stage == 1 ? mine.update[index] : mine.spawn).get();
            // The widest one is made with the others (makeWork), before a step needs it.
            if (work && work->fits(plan, static_cast<std::uint32_t>(kLbBatchLanes << index)) && (stage == 0 || mine.update[widthIndexOf(plan)]))
            {
                (stage == 1 ? updateWork : spawnWork) = work;
                return Result::Ok;
            }
        }
        return makeWork(stage, worker);
    }
    Result makeWork(std::uint32_t stage, std::uint32_t worker) noexcept;
    // The same for the VM of a stage with a plan.
    Result bindVm(std::uint32_t stage, std::uint32_t worker) noexcept
    {
        if (!plan(stage).enabled) return Result::Ok;
        if (auto& works = tables->works; worker < works.workers.size())
            if (vms[stage] = works.workers[worker].vms[stage].get(); vms[stage] != nullptr) return Result::Ok;
        return makeVm(stage, worker);
    }
    Result makeVm(std::uint32_t stage, std::uint32_t worker) noexcept;
    // Bytes this system holds: particle columns, per-slot and shared VMs, batch plans and active indices.
    std::uint64_t memoryBytes() const noexcept;
    // The particle whose stage runs now on this thread (#151: per thread, so lanes of one system each have their own);
    // UINT32_MAX outside a particle evaluation. Particle callbacks read it.
    auto currentSlot() const noexcept -> std::uint32_t { return currentParticle.system == this ? currentParticle.slot : UINT32_MAX; }
    void setCurrent(std::uint32_t slot) noexcept { currentParticle = {this, slot}; }
    // No default member initializers: GCC rejects them in a nested type used by the enclosing class's own
    // static member before the class is complete.
    struct CurrentParticle final {
        System* system;
        std::uint32_t slot;
    };
    static inline thread_local CurrentParticle currentParticle{nullptr, UINT32_MAX};
    static_assert(std::is_trivially_destructible_v<decltype(currentParticle)>);
    std::unique_ptr<EventQueues> queues; // null: it publishes nothing and receives no Signal
    // A Signal from the graph around the system: for its next step. The second is what that graph calls (SignalInput).
    void receive(const Callback& input) noexcept;
    static Result receive(CustomNodeInvocation& call) noexcept;
    // This step's value of every bound input of the two stages (Io::input).
    std::vector<std::array<double, 4>> boundInputs;
    static constexpr std::uint8_t kLbFailedRate = 2; // failedStage of a failed rate

    // Runs `system`; with the tables of its group when another world of it made them, else with its own.
    Result initialize(std::shared_ptr<const SystemProgram> system, std::shared_ptr<SystemTables> group);
    Result tick(Instance& root, double time, bool emitting, bool jumped, double wayShare, std::uint64_t hostStep, const HostQualitySnapshot& quality) noexcept;
    Result run(std::uint32_t slot, std::uint32_t stage, double time, const HostQualitySnapshot& quality) noexcept;
    // Makes the plans of the owner's phase the ones that run. Once per step, before its inputs are refreshed.
    void selectPhasePlans() noexcept;
    // Records what this step of a stage ran on (statistics).
    void notePath(std::uint32_t stageIndex, CpuBatchFallback fallback) noexcept
    {
        stages[stageIndex].fallback = fallback;
        stages[stageIndex].lanes = 0;
    }
    // Runs the plan over one block (LbCpuParticleBatchKernels.cpp). commandsStarted (Update only) asks for
    // ordered retirement and tells a value failure (replayable) from a command failure.
    // deaths (Update): retired particles are marked inactive and appended there (capacity reserved by the caller).
    Result evaluateBatch(BatchWork& work, const std::uint32_t* particles, std::size_t size, double time,
        const HostQualitySnapshot& quality, bool* commandsStarted = nullptr, std::vector<std::uint32_t>* deaths = nullptr,
        std::size_t* failedAt = nullptr, BatchEvents* blockEvents = nullptr) noexcept;
    // After the lanes join: records the lane's emitted events and deaths of the slots before `end`, in slot order (a
    // particle's events before its death), as the interpreter does.
    void recordLane(UpdateLane& lane, std::uint32_t end) noexcept;
    void runUpdateLane(UpdateLane& lane, BatchWork& work, double time, const HostQualitySnapshot& quality) noexcept;
    // Records a retired particle's death (Event Points, live count).
    void recordDeath(std::uint32_t slot) noexcept
    {
        recordEventPoint(kLbEventDeath, slot);
        --live;
    }
    Result runBatchValues(BatchWork& work, const std::uint32_t* particles, std::size_t size, double time,
        const HostQualitySnapshot& quality) noexcept;
    // Runs plan.values[first, last) over the block.
    Result runBatchSteps(BatchWork& work, std::size_t first, std::size_t last, const std::uint32_t* particles,
        std::size_t size, double time, const HostQualitySnapshot& quality) noexcept;
    // #581: whether the node went on with another value. Its author is told; every other result is an error.
    auto told(const ParticleBatchPlan& plan, std::uint32_t node, Result result, const ValueNoteText* note) const noexcept -> bool
    {
        if (result != Result::ValueReplaced) return false;
        program->stages[plan.spawnStage ? 0 : 1].program.tellValue(&tables->notePlace, node, note);
        return true;
    }
    void tellWrong(BatchWork& work, const BatchStep& step, const ValueNoteText* note) const noexcept;
    auto replaced(BatchWork& work, const BatchStep& step, Result error, std::size_t size) const noexcept -> bool;
    auto lookAtSelects(BatchWork& work, std::size_t size) const noexcept -> bool;
    static void leaveValues(BatchWork& work, std::size_t size) noexcept;
    // The same for the births, whose number the graph around the system gives (`source`, a node of it).
    void tellBirths(const Id& source, const ValueNoteText* note) const noexcept;
    static auto attributeNote(std::uint32_t operation) noexcept -> const ValueNoteText*;
    // A size, lifetime or age: below 0 or no number becomes 0.
    static auto notBelowZero(float value, bool& wrong) noexcept -> float
    {
        if (value >= 0) return value;
        wrong = true;
        return 0;
    }
    Result runBatchCommand(const BatchWork& work, const BatchCommand& command, std::uint32_t slot,
        std::size_t lane, BatchEvents* blockEvents) noexcept;
    void writeOwnAttributes(const BatchWork& work, const std::uint32_t* particles, std::size_t size, std::size_t first) noexcept;
    bool runColumnCommands(BatchWork& work, const std::uint32_t* particles, std::size_t size,
        std::size_t first, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept;
    std::size_t runCompareCommands(BatchWork& work, const std::uint32_t* particles, std::size_t first,
        std::size_t size, BatchEvents* blockEvents) noexcept;
    Result runBatchCommands(BatchWork& work, const std::uint32_t* particles, std::size_t first,
        std::size_t size, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept;
    Result callBatchStep(BatchWork& work, const BatchStep& step, const std::uint32_t* particles,
        std::size_t size, double time, const HostQualitySnapshot& quality) noexcept;
    // Writes this step's bound inputs into the uniform columns of a stage's work (LbCpuParticleBatch.cpp); once per step
    // that runs the stage's plan, after the inputs are sampled and before any block runs.
    void refreshBatchInputs(std::uint32_t stage) noexcept;
    Result spawnBatches(std::uint32_t count, double time, const HostQualitySnapshot& quality) noexcept;
    Result updateBatches(double time, const HostQualitySnapshot& quality) noexcept;
    // LbCpuParticleSignals.cpp
    void sendToGraph(const Io& io, const double* values, std::uint64_t particle) noexcept;
    void keepNewest(const Io& io, const double* values, std::uint64_t particle) noexcept;
    void publishRest(BatchEvents& events) noexcept;
    // Room for what an Update lane of `range` slots keeps: none when the graph hears no Signal of the stage.
    auto publishRoom(std::size_t range) const noexcept -> std::size_t;
    // #151: sends on what the particle of a batched block kept (its slot, its values).
    void publishBatched(const BatchEvents::Published& entry) noexcept;
    // Keeps the output Properties of particles[first, first + size) in blockEvents, after their Signals.
    void keepOutputs(const BatchWork& work, const std::uint32_t* particles, std::size_t first, std::size_t size,
        BatchEvents& blockEvents) const noexcept;
    // #151: a branch's clock after this step, from what it was (Instance::updateBranchClocks): 0 at the first evaluation.
    auto branchClock(double before, bool runs) const noexcept -> double
    {
        return before < 0 ? 0.0 : runs && frameDelta > 0 ? ticks::add(before, frameDelta) : before;
    }
    // What the values of particles[first, first + size) leave for the next step: branch clocks, Previous Value's inputs.
    void keepValues(const BatchWork& work, const std::uint32_t* particles, std::size_t first, std::size_t size) noexcept;
    // The output Signal (io kind 3) whose node this is, or null.
    Result collect(Instance& instance, std::uint32_t stage, double time) noexcept;
    static Result invoke(CustomNodeInvocation& call) noexcept;
    struct ParticleOps;
    // #270: a particle operation's body for one particle (slot), as System::invoke runs it; nullptr when unknown.
    using ParticleOperation = Result (*)(System&, const Callback&, std::uint32_t, CustomNodeInvocation&) noexcept;
    static ParticleOperation particleOperation(std::uint32_t operation) noexcept;
    static Result observe(void* context, const std::uint8_t nodeId[16]) noexcept;
};
// #437, #502: while it lives, the Update that runs is the first one of this step's births.
struct FirstUpdate final {
    System& owner;
    explicit FirstUpdate(System& system) noexcept : owner(system) { owner.updatesBirths = true; }
    ~FirstUpdate() { owner.updatesBirths = false; }
    FirstUpdate(const FirstUpdate&) = delete;
    FirstUpdate& operator=(const FirstUpdate&) = delete;
};
// Particle Field (LbCpuParticleGather.cpp): the values this system's captured points give the Particle Fields it feeds.
void captureGatherValues(const System& system, const std::vector<liberafx::world_field::Definition>& fields,
    liberafx::world_field::Frame& frame);
// #250 render interpolation (LbCpuParticleRenderBlend.cpp). renderPreviousFor: the slot's previous step when blend < 1
// and it holds the same particle as now, else null (read the current step). The blend functions mix it in.
const RenderPrevious* renderPreviousFor(const System& system, std::uint32_t slot, double blend) noexcept;
void blendSnapshot(const RenderPrevious& previous, std::uint32_t slot, double blend, CpuParticleSnapshot& out) noexcept;
void blendTiming(const RenderPrevious& previous, std::uint32_t slot, double blend, CpuParticleTiming& out) noexcept;
void blendRender(const System& system, const RenderPrevious& previous, std::uint32_t slot, double blend,
    RenderParticle& out) noexcept;
// The random value that a renderer reads of a particle (Render Particle Seed, standard[3] of the material values), as on the GPU (#213).
inline auto renderRandom(const System& system, std::uint32_t slot) noexcept -> float
{
    return math::particleRandom(particleSeed(system.seed, system.particleData.id[slot]));
}
void readRender(const System& system, std::uint32_t slot, RenderParticle& out) noexcept; // the last step's values
void blendMaterial(const System& system, const RenderPrevious& previous, std::uint32_t slot, double blend,
    LiberaParticleMaterialValues& out) noexcept;
Result parse(const std::uint8_t* bytes, std::size_t count,
    std::vector<std::unique_ptr<SystemProgram>>& systems,
    std::vector<liberafx::world_field::Definition>* worldFields = nullptr,
    std::vector<std::uint8_t>* pointSetTable = nullptr);
}

namespace liberafx {
// The systems and Fields of a scope as its package has them. The Fields are marked with their readers.
struct CpuParticleProgram::Impl final {
    std::vector<std::unique_ptr<const cpu_particle_detail::SystemProgram>> systems;
    std::vector<world_field::Definition> worldFields;
    std::vector<std::uint8_t> pointSetTable;
};
// What one play of a world changes, as cpu_particle_detail::SystemRun.
struct CpuParticleWorldRun {
    bool budgetStopped = false; // #233: every system stopped by the effect world's budget
    bool emitterRestedAlone = false; // #515: noteEmitterRest, until the next advance
    // #128: binds that left sources out (LbStatistics.h FieldTruncations / ParticleFieldTruncations).
    std::uint64_t fieldTruncations = 0, particleFieldTruncations = 0;
};
struct CpuParticleWorld::Impl final : CpuParticleWorldRun {
    std::vector<std::unique_ptr<cpu_particle_detail::System>> systems;
    std::vector<CustomNodeDescriptor> signals;
    std::vector<cpu_particle_detail::SignalInput> signalInputs; // their contexts
    std::vector<world_field::Definition> worldFields;
    std::vector<world_field::Memory> fieldMemory; // one per definition once bound
    std::vector<std::uint32_t> gpuFieldPack;      // W6-1: packed bindings of the last bind
    std::vector<std::uint32_t> gpuFieldData;      // the field pack, then the Point Set block (header word 26)
    std::shared_ptr<const CpuParticleProgram> program; // the Point Sets may read its table later
    // The scope's Point Sets; without any, one empty library that every such world reads and none changes.
    std::unique_ptr<cpu_particle_detail::PointSetLibrary> ownPointSets;
    static auto noPointSets() noexcept -> cpu_particle_detail::PointSetLibrary*;
    cpu_particle_detail::PointSetLibrary* pointSets = noPointSets();
    std::uint64_t packedPointSetRevision = 0;
    std::uint64_t packedPoseRevision = 0;
    void patchGpuPoses() noexcept;
    void rebuildGpuData();
    std::vector<const point_set::PointSet*> gpuSets; // of rebuildGpuData, one a source
    std::vector<point_set::GpuReservation> gpuReservations;
    // Particle Points: copies each source system's live particles into its Point Set.
    Result capturePointSetParticles();
    // Topology Points: runs each topology source's rule at `time` and rebuilds its line set.
    Result buildPointSetTopologies(const CpuParticleWorld& world, double time);
    Result buildPointSetTopology(const CpuParticleWorld& world, cpu_particle_detail::PointSetSource& source, double time);
    Result capturePointSetSource(cpu_particle_detail::PointSetSource& source);
    Result measureLineVelocities(cpu_particle_detail::PointSetSource& source, double time);
    // The rows of the Fields that were too large to linger this frame, and of those that were told of.
    std::vector<std::uint32_t> tooLargeToLinger, toldTooLarge;
    std::vector<std::uint32_t> toldCrowded; // #559: the same, for the ones with too many ribbon segments for GPU particles
    std::vector<std::uint32_t> toldLeftOut; // #559: the same, for the ones that left points out
    const bool* emitterJumped = nullptr;          // #437: the host's (useEmitterJump)
    const double* wayShare = nullptr;             // the host's, too: the part of the way that Spawn reads (#632)
    const std::uint64_t* hostStep = nullptr;      // #624: the same
    PointSetMessages* messages = nullptr;         // the host's, for what the Fields tell their author
    void tellTooLargeToLinger();
    void tellLeftOutPoints(const std::vector<world_field::Binding>& bindings);
    void tellCrowdedFields(const std::vector<world_field::Binding>& bindings);
    bool hasPointSets = false;
    bool gpuFields = false;
    bool fieldNumbers = false; // nodes give numbers of a Field
    bool usesWorldFields = false;
    bool usesSceneDepth = false;
};
}
