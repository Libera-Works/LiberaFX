#pragma once
#include "../Math/LbFloatPolicy.h"
#include "../Collision/LbCollideNodes.h"
#include "../PointSets/LbPointRule.h"
#include "../Fields/LbWorldField.h"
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
#include "LbCpuParticleSignals.h"
#include "../Math/LbRandomMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_detail {
// #153: shared, read-only bytecode (internProgramBytes in LbCpuParticlePackage.cpp).
std::shared_ptr<const std::vector<std::uint8_t>> internProgramBytes(const std::uint8_t* bytes, std::size_t count);
struct Stage final {
    // Whether this instance runs the stage's plan: not when it has none, nor after a value error until the next life.
    bool batched = false;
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
    for (auto lane = 0u; lane < 3; ++lane)
    {
        const auto velocity = data.velocity[lane][slot] + acceleration[lane] * dt;
        const auto position = data.position[lane][slot] + velocity * dt;
        data.velocity[lane][slot] = velocity;
        data.position[lane][slot] = position;
        if (!std::isfinite(velocity) || !std::isfinite(position)) return Result::InvalidArgument;
    }
    return Result::Ok;
}
// The most shapes one Constraint takes (ConstraintShapes.Maximum in the compiler): each is tested for every point in every
// iteration, so the limit is about time.
inline constexpr std::uint32_t kLbMaxConstraintShapes = 8;
// One Constraint Shape (constraint-domain.md §12): points are held outside (or inside) it in every iteration. center and
// size are collideContact's. At most kLbMaxConstraintShapes a Constraint, in the order of their cards.
struct ConstraintShape final {
    collide_node_detail::CollideShape shape = collide_node_detail::CollideShape::Plane;
    bool inside = false;
    collide_node_detail::CollideVector3<double> center, size;
    // #461 the Matrix pin: the ids of its four rows in the root program, and the matrix at the last step and at this one.
    bool matrix = false;
    std::array<std::array<std::uint8_t, 16>, 4> rows{};
    world_field::Matrix from = world_field::kLbIdentity, to = world_field::kLbIdentity;
};
// The table bytes of a shape list: u32 count, then a shape: u32 kind (0 Plane, 1 Sphere, 2 Box) | 4 when inside | 8 with a
// Matrix, f64 center x, y, z, f64 size x, y, z, and with a Matrix the 16-byte ids of its rows. False when they are invalid.
// May throw std::bad_alloc.
bool readConstraintShapes(const std::uint8_t*& cursor, std::size_t& left, std::vector<ConstraintShape>& shapes);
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
// Constraint domain (#108, #193; docs/design/constraint-domain.md; LbCpuParticleConstraints.cpp). XPBD distance links
// between points named by stable id, solved Jacobi-style on the owner side. The links come from Topology (setLinks:
// the id pairs a topology rule joined, Stretch or Bend), never from the solver itself. Per-link state (the rest length
// captured the first step both ends are alive, broken) is a table sorted by id pair; a link the topology no longer
// gives is forgotten, a broken one stays broken while both ends live. Storage is reserved up front; a step does not
// allocate. ConstraintCore knows nothing of particles: the particle solver and the Constrain Points card both use it.
struct ConstraintLink final {
    std::uint64_t a = 0, b = 0; // a < b
    std::uint8_t bend = 0;
    auto key() const noexcept { return std::pair<std::uint64_t, std::uint64_t>{a, b}; }
};
struct ConstraintLinkState final {
    std::uint64_t a = 0, b = 0;
    double rest = -1; // kUncaptured until both ends are alive
    std::uint8_t bend = 0, broken = 0;
};
// A link that broke in the last step: the ids (a < b), the two points, and the link as the pass that broke it saw it: its
// middle, the unit direction from a to b, its rest length (RestScale applied) and how far it was stretched (as Tension).
struct ConstraintBreak final {
    std::uint64_t a = 0, b = 0;
    std::uint32_t pointA = 0, pointB = 0;
    double middle[3] = {}, direction[3] = {};
    double rest = 0, stretch = 0;
    auto key() const noexcept { return std::pair<std::uint64_t, std::uint64_t>{a, b}; }
};
struct ConstraintCore final {
    static constexpr std::uint32_t kMaxLinksPerPoint = 16;
    static constexpr std::size_t kMaxLinks = 262144;
    static constexpr double kUncaptured = -1;
    ConstraintSettings settings;
    std::vector<ConstraintShape> shapes; // at most kLbMaxConstraintShapes (reserve makes room for them)
    // This step's topology links (setLinks) and the per-link state carried between steps, both sorted by id pair.
    std::vector<ConstraintLink> incoming;
    std::vector<ConstraintLinkState> state, merged;
    std::uint64_t ignored = 0; // links past kMaxLinks or kMaxLinksPerPoint, so far
    std::uint64_t broke = 0;   // links broken so far
    // Broken links events (#193): with recordBreaks (set before reserve) a step lists the links it broke, by id pair. Past
    // kLbMaxEventPoints the lowest pairs stay, whatever pass found them, and the rest are counted.
    bool recordBreaks = false;
    std::vector<ConstraintBreak> breaks;
    std::uint64_t droppedBreaks = 0; // of the last step
    // Per point (the caller's order): its id, step start, free-motion end (the Update position), weight
    // (InvMass; 0 pins), and after step: the solved position, velocity, whether it moved and its Tension.
    std::size_t count = 0;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> ids; // sorted (id, point)
    std::array<std::vector<double>, 3> start, end, read, write, velocity;
    std::vector<double> weight, tension;
    std::vector<double> restScale; // per point (restScaleOf; resize sets 1): a link's rest is scaled by its ends' mean
    // What a point's RestScale counts as, on GPU too (GpuConstraint.lsl): a negative one is 0, a non-finite one unwritten.
    static double restScaleOf(double value) noexcept { return !std::isfinite(value) ? 1 : value > 0 ? value : 0; }
    std::vector<std::uint8_t> bound;
    // Adjacency (CSR): point p's links are first[p] .. first[p + 1]: the other point and the link's state index.
    std::vector<std::uint32_t> first, other, link;
    std::vector<double> lambda;
    std::array<std::vector<double>, 3> substepStart;

