#pragma once

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Vm/LbCustomNodePolicy.h"
#include "liberafx/engine/Host/LbEffectBudget.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/engine/Host/LbGameTags.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Host/LbStateSignals.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"
#include <array>
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Host/LbJobScheduler.h"
#include "liberafx/engine/Host/LbThreads.h"
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Math/LbSharedName.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx {
namespace point_set { struct SurfaceEdges; }
class EffectWorld;
namespace gpu { class GpuSource; class GpuSystem; class GpuFrames; struct FluidGridKey; }
namespace gpu_payload { struct PointSetPublish; struct ParticleField; }
class GlobalGameIo;
namespace host { class EffectPlan; }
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
namespace world_field { class Frame; class LingerGrid; }

namespace host { struct ParameterDeltaUpdate; struct FrameInputPorts; class FrameInputs; }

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
struct SpawnableHostEvent final {
    SpawnableHostEventKind kind{};
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
    double time = 0;
    std::uint64_t seed = 0;
    std::uint8_t signalNodeId[16]{};
    // Spawn only: the instance of the parent template that spawned this one
    // (0 = the effect root). With the template's parent container it names the
    // parent scope.
    GeneratorInstanceId parentInstanceId = 0;
};

// The lists of Field sources that an engine registers; each has its own source ids (LIBERA_FIELD_SOURCE_*).
enum class FieldSourceKind : std::uint8_t { GpuPoints = 0, Fluid = 1, ParticleGrid = 2 };

// #88 (docs/design/topology-backend.md): where CPU particle topologies are built. Parent follows the particle
// type (CPU particles on the CPU, GPU particles on the GPU); ComputeOnly builds CPU particle topologies with the GPU
// topology kernels too, through an engine's compute executor (ribbon_adapter::Geometry::setTopologyCompute). GPU
// particles always build theirs on the GPU. Values match LIBERA_TOPOLOGY_BACKEND_*.
enum class TopologyBackend : std::uint8_t { Parent = 0, ComputeOnly = 1 };

// #257: the default and largest per-frame number of valued signal firings (SpawnableHostOptions).
inline constexpr std::uint32_t kLbDefaultValuedSignalFiringsPerFrame = 256, kLbMaxValuedSignalFiringsPerFrame = 65536;
// #630: the work of one step of a GPU program is its capacity and kLbWarmupProgramWork for its dispatch, however few particles it has.
inline constexpr std::uint64_t kLbWarmupWork = 4 * 1024 * 1024, kLbWarmupProgramWork = 4096;
struct SpawnableHostOptions final {
    std::size_t maxActivePerTemplate = kLbMaxInstancesPerGroup;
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
    // #88: chosen when the host is created; read by the engines' Ribbon renderers (topologyBackend()).
    TopologyBackend topologyBackend = TopologyBackend::Parent;
    // #579: the host plays so that the engine draws everything of the package once, for the graphics driver, and nobody hears it: each
    // system has a few births in its first step, each Spawnable Group starts once with its owner, and there is no warm-up. No Signal,
    // Property, State Signal, global value, game tag or post process value leaves it, and it
    // plays alone or in an EffectWorld that has rehearsals only: the world refuses the mixture.
    bool rehearsal = false;
    // #630: how much of an Effect Warmup the GPU gets in one advance (kLbWarmupWork); the next advances go on with it, and the
    // effect is not shown until it is warm. 0: all in the first. The engines leave it; tests change it.
    std::uint64_t warmupWorkPerAdvance = kLbWarmupWork;
};
// #250: whether a new host interpolates the drawing of a fixed-step effect (SpawnableHost::setRenderInterpolation).
inline constexpr bool kLbRenderInterpolationDefault = true;
struct EffectTimeSnapshot final {
    double realTime = 0, effectTime = 0, realDelta = 0, effectDelta = 0, timeScale = 1;
};
// #147 (docs/design/time-determinism.md, "Fixed step"): the fixed-step clock of an effect that chose one.
// stepSeconds 0 = the effect steps once per advance. alpha is the effect time not yet stepped as a fraction of a step
// (0 to <1): where the drawn frame sits between the last step and the next, for an engine that interpolates.
// An Effect Warmup (#419) leaves its steps here too, for the advance that ran it: step 0 is the start of the effect, without a
// delta. stepsLastAdvance is all an engine asks for; stepSeconds stays 0 when the effect has no fixed step.
struct FixedStepInfo final {
    double stepSeconds = 0;
    double alpha = 0;
    double droppedSeconds = 0;       // effect time skipped because an advance needed more than maxSteps steps
    std::uint32_t stepsLastAdvance = 0;
    std::uint32_t maxSteps = 0;
};

// #515 (docs/design/effect-node.md, "Pause from the graph"): a scope that a Paused pin can hold.
struct ScopePause final {
    bool can = false; // false: it is never held, and the others say nothing
    // Its start in effect time, which moves on while the scope stands still: effect time - start is always its own time.
    double start = 0;
    // 0: what it draws may be another picture in every frame. Another number: it stands still, and its picture is that of every other
    // frame with this number in this play. What an engine made of it once stays: nothing of it has to be read, computed or sent to
    // the GPU again, except for another camera.
    std::uint64_t picture = 0;
    double stood = 0; // seconds of the last advance that it stood still, unless the advance had steps (gpuStep has those)
};

// What the GPU programs of one scope do in one step of the last advance (#147, #562).
struct GpuStep final {
    double time = 0;            // the effect time at its end
    double delta = 0;           // 0: a system that has not stepped yet starts
    double emissionSeconds = 0; // of the step before the scope's emission ends
    bool runs = false;          // false: the scope began after this step
    bool emissionOpen = false;  // false: no emission input is read and waiting bursts are dropped
    bool fluids = false;        // fluids step only in the last step of an Effect Warmup
    double wayShare = 1;        // #632: its time by the time of the emitter's way in it: the Emitter Delta of Spawn is the way of its own time
};

// #290: the most seconds SpawnableHost::advanceBy takes in one call; more is given in several calls.
inline constexpr double kLbAdvanceByMaximumSeconds = 10;
// SpawnableHost::deliveries(): popEvent has something / popGameIoEvent has something or closes a step of Signal properties /
// handOverGlobalSignals has something. The other bits are free for the engine's own marks.
inline constexpr std::uint32_t kLbDeliveryEvents = 1, kLbDeliveryGameIo = 2, kLbDeliveryGlobals = 4;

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
    // #394: the same, and what was read from the package is not read again (LbEffectPlan.h).
    static Result create(std::shared_ptr<const host::EffectPlan> plan, const SpawnableHostOptions& options,
                         const CustomNodeDescriptor* registry, std::size_t registryCount,
                         std::unique_ptr<SpawnableHost>& out);
    ~SpawnableHost();
    SpawnableHost(const SpawnableHost&) = delete;
    SpawnableHost& operator=(const SpawnableHost&) = delete;

    Result advance(double time, double frameDelta);
    // #290: seconds more on the effect's own clock, after the start step. Every fixed step that is due runs, none is
    // dropped; 0 finishes what a QueueRejected left. InvalidArgument (nothing changes) above
    // kLbAdvanceByMaximumSeconds, as given or after the time scale.
    Result advanceBy(double seconds);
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
    // #213 (docs/design/shared-random.md): the root instance's seed, set by the game. Until then
    // it is the effect's own (SpawnablePackage::seed). It also reaches the instances spawned from now on (#416). Set it before the first
    // advance: particles already born keep their Seeds.
    Result setSeed(std::uint32_t seed);
    // The root instance's seed in use. Spawned instances publish theirs in their
    // Spawn event's seed.
    std::uint32_t instanceSeed() const noexcept;
    // #416: the one number the engine drew for this play from its truly random source, when the package asks
    // (PackageSeedSource::takesTrulyRandom), for what is set to Truly Random. Set it after setSeed, which sets this to the same
    // seed: until an engine draws one, a play with the same seed repeats completely. Before the first advance.
    Result setTrulyRandomSeed(std::uint32_t seed);
    // #416: the same for the number the play took from the game's shared source (PackageSeedSource::takesShared), for the Random nodes
    // set to Shared.
    Result setSharedSeed(std::uint32_t seed);
    // The seed that a particle system receives in an instance with this seed: what an engine gives a GPU program (by its node's
    // id) as EmitterSeed. The instance's own, unless the system has a setting of its own.
    std::uint32_t systemSeed(const std::uint8_t systemId[16], std::uint32_t instanceSeed) const noexcept;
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
    // #147: when fixedStepInfo().stepsLastAdvance is not 0, an engine dispatches the GPU programs of each scope once per step
    // of the last advance, as gpuStep says, with that step's inputs: fixedStepValue gives what the package names as an input
    // of a GPU program (burst triggers, spawn rate, Emitter Matrix and Owner Discontinuity rows) as that step left it, for the
    // root and every live child. Another node, or a child that did not exist yet, reads its current value, as
    // rootValue/childValue. A step past the last advance's is InvalidArgument.
    Result gpuStep(const SpawnableScope& scope, std::uint32_t step, GpuStep& out) const;
    Result fixedStepValue(const SpawnableScope& scope, const std::uint8_t nodeId[16], std::uint32_t step, double out[4],
                          std::uint8_t& width) const;
    // #437 (docs/design/spread-births.md): the 8 rows of 4 floats that a GPU particle kernel reads from FieldMappings (row
    // kLbGpuBirthRow on) to spread the births of `step` of the last advance (0 without a fixed step) along the way of their
    // emitter. `system`: the GPU program's node id. False, and all zero, when they are not spread.
    bool gpuBirthSpread(const SpawnableScope& scope, const std::uint8_t system[16], std::uint32_t step, float out[32]) const noexcept;
    Result dispatchSignal(const std::uint8_t nodeId[16]);
    Result fireGameSignal(NameId name);
    // #196: fires an Input Signal that carries a value (width = its type's: 1, 2, 3, 4 or 16), in effect
    // coordinates. The value is written first, so what the signal starts reads this firing's value. A valued
    // signal fired without a value, or a value for a signal without one, is InvalidValueType.
    Result fireGameSignal(NameId name, const double* values, std::size_t width);
    // #196: the same with an engine value converted once by the coordinate basis (as setGameSpatialProperty).
    Result fireGameSpatialSignal(NameId name, SpatialValueKind kind, const double* values, std::size_t width);
    // Also before the start step, which then reads it.
    Result setGameProperty(NameId name, const double* values, std::size_t width);
    // #290: a root property in effect coordinates. An Input Property: the value that holds now, the game's or else the
    // package's. An Output Property: the last completed step's (NotReady before the start). NotReady once stopped.
    Result gameProperty(NameId name, double values[16], std::uint8_t& width) const;
    // #290: what the package declares for the value of that name, a property's or a valued Signal's (isWorld: it is a place
    // in the world), or null. Valid as long as the host.
    const NamedIoPort* gameValuePort(NameId name) const noexcept;
    // Back to the value of the placed effect (setStartGameProperty) or else the package's, read by the next step.
    Result clearGameProperty(NameId name);
    // #424: the value this placed effect gives an Input Property in place of the package's Initial value; null: the package's
    // again. It holds until the game sets one. PackageGameIoPort::settable says which properties take one.
    Result setStartGameProperty(NameId name, const double* values, std::size_t width);
    Result setInstanceProperty(const SpawnableDebugTarget& target, NameId name,
                               const double* values, std::size_t width);
    Result instanceProperty(const SpawnableDebugTarget& target, NameId name,
                            double values[16], std::uint8_t& width);
    Result fireInstanceSignal(const SpawnableDebugTarget& target, NameId name);
    // #196: an Instance Input Signal with a value (effect coordinates; spatialKind < 0 means no conversion).
    Result fireInstanceSignal(const SpawnableDebugTarget& target, NameId name, const double* values,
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
    // What the effect asks of the engine's post process (docs/design/post-process.md §2), as one drawing camera sees it (host camera-to-world, columns
    // Right, Up, Forward, Position in host units, and the host projection: mode, vertical FOV in radians or orthographic height in host
    // units, width/height, near in host units; #124): one entry for each module that its Output Properties "PostProcess.…" give a value, for
    // post_process::mergeModules. The weight already includes the falloffs.
    Result postProcessModules(const double hostCameraToWorld[16], const double hostProjection[4],
        std::array<post_process::ModuleEntry, post_process::kLbModules>& out, std::size_t& count) const;
    // #556: adds the places that its radial blur goes out from, for post_process::mergeRadialBlur: that of its Output Properties and those
    // of its Radial Blur Renderers. The camera as above. Owner thread, between advances.
    Result radialBlurPoints(const double hostCameraToWorld[16], const double hostProjection[4],
        std::vector<post_process::RadialBlurPoint>& out);
    // Whether it has a Radial Blur Renderer, which gives places without any Output Property.
    bool hasRadialBlurCards() const noexcept;
    // EffectWorld use only: owner thread, before any host of the frame runs.
    // keepCollected (#290): a host that may read this one's GPU sources is held and does not bind this frame, so what
    // it took last time stays reported. alone: the host's own frame, which no world reads (#647).
    void captureWorldFields(world_field::Frame& frame, bool keepCollected = false, bool alone = false) const;
    // The same for a host that steps alone, with its own Fields only, and binds them.
    Result captureAlone(double delta) noexcept;
    // #419: the wind that this effect's Fields left behind in its warm-up goes into the world's grid, once.
    void handOverWarmWind(world_field::LingerGrid& grid, const world_field::Frame& frame);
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
    // #593: the same with the numbers of the tags (sharedName), for a call of every frame. InvalidArgument for a number that
    // no text was registered for.
    Result setGpuFieldSource(std::uint32_t source, SharedNames tags, const double* points, const std::uint64_t* ids, std::size_t count);
    // Whether a Collect Libera Particles Field took GPU source `source` in the last advance.
    // Engines reduce and read back only while this is true (and once to find out).
    [[nodiscard]] bool gpuFieldSourceCollected(std::uint32_t source) const noexcept;
    // #92: GPU source `source`'s Draw Matrix (simulation space -> effect world; row-major, translation
    // at 3, 7, 11, effect space; null = identity). Kept until the source is removed. Effect world is
    // the World Field's space: nothing places an effect implicitly.
    Result setGpuFieldSourceDrawMatrix(std::uint32_t source, const double* values);
    // Fluid Field (field-kinds.md §7.1): engine fluid `source`'s coarse grid, read back from the GPU for readers on the CPU.
    // domainToEffect maps the fluid's domain metres to effect world (row-major, column vectors); the
    // grid fills [boxMin, boxMin + boxSize] in domain metres with dims cells (each axis 1..64, at most
    // 32768); cells are 4 floats a cell (velocity along the domain axes in m/s, gpu::packFluidCell), x fastest;
    // null: it stands still. A fluid scaled to nothing contains no point. Owner thread, between advances; replaces the previous grid. tagCount == 0 removes the source.
    Result setFluidFieldSource(std::uint32_t source, const char* const* tags, std::size_t tagCount,
        const double* domainToEffect, const double* boxMin, const double* boxSize, const std::uint32_t* dims,
        const float* cells);
    // #593: with the numbers of the tags, as above.
    Result setFluidFieldSource(std::uint32_t source, SharedNames tags, const double* domainToEffect, const double* boxMin,
        const double* boxSize, const std::uint32_t* dims, const float* cells);
    // Who read fluid source `source` through a Collect Libera Fluids Field in the last advance: gpu::kLbFluidReadByCpu and
    // kLbFluidReadByGpu (LbFluidField.h), 0 for nobody. Engines reduce it only while somebody does, and read it back only
    // for the CPU.
    [[nodiscard]] std::uint32_t fluidFieldSourceReaders(std::uint32_t source) const noexcept;
    // #455: says that the engine keeps the grid of fluid source `source` on the GPU, with dims cells, and copies it to its GPU
    // readers. `grid` names it in the blocks of the readers, which may be in other effects (world_field_pack::fluidGrid).
    // Without this call the fluid stands still for GPU readers. Once, right after the source is registered (NotReady before
    // that); kept until the source is removed.
    Result setFluidGrid(std::uint32_t source, const std::uint32_t* dims, std::uint32_t& grid);
    // Particle Field (field-kinds.md §10.6): GPU particle system grid `source` (engine-chosen id) for Field table row
    // `field`, gathered by the engine's GPU pass (shader module GpuFieldGather) and read back: dims cells (each axis
    // 1..64, at most 32768), 4 fixed-point words a cell (liberafx/engine/Fields/LbParticleField.h), x fastest. Owner thread, between
    // advances; replaces the previous grid. Null cells (or dims) remove the source.
    Result setParticleFieldSource(std::uint32_t source, std::uint32_t field, const std::uint32_t* dims, const std::uint32_t* cells);
    // Whether a Particle Field took source `source` in the last advance. Engines gather and read back only while
    // this is true (and once to find out).
    [[nodiscard]] bool particleFieldSourceCollected(std::uint32_t source) const noexcept;
    // #377: the scope that a registered source plays in. In a placed effect with Fields of its own the source then belongs to
    // that effect ("this effect", its Collects, its Field table row); without this call, to the effect that the host plays.
    // Once, right after the source is registered (NotReady before that); kept until the source is removed. InvalidHandle:
    // the instance is not alive. Owner thread, between advances.
    Result setFieldSourceScope(FieldSourceKind kind, std::uint32_t source, const SpawnableScope& scope);
    // #377: where the Fields that this scope reads stand, relative to the effect's origin, as a Draw Matrix is: 0,0,0 for the
    // root effect and its groups; for a placed effect with Fields of its own, the place where it started. The box of a Particle
    // Field counts from here: subtract it from the Draw Matrix given to gridFromSimulation. This is the only shift of that box:
    // the Draw Matrix holds the place of a placed effect (#396), and the box in the program stays as the Field defines it.
    Result fieldOrigin(const SpawnableScope& scope, double out[3]) const noexcept;
    // Foundation 2, row 5: what the CPU reads of a GPU particle system or a fluid `node` of the scope (LbGpuSource.h). The host keeps no hold on
    // it: when the engine lets go of the source, the next publishGpuSources takes it out, and so does the return to a pool.
    // InvalidHandle: the scope's instance is not alive. Owner thread, between advances.
    Result addGpuSource(const std::shared_ptr<gpu::GpuSource>& source, const SpawnableScope& scope, const std::uint8_t node[16]);
    // Once a frame, after the advance and before the lists of its steps: hands over what came back, and says to each source whether the last
    // advance read it. It asks the host itself what the engines had to ask (gpuSystemStopped, collected, readers, fieldOrigin). A source that
    // fails leaves the others alone; the first failure is returned. Owner thread, between advances.
    Result publishGpuSources() noexcept;
    // Foundation 2, rows 1 and 2: a GPU system of the scope (LbGpuFrame.h). The host keeps no hold on it, as of a source. InsufficientWork: over
    // the memory that an effect may have. InvalidArgument: its payload is that of another scope or effect. InvalidHandle: the scope's instance is
    // not alive. effect: its name, for why. why: for the log.
    Result addGpuSystem(const std::shared_ptr<gpu::GpuSystem>& system, const SpawnableScope& scope, std::string_view effect = {}, std::string* why = nullptr);
    // The same memory for what is no GPU system: a fluid, a procedural resource. bytes: without the pixels of textures. resource: 0, or a number
    // for something that several scopes of the effect show; it counts once. Empty, and why has the text for the log: there is no room for it.
    // Keep the share as long as the thing lives. Owner thread.
    [[nodiscard]] auto takeGraphicsMemory(std::uint64_t bytes, std::uint64_t resource = 0, std::string_view effect = {}, std::string* why = nullptr) -> EffectMemoryShare;
    // What the effect holds now.
    [[nodiscard]] auto graphicsMemory() const noexcept -> std::uint64_t;
    // After an advance: writes what the systems do in this frame into the frame that is being made, and places their sources (GpuSource::place), so
    // that publishGpuSources comes after it. On failure the frame has nothing of this host, and every
    // system and source of it is as it was. Owner thread, between advances.
    Result fillGpuFrame(gpu::GpuFrames& frames, const LiberaGpuFrameInput& input, std::string* why = nullptr);
    Result setCoordinateBasis(const CoordinateBasis& basis);
    CoordinateBasis coordinateBasis() const noexcept;
    Result setGameSpatialProperty(NameId name, SpatialValueKind kind, const double* values, std::size_t width);
    Result setHostQuality(const HostQualitySnapshot& snapshot);
    // The last snapshot setHostQuality accepted (Unprovided before the first). Owner thread, between
    // advances: engines pass it to Render Graph evaluators so Scalability follows the same tier (#109).
    HostQualitySnapshot hostQuality() const noexcept;
    // #391 (docs/design/target-renderers.md §12): the renderer the engine draws with, by its id in the engine
    // definition ("compatibility"). The package turns the id into LIBERA FX's own Feature Level (1 minimal, 2 reduced,
    // 3 full; not Direct3D's or an engine's), and rows set to Stop that are off at that level stop. Call it before the
    // first advance and again when the renderer changes; owner thread, between advances. The same id again does nothing.
    // InvalidArgument: an empty id or one over kLbMaxRendererId bytes. An id the package does not list is no error:
    // everything runs, and rendererWarning says so.
    static constexpr std::size_t kLbMaxRendererId = 128;
    Result setRenderer(std::string_view id);
    // The Feature Level in use; 0 when the package has none for the reported renderer, or none at all.
    std::uint8_t featureLevel() const noexcept;
    // One sentence for the log when the package has Feature Levels and the renderer was not reported or is not one of
    // them, with the reported id and the ids there are; empty otherwise.
    // Or, when that is no matter, what of the effect this renderer does not draw (gpu_payload::ribbonMeshNotice).
    // proceduralRibbonsAreMeshes: the engine draws a GPU ribbon with a Procedural Material as that mesh (Unreal).
    std::string rendererWarning(bool proceduralRibbonsAreMeshes = false) const;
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
    // hidden by the game, by the budget (budgetHidden) or by an Effect Warmup that is not at its end (#630), what the engines
    // ask before they build or draw.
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
    Result stopWithSignal(NameId signal, StopOutcome& outcome) noexcept;
    // One game-tag operation on this instance (what EffectWorld::applyGameTagOperation does to each match, and what an
    // engine does to a player it found): Hide hides, HideAndFreeze hides and freezes, Show shows and thaws, Stop is
    // stopWithSignal (Ok with nothing done, outcome AlreadySignalled, once stopped or finished).
    Result applyGameTagOperation(GameTagOperation operation, NameId signal, StopOutcome& outcome) noexcept;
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
    // #368, #562: the clocks of a scope at the last step, the effect's or a Spawnable instance's: what Time and the ages in its
    // Render Graphs read (RenderGraphEvaluator::setClock), on the CPU and on the GPU.
    Result scopeClock(const SpawnableScope& scope, ScopeClock& clock) const noexcept;
    // #515: see ScopePause. A scope that cannot pause at its start never can, so an engine asks the others once.
    ScopePause scopePause(const SpawnableScope& scope) const noexcept;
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
    // What waits for the game (#394): kLbDelivery bits, 0 = popEvent, popGameIoEvent and handOverGlobalSignals would do nothing.
    // Engines visit an effect after an advance only when it has one. Reads no queue; between advances, or on the lane of the host.
    std::uint32_t deliveries() const noexcept;
    // #394: what was read once from the package of this host, shared by all plays of the effect. Never null.
    const std::shared_ptr<const host::EffectPlan> &plan() const noexcept;
    bool popEvent(SpawnableHostEvent& out) noexcept;
    bool popGameIoEvent(NamedIoEvent& out) noexcept;
    // An Output Property as it was when the event's Signal was sent (docs/design/game-api.md §8): the effect's, or for an
    // Instance Output Signal its instance's. As NamedIo::property gives values. Until the first advance after the event was
    // taken. NodeNotFound: no such Output Property. NotReady: the effect has advanced since. QueueRejected: too many were
    // unread (StatisticsCounter::SignalPropertyDrops). InvalidArgument: not the event of an Output Signal.
    Result eventProperty(const NamedIoEvent& event, NameId name, double values[16], std::uint8_t& width,
                         EventPropertyPort* port = nullptr) const noexcept;
    // The names that this effect's Output Signal events can have, one per line, each once: the effect's own, then those of
    // its Spawnable Groups' instances. Not the global ones, which go to GlobalGameIo.
    std::string outputSignalNames() const;
    // #390: the warning of a run without a graphics device, where every value that comes back from the GPU stays "nothing":
    // it names these values and the outputs that may carry them. Empty: this effect's CPU side reads none. Reads the package:
    // ask once per effect.
    std::string noGraphicsWarning() const;
    std::size_t activeCount() const noexcept;
    // Nothing new is emitted and what is alive finishes (#290); false once it has ended.
    bool rootEnding() const noexcept;
    bool rootFinished() const noexcept;
    bool stopped() const noexcept; // #289: stopped (Stop, or a game-tag Stop that killed it): engines release it
    const SpawnablePackage& package() const noexcept;
    // #394: the reserved ports of the package that FrameInputs writes (LbFrameInputs.h), found once in create.
    const host::FrameInputPorts& frameInputPorts() const noexcept;
    Result cpuParticleCount(const std::uint8_t systemId[16], std::size_t& out) const noexcept;
    /// #109 counted drops of CPU particles (spawns beyond capacity, full event and signal queues) since the host started.
    CpuParticleWorld::Drops cpuParticleDrops() const noexcept;
    /// #128 limits and costs (LbStatistics.h): CPU time of advance, CPU particles, capacity and storage bytes, the
    /// engine's last report and every counter (drops, truncations, skips; ended scopes included). systems, when
    /// given, is replaced by one entry per CPU Particle system (merged over scopes). Owner thread, between advances.
    Result statistics(EffectStatistics& out, std::vector<SystemStatistics>* systems = nullptr) const;
    // #445: the node that made an advance or a Signal end with `error`, then the nodes around it, nearest first, then the CPU
    // Particle and the Spawnable Group it is in: the first id that the author's graph has is the place to look at. 0: the
    // error came from no node. For the way out of an error; at most 64 + 2 ids.
    std::size_t failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept;
    // What the editor's preview shows of a running effect, as JSON (docs/design/preview-report.md):
    // {"failure":{"result":9,"nodes":[uuid]},"signals":[{"node":uuid,"count":3}]}. failure: only with an `error`. signals: the
    // Output Signals that were sent, and how often since the effect started. Between advances.
    auto previewReport(Result error, std::string& out) const -> Result;
    // #581: a rate (births per second) or the number of a burst that a graph wires into GPU particles, as every engine takes it: a
    // rate from 0 to kLbGpuMaxSpawnRate, a burst rounded down; below 0 and not a number are 0. A wrong value is told once, like
    // those of CPU particles. containerId: null at the root. nodeId: where the value was read. Any thread.
    double gpuBirths(bool burst, const std::uint8_t* containerId, const std::uint8_t nodeId[16], double value) const noexcept;
    // #376: which Spawnable Group a GroupInstanceRejects (or, with `memory`, a GroupMemoryRejects) is about: the one that
    // left out the most. NotReady: none did. It searches, so call it when the counter leaves zero, not every frame.
    Result instanceLimitReport(bool memory, InstanceLimitReport& out) const;
    // #376: the name of a Spawnable Group or Effect node for a message, its owners before it ("Rocket / Burst"); its id as
    // text when the package has no name for it. NodeNotFound: no such group.
    Result groupName(const std::uint8_t containerId[16], std::string& out) const;
    /// #257: only statistics' counters, without the per-system numbers (no allocation): what an engine checks to warn
    /// about the first drop of each kind.
    Result counters(std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)>& out) const noexcept;
    /// #153 Estimated bytes this host holds now (host state, queues, child storage, idle and live CPU worlds), not
    /// counting the package it shares with the other hosts of its pool. Prepared pools budget with it.
    std::uint64_t reservedBytes() const noexcept;
    /// Whether the engine collects now: its report, its counts, and the warnings about what was lost. Nobody reads them in most
    /// frames, so once in kLbStatisticsSeconds of the play's unscaled time is enough; and at once in the first frame, after a
    /// group started or ended (the quality budget counts the report), with a message that waits, and when the effect is over.
    /// The counters go on in between. Who reads the statistics collects first, whatever this says. Owner thread, between
    /// advances, once a frame: true starts the time anew.
    bool takeStatisticsTurn() noexcept;
    /// #128 the engine's numbers of the last frame (GPU capacity and bytes, GPU time, vertices, render bytes).
    /// Replaces the previous report.
    void reportEngineStatistics(const EngineStatistics& values) noexcept;
    /// #128 adds to a counter only the engine can count (LbLimits: CounterEntry::engine); InvalidArgument otherwise.
    Result addEngineCount(StatisticsCounter counter, std::uint64_t count) noexcept;
    // The engine's fluid pool had no room for a fluid of this effect under its cap (bytes; fluidMemoryMiB of the profile), so it does not run. Counts
    // it (fluidDrops), and nextPointSetMessage says it, the first one of this playback only. Owner thread.
    void fluidLeftOut(const gpu::FluidGridKey& fluid, std::uint64_t cap);
    // #647: the mesh that the engine gives for a model has no material in this slot, and the effect gives none. The engine draws the slot
    // with a plain look of its own and never refuses the effect; nextPointSetMessage says it. Owner thread.
    void modelWithoutMaterial(std::string_view mesh, std::uint32_t slot);
    // #546: this mesh of the game has more decals than the renderer of the engine draws on one mesh (most), so some of this effect's are missing.
    // nextPointSetMessage says it, the first mesh of this playback only. Owner thread.
    void decalsLeftOut(std::string_view mesh, std::uint32_t most);
    // #622: a fluid of this effect waited for room on the graphics card, or lost time there (LbFluidBudget.h). nextPointSetMessage says it, the first one
    // of this playback only. Owner thread.
    void fluidHeldBack(const gpu::FluidGridKey& fluid);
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
    // package's Point Sets need and have no mesh for yet (every scope, first use order, no duplicates). The engine
    // supplies each mesh with setPointSetMesh, in host space (the mesh's own units and axes;
    // the coordinate basis converts it to effect space), between steps: vertices as LiberaProceduralModelVertex (position, normal, tangent, uv, uv2,
    // color) and triangles as index triples. vertexCount 0 clears it. The sets update at the
    // next step of every scope.
    // #581: what the engine does not have it leaves out. The Point Set is empty then, the effect plays, and nextPointSetMessage
    // names both once. takePointSetAssetsTurn, asked before each step, says when to give what is still missing another try: the
    // mesh or the texture may have come in the meantime.
    bool takePointSetAssetsTurn();
    // #593: each call that is for every frame also takes the number of the shared name (sharedName, LbSharedName.h), so it
    // needs no lock. A refused name ("no name") does nothing.
    std::vector<std::string> pointSetMeshIdentities() const;
    // #192: why a Point Set of this host is empty (its Procedural Model cannot be built with the points it reads, or its mesh is missing), or which
    // Field is too large to linger, for the log of the engine: the next text, or false. One is given once, but it stays when it is longer than `most`. Read it after
    // each advance: without a text it costs one atomic load.
    bool nextPointSetMessage(std::string& text, std::size_t most = static_cast<std::size_t>(-1));
    // #102 Engine Textures read by Point Texture (docs/design/morph-colors.md). pointSetTextureIdentities lists the
    // asset identities this package's Point Attributes read and have no texture for yet (every scope, first use order, no duplicates). The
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
    Result setPointSetMeshPose(NameId identity, const float* matrices, std::uint32_t boneCount) noexcept;
    // #101 material sections of a mesh above, after setPointSetMesh: section k covers triangles [first[k], first[k + 1])
    // (first[0] = 0; the engine lists its sub-meshes in order). names (optional): sectionCount UTF-8 names, each
    // ending in '\0', namesBytes in all (Point Set Weight, Sections). A new mesh clears them.
    Result setPointSetMeshSections(const char* identity, const std::uint32_t* first, std::uint32_t sectionCount,
        const char* names = nullptr, std::uint32_t namesBytes = 0) noexcept;
    // Morphs (blend shapes / morph targets) of a mesh above: once, morphCount blocks of vertexCount * 6 floats
    // (position delta, normal delta; host space), then a weight a morph whenever they change (usually each frame).
    Result setPointSetMeshMorphs(const char* identity, const float* deltas, std::uint32_t vertexCount, std::uint32_t morphCount) noexcept;
    Result setPointSetMeshMorphWeights(const char* identity, const float* weights, std::uint32_t morphCount) noexcept;
    Result setPointSetMeshMorphWeights(NameId identity, const float* weights, std::uint32_t morphCount) noexcept;
    // #105 Engine Splines. pointSetCurveSlots lists the slots the package's Engine Spline Point Sets name, each with
    // the most splines it holds. setPointSetCurve supplies spline `index` of a slot: `count` knots of 16 floats
    // (position 3, arrive 3, leave 3 as offsets from the knot, up 3, roll, scale 3) in host space; type 0 Bezier,
    // 1 Catmull-Rom. Call it again whenever the spline changes; count 0 clears it.
    const std::vector<PointSetCurveSlot>& pointSetCurveSlots() const noexcept;
    Result setPointSetCurve(const char* slot, std::uint32_t index, std::uint32_t type, bool closed, const float* knots,
        std::uint32_t count) noexcept;
    Result setPointSetCurve(NameId slot, std::uint32_t index, std::uint32_t type, bool closed, const float* knots,
        std::uint32_t count) noexcept;
    // #105 External Points: any point list of the game (enemies, hits), vertices in host space, no triangles.
    std::vector<std::string> pointSetPointSlots() const;
    // #165: the Point Sets of the package that read bones and sockets by slot (table kind 16), one entry per distinct read.
    // pointSetBoneLists: their slots, each with the list that counts while the placed effect says nothing about it (the first
    // one that is not empty). The engine gives it to setPointSetBones.
    std::vector<bone_points::Read> pointSetBoneReads() const;
    std::vector<std::pair<std::string, std::string>> pointSetBoneLists() const;
    // #201: the shared Point Sets the package reads (table kind 12), one entry per distinct read. The shared effect
    // world supplies them before each advance (EffectWorld::setSharedPoints). The package decides them: the host keeps
    // the list from its creation on (#388).
    const std::vector<shared_points::Read>& sharedPointReads() const noexcept;
    // #110: the root effect's Point Set `index` in the frozen layout (CpuParticleWorld::freezePointSet).
    Result freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
        std::uint8_t& primitive) const;
    // #192: the scope's Point Set `index` as it is now (CpuParticleWorld::pointSet), for a Procedural Model that copies to its
    // points or sweeps along its curve. The copy shares its data. NotReady while it has no points.
    Result pointSet(const SpawnableScope& scope, std::size_t index, point_set::PointSet& set) const noexcept;
    Result setPointSetPoints(const char* slot, const LiberaProceduralModelVertex* vertices, std::uint32_t count) noexcept;
    Result setPointSetPoints(NameId slot, const LiberaProceduralModelVertex* vertices, std::uint32_t count) noexcept;
    // #165 bones and sockets in an External Points slot (docs/design/bones.md). setPointSetBones, when the list or the
    // skeleton changes: `names` are the skeleton's bones and sockets, UTF-8, each ending in '\0', namesBytes in all.
    // `bones` receives one entry a point: the index of its name, or bone_points::kLbMissingBone. `message` receives what the
    // user should know (a name that is missing, with similar ones), a line each, and each only once a slot; else it is empty.
    // setPointSetBonePose, before each step: one row-major 3x4 matrix a point, bone to owner, in host space (that of a
    // missing bone is not read). `bones` and `rest` are read only when pointSetBoneTurns says so (it can change with
    // setPointSetBones only): the same matrices of the bone that each point hangs on, for a bone its own, now and in the
    // rest pose of the skeleton. A Point Set that reads the velocity takes the pose at the next advance.
    // setBoneOwner, before each step: the owner's row-major 4x4 world matrix in host space, and whether it jumped there. The
    // velocity of the points has its movement in it. FrameInputs::publish does it.
    Result setPointSetBones(const char* slot, const char* list, const char* names, std::uint32_t namesBytes,
        std::vector<std::uint32_t>& bones, std::string& message) noexcept;
    bool pointSetBoneTurns(const char* slot) const noexcept;
    bool pointSetBoneTurns(NameId slot) const noexcept;
    Result setPointSetBonePose(const char* slot, const float* matrices, std::uint32_t count, const float* bones = nullptr,
        const float* rest = nullptr) noexcept;
    Result setPointSetBonePose(NameId slot, const float* matrices, std::uint32_t count, const float* bones = nullptr,
        const float* rest = nullptr) noexcept;
    Result setBoneOwner(const double* matrix, bool jumped) noexcept;
    Result cpuFieldRead(const SpawnableScope& scope, std::size_t field, std::size_t first,
        CpuParticleSnapshot* snapshots, CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // #193: the scope's broken Constraint links (CpuParticleWorld::readBrokenLinks; the system, field and tear of a Ribbon draw).
    Result cpuBrokenLinks(const SpawnableScope& scope, const std::uint8_t system[16], std::int64_t field, std::uint32_t constraints,
        std::vector<std::uint64_t>& pairs) const noexcept;
    // #479: the edges of the scope's Point Set `set` (CpuParticleWorld::surfaceEdges).
    Result cpuSurfaceEdges(const SpawnableScope& scope, std::size_t set, std::shared_ptr<const point_set::SurfaceEdges>& edges) const noexcept;
    // W6-1: the scope's World Field bindings packed for the GPU (world_field::pack
    // layout) as of its last advance; empty when no Field is read by GPU
    // particles. The pointer is valid until the next advance, stop or release.
    Result worldFieldGpuData(const SpawnableScope& scope, std::int64_t step, const std::uint32_t*& data, std::size_t& words) const noexcept;
    // #140 GPU sources (docs/design/gpu-point-set-sources.md): whether a CPU reader reads Point Set `set` of the scope (read
    // its region back only then), and hand over a read-back region (owner thread, between advances).
    Result gpuPointSetReadBack(const SpawnableScope& scope, std::uint32_t set, bool& wanted) const noexcept;
    Result setGpuPointSet(const SpawnableScope& scope, std::uint32_t set, const std::uint32_t* words, std::uint64_t count) noexcept;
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
    // #394: the arrays of a scope's CPU particles for a draw on the GPU (CpuParticleWorld::readSprites).
    Result cpuParticleReadSprites(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first, std::size_t count,
        const CpuSpriteUpload& upload, std::size_t& written) const noexcept;
    // #573: which particles they are, in the order of the readers above, so that an engine finds each one's place of the frame before.
    Result cpuParticlePlaces(const SpawnableScope& scope, const std::uint8_t systemId[16], std::size_t first, std::size_t count,
        CpuParticlePlace* places, std::size_t& written) const noexcept;
    Result cpuParticleCount(const SpawnableScope& scope,
                            const std::uint8_t systemId[16],
                            std::size_t& out) const noexcept;
    Result cpuParticleAt(const SpawnableScope& scope,
                         const std::uint8_t systemId[16], std::size_t index,
                         CpuParticleSnapshot& out) const noexcept;

    // #290 Global Game I/O for a host that advances on its own; null: none. A shared EffectWorld gives its hosts its
    // own (Busy then). Between advances.
    Result setGlobalGameIo(std::shared_ptr<GlobalGameIo> globals) noexcept;
    // What GlobalSignalEvent::sender says for this host, until it returns to its pool.
    void setGlobalSender(std::uint64_t sender) noexcept;
    // Global Output Signals reach the store with an advance. Those that a call of the game made (Finish, a Signal) after the
    // last advance of an effect go there with this. Between advances.
    Result handOverGlobalSignals() noexcept;
    // The end of a pause: the global Signals that came while nothing advanced this host pass by unheard. Only for a host with
    // a store of its own; a shared EffectWorld leaves out who does not advance. Between advances.
    void skipGlobalSignals() noexcept;
    std::uint64_t sender() const noexcept;
    // #352 (LbStateSignals.h, docs/design/sound.md §2): the ID of this Play, on every event that the game gets. It is never
    // used again while the program runs: a prepared host has a new one for each Play.
    std::uint64_t effectId() const noexcept;
    // Where the game learns that this Play is gone, hidden or paused: given when it begins, until it is over. Null: nowhere,
    // without a Gone. Owner thread, between advances, as the three below.
    Result setStateSignals(std::shared_ptr<StateSignals> signals) noexcept;
    // What only the engine knows: the object that the effect is on is hidden, and the engine does not advance the effect
    // because the game paused it. Told besides displayHidden() and frozen(); they change nothing here.
    void setOwnerHidden(bool hidden) noexcept;
    void setPaused(bool paused) noexcept;
    // The Play is over; for this reason, if the host still runs. One that has stopped, finished or failed keeps that reason.
    // Without the call it is over when the host is destroyed or returns to its pool: then a running one is OwnerGone.
    void endPlay(GoneReason reason) noexcept;
    // Whether its package has a global port. An engine makes its store for the first such effect.
    bool usesGlobalGameIo() const noexcept;
    // Its global ports whose type is not the store's: the effect must be exported again.
    std::uint32_t globalTypeMismatches() const noexcept;

private:
    friend class SpawnableHostPool;
    friend class host::EffectPlan;
    friend class host::FrameInputs;
    friend class EffectWorld;
    friend struct GlobalGameIoReader;
    friend class StateSignals;
    friend class Stage;
    friend class Player;
    NamedIo::GlobalImpl* globalPorts() const noexcept;
    bool hasWaitingGlobalSignals() const noexcept;
    Result advanceWithGlobals(double at, double delta);
    // A debugger advances it from now on, and not its world: it hears the global Signals and values with its own steps.
    Result holdGlobals(bool on) noexcept;
    // #289: the world that advanced this host (it keeps the hosts for game-tag operations); the host leaves it when it is
    // released to a pool or destroyed.
    void linkEffectWorld(EffectWorld* world) noexcept;
    void recordAdvanceSeconds(double seconds) noexcept; // #251: by the thread that advanced it, inside the frame
    double lastAdvanceSeconds() const noexcept;
    friend struct SpawnableHostTestAccess;
    // #201: what the host holds under a shared read's key, and a new set for it (the shared effect world, before an advance).
    std::shared_ptr<const point_set::PointSet> sharedPointSet(const PointSetKey& key) const;
    void publishSharedPointSet(const PointSetKey& key, std::shared_ptr<const point_set::PointSet> set);
    Result supplyPointSet(const PointSetKey& key, const LiberaProceduralModelVertex* vertices, std::uint32_t vertexCount,
        const std::uint32_t* indices, std::uint32_t indexCount) noexcept;
    Result publishBonePose(bone_points::Slot& slot); // #165: the slot's pose and velocities as new sets
    Result moveBonePoints(double seconds) noexcept; // #165: at the start of an advance, for the sets that read the velocity
    Result retireGpuSource(std::uint32_t kind, std::uint32_t id) noexcept;
    Result emptyGpuPointSet(const SpawnableScope& scope, const gpu_payload::PointSetPublish& set) noexcept;
    Result emptyParticleGrid(std::uint32_t id, const gpu_payload::ParticleField& field) noexcept;
    bool reserveEffectWorldExecution() noexcept;
    void releaseEffectWorldExecution() noexcept;
    // lanes: the world's threads for this host's systems (#251 phase 2 and 3), or one lane (phase 1).
    Result advanceForEffectWorld(double at, double delta, std::uint32_t frameFlags, const Threads& lanes = {});
    Result checkAdvanceBy(double seconds) const noexcept; // what refuses an advanceBy
    Result advanceByImpl(double seconds, bool effectWorld);
    // kLbFrameHold: nothing is simulated and no step is reported; owner-attached draws follow the owner.
    Result holdForEffectWorld() noexcept;
    Result advanceImpl(double at, double delta, bool effectWorld, bool allSteps = false);
    Result advanceFrameImpl(double at, double delta, bool effectWorld, bool allSteps);
    Result warmUp(double at, double delta, bool effectWorld, bool allSteps);
    Result advanceStepImpl(double at, double delta, bool effectWorld);
    Result advanceFixedImpl(double at, double delta, bool effectWorld, bool allSteps);
    Result stopImpl();
    Result finishImpl(double seconds);
    Result forceTerminateImpl(const SpawnableScope& scope);
    Result dispatchSignalImpl(const std::uint8_t nodeId[16]);
    Result notifyEndRequestImpl(const SpawnableScope& scope, const std::uint8_t nodeId[16]);
    Result setGamePropertyImpl(NameId name, const double* values, std::size_t width);
    // #593: the Input Property at an index in the package's gameIoPorts.
    Result setGamePropertyAt(std::uint32_t port, const double* values, std::size_t width);
    // port: the Input Signal at that index, whose value was checked (#290, a global one); the name does not count then.
    void fireWarmupSignals();
    Result fireGameSignalImpl(NameId name, const double* values, std::size_t width, std::size_t port = kLbByName);
    static constexpr auto kLbByName = static_cast<std::size_t>(-1);
    Result setHostQualityImpl(const HostQualitySnapshot& snapshot);
    Result prepareForPoolReuse() noexcept;
    Result resetForPoolReuse() noexcept;
    struct Impl;
    explicit SpawnableHost(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// #391: the Feature Level that the package gives to a renderer, as SpawnableHost::featureLevel after setRenderer: for an engine that
// reads the draws before it makes the host. 0: none.
LIBERA_RUNTIME_CORE_API auto featureLevelOf(const SpawnablePackage& package, std::string_view renderer) -> std::uint8_t;
// Whether the author checked the effect for this renderer in the editor (a project that checks none writes no list). Only the engine can look
// into its own materials, so its import asks.
LIBERA_RUNTIME_CORE_API auto checksRenderer(const SpawnablePackage& package, std::string_view renderer) -> bool;
// The systems of a kind ("gpu": GPU Particles and fluids) that the package stops at this Feature Level (0: none).
LIBERA_RUNTIME_CORE_API auto systemsOffAt(const SpawnablePackage& package, std::string_view kind, std::uint8_t featureLevel)
    -> std::vector<std::array<std::uint8_t, 16>>;

}
