#pragma once
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Topology/LbTopology.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include <array>
#include <vector>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace liberafx {

class CpuParticleWorld;
namespace world_field { class Frame; }

// #144 stage 4: particle values are float (binary32), as the simulation stores them.
struct CpuParticleSnapshot final {
    std::uint64_t id = 0;
    float position[3]{};
    float color[4]{1, 1, 1, 1};
    float size[2]{1, 1};
    float reserved = 0;
};
static_assert(sizeof(CpuParticleSnapshot) == 48);
struct CpuParticleTiming final { double age = 0, life = 0; };
// Ribbon topology sources at or above this read a Point Set (render config sourceKind "pointSet").
inline constexpr std::size_t kLbPointSetTopologySource = 0x10000;
namespace point_set { class PointSet; struct Texture; }
// #103 Engine Mesh Point Sets: what the host was given, by asset identity. Immutable once
// published; the host replaces the whole snapshot (and its revision) between steps.
// #105 Engine Splines and External Points travel in the same snapshot under these keys.
struct PointSetMeshes final {
    std::vector<std::pair<std::string, std::shared_ptr<const point_set::PointSet>>> sets;
    std::uint64_t revision = 0;
    // #102 Engine Textures read by Point Texture (docs/design/morph-colors.md), with their own revision: a new
    // texture rebuilds only the sets whose Point Attributes read it.
    std::vector<std::pair<std::string, std::shared_ptr<const point_set::Texture>>> textures;
    std::uint64_t textureRevision = 0;
};
inline std::string pointSetCurveKey(const std::string& slot, std::uint32_t index)
{
    return std::string("" "curve") + slot + "" + std::to_string(index);
}
inline std::string pointSetPointsKey(const std::string& slot) { return std::string("" "points") + slot; }
// #201 Shared Points (table kind 12): one key per distinct read (its names and attribute columns).
inline std::string pointSetSharedKey(const std::string& read) { return std::string("\x1f" "shared\x1f") + read; }
// An Engine Spline slot: its name and how many splines (consecutive sets) it holds at most.
struct PointSetCurveSlot final {
    std::string name;
    std::uint32_t count = 1;
};

// Every outbound message retains its origin, including messages from particles
// that died in the same step. Property=1, Signal=2. No engine callback is invoked.
struct CpuParticleEvent final {
    std::uint8_t systemId[16]{};
    std::uint8_t nodeId[16]{};
    std::uint64_t particleId = 0;
    double time = 0;
    double values[4]{};
    std::uint32_t kind = 0;
    std::uint32_t width = 0;
};
static_assert(sizeof(CpuParticleEvent) == 88);

enum class CpuParticleLifecycleKind : std::uint8_t { Birth, Death };
struct CpuParticleLifecycleEvent final {
    CpuParticleLifecycleKind kind = CpuParticleLifecycleKind::Birth;
    std::uint64_t particleId = 0;
    // Birth position after the successful spawn/initial update; unused for death.
    double position[3]{};
};