    // May throw std::bad_alloc.
    void reserve(std::size_t points, std::size_t links);
    // Replaces this step's links: `count` pairs (any order, either id first; duplicates and self-links dropped).
    // Past kMaxLinks the rest are ignored (counted).
    void setLinks(const std::array<std::uint64_t, 2>* pairs, std::size_t pairCount, bool bend) noexcept;
    void clearLinks() noexcept { incoming.clear(); }
    // Forgets every link's state (rest length, broken): the points' ids start over.
    void restart() noexcept
    {
        incoming.clear();
        state.clear();
        ignored = broke = droppedBreaks = 0;
        breaks.clear();
    }
    // Prepares `points` points; the caller fills ids, start, end and weight for 0 .. points - 1.
    auto resize(std::size_t points) noexcept -> bool;
    // Merges the links into the state, captures rest lengths from the end positions, solves and fills read
    // (positions), velocity, bound and tension. dt <= 0 only binds links.
    void step(double dt) noexcept;
    void recordBreak(const ConstraintLinkState& item, double rest) noexcept;
    // The links that are broken now (both ends still there), by id pair: two ids a link. May throw std::bad_alloc.
    void brokenLinks(std::vector<std::uint64_t>& pairs) const;
};
// The last byte of the solver's node type when the particles have a RestScale channel (0xC1 otherwise).
inline constexpr std::uint8_t kLbScaledConstraintNode = 0xC2;
struct ConstraintSolver final {
    // PrevPosition 3, InvMass 1, Tension 1: the last five custom channels. With `scaled`, RestScale 1 is before them.
    static constexpr std::uint32_t channels = 5;
    static constexpr std::uint32_t kNoSource = UINT32_MAX;
    bool scaled = false;    // ... of the node type whose particles have a RestScale (channel base - 1)
    bool requested = false; // a particle reached it in this step
    std::uint32_t base = 0; // first reserved channel (customCount - channels)
    // The scope's Point Set table entries (hidden Topology Points) whose links the solver reads: Stretch and Bend.
    // Each is `count` consecutive sets (one a merged branch of the ◆ topology).
    std::uint32_t stretchSource = kNoSource, bendSource = kNoSource, stretchCount = 0, bendCount = 0;
    ConstraintCore core;
    std::vector<std::uint32_t> order; // active slots, slot order

