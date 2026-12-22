#pragma once

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Vm/LbCustomNodePolicy.h"
#include "liberafx/engine/Host/LbEffectBudget.h"
#include "liberafx/engine/Host/LbGameTags.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Host/LbJobScheduler.h"
#include "liberafx/engine/Host/LbThreads.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx {
class EffectWorld;
namespace cost_timing { struct Totals; }

// #271: where this host's CPU time went since setCostTiming(true), cumulative over advances (nanoseconds).
struct SpawnableCostTiming
{
    std::uint64_t particlesNs = 0;     // CPU particle systems' steps
    std::uint64_t childrenNs = 0;      // Spawnable children: spawn and retirement
    std::uint64_t fieldTopologyNs = 0; // World Field capture, settle and binding, Point Sets and their topologies
    // #298: inside fieldTopologyNs: every World Field part, and inside that the lingering wind and Simulation Fields
    std::uint64_t worldFieldsNs = 0, lingeringWindNs = 0, simulationFieldsNs = 0;
    std::uint64_t totalNs = 0;         // the advances, whole (the rest: total minus the sections)
    std::uint64_t frames = 0;          // advances counted
};
namespace world_field { class Frame; }

namespace host { struct ParameterDeltaUpdate; }

// SpawnableHost::finish without a time limit.
inline constexpr double kLbFinishWithoutTime = -1;

enum class SpawnableHostEventKind : std::uint8_t {
    Spawn = 1, Stop = 2, Destroy = 3, Signal = 4, ForceTerminated = 5
};

enum class SpawnableScopeKind : std::uint8_t { Effect, Instance };
struct SpawnableScope final {
    SpawnableScopeKind kind = SpawnableScopeKind::Effect;
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
};
struct SpawnableDebugTarget final {
    std::uint64_t hostGeneration = 0;
    SpawnableScope scope{};
};
struct SpawnableCpuTopologyStream final {
    SpawnableDebugTarget target{};
    std::uint8_t systemId[16]{};
};

// Opaque bearer identity, valid only for the originating host generation and
// scope/system. Copy only to trusted consumers of the same coordinator.
struct CpuTopologyCoordinator final {
    std::uint64_t hostGeneration = 0;
    std::uint64_t serial = 0;
};

struct CpuTopologyJournalInspection final {
    std::size_t pendingEvents = 0, liveNodes = 0;
    std::size_t streamsUsed = 0, streamCapacity = 0;
    bool valid = false, streamCountsValid = false, streamTableFull = false;
};

struct SpawnableHostEvent final {
    SpawnableHostEventKind kind{};
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
    double time = 0;
    std::uint64_t seed = 0;
    std::uint8_t signalNodeId[16]{};
    // Spawn only: the instance of the parent template that spawned this one
    // (0 = the effect root). With the template's parent container it names the
    // parent scope, so a child can bind its ancestors' Local Field producers.
    GeneratorInstanceId parentInstanceId = 0;
};

// #88 (docs/design/topology-backend.md): where CPU particle topologies are built. Parent follows the particle
// type (CPU particles on the CPU, GPU particles on the GPU); ComputeOnly builds CPU particle topologies with the GPU
// topology kernels too, through an engine's compute executor (ribbon_adapter::Geometry::setTopologyCompute). GPU
// particles always build theirs on the GPU. Values match LIBERA_TOPOLOGY_BACKEND_*.
enum class TopologyBackend : std::uint8_t { Parent = 0, ComputeOnly = 1 };

// #257: the default and largest per-frame number of valued signal firings (SpawnableHostOptions).
inline constexpr std::uint32_t kLbDefaultValuedSignalFiringsPerFrame = 256, kLbMaxValuedSignalFiringsPerFrame = 65536;
struct SpawnableHostOptions final {
    std::size_t maxActivePerTemplate = 32;
    std::size_t memoryBudgetBytesPerTemplate = 4 * 1024 * 1024;
    std::size_t eventCapacity = 128;
    std::size_t instructionBudget = 10000;
    // Disable for interpreter comparisons; unsupported stages always use the VM.
    bool cpuParticleBatching = true;
    // #257: an ended Spawnable instance's CPU particle world is reset and kept for the template's next spawn (a
    // launcher spawns the same templates again and again) instead of being made anew. The results are the same
    // either way; off only for comparisons. A host prepared for pool reuse always keeps them.
    bool recycleInstanceWorlds = true;
    // #264: the CPU particle worlds of one Spawnable template's instances advance together, after the template's
    // instances are evaluated, instead of one by one between them (anything that needs one of them sooner advances it
    // first). With enough particles they split over the game's threads, a world per task. Each instance keeps its own
    // time, frame delta, inputs and random streams, so the results are the same bits either way; off only for
    // comparisons.
    bool instanceGroups = true;
    // #264: live particles a group needs per task before it uses one more (tests lower it).
    std::uint32_t instanceGroupParticlesPerTask = 512;
    // #151 / #251 (docs/design/thread-provider.md): the game's threads, which one CPU Particle system's batched Update
    // may split over when it has many particles (lanes = threads.lanes, the caller included). Unset = one thread:
    // LIBERA FX never starts threads of its own. Results are bit-identical for any value. A host advanced by an
    // EffectWorld uses the world's threads instead.
    Threads threads{};
    // Live particles a system needs per lane before it uses one more (below it, waking a lane costs more than it
    // saves; measured in docs/design/cpu-particle-speed.md, part 3). Tests lower it.
    std::uint32_t cpuParticlesPerLane = 1024;
    // #257: signal firings with a value (root and instance together) an effect accepts between two advances; the next
    // returns QueueRejected and is counted (StatisticsCounter::SignalValueRejects). Firings run at once, so the limit
    // costs no memory. 1 to kLbMaxValuedSignalFiringsPerFrame; the platform profile's signalValuesPerFrame sets it.
    std::uint32_t valuedSignalFiringsPerFrame = kLbDefaultValuedSignalFiringsPerFrame;
    std::vector<CustomNodePolicy> customNodePolicies;
    // Reserve this many lifecycle events for every CPU system in each
    // simulation world. Disabled by default; zero capacity is allowed and
    // fails closed on the first event. An empty world enables successfully;
    // capture of a nonexistent system returns InvalidHandle.
    // Approximate storage per world is system count * capacity *
    // sizeof(CpuParticleLifecycleEvent), plus vector/allocator overhead.
    // Add root and all concurrent child worlds, and every prepared child
    // world in every pool slot to the budget. A separate bounded stream table
    // reserves cpuTopologyMaxStreamsPerEpoch entries per host (scope/system
    // identity and bookkeeping per entry). Root and prepared-world
    // reservations are acquired before playback and retained until host
    // destruction; ordinary child reservations last until scope retirement.
    // Every system is journaled, including systems without a Draw. Its
    // coordinator must drain often enough or the bounded journal fails closed.
    bool cpuTopologyJournal = false;
    std::size_t cpuTopologyJournalCapacityPerSystem = 0;
    std::size_t cpuTopologyMaxStreamsPerEpoch = 128;
    // Opt in to lifetime-exclusive journal coordination. Requires the journal.
    // Fixed host-owned table: one entry per simultaneously live claimed
    // scope/system, including systems without a Draw. A retired scope's slot
    // is reclaimed lazily on the next claim. Zero capacity is allowed; a
    // valid claim returns InsufficientWork without failing the host.
    // Reservation is per host, including each prepared pool slot; allocated at
    // construction and retained until destruction. Approximate bytes per host
    // are capacity times (SpawnableDebugTarget + 16 UUID bytes + uint64 serial
    // + capture state + padding), plus allocator/vector overhead. In strict mode only the
    // coordinator overloads below can capture, acknowledge or validate.
    bool cpuTopologyRequireCoordinator = false;
    std::size_t cpuTopologyMaxCoordinators = 128;
    // #88: chosen when the host is created; read by the engines' Ribbon renderers (topologyBackend()).
    TopologyBackend topologyBackend = TopologyBackend::Parent;
};
// #250: whether a new host interpolates the drawing of a fixed-step effect (SpawnableHost::setRenderInterpolation).
inline constexpr bool kLbRenderInterpolationDefault = true;
struct EffectTimeSnapshot final {
    double realTime = 0, effectTime = 0, realDelta = 0, effectDelta = 0, timeScale = 1;
};
// #147 (docs/design/time-determinism.md, "Fixed step"): the fixed-step clock of an effect that chose one.
// stepSeconds 0 = the effect steps once per advance. alpha is the effect time not yet stepped as a fraction of a step
// (0 to <1): where the drawn frame sits between the last step and the next, for an engine that interpolates.
struct FixedStepInfo final {
    double stepSeconds = 0;
    double alpha = 0;
    double droppedSeconds = 0;       // effect time skipped because an advance needed more than maxSteps steps
    std::uint32_t stepsLastAdvance = 0;
    std::uint32_t maxSteps = 0;
};

