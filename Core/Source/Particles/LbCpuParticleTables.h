#pragma once
// What the instances of a CPU particle system have in common (#384, docs/design/limits-and-costs.md): the programs of its
// two stages with their bindings and callbacks, the batch plans, and what a thread needs while it runs them. It is made
// once for a group (its descriptor world, LbSpawnableHostInternal.h) and shared by the worlds of all instances; a System
// holds only what differs between instances. Nothing here but `works` changes after System::buildTables.
#include "../Fields/LbTagList.h"
#include "LbCpuParticleBatchPlan.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Vm/LbValueNotes.h"
#include "liberafx/LiberaFX.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_detail {
using Id = std::array<std::uint8_t, 16>;
inline auto nonzero(const Id& id) noexcept -> bool
{
    return std::any_of(id.begin(), id.end(), [](auto value) { return value != 0; });
}
inline auto typeId(std::uint8_t suffix) noexcept -> Id
{
    return {0x7c, 0x7e, 0x10, 0x00, 0x25, 0x21, 0x4b, 0xdb, 0xb8, 0xa0, 0x21, 0, 0, 0, 0, suffix};
}
struct Buffer final {
    void* data = nullptr;
    std::size_t alignment = 16;
    Buffer() = default;
    Buffer(Buffer&& other) noexcept : data(std::exchange(other.data, nullptr)), alignment(other.alignment) {}
    Buffer& operator=(Buffer&&) = delete;
    ~Buffer() { reset(); }
    void reset() noexcept
    {
        if (data)
        {
            ::operator delete(data, std::align_val_t{alignment});
            data = nullptr;
        }
    }
    void allocate(std::size_t bytes, std::size_t align)
    {
        alignment = std::max<std::size_t>(16, align);
        if (bytes != 0)
        {
            data = ::operator new(bytes, std::align_val_t{alignment});
        }
    }
};
struct Io final {
    std::uint8_t kind = 0;
    std::uint32_t width = 0;
    Id node{}, root{};
    std::uint32_t component = 0;
    // A bound input (kind 0 with a root source): where System::boundInputs holds this step's value of it.
    std::uint32_t input = UINT32_MAX;
    // #402 An output Property that the graph around the system reads: its place in EventQueues::pins, and where the row of
    // a Signal holds its values (SentSignals).
    std::uint32_t pin = UINT32_MAX, lane = 0;
    std::uint32_t stage = 0; // 0 Spawn, 1 Update
    // #437 A bound input that is a row of the Emitter Matrix: which one, or kLbNoEmitterRow.
    static constexpr std::uint32_t kLbNoEmitterRow = 4;
    std::uint32_t emitterRow = kLbNoEmitterRow;
};
// #152 Event Points (docs/design/event-points.md): the kinds a particle event can be (bit mask of a source), and the
// most events one system keeps per advance (the rest are dropped and counted).
// kLbEventBroken (#193): a link of the system's Constraint Solver broke; a source holds it alone.
inline constexpr std::uint8_t kLbEventDeath = 1, kLbEventEmitted = 2, kLbEventKinds = 3, kLbEventBroken = 4;
inline constexpr std::uint32_t kLbMaxEventPoints = 4096;
// #347 Named events: a system has at most kLbMaxEventNames names (the empty one is one of them); a mask of them is a byte.
inline constexpr std::uint32_t kLbMaxEventNames = gpu_point_set::kLbMaxEventNames;
inline constexpr std::uint8_t kLbAnyEventName = 255;
// One recorded event: the point the particle became (gpu_point_set::particleVertex) and its kind.
struct EventPoint final {
    LiberaProceduralModelVertex vertex;
    std::uint8_t kind = 0;
    std::uint8_t names = 0; // kLbEventEmitted: the names that the particle fired in this step
    float ends[2] = {}; // kLbEventBroken: the two points (PointA, PointB)
    float velocity[3] = {}; // #347 a stored value of a particle's event
};
// A Constraint Solver's settings (constraint-domain.md).
struct ConstraintSettings final {
    std::uint32_t iterations = 8, substeps = 1;
    double compliance = 0, bendCompliance = 0.001, damping = 0.01, breakStretch = 0;
    // For all its shapes: how far a point's surface is from its middle (metres), and the share of its sliding it loses a step.
    double collideRadius = 0, collideFriction = 0;
};
// #151: what a block emits and publishes, in slot order, kept until the caller records it in the interpreter's order.
struct BatchEvents final {
    struct Point final {
        std::uint32_t slot = 0;
        EventPoint event;
    };
    std::vector<Point> points;  // at most kLbMaxEventPoints (reserved by the caller)
    std::uint64_t extra = 0;    // events past that, after every kept one: they cannot fit
    std::size_t stageBegin = 0; // the first of `points` of the stage that runs (a block of births has the Spawn's before the Update's)
    // Game I/O outputs: an output Signal, or an output Property with its values.
    struct Published final {
        std::uint32_t slot = 0;
        const Io* io = nullptr;
        std::array<double, 4> values{};
    };
    // What the graph needs (#402): the Signals with the Properties of their particles, and of the other particles the
    // newest value of each Property (`newest`). A block of births keeps all.
    std::vector<Published> published;
    bool keepAll = false;
    bool rest = false;                 // something is not in `published`
    std::uint64_t lost = 0;            // no memory
    std::uint32_t signalSlot = UINT32_MAX; // the last particle that sent a Signal to the graph
    struct Newest final {
        std::uint64_t id = 0; // 0: none left out
        std::array<double, 4> values{};
    };
    std::vector<Newest> newest; // one per Io::pin
    void publish(std::uint32_t slot, std::uint64_t id, const Io& io, const std::array<double, 4>& values) noexcept
    {
        if (io.kind == 3 && io.root != Id{}) signalSlot = slot;
        if (!keepAll && signalSlot != slot)
        {
            rest = true;
            if (io.pin < newest.size() && id >= newest[io.pin].id) newest[io.pin] = {id, values};
            return;
        }
        try { published.push_back({slot, &io, values}); }
        catch (const std::bad_alloc&) { ++lost; }
    }
    void clearPublished() noexcept
    {
        published.clear();
        rest = false;
        lost = 0;
        signalSlot = UINT32_MAX;
        std::fill(newest.begin(), newest.end(), Newest{});
    }
    void clear() noexcept
    {
        points.clear();
        stageBegin = 0;
        clearPublished();
        extra = 0;
    }
};
// #151 part 3 (LbCpuParticleBatchUpdate.cpp): one lane's slot range of the batched Update.
struct UpdateLane final {
    std::uint32_t begin = 0, end = 0;    // slot range
    std::vector<std::uint32_t> deaths;   // slots retired in this range (ascending within each block's phase)
    std::uint64_t batched = 0;           // particles evaluated on the batch path
    Result status = Result::Ok;          // the first failing block's status
    bool commandsStarted = false;        // ... after its commands began (not replayable)
    std::uint32_t failStart = 0, failEnd = 0; // slots scanned for the failing block
    BatchWork* work = nullptr;           // its columns in this step; lane 0's are updateWork
    std::size_t failSize = 0;
    BatchEvents events;                  // Emit Event points of this range, in slot order
    std::size_t nextDeath = 0, nextEvent = 0; // recorded so far (recordLane)
};
struct System;
// The context of a particle node. It is shared, so it does not name the instance that runs: that is the system of the
// particle the thread evaluates (System::currentParticle). A Signal input or a burst has no particle: `owner` is the
// system that made the tables (the host sends them through CpuParticleWorld::queueSignal instead).
struct Callback final {
    System* owner = nullptr;
    Id node{};
    std::uint32_t operation = 0, stage = 0;
};
// What the programs of both stages use.
struct ProgramTraits {
    bool customUpdateAge = false;
    bool usesReadById = false, usesNeighbors = false, usesPath = false;
    bool usesWorldField = false, usesSceneDepth = false;
    bool usesEmitterMotion = false;                      // ops 0x5c - 0x60
    // #264: a stage binds a project custom node (its type id): the world may not advance beside another one.
    bool projectNode = false;
    Id projectNodeType{};
};
// Start, Loop and End (the values of the Current Phase enum).
inline constexpr std::int32_t kLbPhaseCount = 3;
struct StageTables final {
    Program program;
    std::vector<CustomNodeBinding> bindings;
    Id entry{};
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    std::vector<Io> io;
    std::size_t workStride = 0, defaultStride = 0;
    // #151: why the plan could not be built (None when it was), and the program node that caused it.
    CpuBatchFallback planFallback = CpuBatchFallback::NotRun;
    Id planNode{};
    // One plan, or one per phase of the owner where Current Phase chooses the branches (#151, decodePhases): each system
    // runs the one of its own phase (System::planPhase).
    std::vector<ParticleBatchPlan> plans = std::vector<ParticleBatchPlan>(1);
};
// The VM of a stage with a plan: it checks the step's time and quality, holds the bound inputs, and replays a block that
// failed. It keeps nothing from one particle to the next, so the worlds of a group take turns with it.
struct StageVm final {
    Buffer work, defaults;
    Instance instance;
    SignalHandle entry{};
    // Starts the VM over. A run that failed may leave it waiting for its Signals (System::run).
    auto start(const StageTables& stage) noexcept -> Result;
};
// The working columns and VMs of one CPU particle system, shared by every world of its group: one set per simulation
// thread that runs worlds of the group at the same time (cpu_particle_parallel::Lanes::worker), or per lane of one large
// system, and per width in use. They are made when a thread first needs them and go with the group.
struct BatchWorks final {
    static constexpr std::size_t kLbWidths = 6; // 32, 64 .. kLbBatchMaxWidth
    static_assert(kLbBatchLanes << (kLbWidths - 1) == kLbBatchMaxWidth);
    struct Worker final {
        // The columns of a phase's plans (StageTables::plans): another phase has other columns and other constants in them.
        struct Phase final {
            std::unique_ptr<BatchWork> spawn;
            std::array<std::unique_ptr<BatchWork>, kLbWidths> update;
        };
        std::array<Phase, kLbPhaseCount> phases;
        std::array<std::unique_ptr<StageVm>, 2> vms; // 0 Spawn, 1 Update
        UpdateLane lane;         // what an Update on this thread records
        BatchEvents spawnEvents; // of the batched Spawn block being run: its Spawn stage's, then its Update stage's
    };
    std::vector<Worker> workers = std::vector<Worker>(1);
    std::array<std::atomic<std::uint32_t>, kLbWidths> users{}; // systems that may run this wide, and no wider