    // May throw std::bad_alloc; called only while creating the system.
    void reserve(std::size_t capacity);
    // Reserves the channels and their start values. InvalidBinary when the package has too few channels.
    auto bind(ParticleStorage& storage, std::uint32_t customCount) noexcept -> Result;
    // Op 0xC1: {stretch source, bend source (-1 none), stretch sets + 256 × bend sets, base}, {iterations, substeps, compliance, bendCompliance},
    // {damping, breakStretch, 0, 0}, {collide radius, collide friction, 0, 0}. Records the settings for this step's solve: the last
    // particle's count. read checks the records alone (several lanes may), apply records them.
    auto configure(const double* inputs) noexcept -> Result;
    auto read(const double* inputs, ConstraintRequest& out) const noexcept -> Result;
    void apply(const ConstraintRequest& request) noexcept;
    // Start of a step, before Update: PrevPosition = Position of every active particle.
    void begin(ParticleStorage& storage, std::size_t capacity) noexcept;
    // After Update and Spawn: reads the links (`library`, may be null), solves, then rewrites positions, velocities
    // and Tension. Particles with id >= firstNew were born in this step (PrevPosition = their spawn position).
    auto solve(ParticleStorage& storage, std::size_t capacity, double dt, std::uint64_t firstNew,
        const struct PointSetLibrary* library) noexcept -> Result;
};
struct PointSetSource;
struct PointSetLibrary;
// #193 Constrain Points (constraint-domain.md §4): a Point Set whose points the Constraint owns. It keeps a position and
// a velocity a point, moves them by Gravity, solves the links its ◆ topologies give (built over this set at the end of
// the previous advance) and publishes the constrained set in the source's place. Pinned points (InvMass <= 0) follow
// the source. LbCpuParticleConstrainedPoints.cpp.
struct ConstrainedPoints final {
    ConstraintCore core;
    std::uint32_t stretchSource = 0, stretchCount = 0, bendSource = UINT32_MAX, bendCount = 0;
    double gravity[3] = {};
    // Field: the row of the scope's Field table whose Force, times fieldStrength, is added to Gravity (-1 none).
    std::int32_t field = -1;
    double fieldStrength = 1;
    // User columns (0-based) InvMass and RestScale read (lane 0) and Tension written (lane 0); -1 none.
    std::int32_t invMassColumn = -1, restScaleColumn = -1, tensionColumn = -1;
    std::shared_ptr<const point_set::PointSet> input, output;
    std::vector<EventPoint> brokenLinks; // of the last step (core.recordBreaks)
    std::vector<double> position, velocity; // 3 a point of `input`
    std::vector<float> scratch;
    // Shared Points (point_set::Chains): who each point of position / velocity is (0: nobody), the world place of their
    // zero, and space for the links by key and for points whose place in the set changed.
    std::vector<std::uint64_t> keys;
    std::vector<std::uint8_t> present;
    double origin[3] = {};
    std::vector<std::array<std::uint64_t, 2>> keyedLinks;
    std::vector<double> oldPosition, oldVelocity;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> oldKeys;
    double lastTime = 0;
    bool started = false;
    // The table bytes after the sort: the settings, and with `fields` the Field and its strength. False when they are invalid.
    auto read(const std::uint8_t*& cursor, std::size_t& left, bool fields) -> bool;
    // The broken links as the ids the source's topologies read (CpuParticleWorld::readField).
    void readBrokenLinks(std::vector<std::uint64_t>& pairs) const;
    // Shared Points: moves position and velocity to where their points are in the set now, and the world zero to its new
    // place; keys stay 0 for a point that has none yet, and present tells which points exist.
    void follow(const point_set::Chains& chains, std::uint32_t count);
    // After the library's refresh at `time`: takes a rebuilt source set as the new input, steps and replaces source.set.
    auto step(PointSetSource& source, const PointSetLibrary& library, double time) noexcept -> Result;
    // The host replaced the source's set between two advances: keeps it as the next step's input and gives readers the
    // constrained points of the last step until then.
    void hold(PointSetSource& source) noexcept;
    // A new life of the world (pool reuse): the source's own points again, and no position, velocity, rest length or
    // broken link of the last life.
    void restart(PointSetSource& source) noexcept;
};
// The event point of a broken link: Position, Normal (the direction), Color (`color`: the mean of both ends), UV0 = (how far
// it was stretched, a random number of the pair), UV1 = (rest length, 0). False when it is not finite.
bool makeBreakEvent(const ConstraintBreak& broken, const double* color, std::uint32_t seed, float endA, float endB, EventPoint& out) noexcept;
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
    // The events this set has held so far (Point Set Count "Events so far": K × it spawns K particles per event).
    double eventTotal = 0;
    // #193 Broken links (kLbEventBroken): the user columns of PointA and PointB, and for table kind 14 the constrained set
    // (its index) whose links are meant instead of a system's.
    std::uint32_t endColumns[2] = {};
    std::uint32_t brokenOf = UINT32_MAX;
    // #193 Topology Points of a ◆ a Constraint links with: their lines end at the links it broke.
    bool torn = false;
    std::vector<std::uint64_t> tornPairs;
    // #193 the hidden Stretch links of a Constraint Solver: the solver's shapes.
    std::vector<ConstraintShape> solverShapes;
    std::array<std::uint8_t, 16> system{};
    // Topology Points (#103): the strips of a topology rule over a CPU particle system
    // (topologyKind 0, `system`), a remembering Field (1) or another Point Set (2, topologyIndex),
    // rebuilt after every advance as a line set (segments are the primitives).
    LiberaRibbonTopology* topology = nullptr;
    std::uint8_t topologyKind = 0;
    std::uint32_t topologyIndex = 0;
    std::uint32_t topologyMax = 0;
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
    std::string sprayOf; // #399: the Fluid 3D whose water fills it
    // Engine Mesh (#103): the asset identity the host supplies a mesh for (empty until it does).
    bool engineMesh = false;
    bool skinned = false; // a Skeletal Mesh (table kind 4)
    // Procedural Spline (#105, table kind 5): a curve built once at load.
    bool curve = false;
    // #110 Baked Points (table kind 8): built once at load from the frozen data.
    bool frozen = false;
    // #105 Engine Spline (kind 6: 1) and External Points (kind 7: 2) come from the host like a mesh, by slot;
    // meshIdentity then holds pointSetCurveKey / pointSetPointsKey.
    std::uint8_t external = 0; // 3: #201 Shared Points (table kind 12), 4: #165 bones and sockets (kind 16)
    bone_points::Read bones; // external 4
    // #201 Shared Points: the shared names gathered and, per attribute read, its user column.
    std::vector<std::string> sharedNames;
    std::vector<shared_points::ReadAttribute> sharedAttributes;
    std::string slot;
    std::uint32_t slotIndex = 0, slotCount = 1;
    std::string meshIdentity;
    std::uint64_t meshRevision = ~std::uint64_t{};
    // Tagged sets publish their points into the World Field (effect world, ids = index + 1).
    std::vector<std::string> tags;
    // Point Set Weight: every rebuilt set is weighted (engine meshes through a copy of the shared mesh).
    bool weighted = false;
    point_set::Weighting weighting;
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
        if (weighted)
            if (const auto status = built->weight(weighting); status != Result::Ok) return status;
        set = std::move(built);
        return Result::Ok;
    }
    std::vector<LiberaProceduralModelVertex> captured;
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
    std::uint32_t followedSlots = 0; // a bit for each slot that only a Sweep reads, along a spline that the game moves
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
    bool movingShapes = false;
    double shapeTime = -1;
    void moveShapes(Instance& root, double time) noexcept;
    // Pool reuse: every set, topology, constraint and count as load left them. Meshes and points of the host stay.
    Result restart();
    const std::shared_ptr<const PointSetMeshes>* meshes = nullptr;
    PointSetMessages* messages = nullptr;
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
struct System final : ProgramTraits {
    ~System()
    {
        // The VMs of the slots borrow the programs and node descriptors of the tables.
        slotChunks.clear();
        leaveTables();
    }
    // The scope's Point Sets (owned by the world); null when the package has none.
    PointSetLibrary* pointSets = nullptr;
    Id id{}, emissionSource{}, rateSource{};
    bool emissionCanContinue = true;
    // A Direct Draw item (package emission byte 2): it never holds its scope's end (drainCount, holdsIdle); a scope of
    // Direct Draws only is lifetime-less instead (lifetimeless, #194).
    bool persistent = false;
    // seed: this instance's system Seed (#213: instanceSystemSeed(authoredSeed, instance seed)); authoredSeed: the
    // CPU Particle's Seed setting.
    std::uint32_t authoredSeed = 0;
    std::uint32_t capacity = 0, seed = 0, queueCapacity = 0, burst = 0, emissionComponent = 0, customCount = 0, rateComponent = 0;
    double rate = 0, remainder = 0, lastTotal = 0, lastTime = -1, stepDelta = 0;
    double frameDelta = 0;
    double realTime = 0, realDelta = 0;
    double ownerRealAge = 0;  // #389: Instance Age's real output, of the owner
    // #316: the phase of the effect or Spawnable instance this system belongs to and its time (#389), as of this step.
    vfx_runtime_detail::OwnerPhase ownerPhase{};
    std::uint32_t initialBurst = 0;
    std::unique_ptr<EmitterMotion> emitterMotion; // usesEmitterMotion
    // #231: bit t = stopped at quality tier t (CpuParticleWorld::setQualityStops); qualityStopped: stopped last advance.
    std::uint8_t stoppedTiers = 0;
    bool qualityStopped = false;
    // Stops the system for its tier (LbCpuParticles.cpp): its particles end, its spawn state
    // and pending work restart, and its time and emission total follow the effect so it resumes without a catch-up.
    Result holdStopped(Instance& root, double time) noexcept;
    // #153: made only when the program reads them (initialize), so an ordinary system does not carry them.
    std::unique_ptr<ParticleSnapshot> readSnapshot;
    std::unique_ptr<NeighborIndex> neighborIndex;
    std::unique_ptr<PathIndex> pathIndex;
    // Constraint Solver (#108): when the Update program holds op 0xC1.
    std::unique_ptr<ConstraintSolver> constraints;
    // Ribbon Field (#82): another system's particles, joined in birth order,
    // form a polyline this system samples. Every system's polyline is rebuilt
    // at frame start (before any system ticks) when any system samples one.
    std::unique_ptr<FieldSpace> fieldSpace; // usesWorldField
    // #92: the Draw Matrix (simulation space -> effect world), read from the scope's VM at each step when connected
    // (SystemTables::hasDrawRows) and a Field gathers the system or is read by it; else null.
    std::unique_ptr<DrawRows> drawRows;
    auto drawMatrix() const noexcept -> const world_field::Matrix& { return drawRows ? drawRows->matrix : world_field::kLbIdentity; }
    // #127: the custom channels holding Rotation (1) and Orientation (4: x, y, z, w; w starts at 1),
    // kNoRenderChannel when no stage reads or writes them. Render reads (copyRenderParticles) use them.
    static constexpr std::uint32_t kNoRenderChannel = 0xffffffffu;
    std::uint32_t rotationChannel = kNoRenderChannel, orientationChannel = kNoRenderChannel;
    const std::vector<liberafx::world_field::Definition>* worldFields = nullptr;
    std::uint64_t nextId = 1;
    // The particles spawned in this step: the first id and how many (#105 Point Set Sample "Uniform").
    std::uint64_t spawnFirstId = 1;
    std::uint32_t spawnCount = 0;
    std::size_t live = 0;
    // #109 counted drops: work that did not fit (capacity, Event Points, the signal queue) is dropped and counted, not an error.
    std::uint64_t droppedSpawns = 0, droppedEvents = 0, droppedSignals = 0;
    // #152 Event Points: the kinds an Event Points source reads from this system (0: none, nothing is recorded), the
    // events of the current advance (in the order they happened; past kLbMaxEventPoints they count in droppedEvents).
    // The world publishes and clears them after every advance (readers see the previous frame).
    std::uint8_t eventPointKinds = 0;
    std::vector<EventPoint> eventPoints;
    // Records the particle in `slot` as an event of `kind` when a source reads that kind (LbCpuParticlePointSets.cpp).
    void recordEventPoint(std::uint8_t kind, std::uint32_t slot) noexcept;
    // The point recordEventPoint makes of the particle; false when it has no finite point.
    bool makeEventPoint(std::uint8_t kind, std::uint32_t slot, EventPoint& out) const noexcept;
    // #151: an Emit Event of a batched block: keeps the point in `blockEvents`; recordBatchEvent records it later.
    void deferEmittedEvent(BatchEvents& blockEvents, std::uint32_t slot) const noexcept;
    void recordBatchEvent(const EventPoint& event) noexcept;
    // The links the Constraint Solver broke in this step, by id pair (kLbEventBroken).
    void recordBrokenLinks() noexcept;
    Stage stages[2];
    // #384: the programs, plans and VMs, shared by the worlds of a group, and the columns and VMs this step uses
    // (bindWork, bindVm; null without a plan).
    std::shared_ptr<SystemTables> tables;
    BatchWork *spawnWork = nullptr, *updateWork = nullptr;
    std::array<StageVm*, 2> vms{};
    std::uint32_t updateWidth = kLbBatchLanes; // #270 D: how wide the Update runs; it grows with the slots
    std::uint32_t updateWidthIndex = 0;        // BatchWorks::widthIndex(updateWidth)
    // #151: per stage, which of StageTables::plans this system runs: that of its owner's phase (selectPhasePlans).
    std::array<std::int32_t, 2> planPhase{};
    ParticleStorage particleData;
    // #250: made by the first capture of a fixed-step effect that interpolates (LbCpuParticleRenderBlend.cpp).
    std::unique_ptr<RenderPrevious> renderPrevious;
    // Per-slot VMs (null chunks list when both stages have a plan and so run on the VMs of the tables).
    std::vector<SlotChunk> slotChunks;
    bool slotVms = false;
    std::vector<std::uint32_t> activeIndices;
    auto plan(std::uint32_t stage) const noexcept -> const ParticleBatchPlan&
    {
        return tables->stages[stage].plans[static_cast<std::size_t>(planPhase[stage])];
    }
    // How wide this system runs an Update plan, and its place in BatchWorks::Worker::Phase::update.
    auto widthOf(const ParticleBatchPlan& update) const noexcept -> std::uint32_t { return std::min(updateWidth, update.maxWidth); }
    auto widthIndexOf(const ParticleBatchPlan& update) const noexcept -> std::size_t
    {
        return updateWidth <= update.maxWidth ? updateWidthIndex : BatchWorks::widthIndex(update.maxWidth);
    }
    // The slot's VM of a stage without a plan.
    auto slotVm(std::uint32_t slot, std::uint32_t stage) noexcept -> Instance&
    {
        return slotChunks[slot / kLbSlotChunk].vms[stage][slot % kLbSlotChunk];
    }
    auto slotWork(std::uint32_t stage, std::uint32_t slot) noexcept -> double*
    {
        auto* base = slotChunks[slot / kLbSlotChunk].work[stage];
        return reinterpret_cast<double*>(base + std::size_t{slot % kLbSlotChunk} * tables->stages[stage].workStride);
    }
    auto slotDefaults(std::uint32_t stage, std::uint32_t slot) noexcept -> double*
    {
        auto* base = slotChunks[slot / kLbSlotChunk].defaults[stage];
        return base ? base + std::size_t{slot % kLbSlotChunk} * tables->stages[stage].defaultStride : nullptr;
    }
    // Makes at least `needed` (<= capacity) slots exist: grows the columns, the per-slot VMs and the active index.
    // InsufficientWork when memory runs out. A steady state never grows (LbCpuParticleSlots.cpp).
    Result reserveSlots(std::size_t needed) noexcept;
    // #270 D: widens the Update to cover `particles`, up to the plan's maxWidth. Called where storage grows.
    void widenUpdateBatch(std::size_t particles) noexcept;
    // Tables of its own, for parse to fill; a system that joins those of its group drops them.
    void makeTables(); // may throw std::bad_alloc
    // #384: takes part in the tables of another world's system (the same system of the same payload).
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
            auto* work = (stage == 1 ? mine.update[widthIndexOf(plan)] : mine.spawn).get();
            if (work && work->fits(plan, stage == 1 ? widthOf(plan) : kLbBatchLanes))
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
    std::unique_ptr<EventQueues> queues; // null: it publishes nothing and receives no Signal
    std::size_t incomingCount = 0;       // Signals waiting in queues->incoming
    // This step's value of every bound input of the two stages (Io::input).
    std::vector<std::array<double, 4>> boundInputs;
    Result failure = Result::Ok;
    // #445: where the failure came from: a node of the stage's program, or the rate that the graph gives.
    static constexpr std::uint8_t kLbFailedRate = 2;
    std::uint8_t failedStage = 0;
    std::uint32_t failedNode = Instance::kLbNoFailedNode;

