#pragma once
#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include "liberafx/engine/Math/LbSeeds.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbStatistics.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace liberafx {

class CpuParticleWorld;
namespace world_field { class Frame; struct EffectId; }
struct CpuSpriteUpload;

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
namespace point_set { class PointSet; struct SurfaceEdges; struct Texture; }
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
// What the Point Sets of a host tell its author (#192), each text once a build; and its Fields that are too large to linger,
// each once. Worlds add from any thread.
class PointSetMessages final {
public:
    void add(std::string text) {
        const auto lock = std::lock_guard(mutex_);
        waiting_.push_back(std::move(text));
        any_.store(true, std::memory_order_release);
    }
    // #399: a Fluid 3D whose water should throw spray. Only a host whose engine does not make it tells of it.
    void addSpray(const std::string& fluid) {
        auto text = "The water of '" + fluid + "' throws no spray here. Spray of water plays in Godot only (Forward+ and Mobile).";
        const auto lock = std::lock_guard(mutex_);
        if (makesSpray_.load(std::memory_order_acquire)) return;
        if (std::find(spray_.begin(), spray_.end(), text) != spray_.end()) return; // every new instance of a group comes here again
        spray_.push_back(text);
        waiting_.push_back(std::move(text));
        any_.store(true, std::memory_order_release);
    }
    void makesSpray() {
        if (makesSpray_.exchange(true, std::memory_order_acq_rel)) return;
        const auto lock = std::lock_guard(mutex_);
        waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const auto& text) {
            return std::find(spray_.begin(), spray_.end(), text) != spray_.end(); }), waiting_.end());
        spray_.clear();
        any_.store(!waiting_.empty(), std::memory_order_release);
    }
    // The next text; false when there is none. It stays when it is longer than `most`.
    auto next(std::string& text, std::size_t most = std::numeric_limits<std::size_t>::max()) -> bool {
        if (!any_.load(std::memory_order_acquire)) return false;
        const auto lock = std::lock_guard(mutex_);
        if (waiting_.empty()) return false;
        text = waiting_.front();
        if (text.size() <= most) waiting_.erase(waiting_.begin());
        any_.store(!waiting_.empty(), std::memory_order_release);
        return true;
    }
private:
    std::mutex mutex_;
    std::vector<std::string> waiting_, spray_; // spray_: the texts of addSpray, waiting or told
    std::atomic<bool> makesSpray_{false};
    std::atomic<bool> any_{false};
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