    // The most slots a system has, and how many Emit Event points and published outputs a lane may keep for them
    // (System::reserveSlots).
    std::atomic<std::size_t> slots{}, points{}, published{};
    std::uint32_t pins = 0; // SystemTables::pinCount
    // Room in a worker's lane for them. May throw std::bad_alloc.
    void reserveLane(Worker& worker)
    {
        worker.lane.deaths.reserve(slots.load(std::memory_order_relaxed));
        worker.lane.events.points.reserve(points.load(std::memory_order_relaxed));
        worker.lane.events.published.reserve(published.load(std::memory_order_relaxed));
        worker.lane.events.newest.resize(pins);
    }

    static auto widthIndex(std::uint32_t width) noexcept -> std::size_t
    {
        auto index = std::size_t{};
        while ((kLbBatchLanes << index) < width) ++index;
        return index;
    }
    // Whether a system may run the Update plan this wide. A plan with many columns stays at its maxWidth in wider systems.
    auto used(const ParticleBatchPlan& plan, std::size_t index) const noexcept -> bool
    {
        if (index > widthIndex(plan.maxWidth)) return false;
        for (auto at = index; at < kLbWidths; ++at)
            if (users[at].load(std::memory_order_relaxed) != 0) return true;
        return false;
    }
    // May throw std::bad_alloc.
    static auto work(std::unique_ptr<BatchWork>& place, const ParticleBatchPlan& plan, std::uint32_t width, bool chunks) -> BatchWork&
    {
        if (!place) place = std::make_unique<BatchWork>();
        place->use(plan, width, chunks);
        return *place;
    }
    // Room for `count` threads, for every width in use; frees the widths nobody uses any more. Called while no other
    // thread uses these. May throw std::bad_alloc.
    void prepare(std::size_t count, const std::vector<ParticleBatchPlan>& spawn, const std::vector<ParticleBatchPlan>& update);
    auto bytes() const noexcept -> std::uint64_t;
};
// #465: the Age of a particle that stays never reaches its Lifetime, so every reader of the two takes it for alive and the
// last frame of a flipbook stays the last. GpuStayLowering.LongestStay is the same number for GPU particles.
inline constexpr auto kLbLongestStay = 1.0f - 1.0f / (1u << 22);