// Owner-thread lifecycle and routing host for one engine-neutral package.
// Rendering and engine object operations remain the adapter's responsibility.
// Ordinary calls are owner-thread only, never concurrent. EffectWorld may hand
// an eligible host exclusively to a joined worker lane between input/publication
// boundaries. Standalone evaluation jobs are inline;
// reentrant lifecycle calls return Busy without freeing work. Submit force before
// advance/notifications for same-tick priority. Already executed side effects
// cannot be undone. Force discards queued target events before publishing its
// own cleanup notice; the adapter must invalidate matching render snapshots.
class LIBERA_RUNTIME_CORE_API SpawnableHost final {
public:
    static Result create(SpawnablePackage package, const SpawnableHostOptions& options,
                         std::unique_ptr<SpawnableHost>& out);
    // Descriptors are copied. Callback code and contexts must outlive the host.
    static Result create(SpawnablePackage package, const SpawnableHostOptions& options,
                         const CustomNodeDescriptor* registry, std::size_t registryCount,
                         std::unique_ptr<SpawnableHost>& out);
    // #153: hosts made from one shared package keep a reference instead of a copy (prepared pools use this).
    static Result create(std::shared_ptr<const SpawnablePackage> package, const SpawnableHostOptions& options,
                         const CustomNodeDescriptor* registry, std::size_t registryCount,
                         std::unique_ptr<SpawnableHost>& out);
    ~SpawnableHost();
    SpawnableHost(const SpawnableHost&) = delete;
    SpawnableHost& operator=(const SpawnableHost&) = delete;