// Whole-effect owner creates this once. All particles use contiguous caller
// (effect-host)-owned work/default slabs; no per-node/per-frame allocations.
// Descriptors and payload must outlive the world. Calls are serialized by the
// owning host; EffectWorld may exclusively hand eligible hosts to joined workers.
class LIBERA_RUNTIME_CORE_API CpuParticleWorld final {
public:
    // group (#384): a world of the same payload, registry and batching whose programs, plans, Point Set table and
    // working columns this one uses too; it must live as long as this one. The worlds of a group may advance at the same
    // time only on different workers (prepareWorkers).
    static Result create(const std::uint8_t* payload, std::size_t bytes,
        const CustomNodeDescriptor* registry, std::size_t registryCount,
        std::unique_ptr<CpuParticleWorld>& out, bool enableBatching = true, const CpuParticleWorld* group = nullptr) noexcept;
    ~CpuParticleWorld();
    const CustomNodeDescriptor* signalDescriptors(std::size_t& count) const noexcept;
    // Serialized host boundary only. IDs are copied, not borrowed; system
    // ordering is stable for the lifetime of this world.
    std::size_t systemCount() const noexcept;
    Result systemIdAt(std::size_t index, std::uint8_t out[16]) const noexcept;
    // #445: the node of a system that gave `error` and the nodes around it (Program::nodesAround), then the system's own id.
    // 0 when no system failed with it. Between advances.
    std::size_t failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept;
    // World Field (#82 W2). Owner thread, between steps. Fields resolve in effect world; each system
    // maps its simulation space there by its Draw Matrix as of its last step (identity unconnected, #92).
    bool usesWorldFields() const noexcept;
    // #175: a system collides with the engine's scene depth (Collide Scene Depth).
    bool usesSceneDepth() const noexcept;
    // The same of one system, by the index of systemIdAt.
    bool systemUsesSceneDepth(std::size_t index) const noexcept;
    // §4.6: a published Field still lives at effect time `time` (Always, or a
    // Burst / Fade within its duration); it keeps the effect from ending idle.
    bool publishesFields(double time) const noexcept;
    // time: effect time of the instance (published Fields' time shape, §4.6). scopeTimes (#120): the ages of this
    // scope's instance and its ancestors', nearest first; a Local Primitive Field runs on its owner scope's age.
    // Null = only this scope (time).
    // fieldWorld (#144 stage 5): this effect's space -> the frame's World Field space, row-major 4x4 (the translation
    // O - F: the effect origin less the Field origin, in double). Null = the same space.
    // fieldPlace: the same for the Fields themselves, when they stand elsewhere (#377: a placed effect's stay where it
    // started). Null = fieldWorld.
    void captureWorldFields(world_field::Frame& frame, world_field::EffectId instance, double time = 0,
        const std::vector<double>* scopeTimes = nullptr, const double* fieldWorld = nullptr, const double* fieldPlace = nullptr);
    void bindWorldFields(world_field::Frame* frame, world_field::EffectId instance, double time = 0,
        const double* fieldWorld = nullptr, const double* fieldPlace = nullptr,
        const std::vector<std::uint64_t>* scopes = nullptr); // scopes: see world_field::Frame::bind
    // Field topology (W4): what Field `field` (index in the effect's Field
    // table; must remember) holds now, in capture order. Effect space.
    // Point Set topology (#103): field = kLbPointSetTopologySource + set index reads
    // the scope's Point Set points instead (id = index + 1, the set's own space).
    Result readField(std::size_t field, std::size_t first, CpuParticleSnapshot* snapshots,
        CpuParticleTiming* timings, std::size_t capacity, std::size_t& written) const noexcept;
    // #193: the links the Constraint of a system (`system`), or of a Point Set (field = kLbPointSetTopologySource + set
    // index, -1 for a system), has broken and whose ends both live: two point ids a link, the smaller first, in order.
    // `constraints` names those of a system: bit k is the k-th from the top (bit 31: that one and all below), ~0u all.
    // Empty without a Constraint. A torn ribbon ends its strips there (libera_ribbon_topology_set_broken_links).
    Result readBrokenLinks(const std::uint8_t system[16], std::int64_t field, std::uint32_t constraints,
        std::vector<std::uint64_t>& pairs) const noexcept;
    // #479 Surface Edges: the edges of Point Set `set`, the same object until its surface changes (a pose does not change it).
    Result surfaceEdges(std::size_t set, std::shared_ptr<const point_set::SurfaceEdges>& edges) const noexcept;
    // #110 Bake: the velocity grid Simulation Field `field` holds now (xyz per cell, x fastest; cubic cells of
    // `cell` metres, box centred on the field's offset). InvalidArgument for another kind, NotReady before a step.
    Result fieldGrid(std::size_t field, std::uint32_t dims[3], double& cell, std::vector<float>& xyz) const;
    // #110 Bake (Flow Map): binds this world's Fields against `frame` at `time` and samples Field `field` at
    // `count` effect-space positions (xyz each); out gets force xyz, influence, distance, direction xyz (8 each).
    Result sampleWorldField(world_field::Frame& frame, world_field::EffectId instance, double time, std::size_t field,
        const double* positions, std::size_t count, double* out);
    // #103: the host's Engine Mesh slot, read at each step, and where its Point Sets tell why one is empty (both must outlive this world).
    void usePointSetMeshes(const std::shared_ptr<const PointSetMeshes>* slot, PointSetMessages* messages = nullptr) noexcept;
    // #437: where the host says that the owner jumped, so this step's births are not spread along its way (must outlive this world).
    void useEmitterJump(const bool* jumped) noexcept;
    // Asset identities of this world's Engine Mesh Point Sets, in table order.
    std::vector<std::string> pointSetMeshIdentities() const;
    // #102 the Engine Texture identities the Point Sets' Point Attributes read.
    std::vector<std::string> pointSetTextureIdentities() const;
    // The Skeletal Mesh ones among them (#103 phase 5).
    std::vector<std::string> pointSetSkinnedMeshIdentities() const;
    // #105: Engine Spline slots (name, most splines) and External Points slots, in table order.
    std::vector<PointSetCurveSlot> pointSetCurveSlots() const;
    std::vector<std::string> pointSetPointSlots() const;
    // #165: the bone slots this world's table reads (kind 16), one entry per distinct key.
    std::vector<bone_points::Read> pointSetBoneReads() const;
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
    bool readsGpuPointSets() const noexcept; // any of them
    Result setGpuPointSet(std::size_t index, const std::uint32_t* words, std::uint64_t count);
    // W6-1: this world's Field bindings of the last bind, packed for the GPU
    // (world_field::pack). Empty unless a Field is read by GPU particles.
    const std::vector<std::uint32_t>& gpuFieldData() const noexcept;
    // At a new effect step, deliver previous step's explicit LastById reductions
    // before root evaluation, and signals after it. Inputs are then sampled once.
    Result prepare(Instance& root, double time) noexcept;
    // #101: hands `root` the scope's Point Set pick counts (Point Set Count in Emission graphs), after taking any engine
    // mesh the host has published. prepare and advance call it; hosts call it once before the first evaluation.
    // #534: and the sets themselves when the program of `root` reads them. Then they are those of `time`, the time that `root` is
    // evaluated at next; without such a reader they stay those of the last step, as before.
    Result publishPointSets(Instance& root, double time) noexcept;
    auto hasPointSets() const noexcept -> bool;
    // The Signals that the particles sent in the last step, each with the output Properties of its particle.
    Result deliverSignals(Instance& root, double time, std::size_t budget) noexcept;
    // The particles sent the graph Signals that the next step hands over.
    bool hasSentSignals() const noexcept;
    // #402: the nodes of the graph whose values change from one of those Signals to the next.
    void signalValueNodes(std::vector<std::array<std::uint8_t, 16>>& out) const;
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
    Result readMaterial(const std::uint8_t systemId[16], std::size_t first,
        LiberaParticleMaterialValues* values, std::size_t capacity, std::size_t& written,
        const std::uint32_t* customSlots = nullptr, double blend = 1) const noexcept;
    // Render Graph input boundary: copies a bounded range (same order as read())
    // in simulation space. When customStride > 0, custom receives slots
    // 0..customStride-1 per particle (missing slots read 0).
    Result readRender(const std::uint8_t systemId[16], std::size_t first,
        RenderParticle* particles, std::size_t capacity, std::size_t& written,
        double* custom = nullptr, std::size_t customStride = 0, double blend = 1) const noexcept;
    // #394: count particles from first on (same order) into the arrays of a draw on the GPU, in one pass
    // (liberafx/engine/Renderer/LbCpuSpriteGpu.h).
    Result readSprites(const std::uint8_t systemId[16], std::size_t first, std::size_t count, const CpuSpriteUpload& upload,
        std::size_t& written, double blend = 1) const noexcept;
    // Caller owns capacity * slotCount floats, in active-particle-major order.
    Result readMaterialCustom(const std::uint8_t systemId[16], std::size_t first,
        const std::uint32_t* slots, std::size_t slotCount, float* values,
        std::size_t capacity, std::size_t& written) const noexcept;
    std::size_t activeCount() const noexcept;
    // Live particles an ending scope waits for: all but Direct Draw items (persistent systems), which
    // exist while their scope does and never hold its end.
    std::size_t drainCount() const noexcept;
    // #290: the longest Lifetime minus Age among the particles drainCount counts (0 without any).
    double longestRemainingLife() const noexcept;
    // Whether live particles keep an auto-ending (idle) scope running: any non-persistent live particle.
    // Direct Draw items never do; a scope of Direct Draws only is lifetime-less instead (lifetimeless).
    bool holdsIdle(bool finishing) const noexcept;
    // #194: no particle system of the scope ends by itself: every system is a Direct Draw item (persistent), or there
    // is none (a Direct Ribbon drawing a Point Set topology has no particle program). SpawnableHost decides with it
    // and with what the scope draws whether it is lifetime-less (it then stays until stopped).
    bool lifetimeless() const noexcept;
    // #264: true when a stage binds a project custom node (typeId receives the first one's type id, may be null): unless
    // the host's project nodes are declared worker-safe, the world then does not advance on a thread beside another.
    bool usesProjectNode(std::uint8_t* typeId) const noexcept;
    std::size_t reservedCapacity() const noexcept;
    // Allocates every system's particle slots up to its capacity now (they otherwise grow as spawning needs them),
    // so later frames never grow them. Prepared pool hosts call it; InsufficientWork when memory runs out.
    Result reserveAllSlots() noexcept;
    // #384: makes the working columns of `count` threads that will advance worlds of this group at the same time, each
    // with its own cpu_particle_parallel::Lanes::worker below count. No world of the group may be advancing.
    Result prepareWorkers(std::uint32_t count) noexcept;
    // Bytes of the programs, plans and working columns this world counts for its group (reservedBytes and
    // collectStatistics include them).
    [[nodiscard]] std::uint64_t sharedBytes() const noexcept;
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
    // A system whose id is in `systems` receives another seed (math::receivedSeed, with the play's truly random number).
    void setInstanceSeed(std::uint32_t seed, const std::vector<SystemSeed>& systems = {}, std::uint32_t trulyRandom = 0) noexcept;
private:
    friend struct SpawnableHostTestAccess;
    struct Impl;
    explicit CpuParticleWorld(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// Only the two effect-level emitter nodes belong to the global registry.
LIBERA_RUNTIME_CORE_API const CustomNodeDescriptor* cpuEmitterNodes(std::size_t& count) noexcept;
}