    // Uses `shared` when another world of the group made the tables, else completes its own (buildTables, buildBatches).
    Result initialize(const CustomNodeDescriptor* registry, std::size_t registryCount, bool enableBatching = false,
        std::shared_ptr<SystemTables> shared = nullptr);
    Result buildTables(const CustomNodeDescriptor* registry, std::size_t registryCount);
    // #153: after the stage programs are loaded, keeps only the descriptors and callbacks they use (buildTables).
    void compactBindings();
    Result tick(Instance& root, double time, bool emitting, const HostQualitySnapshot& quality) noexcept;
    Result run(std::uint32_t slot, std::uint32_t stage, double time, const HostQualitySnapshot& quality) noexcept;
    void buildBatches();
    void buildBatch(std::uint32_t stageIndex);
    // Decodes the stage program into `plan`; the reason (and node index, or UINT32_MAX) when it needs the
    // interpreter (LbCpuParticleBatch.cpp).
    // phase: the branches run as in that phase of the owner (Current Phase), or kLbAnyPhase: then they may not depend on it.
    static constexpr std::int32_t kLbAnyPhase = -1;
    CpuBatchFallback decodeBatch(std::uint32_t stageIndex, ParticleBatchPlan& plan, std::uint32_t& node,
        std::int32_t phase = kLbAnyPhase);
    // One plan per phase when Current Phase chooses a stage's branches (LbCpuParticleBatchBuild.cpp).
    CpuBatchFallback decodePhases(std::uint32_t stageIndex, std::vector<ParticleBatchPlan>& plans, std::uint32_t& node);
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
    Result runBatchCommand(const BatchWork& work, const BatchCommand& command, std::uint32_t slot,
        std::size_t lane, BatchEvents* blockEvents) noexcept;
    Result readConstraint(const BatchWork& work, const BatchCommand& command, std::uint32_t slot, std::size_t lane,
        BatchEvents* blockEvents) const noexcept;
    bool checkConstraints(const BatchWork& work, const BatchCommand& command, const std::uint32_t* particles,
        std::size_t size, std::size_t first) const noexcept;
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
    const Io* signalOutput(const std::uint8_t nodeId[16]) const noexcept;
    Result collect(Instance& instance, std::uint32_t stage, double time) noexcept;
    static Result invoke(CustomNodeInvocation& call) noexcept;
    struct ParticleOps;
    // #270: a particle operation's body for one particle (slot), as System::invoke runs it; nullptr when unknown.
    using ParticleOperation = Result (*)(System&, const Callback&, std::uint32_t, CustomNodeInvocation&) noexcept;
    static ParticleOperation particleOperation(std::uint32_t operation) noexcept;
    static Result observe(void* context, const std::uint8_t nodeId[16]) noexcept;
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
void blendMaterial(const System& system, const RenderPrevious& previous, std::uint32_t slot, double blend,
    LiberaParticleMaterialValues& out) noexcept;
Result parse(const std::uint8_t* bytes, std::size_t count,
    std::vector<std::unique_ptr<System>>& systems,
    std::vector<liberafx::world_field::Definition>* worldFields = nullptr,
    std::vector<std::uint8_t>* pointSetTable = nullptr);
}