struct SystemTables final {
    const System* owner = nullptr; // the system that counts these bytes
    ProgramTraits traits;
    // World Field (#82 W2): effective tags (effect + system).
    world_field::TagList tags;
    std::vector<std::uint32_t> fieldRows; // the rows that its World Field nodes read (world_field::kLbNoField: any row)
    // #92: the rows of the Draw Matrix, when connected; and those of the Emitter Matrix.
    bool hasDrawRows = false;
    std::array<Id, 4> drawRowIds{}, emitterRowIds{};
    // #437 (docs/design/spread-births.md): births are spread along the emitter's way; the Emitter Rates of the emission.
    bool spreadBirths = false;
    std::vector<Id> rateNodes;
    // #465: the part of its Lifetime where a particle that stays until the end of its scope stops its Age (0 to
    // kLbLongestStay); below 0 it dies at the end of its Lifetime.
    float staysAt = -1;
    std::uint32_t inputCount = 0; // bound inputs of both stages (Io::input)
    std::uint32_t pinCount = 0;   // output Properties of both stages that the graph reads (Io::pin)
    std::vector<CustomNodeDescriptor> descriptors;
    std::vector<Callback> callbacks;
    std::array<StageTables, 2> stages; // 0 Spawn, 1 Update
    // #581: where the notes of its nodes go. The host sets it before it plays (CpuParticleWorld::tellsValuesTo).
    ValueNotePlace notePlace;
    Id noteSystem{}, noteGroup{};
    BatchWorks works; // last: its VMs borrow the programs and descriptors
    // The VM of a stage with a plan for a thread. May throw std::bad_alloc; null when it cannot start.
    auto makeVm(std::uint32_t stage, std::unique_ptr<StageVm>& place) const -> StageVm*;
    // Emit Event points one batched Spawn block may record.
    auto spawnPoints() const noexcept -> std::size_t
    {
        return std::min<std::size_t>(kLbMaxEventPoints, kLbBatchLanes * std::size_t{stages[0].plans[0].emits + stages[1].plans[0].emits});
    }
    // Room for what a batched block of births records and publishes: everything both stages publish, because it is
    // published particle by particle. May throw std::bad_alloc.
    void reserveSpawnEvents(BatchEvents& events) const
    {
        events.points.reserve(spawnPoints());
        events.keepAll = true;
        events.published.reserve(kLbBatchLanes * (stages[0].plans[0].extra().publishes + stages[1].plans[0].extra().publishes));
    }
    // works.prepare, and the VMs of `count` threads. May throw std::bad_alloc.
    void prepare(std::size_t count);
    auto bytes() const noexcept -> std::uint64_t;
};
} // namespace liberafx::cpu_particle_detail