    Result advance(double time, double frameDelta);
    // advance receives monotonic unscaled elapsed time and unscaled frame delta.
    // Changing the ratio affects only future intervals, never elapsed history.
    Result setTimeScale(double ratio);
    // #257: changes SpawnableHostOptions::valuedSignalFiringsPerFrame (1 to kLbMaxValuedSignalFiringsPerFrame), from the
    // next firing on. Owner thread. Engines that create hosts without options (or reuse prepared ones) call it.
    Result setValuedSignalFiringsPerFrame(std::uint32_t limit) noexcept;
    // #263: the limit in use, for engines that show it next to SignalValueRejects (the editor preview warning).
    std::uint32_t valuedSignalFiringsPerFrame() const noexcept;
    // #271 (Core/Source/Host/LbCostTiming.h): the editor's CPU cost measurement. On starts counting from zero, off (the
    // default) stops reading clocks. Owner thread, between advances.
    void setCostTiming(bool on);
    // Zeros while off.
    SpawnableCostTiming costTiming() const noexcept;
    // Core only: the sink an effect world binds while it does this host's share of shared work (null while off).
    cost_timing::Totals* costTimingSink() const noexcept;
    // #213 (docs/design/shared-random.md): the root instance's seed, set by the game (default 0). With the effect's
    // Fixed Seed it changes nothing. Set it before the first advance: particles already born keep their Seeds.
    Result setSeed(std::uint32_t seed);
    // The root instance's seed in use: the Fixed Seed, else the game's. Spawned instances publish theirs in their
    // Spawn event's seed.
    std::uint32_t instanceSeed() const noexcept;
    EffectTimeSnapshot timeSnapshot() const noexcept;
    FixedStepInfo fixedStepInfo() const noexcept;
    // #250 (docs/design/time-determinism.md, "Fixed step"): render interpolation of a fixed-step effect. On, the CPU
    // particle readers (cpuParticleAt, cpuParticleTiming, cpuParticleRead, cpuParticleReadRender,
    // cpuParticleReadMaterial) return each particle mixed between the step before the last and the last step by
    // fixedStepInfo().alpha: the drawn frame is exactly one step behind the engine's time and moves smoothly at any
    // frame rate. Off, they return the last step (as before). The simulation is the same either way. No effect on an
    // effect without a fixed step. Default kLbRenderInterpolationDefault; owner thread, between advances; turning it on
    // takes effect from the next advance that steps.
    Result setRenderInterpolation(bool on) noexcept;
    bool renderInterpolation() const noexcept;
    // #250: the alpha the CPU readers mix by now, for a GPU renderer that mixes its own copy the same way: 0 to < 1 while
    // a fixed-step effect interpolates, else exactly 1 (draw the last step).
    double renderBlend() const noexcept;
    // #147: an engine that runs GPU programs of a fixed-step effect dispatches them once per step of the last advance
    // (fixedStepInfo().stepsLastAdvance), each with stepSeconds. The inputs it reads for a dispatch (burst triggers,
    // spawn rate, Emitter Matrix rows) must be that step's: watch those nodes once after creating the host, then read
    // fixedStepValue(scope, node, step) for step 0 .. stepsLastAdvance - 1. Values are recorded for the root and every
    // live child that has the node; a scope or node with no record for that step (not watched, the child did not exist
    // yet) reads its current value, as rootValue/childValue. step past the last advance's steps is InvalidArgument.
    Result watchFixedStepValue(const std::uint8_t nodeId[16]);
    // The effect time at the end of step (0 .. stepsLastAdvance - 1): the elapsed time of that step's GPU dispatch.
    Result fixedStepTime(std::uint32_t step, double& time) const;
    Result fixedStepValue(const SpawnableScope& scope, const std::uint8_t nodeId[16], std::uint32_t step, double out[4],
                          std::uint8_t& width) const;
    Result dispatchSignal(const std::uint8_t nodeId[16]);
    Result fireGameSignal(const char* name);
    // #196: fires an Input Signal that carries a value (width = its type's: 1, 2, 3, 4 or 16), in effect
    // coordinates. The value is written first, so what the signal starts reads this firing's value. A valued
    // signal fired without a value, or a value for a signal without one, is InvalidValueType.
    Result fireGameSignal(const char* name, const double* values, std::size_t width);
    // #196: the same with an engine value converted once by the coordinate basis (as setGameSpatialProperty).
    Result fireGameSpatialSignal(const char* name, SpatialValueKind kind, const double* values, std::size_t width);
    Result setGameProperty(const char* name, const double* values, std::size_t width);
    Result setInstanceProperty(const SpawnableDebugTarget& target, const char* name,
                               const double* values, std::size_t width);
    Result instanceProperty(const SpawnableDebugTarget& target, const char* name,
                            double values[16], std::uint8_t& width);
    Result fireInstanceSignal(const SpawnableDebugTarget& target, const char* name);
    // #196: an Instance Input Signal with a value (effect coordinates; spatialKind < 0 means no conversion).
    Result fireInstanceSignal(const SpawnableDebugTarget& target, const char* name, const double* values,
                              std::size_t width, int spatialKind = -1);
    Result instancePortName(const std::uint8_t containerId[16], std::size_t index,
                            const char*& name) const noexcept;
    // The owner's world transform in host coordinates (double): a 3x4 (width 12) or a 4x4 whose row 3 is
    // (0, 0, 0, 1) (width 16), row-major, column vectors. Core keeps it relative to the origin (#144 stage 5).
    Result setOwnerMatrix(const double* values, std::size_t width);
    // #144 stage 5 (docs/design/vm-typed-values.md, "The float/double boundary"): the instance origin O. Every value
    // inside the effect (particles, Draw and Emitter matrices, Point Sets, draw descriptions, GPU uniforms) is float
    // and relative to O; Core adds or subtracts O in double where values cross to the host. O is fixed by setOrigin,
    // by the first setOwnerMatrix (its translation) or by the start, whichever comes first, and is never rebased;
    // pool reuse clears it. Only an effect that reads Owner Matrix takes a non-zero O (setOrigin: NotReady otherwise); O
    // is rounded to binary32 so the world identity T(-O) that unconnected placements read is exact. setOrigin takes
    // host coordinates; Busy once O is fixed.
    Result setOrigin(const double hostPosition[3]);
    // O in effect coordinates (metres, effect axes) and in host coordinates. An engine places effect-space output
    // with EffectToHost x Translate(O), building camera-relative transforms in double: (O - camera) + relative.
    Result origin(double effectOut[3]) const noexcept;
    Result hostOrigin(double hostOut[3]) const noexcept;
    bool originFixed() const noexcept;
    // #262 (docs/design/instance-matrix.md): a Spawnable instance's Instance Matrix, the value wired into its group's
    // Instance Matrix pin (identity when unconnected), as the instance sees it now (captured at spawn, or Live).
    // effectOut: row-major 4x4, column vectors, effect coordinates with O added (not relative to O). The instance
    // scope's LOD distance, sort point and bounds centre are its translation; instancePosition gives it in host
    // coordinates. A template compiled without one (pin unconnected, no Instance Matrix node) answers the identity.
    // InvalidHandle for an unknown container or instance.
    Result instanceMatrix(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                          double effectOut[16]) const;
    Result instancePosition(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                            double hostOut[3]) const;
    // #112 Post Process (docs/design/post-process.md): the root Post Process Screens as seen by one drawing camera
    // (host camera-to-world, columns Right, Up, Forward, Position in host units, and the host projection: mode,
    // vertical FOV in radians or orthographic height in host units, width/height, near in host units; #124).
    // Each entry's weight already includes the distance and screen falloffs; merge them with post_process::merge.
    Result postProcessEntries(const double hostCameraToWorld[16], const double hostProjection[4],
        post_process::Entry* out, std::size_t capacity, std::size_t& count) const;
    // EffectWorld use only: owner thread, before any host of the frame runs.
    void captureWorldFields(world_field::Frame& frame) const;
    void bindWorldFields(world_field::Frame* frame);
    [[nodiscard]] auto usesWorldFields() const noexcept -> bool;
    // #175: a CPU particle system of this effect or its spawned instances reads the scene depth.
    [[nodiscard]] auto usesSceneDepth() const noexcept -> bool;
    // W6-3: GPU particle system `source` (engine-chosen id) as a World Field source
    // with `tags`. points are xyz triples in effect space (the engine's GPU reduction:
    // one representative point per occupied cell), ids one per point (stable cell keys).
    // Owner thread, between advances; replaces the source's previous points. The next
    // advance captures them like a tagged CPU system. tagCount == 0 removes the source.
    Result setGpuFieldSource(std::uint32_t source, const char* const* tags, std::size_t tagCount,
        const double* points, const std::uint64_t* ids, std::size_t count);
    // Whether a Collect Libera Particles Field took GPU source `source` in the last advance.
    // Engines reduce and read back only while this is true (and once to find out).
    [[nodiscard]] bool gpuFieldSourceCollected(std::uint32_t source) const noexcept;
    // #92: GPU source `source`'s Draw Matrix (simulation space -> effect world; row-major, translation
    // at 3, 7, 11, effect space; null = identity). Kept until the source is removed. Effect world is
    // the World Field's space: nothing places an effect implicitly.
    Result setGpuFieldSourceDrawMatrix(std::uint32_t source, const double* values);
    // Fluid Field (field-kinds.md §7.1): engine fluid `source`'s coarse grid, read back from the GPU.
    // domainToEffect maps the fluid's domain metres to effect world (row-major, column vectors); the
    // grid fills [boxMin, boxMin + boxSize] in domain metres with dims cells (each axis 1..64, at most
    // 32768); cells are 4 floats a cell (velocity along the domain axes in m/s, density), x fastest.
    // Owner thread, between advances; replaces the previous grid. tagCount == 0 removes the source.
    Result setFluidFieldSource(std::uint32_t source, const char* const* tags, std::size_t tagCount,
        const double* domainToEffect, const double* boxMin, const double* boxSize, const std::uint32_t* dims,
        const float* cells);
    // Whether a Collect Libera Fluids Field took fluid source `source` in the last advance. Engines
    // reduce and read back only while this is true (and once to find out).
    [[nodiscard]] bool fluidFieldSourceCollected(std::uint32_t source) const noexcept;
    // Particle Field (field-kinds.md §10.6): GPU particle system grid `source` (engine-chosen id) for Field table row
    // `field`, gathered by the engine's GPU pass (shader module GpuFieldGather) and read back: dims cells (each axis
    // 1..64, at most 32768), 4 fixed-point words a cell (liberafx/engine/Fields/LbParticleField.h), x fastest. Owner thread, between
    // advances; replaces the previous grid. Null cells (or dims) remove the source.
    Result setParticleFieldSource(std::uint32_t source, std::uint32_t field, const std::uint32_t* dims, const std::uint32_t* cells);
    // Whether a Particle Field took source `source` in the last advance. Engines gather and read back only while
    // this is true (and once to find out).
    [[nodiscard]] bool particleFieldSourceCollected(std::uint32_t source) const noexcept;
    Result setCoordinateBasis(const CoordinateBasis& basis);
    CoordinateBasis coordinateBasis() const noexcept;
    Result setGameSpatialProperty(const char* name, SpatialValueKind kind, const double* values, std::size_t width);
    Result setHostQuality(const HostQualitySnapshot& snapshot);
    // The last snapshot setHostQuality accepted (Unprovided before the first). Owner thread, between
    // advances: engines pass it to Render Graph evaluators so Scalability follows the same tier (#109).
    HostQualitySnapshot hostQuality() const noexcept;
    // #231 (docs/design/quality-lod.md §8.1): whether a GPU Particle system set to Stop is stopped at the host's tier
    // (container null: a system of the root scope). Engines skip its simulation and clear its particles while it is.
    bool gpuSystemStopped(const std::uint8_t *containerId, const std::uint8_t systemId[16]) const noexcept;
    // #233 (docs/design/quality-lod.md §8.3) budget and significance. The package's group, priority and When over
    // budget; the game may override the priority (overridePriority false: back to the package's). The shared
    // EffectWorld sets the state before each advance (applyBudget, EffectWorld use only, owner thread); a Stopped host
    // stops every system and Spawnable Group at that boundary (gpuSystemStopped answers true for all its GPU systems), a
    // Hidden one only asks the engines not to build or draw it (budgetHidden). A decision applied with an epoch ends
    // (the host is back to Run) once the world advances that epoch, which it does when its budget is removed.
    const BudgetSettings& budgetSettings() const noexcept;
    Result setBudgetPriority(std::int32_t priority, bool overridePriority = true) noexcept;
    BudgetReport budget() const noexcept;
    bool budgetHidden() const noexcept;
    void applyBudget(const BudgetReport& report, BudgetEpoch epoch = {}) noexcept;
    // #289 (docs/design/instance-tags-and-time.md): game tags, the team's game rules (never the effect tags World
    // Fields use). The instance's set is the package's "gameTags" plus the tags the game gives when it creates the
    // instance (setGameTags replaces those; a pool release forgets them). At most kLbMaxGameTags in all, each 1 ..
    // kLbMaxGameTagLength bytes; a duplicate is kept once. Owner thread, between advances.
    Result setGameTags(const char* const* tags, std::size_t count) noexcept;
    std::size_t gameTagCount() const noexcept;
    const char* gameTag(std::size_t index) const noexcept; // null past the end
    bool matchesGameTags(const GameTagQuery& query) const noexcept;
    // Hidden by the game: the engines build and draw nothing; the simulation goes on unless frozen. displayHidden():
    // hidden by the game or by the budget (budgetHidden), what the engines ask before they build or draw.
    Result setHidden(bool hidden) noexcept;
    bool hidden() const noexcept;
    bool displayHidden() const noexcept;
    // Frozen: every advance moves effect time by 0 (as a time scale of 0) until unfrozen; it keeps drawing unless
    // hidden. The engine's own time keeps running, so unfreezing does not catch up.
    Result setFrozen(bool frozen) noexcept;
    bool frozen() const noexcept;
    // The effect world that keeps this host for game-tag operations (the last that advanced it), or null.
    EffectWorld* linkedEffectWorld() const noexcept;
    // Stop with an optional Signal name (GameTagOperation::Stop): see StopOutcome. An effect that cannot take the
    // Signal (not started, failed) is killed. NotReady once stopped or finished.
    Result stopWithSignal(const char* signal, StopOutcome& outcome) noexcept;
    // One game-tag operation on this instance (what EffectWorld::applyGameTagOperation does to each match, and what an
    // engine does to a player it found): Hide hides, HideAndFreeze hides and freezes, Show shows and thaws, Stop is
    // stopWithSignal (Ok with nothing done, outcome AlreadySignalled, once stopped or finished).
    Result applyGameTagOperation(GameTagOperation operation, const char* signal, StopOutcome& outcome) noexcept;
    // What the instance costs the budget now: [0] 1, [1] live CPU particles of every scope, [2] the GPU particle slots
    // the engine last reported (EngineStatistics::gpuCapacity). Owner thread, between advances.
    std::array<std::uint64_t, kLbBudgetCostCount> budgetCosts() const noexcept;
    // Where the budget measures view distances from: the Owner Matrix translation (the world origin until one is
    // set), in host coordinates.
    void budgetPosition(double hostOut[3]) const noexcept;
    // #88: SpawnableHostOptions::topologyBackend, as created.
    TopologyBackend topologyBackend() const noexcept;
    Result setNodeParameter(const std::uint8_t containerId[16], const std::uint8_t nodeId[16],
                            std::uint32_t inputSlot, std::uint32_t component,
                            bool isInt32, std::int32_t intValue, double floatValue);
    Result setNodeParameters(const host::ParameterDeltaUpdate* updates, std::size_t count);
    // #290 (docs/design/game-api.md §6): the soft end. The root stops emitting, Owner Destroy reaches the live
    // instances, and once everything has ended On Destroy fires and the root is finished; GPU particles at the root
    // are waited for as long as they can live (SpawnablePackage::rootGpuLifetime). seconds: the effect ends at that
    // effect time from now at the latest, dropping what is left before On Destroy (0: inside this call); negative or
    // infinite: no limit. A later call can only bring the end nearer.
    Result finish(double seconds = kLbFinishWithoutTime);
    EffectFinishState finishState() const noexcept;
    // At once, whatever plays: no Owner Destroy, no On Destroy, waiting work and Output Signals dropped, one Stop event
    // for each live instance (also when the event queue is full). Not a Finish of 0 seconds. NotReady once stopped.
    Result stop();
    // Notification only: nodeId is an explicit user-authored signal entry.
    // Every call is a separate arrival; no fixed immediate/boundary End policy,
    // rootEnding, lifetime change or automatic Destroy is attached to it.
    Result notifyEndRequest(const SpawnableScope& scope, const std::uint8_t nodeId[16]);
    // Effect covers root, all child pools, pending spawns and continuations.
    // Instance covers (containerId,instanceId) and its dynamically owned
    // descendant subtree, including deferred signals, CPU worlds and queued
    // spawns. Sibling instances and Destroy-route targets remain unaffected.
    // Per-descendant cleanup notices are retained beyond eventCapacity.
    // Issued, retired targets and duplicate requests succeed without replay.
    Result forceTerminate(const SpawnableScope& scope);
    // Only at an owner/job boundary. Scope Effect means root only here.
    Result debugTarget(const SpawnableScope& scope, SpawnableDebugTarget& out) noexcept;
    Result setDebugHooks(const SpawnableDebugTarget& target, const ExecutionDebugHooks& hooks) noexcept;
    std::uint64_t debugGeneration() const noexcept;
    // Snapshot of live CPU journal scope/system identities at this boundary;
    // scopes both born and retired during an operation are not a lifecycle log. The
    // strict journal-retirement hold is experimental: it does not yet preserve
    // natural child Destroy/route time or ordering, and must not be exposed as
    // a completed playback integration.
    // caller must serialize every host operation and worker at the same owner
    // boundary. No callbacks and no allocation. On insufficient capacity,
    // written=0, required is the full count and output remains unchanged.
    // Output, written and required must not overlap. This is not a reservation.
    Result cpuTopologyStreams(SpawnableCpuTopologyStream* output, std::size_t capacity,
        std::size_t& written, std::size_t& required) const noexcept;
    bool supportsWorkerExecution() const noexcept;
    bool supportsPoolReuse() const noexcept;
    bool supportsSharedExecution() const noexcept;
    bool supportsParallelPreparation() const noexcept;
    std::size_t simulationWorkEstimate() const noexcept;
    // #251 (thread-provider.md §6a): one effect-world advance of this host, measured and smoothed (EWMA, seconds);
    // negative until an effect world has measured one. Only the order effects run in uses it, never their results.
    double measuredAdvanceSeconds() const noexcept;
    // #251 §6b: the package's compiled cost weight (header flag kLbPackageHeaderCostWeight); 0 when it has none.
    std::uint64_t costWeight() const noexcept;