namespace liberafx {
struct CpuParticleWorld::Impl final {
    std::vector<std::unique_ptr<cpu_particle_detail::System>> systems;
    std::vector<CustomNodeDescriptor> signals;
    std::vector<world_field::Definition> worldFields;
    std::vector<world_field::Memory> fieldMemory; // one per definition once bound
    std::vector<std::uint32_t> gpuFieldPack;      // W6-1: packed bindings of the last bind
    std::vector<std::uint32_t> gpuFieldData;      // the field pack, then the Point Set block (header word 26)
    std::vector<std::uint8_t> pointSetTableBytes;
    // The scope's Point Sets; without any, one empty library that every such world reads and none changes.
    std::unique_ptr<cpu_particle_detail::PointSetLibrary> ownPointSets;
    static auto noPointSets() noexcept -> cpu_particle_detail::PointSetLibrary*;
    cpu_particle_detail::PointSetLibrary* pointSets = noPointSets();
    std::uint64_t packedPointSetRevision = 0;
    std::uint64_t packedPoseRevision = 0;
    void patchGpuPoses() noexcept;
    void rebuildGpuData();
    // Particle Points: copies each source system's live particles into its Point Set.
    Result capturePointSetParticles();
    // Topology Points: runs each topology source's rule at `time` and rebuilds its line set.
    Result buildPointSetTopologies(const CpuParticleWorld& world, double time);
    Result measureLineVelocities(cpu_particle_detail::PointSetSource& source, double time);
    std::vector<std::uint8_t> burstSent;          // §4.6: a Burst with physics sent its impulse
    // The rows of the Fields that were too large to linger this frame, and of those that were told of.
    std::vector<std::uint32_t> tooLargeToLinger, toldTooLarge;
    PointSetMessages* messages = nullptr;         // the host's, for what the Fields tell their author
    void tellTooLargeToLinger();
    double lastCaptureTime = 0;
    bool budgetStopped = false; // #233: every system stopped by the effect world's budget
    bool hasPointSets = false;
    bool gpuFields = false;
    bool usesWorldFields = false;
    bool usesSceneDepth = false;
    // #128: binds that left sources out (LbStatistics.h FieldTruncations / ParticleFieldTruncations).
    std::uint64_t fieldTruncations = 0, particleFieldTruncations = 0;
};
}