// Whole-effect owner creates this once. All particles use contiguous caller
// (effect-host)-owned work/default slabs; no per-node/per-frame allocations.
// Descriptors and payload must outlive the world. Calls are serialized by the
// owning host; EffectWorld may exclusively hand eligible hosts to joined workers.
class LIBERA_RUNTIME_CORE_API CpuParticleWorld final {
public:
    static Result create(const std::uint8_t* payload, std::size_t bytes,
        const CustomNodeDescriptor* registry, std::size_t registryCount,
        std::unique_ptr<CpuParticleWorld>& out, bool enableBatching = true) noexcept;
    ~CpuParticleWorld();
    const CustomNodeDescriptor* signalDescriptors(std::size_t& count) const noexcept;
    // Serialized host boundary only. IDs are copied, not borrowed; system
    // ordering is stable for the lifetime of this world.
    std::size_t systemCount() const noexcept;
    Result systemIdAt(std::size_t index, std::uint8_t out[16]) const noexcept;
    // World Field (#82 W2). Owner thread, between steps. Fields resolve in effect world; each system
    // maps its simulation space there by its Draw Matrix as of its last step (identity unconnected, #92).
    bool usesWorldFields() const noexcept;
    // #175: a system collides with the engine's scene depth (Collide Scene Depth).
    bool usesSceneDepth() const noexcept;
    // §4.6: a published Field still lives at effect time `time` (Always, or a
    // Burst / Fade within its duration); it keeps the effect from ending idle.
    bool publishesFields(double time) const noexcept;
    // time: effect time of the instance (published Fields' time shape, §4.6). scopeTimes (#120): the ages of this
    // scope's instance and its ancestors', nearest first; a Local Primitive Field runs on its owner scope's age.
    // Null = only this scope (time).
    // fieldWorld (#144 stage 5): this effect's space -> the frame's World Field space, row-major 4x4 (the translation
    // O - F: the effect origin less the Field origin, in double). Null = the same space.
    void captureWorldFields(world_field::Frame& frame, std::uintptr_t instance, double time = 0,
        const std::vector<double>* scopeTimes = nullptr, const double* fieldWorld = nullptr);
    void bindWorldFields(world_field::Frame* frame, std::uintptr_t instance, double time = 0,
        const double* fieldWorld = nullptr);
    // Field topology (W4): what Field `field` (index in the effect's Field
    // table; must remember) holds now, in capture order. Effect space.
    // Point Set topology (#103): field = kLbPointSetTopologySource + set index reads
    // the scope's Point Set points instead (id = index + 1, the set's own space).
    Result readField(std::size_t field, std::size_t first, CpuParticleSnapshot* snapshots,
        CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // #193: the links the Constraint of a system (`system`), or of a Point Set (field = kLbPointSetTopologySource + set
    // index, -1 for a system), has broken and whose ends both live: two point ids a link, the smaller first, in order.
    // Empty without a Constraint. A torn ribbon ends its strips there (libera_ribbon_topology_set_broken_links).
    Result readBrokenLinks(const std::uint8_t system[16], std::int64_t field, std::vector<std::uint64_t>& pairs) const noexcept;
    // #110 Bake: the velocity grid Simulation Field `field` holds now (xyz per cell, x fastest; cubic cells of
    // `cell` metres, box centred on the field's offset). InvalidArgument for another kind, NotReady before a step.
    Result fieldGrid(std::size_t field, std::uint32_t dims[3], double& cell, std::vector<float>& xyz) const;
    // #110 Bake (Flow Map): binds this world's Fields against `frame` at `time` and samples Field `field` at
    // `count` effect-space positions (xyz each); out gets force xyz, influence, distance, direction xyz (8 each).
    Result sampleWorldField(world_field::Frame& frame, std::uintptr_t instance, double time, std::size_t field,
        const double* positions, std::size_t count, double* out);
    // #103: the host's Engine Mesh slot, read at each step (the slot must outlive this world).
    void usePointSetMeshes(const std::shared_ptr<const PointSetMeshes>* slot) noexcept;
    // Asset identities of this world's Engine Mesh Point Sets, in table order.
    std::vector<std::string> pointSetMeshIdentities() const;
    // #102 the Engine Texture identities the Point Sets' Point Attributes read.
    std::vector<std::string> pointSetTextureIdentities() const;
    // The Skeletal Mesh ones among them (#103 phase 5).
    std::vector<std::string> pointSetSkinnedMeshIdentities() const;
    // #105: Engine Spline slots (name, most splines) and External Points slots, in table order.
    std::vector<PointSetCurveSlot> pointSetCurveSlots() const;
    std::vector<std::string> pointSetPointSlots() const;
    // #201: the shared Point Sets this world's table reads (kind 12), one entry per distinct key.
    std::vector<shared_points::Read> sharedPointReads() const;
    // #110: Point Set `index` (package order) as it is now, in the frozen layout (point_set::freeze).
    Result freezePointSet(std::size_t index, std::vector<float>& points, std::vector<std::uint32_t>& indices,
        std::uint8_t& primitive) const;
    // #192: Point Set `index` as it is now; the copy shares its data. NotReady while it has no points.
    Result pointSet(std::size_t index, point_set::PointSet& out) const noexcept;
    // #140 GPU sources (docs/design/gpu-point-set-sources.md): whether CPU readers read Point Set `index` (the engine reads
    // its region back only then), and a read-back region (gpu_point_set::decode) that becomes the set CPU readers see.
    // InvalidArgument when `index` is not a GPU source or the region does not match it.
    bool gpuPointSetReadBack(std::size_t index) const noexcept;
    Result setGpuPointSet(std::size_t index, const std::uint32_t* words, std::uint64_t count);
    // W6-1: this world's Field bindings of the last bind, packed for the GPU
    // (world_field::pack). Empty unless a Field is read by GPU particles.
    const std::vector<std::uint32_t>& gpuFieldData() const noexcept;
    // At a new effect step, deliver previous step's explicit LastById reductions
    // before root evaluation, and signals after it. Inputs are then sampled once.
    Result prepare(Instance& root) noexcept;
    // #101: hands `root` the scope's Point Set pick counts (Point Set Count in Emission graphs), after taking any engine
    // mesh the host has published. prepare and advance call it; hosts call it once before the first evaluation.
    Result publishPointSetCounts(Instance& root) noexcept;
    Result deliverSignals(Instance& root, double time, std::size_t budget) noexcept;
    Result advance(Instance& root, double time, bool emitting, const HostQualitySnapshot& quality,
        double frameDelta = 0) noexcept;
    Result queueSignal(const std::uint8_t nodeId[16]) noexcept;
    Result count(const std::uint8_t systemId[16], std::size_t& out) const noexcept;
    // #250 blend: the fixed-step clock's alpha (0 to <1) mixes each particle's previous step (captureRenderPrevious)
    // with its current one: position, colour, size, age, Rotation (linear) and Orientation (normalised). 1 (the default)
    // reads the current step as it is. A particle with no previous step (born in the last step, its slot reused, nothing
    // captured) reads its current step. Velocity, life, id and custom channels are always the current step's.
    Result at(const std::uint8_t systemId[16], std::size_t index, CpuParticleSnapshot& out,
        double blend = 1) const noexcept;
    Result timing(const std::uint8_t systemId[16], std::size_t index, CpuParticleTiming& out,
        double blend = 1) const noexcept;
    // Copies a bounded range in the same stable order as at(). Timing is optional.
    Result read(const std::uint8_t systemId[16], std::size_t first,
        CpuParticleSnapshot* snapshots, CpuParticleTiming* timings,
        std::size_t capacity, std::size_t& written, double blend = 1) const noexcept;
    // #250: copies what every live particle draws now as its previous step (the host calls it just before the last
    // step of a fixed-step advance). Render-side only: the simulation never reads it. InsufficientWork when memory runs
    // out (the copy is then dropped, so readers read the current step). dropRenderPrevious frees it.
    Result captureRenderPrevious() noexcept;
    void dropRenderPrevious() noexcept;
    // Explicit, complete snapshot sorted by NodeRef. identity must contain a
    // nonzero scope/generation, this systemId and particle=0. The caller owns
    // the identity domain and must change it before IDs can restart. Nodes use
    // position in simulation space, group=0, order=particle ID. No partial
    // success: capacity below the live count returns InsufficientWork.
    // A null output is valid only when capacity=0. On error written=0 and the
    // output is unspecified. No simulation or topology building is performed.
    Result topologySnapshot(const std::uint8_t systemId[16], const topology::NodeRef& identity,
        topology::Node* nodes, std::size_t capacity, std::size_t& written) const noexcept;
    // Opt in per system before the world's first advance. Reserves capacity
    // events here, including both undrained and currently staged records;
    // no journal allocation occurs during simulation. Zero is allowed.
    // Calls must be serialized and non-reentrant, including from callbacks.
    // A successful world advance commits all its systems' warmup/substeps.
    // Failure after starting simulation or overflow invalidates every enabled
    // journal; advance/drain then fail until a successful pool reset. The
    // simulation itself is not rolled back. clear() invalidates journals
    // without synthesizing deaths; reset disables them and starts a new ID
    // lifetime. Draining and reenabling cannot recover lost history.
    // A successful zero-life spawn emits Birth followed by Death. IDs are
    // recorded in spawn order; within each update phase the order of Death
    // events is unspecified and may differ between scalar and batch paths.
    // Update-phase deaths precede the following spawn phase; a birth precedes
    // that particle's death and phase/substep order is preserved.
    // Overflow returns InsufficientWork; the same result can also indicate a
    // simulation failure, so status alone does not distinguish those causes.
    // clear() changes the latched status to NotReady and advance then stops.
    // IDs are system-local and restart on pool reset. For a standalone world,
    // the caller must use a different nonzero domain generation after each
    // reset, without wrapping or reusing one within the same scope/owner.
    // Identity domains and conversion to topology events remain the caller's
    // duty. SpawnableHost provides a separate C++ capture/commit boundary for
    // host-owned worlds; do not drain those worlds directly. Explicit C ABI
    // bindings (Unity today) expose this host boundary, not a renderer.
    Result enableLifecycleJournal(const std::uint8_t systemId[16], std::size_t capacity) noexcept;
    // Enables all systems before first advance, with capacity per system.
    // Any already enabled system returns InvalidArgument, and a closed
    // configuration returns NotReady. Allocation failure changes no journal.
    // Successful pool reset disables journals but retains reserved storage;
    // reenabling with capacity <= each retained capacity allocates nothing.
    // This also applies to the per-system enable call. Logical size may be
    // reinitialized in O(capacity); retained storage is released with the world.
    // An empty world succeeds without allocation.
    Result enableAllLifecycleJournals(std::size_t capacity) noexcept;
    // Any enabled latch failure wins (first in system order); otherwise
    // NotReady if any system is disabled, Ok if all enabled or world is empty.
    Result lifecycleJournalsStatus() const noexcept;
    /// #109 counted drops since creation (or the last pool reuse), summed over the systems.
    struct Drops final { std::uint64_t spawns = 0, events = 0, signals = 0; };
    [[nodiscard]] Drops drops() const noexcept;
    /// #128 Field binds that left sources out since creation (or the last pool reuse): Collect Fields over Max
    /// Sources (fields) and Particle Fields over 65536 particles (particleFields).
    struct FieldTruncations final { std::uint64_t fields = 0, particleFields = 0; };
    [[nodiscard]] FieldTruncations fieldTruncations() const noexcept;
    /// #128 Adds this world's systems to `out`, merged by system id: one scope, live particles, capacity and storage
    /// bytes (live = true), and the drop counts. live = false adds only the drop counts (a scope that ended).
    void collectStatistics(std::vector<SystemStatistics>& out, bool live = true) const;
    /// #153 Estimated bytes the world holds now: particle storage, VMs, batch plans and event/signal queues.
    [[nodiscard]] std::uint64_t reservedBytes() const noexcept;
    // At a serialized step boundary, report whether any system has committed
    // undrained lifecycle history. A partial or failed journal is an error;
    // pending is false on every error.
    Result lifecycleJournalsPending(bool& pending) const noexcept;
    // On success reports the number of committed, undrained events. On a
    // latched overflow/failure returns that result and sets pending=0; this
    // distinguishes a failed journal from a too-small drain buffer.
    Result lifecycleJournalStatus(const std::uint8_t systemId[16], std::size_t& pending) const noexcept;
    // Complete non-paginated drain; insufficient capacity leaves the journal
    // and output unchanged, with written=0. Output is never retained and must
    // not overlap written or the input UUID.
    Result drainLifecycleJournal(const std::uint8_t systemId[16],
        CpuParticleLifecycleEvent* events, std::size_t capacity, std::size_t& written) noexcept;
    Result readMaterial(const std::uint8_t systemId[16], std::size_t first,
        LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& written,
        const std::uint32_t* customSlots = nullptr, double blend = 1) const noexcept;
    // Render Graph input boundary: copies a bounded range (same order as read())
    // in simulation space. When customStride > 0, custom receives slots
    // 0..customStride-1 per particle (missing slots read 0).
    Result readRender(const std::uint8_t systemId[16], std::size_t first,
        RenderParticle* particles, std::size_t capacity, std::size_t& written,
        double* custom = nullptr, std::size_t customStride = 0, double blend = 1) const noexcept;
    bool popEvent(CpuParticleEvent& out) noexcept;
    // Caller owns capacity * slotCount floats, in active-particle-major order.
    Result readMaterialCustom(const std::uint8_t systemId[16], std::size_t first,
        const std::uint32_t* slots, std::size_t slotCount, float* values,
        std::size_t capacity, std::size_t& written) const noexcept;
    std::size_t pendingEventCount() const noexcept;
    std::size_t activeCount() const noexcept;
    // Live particles an ending scope waits for: all but Direct Draw items (persistent systems), which
    // exist while their scope does and never hold its end.
    std::size_t drainCount() const noexcept;
    // #290: the longest Lifetime minus Age among the particles drainCount counts (0 without any).
    double longestRemainingLife() const noexcept;
    // Whether live particles keep an auto-ending (idle) scope running: any non-persistent live particle.
    // Direct Draw items never do; a scope of Direct Draws only is lifetime-less instead (lifetimeless).
    bool holdsIdle() const noexcept;
    // #194: no particle system of the scope ends by itself: every system is a Direct Draw item (persistent), or there
    // is none (a Direct Ribbon drawing a Point Set topology has no particle program). SpawnableHost decides with it
    // whether the scope is lifetime-less (it then stays until stopped).
    bool lifetimeless() const noexcept;
    // #264: true when a stage binds a project custom node (typeId receives the first one's type id, may be null): unless
    // the host's project nodes are declared worker-safe, the world then does not advance on a thread beside another.
    bool usesProjectNode(std::uint8_t* typeId) const noexcept;
    std::size_t reservedCapacity() const noexcept;
    // Allocates every system's particle slots up to its capacity now (they otherwise grow as spawning needs them),
    // so later frames never grow them. Prepared pool hosts call it; InsufficientWork when memory runs out.
    Result reserveAllSlots() noexcept;
    bool canEmit() const noexcept;
    bool hasPendingRoutes() const noexcept;
    void clear() noexcept;
    // #231 (docs/design/quality-lod.md §8.1): a CPU Particle row set to Stop. stoppedTiers: bit t = the system is
    // stopped at quality tier t (not simulated, no particles; it starts empty when its tier draws it again).
    // InvalidArgument for an unknown system.
    Result setQualityStops(const std::uint8_t systemId[16], std::uint8_t stoppedTiers) noexcept;
    // #233 (quality-lod.md §8.3): the budget stops every system of the world (as a Stop row at every tier) while set.
    void setBudgetStopped(bool stopped) noexcept;
    // Live particles of every system (#233 budget costs).
    std::uint64_t liveParticles() const noexcept;
    bool supportsPoolReuse() const noexcept;
    bool usesDescriptor(const CustomNodeDescriptor &) const noexcept;
    Result resetForPoolReuse() noexcept;
    // #213: this instance's seed (docs/design/shared-random.md): every system's Seed becomes
    // instanceSystemSeed(its Seed setting, seed). A new world has instance seed 0. Set it before particles are born.
    void setInstanceSeed(std::uint32_t seed) noexcept;
private:
    struct Impl;
    explicit CpuParticleWorld(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// Only the two effect-level emitter nodes belong to the global registry.
LIBERA_RUNTIME_CORE_API const CustomNodeDescriptor* cpuEmitterNodes(std::size_t& count) noexcept;
}