    Result rootValue(const std::uint8_t nodeId[16], double out[4],
                     std::uint8_t& width) const;
    Result childValue(const std::uint8_t containerId[16], GeneratorInstanceId instanceId,
                      const std::uint8_t nodeId[16], double out[4], std::uint8_t& width) const;
    // Effect time after which the scope creates no new particles, or +infinity
    // while no end is known. Root: Finish, automatic end, stop or finished.
    // Child: its Life Time deadline (it may still drain before Destroy), or the
    // root's stop/finished time; Finish of the root alone does not close children.
    // Released or unknown child scopes return InvalidHandle. Adapters emit only
    // for the part of a frame before this time and must not sample emission
    // inputs (rate, burst) for a frame that starts at or after it.
    Result scopeEmissionEnd(const SpawnableScope& scope, double& endTime) const;
    bool popEvent(SpawnableHostEvent& out) noexcept;
    bool popGameIoEvent(NamedIoEvent& out) noexcept;
    std::size_t activeCount() const noexcept;
    bool rootFinished() const noexcept;
    bool stopped() const noexcept; // #289: stopped (Stop, or a game-tag Stop that killed it): engines release it
    bool hasCpuParticleEvents() const noexcept;
    const SpawnablePackage& package() const noexcept;
    Result cpuParticleCount(const std::uint8_t systemId[16], std::size_t& out) const noexcept;
    /// #109 counted drops of CPU particles (spawns beyond capacity, full event and signal queues) since the host started.
    CpuParticleWorld::Drops cpuParticleDrops() const noexcept;
    /// #128 limits and costs (LbStatistics.h): CPU time of advance, CPU particles, capacity and storage bytes, the
    /// engine's last report and every counter (drops, truncations, skips; ended scopes included). systems, when
    /// given, is replaced by one entry per CPU Particle system (merged over scopes). Owner thread, between advances.
    Result statistics(EffectStatistics& out, std::vector<SystemStatistics>* systems = nullptr) const;
    /// #257: only statistics' counters, without the per-system numbers (no allocation): what an engine checks every
    /// frame to warn about the first drop of each kind.
    Result counters(std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)>& out) const noexcept;
    /// #153 Estimated bytes this host holds now (host state, queues, child storage, idle and live CPU worlds), not
    /// counting the package it shares with the other hosts of its pool. Prepared pools budget with it.
    std::uint64_t reservedBytes() const noexcept;
    /// #128 the engine's numbers of the last frame (GPU capacity and bytes, GPU time, vertices, render bytes).
    /// Replaces the previous report.
    void reportEngineStatistics(const EngineStatistics& values) noexcept;
    /// #128 adds to a counter only the engine can count (FluidDrops, VisibilitySkips); InvalidArgument otherwise.
    Result addEngineCount(StatisticsCounter counter, std::uint64_t count) noexcept;
    // #110 Bake: the root effect's Simulation Field grid (see CpuParticleWorld::fieldGrid).
    // #110 Bake (Flow Map): samples the root effect's World Field `field` at effect-space positions after the last
    // advance (standalone hosts; NotReady inside an EffectWorld or before the first advance).
    Result sampleWorldField(std::size_t field, const double* positions, std::size_t count, double* out);
    Result cpuWorldFieldGrid(std::size_t field, std::uint32_t dims[3], double& cell, std::vector<float>& xyz) const;
    Result cpuParticleAt(const std::uint8_t systemId[16], std::size_t index, CpuParticleSnapshot& out) const noexcept;
    Result cpuParticleTiming(const SpawnableScope& scope, const std::uint8_t systemId[16],
        std::size_t index, CpuParticleTiming& out) const noexcept;
    Result cpuParticleRead(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // Field topology (W4): what Field `field` of the scope's CPU particle world
    // holds now (the Field must remember), in capture order. id = capture
    // order, effect-space position, white, size 1; timings.age = time since
    // captured. Same paging as cpuParticleRead (written < capacity ends).
    // #103 Engine Mesh Point Sets. pointSetMeshIdentities lists the asset identities this
    // package's Point Sets need (every scope, first use order, no duplicates). The engine
    // supplies each mesh with setPointSetMesh, in host space (the mesh's own units and axes;
    // the coordinate basis converts it to effect space), between steps: vertices as LiberaProceduralModelVertex (position, normal, tangent, uv, uv2,
    // color) and triangles as index triples. vertexCount 0 clears it. The sets update at the
    // next step of every scope.
    std::vector<std::string> pointSetMeshIdentities() const;
    // #102 Engine Textures read by Point Texture (docs/design/morph-colors.md). pointSetTextureIdentities lists the
    // asset identities this package's Point Attributes read (every scope, first use order, no duplicates). The
    // engine sends each once with setPointSetTexture: width x height RGBA8 texels, row 0 at UV v = 0 of its own
    // meshes; srgb when R, G and B are sRGB-encoded. At most kLbMaxPointTextureSize a side; width or height 0
    // clears it. The sets that read it are rebuilt at the next step of every scope.
    std::vector<std::string> pointSetTextureIdentities() const;
    Result setPointSetTexture(const char* identity, std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba,
        bool srgb) noexcept;
    Result setPointSetMesh(const char* identity, const LiberaProceduralModelVertex* vertices, std::uint32_t vertexCount,
        const std::uint32_t* indices, std::uint32_t indexCount) noexcept;
    // #103 phase 5, Skeletal Mesh Point Sets (GPU and CPU read them the same way). pointSetSkinnedMeshIdentities
    // lists the identities above that are skeletal meshes. After setPointSetMesh (the reference pose), the engine
    // gives the skin once: four bone indices and weights per vertex (bones index the pose matrices). Then before
    // each step it gives the pose: boneCount row-major 3x4 matrices, reference pose to the current pose, in host
    // space (the coordinate basis converts them). A new mesh clears the skin. boneNames (optional, for bone groups
    // in Point Set Weight): boneCount UTF-8 names, each ending in '\0', boneNamesBytes in all.
    std::vector<std::string> pointSetSkinnedMeshIdentities() const;
    Result setPointSetMeshSkin(const char* identity, const std::uint16_t* bones, const float* weights, std::uint32_t vertexCount,
        std::uint32_t boneCount, const char* boneNames = nullptr, std::uint32_t boneNamesBytes = 0) noexcept;
    Result setPointSetMeshPose(const char* identity, const float* matrices, std::uint32_t boneCount) noexcept;
    // #101 material sections of a mesh above, after setPointSetMesh: section k covers triangles [first[k], first[k + 1])
    // (first[0] = 0; the engine lists its sub-meshes in order). names (optional): sectionCount UTF-8 names, each
    // ending in '\0', namesBytes in all (Point Set Weight, Sections). A new mesh clears them.
    Result setPointSetMeshSections(const char* identity, const std::uint32_t* first, std::uint32_t sectionCount,
        const char* names = nullptr, std::uint32_t namesBytes = 0) noexcept;
    // Morphs (blend shapes / morph targets) of a mesh above: once, morphCount blocks of vertexCount * 6 floats
    // (position delta, normal delta; host space), then a weight a morph whenever they change (usually each frame).
    Result setPointSetMeshMorphs(const char* identity, const float* deltas, std::uint32_t vertexCount, std::uint32_t morphCount) noexcept;
    Result setPointSetMeshMorphWeights(const char* identity, const float* weights, std::uint32_t morphCount) noexcept;
    // #105 Engine Splines. pointSetCurveSlots lists the slots the package's Engine Spline Point Sets name, each with
    // the most splines it holds. setPointSetCurve supplies spline `index` of a slot: `count` knots of 16 floats
    // (position 3, arrive 3, leave 3 as offsets from the knot, up 3, roll, scale 3) in host space; type 0 Bezier,
    // 1 Catmull-Rom. Call it again whenever the spline changes; count 0 clears it.
    std::vector<PointSetCurveSlot> pointSetCurveSlots() const;
    Result setPointSetCurve(const char* slot, std::uint32_t index, std::uint32_t type, bool closed, const float* knots,
        std::uint32_t count) noexcept;
    // #105 External Points: any point list of the game (enemies, hits), vertices in host space, no triangles.
    std::vector<std::string> pointSetPointSlots() const;
    // #201: the shared Point Sets the package reads (table kind 12), one entry per distinct read. The shared effect
    // world supplies them before each advance (EffectWorld::setSharedPoints).
    std::vector<shared_points::Read> sharedPointReads() const;
    // #110: the root effect's Point Set `index` in the frozen layout (CpuParticleWorld::freezePointSet).
    Result freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
        std::uint8_t& primitive) const;
    // #192: the scope's Point Set `index` as it is now (CpuParticleWorld::pointSet), for a Procedural Model that copies to its
    // points or sweeps along its curve. The copy shares its data. NotReady while it has no points.
    Result pointSet(const SpawnableScope& scope, std::size_t index, point_set::PointSet& set) const noexcept;
    Result setPointSetPoints(const char* slot, const LiberaProceduralModelVertex* vertices, std::uint32_t count) noexcept;
    Result cpuFieldRead(const SpawnableScope& scope, std::size_t field, std::size_t first,
        CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // #193: the scope's broken Constraint links (CpuParticleWorld::readBrokenLinks; the system and field of a Ribbon draw).
    Result cpuBrokenLinks(const SpawnableScope& scope, const std::uint8_t system[16], std::int64_t field,
        std::vector<std::uint64_t>& pairs) const noexcept;
    // W6-1: the scope's World Field bindings packed for the GPU (world_field::pack
    // layout) as of its last advance; empty when no Field is read by GPU
    // particles. The pointer is valid until the next advance, stop or release.
    Result worldFieldGpuData(const SpawnableScope& scope, const std::uint32_t*& data, std::size_t& words) const noexcept;
    // #140 GPU sources (docs/design/gpu-point-set-sources.md): whether a CPU reader reads Point Set `set` of the scope (read
    // its region back only then), and hand over a read-back region (owner thread, between advances).
    Result gpuPointSetReadBack(const SpawnableScope& scope, std::uint32_t set, bool& wanted) const noexcept;
    Result setGpuPointSet(const SpawnableScope& scope, std::uint32_t set, const std::uint32_t* words, std::uint64_t count) noexcept;
    // Owner-thread/job-boundary only. The target must still identify this
    // current host generation and an existing CPU scope/system. Like
    // cpuParticleRead, this can read a retained world before start, after root
    // finish or while a child retires; stop/force can clear or remove worlds.
    // Stale generations and absent scopes/systems return InvalidHandle.
    // debugTarget() has stricter debugger lifecycle rules; alternatively form
    // a target from debugGeneration() and the desired SpawnableScope.
    // See CpuParticleWorld::topologySnapshot for buffer and position semantics.
    // Output and any resulting edges belong to the caller. Discard them on
    // reset/release or scope retirement; after another simulation step they are
    // historical and must be rebound against a fresh snapshot before use.
    Result cpuTopologySnapshot(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        topology::Node* nodes, std::size_t capacity, std::size_t& written) const noexcept;
    // One coordinator per scope/system drains the complete journal and shares
    // its resulting immutable topology with all Draws. Do not drain separately
    // for individual Draws. The snapshot and events are from one owner/job
    // boundary; buffers and counts must be caller-owned and non-overlapping.
    // InsufficientWork from too-small capture buffers does not drain or latch;
    // retry with larger buffers. Stream-table exhaustion does not drain or
    // latch; retry after the next epoch. Actual journal overflow latches
    // InsufficientWork for all consumers. On failure counts, epoch and token
    // are zero; buffer contents are unspecified. Preserve a drained batch
    // and snapshot until updateSequential commits, including capacity retries;
    // then acknowledge that exact token with commitCpuTopologyJournal. Only one
    // capture may be outstanding per host and simulation is Busy until commit.
    // An unrecoverable update must be aborted; abort invalidates the entire
    // host's topology and requires a new host lifetime.
    // Force-terminating any child during an outstanding capture cancels the
    // token and permanently invalidates the entire host topology, even when
    // that child is unrelated to the captured scope. An existing host failure
    // also cancels the pending token; commit/abort report that failure.
    // A scope/system may be captured only once per epoch, so separate Draws
    // cannot silently drain the same history twice. The bounded stream table
    // rejects additional distinct systems before consuming their journals.
    // Before every submission, *each* consumer must validate the capture's
    // epoch. Busy is not permission to submit. Any other non-Ok result
    // invalidates old geometry; retired scopes are terminal InvalidHandle.
    // A later operation may invalidate even an otherwise unchanged scope.
    // Validation can latch a world failure and cancel a pending token; it is
    // non-const. These functions are owner-thread/job-boundary only, not
    // thread-safe, and do not submit.
    Result captureCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuParticleLifecycleEvent* events, std::size_t eventCapacity, std::size_t& eventCount,
        topology::Node* nodes, std::size_t nodeCapacity, std::size_t& nodeCount,
        std::uint64_t& epoch, std::uint64_t& token) noexcept;
    Result commitCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t token) noexcept;
    Result abortCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t token) noexcept;
    Result validateCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        std::uint64_t epoch) noexcept;
    // Strict coordinator mode is selected at host construction. Claim before
    // capture; only one claim may exist per scope/system. A reservation that
    // has never started capture may be abandoned and claimed again. Returned
    // identities are unique within the host generation; a released token is
    // never revived. A duplicate claim or incorrect/unclaimed coordinator is
    // InvalidHandle without disturbing the current owner.
    // While any capture is outstanding, claim returns Busy. A full table
    // returns retryable InsufficientWork without latching; serial exhaustion
    // latches an error for the whole host. A short
    // capture remains retryable and does not drain. The same coordinator is
    // shared by Draws for validate, never used for multiple independent drains.
    // In strict mode, input/clock/quality/parameter/debug-hook changes return
    // Busy while a capture token is outstanding. They also reject reentrant
    // changes during a host operation. Stop and force remain explicit
    // cancellation paths. Those strict input methods also reserve against
    // EffectWorld and private CPU playback. This is not a general Host lock:
    // journal operations, getters, event consumers, borrowed references and
    // renderer resources still require external exclusive serialization.
    // Abandon before capture starts releases only that reservation, including
    // while another scope has a pending capture. Retryable preflight errors
    // (e.g. short buffers) have not started capture. Once capture passes
    // preflight and starts snapshot/drain, even an empty or committed capture
    // cannot be replaced: abandoning it permanently latches NotReady host-wide
    // and cancels any in-flight capture, including in a different scope.
    // Partial capture failures already latch their error host-wide.
    // On host failure the failure wins and pending captures are invalidated.
    // Stop, force and scope retirement invalidate affected targets. A pool
    // reset invalidates the host generation after obtaining a new generation
    // and before changing any world, even if a later reset step fails. A Busy,
    // unsupported or generation-exhausted reset returns before that point.
    // Discard caller state on every reset attempt. The bounded table reclaims
    // retired scopes on the next claim; stop and force also clean affected
    // identities. Abandon of an unclaimed, released or retired token returns
    // InvalidHandle unless an already-latched host failure takes precedence.
    // This bearer API cannot detect a caller silently dropping its identity:
    // the owner must explicitly abandon before dropping a live coordinator.
    // Owner-thread/job-boundary only; no concurrent host or token access.
    Result claimCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator& coordinator) noexcept;
    Result abandonCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator) noexcept;
    // RAII owner teardown only, on the serialized host owner/job thread.
    // Like abandon, but also accepts a same-thread reentrant teardown during a
    // host operation: unused slots are deferred for reclamation, and a used
    // slot immediately latches host-wide NotReady (pending capture cleanup is
    // deferred). No callbacks or allocations occur. Keep the host alive for
    // the entire host operation, independently of the object being destroyed.
    Result releaseCpuTopologyCoordinatorForOwner(const SpawnableDebugTarget& target,
        const std::uint8_t systemId[16], CpuTopologyCoordinator coordinator) noexcept;
    // Validate a strict lifetime independent of its captured epoch. Busy
    // while host execution or any capture is in progress.
    Result validateCpuTopologyCoordinator(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator) noexcept;
    // Non-destructive owner-thread capacity preflight. Returns pending events
    // and current live nodes into distinct outputs; does not reserve a
    // capture or consume history.
    // Caller must serialize preflight and capture at the same job boundary.
    Result inspectCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::size_t& pendingEvents, std::size_t& liveNodes) noexcept;
    // On Ok or a proven full stream table, valid is true and all counts are
    // populated. Full returns InsufficientWork without consuming history.
    // On every other error the output is cleared, including a host failure
    // that happens to have the same InsufficientWork result.
    Result inspectCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuTopologyJournalInspection& inspection) noexcept;
    Result captureCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, CpuParticleLifecycleEvent* events, std::size_t eventCapacity,
        std::size_t& eventCount, topology::Node* nodes, std::size_t nodeCapacity,
        std::size_t& nodeCount, std::uint64_t& epoch, std::uint64_t& token) noexcept;
    Result commitCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept;
    Result abortCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t token) noexcept;
    Result validateCpuTopologyJournal(const SpawnableDebugTarget& target, const std::uint8_t systemId[16],
        CpuTopologyCoordinator coordinator, std::uint64_t epoch) noexcept;
    Result cpuParticleReadMaterial(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& written,
        const std::uint32_t* customSlots = nullptr) const noexcept;
    Result cpuParticleReadMaterialCustom(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        const std::uint32_t* slots, std::size_t slotCount, float* values,
        std::size_t capacity, std::size_t& written) const noexcept;
    // Render Graph inputs of a scope's CPU particles (CpuParticleWorld::readRender).
    Result cpuParticleReadRender(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first,
        RenderParticle* particles, std::size_t capacity, std::size_t& written,
        double* custom = nullptr, std::size_t customStride = 0) const noexcept;
    bool popCpuParticleEvent(CpuParticleEvent& out) noexcept;
    Result cpuParticleCount(const SpawnableScope& scope,
                            const std::uint8_t systemId[16],
                            std::size_t& out) const noexcept;
    Result cpuParticleAt(const SpawnableScope& scope,
                         const std::uint8_t systemId[16], std::size_t index,
                         CpuParticleSnapshot& out) const noexcept;
    bool popCpuParticleEvent(const SpawnableScope& scope,
                             CpuParticleEvent& out) noexcept;

private:
    friend class SpawnableHostPool;
    friend class EffectWorld;
    // #289: the world that advanced this host (it keeps the hosts for game-tag operations); the host leaves it when it is
    // released to a pool or destroyed.
    void linkEffectWorld(EffectWorld* world) noexcept;
    void recordAdvanceSeconds(double seconds) noexcept; // #251: by the thread that advanced it, inside the frame
    double lastAdvanceSeconds() const noexcept;
    friend struct SpawnableHostTestAccess;
    // #201: what the host holds under a shared read's key, and a new set for it (the shared effect world, before an advance).
    std::shared_ptr<const point_set::PointSet> sharedPointSet(const std::string& key) const;
    void publishSharedPointSet(const std::string& key, std::shared_ptr<const point_set::PointSet> set);
    bool reserveEffectWorldExecution() noexcept;
    void releaseEffectWorldExecution() noexcept;
    // lanes: the world's threads for this host's systems (#251 phase 2 and 3), or one lane (phase 1).
    Result advanceForEffectWorld(double at, double delta, const Threads& lanes = {});
    Result advanceImpl(double at, double delta, bool effectWorld);
    Result advanceStepImpl(double at, double delta, bool effectWorld);
    Result advanceFixedImpl(double at, double delta, bool effectWorld);
    Result stopImpl();
    Result finishImpl(double seconds);
    Result forceTerminateImpl(const SpawnableScope& scope);
    Result dispatchSignalImpl(const std::uint8_t nodeId[16]);
    Result notifyEndRequestImpl(const SpawnableScope& scope, const std::uint8_t nodeId[16]);
    Result setGamePropertyImpl(const char* name, const double* values, std::size_t width);
    Result fireGameSignalImpl(const char* name, const double* values, std::size_t width);
    Result setHostQualityImpl(const HostQualitySnapshot& snapshot);
    Result prepareForPoolReuse() noexcept;
    Result resetForPoolReuse() noexcept;
    struct Impl;
    explicit SpawnableHost(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

}
