#pragma once
#include "liberafx/engine/Host/LbMessageQueue.h"
#include "liberafx/engine/PointSets/LbBonePoints.h"
#include "liberafx/engine/PointSets/LbPointSetKey.h"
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
struct SpawnablePackage;

class CpuParticleWorld;
namespace world_field { class Frame; struct EffectId; }
struct CpuSpriteUpload;
struct CpuParticlePlace;

// #144 stage 4: particle values are float (binary32), as the simulation stores them.
struct CpuParticleSnapshot final {
    std::uint64_t id = 0;
    float position[3]{};
    float color[4]{1, 1, 1, 1};
    float size[2]{1, 1};
    float random = 0; // #416: as RenderParticle::random
};
static_assert(sizeof(CpuParticleSnapshot) == 48);
struct CpuParticleTiming final { double age = 0, life = 0; };
// Ribbon topology sources at or above this read a Point Set (render config sourceKind "pointSet").
inline constexpr std::size_t kLbPointSetTopologySource = 0x10000;
// #579: enough for what needs several: the points of a trail or a rope, the corners of a surface.
inline constexpr std::uint32_t kLbRehearsalBirths = 4;
namespace point_set { class PointSet; struct SurfaceEdges; struct Texture; }
// #103 Engine Mesh Point Sets: what the host was given, by asset identity. Immutable once
// published; the host replaces the whole snapshot (and its revision) between steps.
// #105 Engine Splines and External Points travel in the same snapshot under their own keys.
struct PointSetMeshes final {
    std::vector<std::pair<PointSetKey, std::shared_ptr<const point_set::PointSet>>> sets;
    std::uint64_t revision = 0;
    // #102 Engine Textures read by Point Texture (docs/design/morph-colors.md), with their own revision: a new
    // texture rebuilds only the sets whose Point Attributes read it.
    std::vector<std::pair<std::string, std::shared_ptr<const point_set::Texture>>> textures;
    std::uint64_t textureRevision = 0;
};
// What the Point Sets of a host tell its author (#192), each text once a build; and its Fields that are too large to linger,
// each once. Worlds add from any thread.
using PointSetMessages = MessageQueue;
// An Engine Spline slot: its name and how many splines (consecutive sets) it holds at most.
struct PointSetCurveSlot final {
    std::string name;
    std::uint32_t count = 1;
    NameId id; // the shared name of the slot (#593)
};

// What a Point Set takes from the engine: a mesh that it is made of, or a texture that its Point Attributes read.
struct PointSetAsset final {
    enum class Kind : std::uint8_t { Mesh, SkinnedMesh, Texture };
    Kind kind = Kind::Mesh;
    std::string identity;
    std::string set; // the name of the Point Set
};

// The CPU particles of a scope as its package has them: what the author set, the programs of each system and their plans. Read
// once; nothing of it changes, and the worlds of all effects of the package share it (host::EffectPlan::particles), on any threads.
class LIBERA_RUNTIME_CORE_API CpuParticleProgram final {
public:
    // registry: the project's nodes. Their contexts must outlive the program; payload and registry need not.
    static Result load(const std::uint8_t* payload, std::size_t bytes, const CustomNodeDescriptor* registry, std::size_t registryCount,
        bool enableBatching, std::shared_ptr<const CpuParticleProgram>& out) noexcept;
    ~CpuParticleProgram();
    CpuParticleProgram(const CpuParticleProgram&) = delete;
    CpuParticleProgram& operator=(const CpuParticleProgram&) = delete;
    std::uint64_t bytes() const noexcept;
private:
    friend class CpuParticleWorld;
    struct Impl;
    explicit CpuParticleProgram(std::unique_ptr<const Impl> impl) noexcept;
    std::unique_ptr<const Impl> impl_;
};

// Whole-effect owner creates this once. All particles use contiguous caller
// (effect-host)-owned work/default slabs; no per-node/per-frame allocations.
// The contexts of the descriptors must outlive the world. Calls are serialized by the
// owning host; EffectWorld may exclusively hand eligible hosts to joined workers.
class LIBERA_RUNTIME_CORE_API CpuParticleWorld final {
public:
    static Result create(std::shared_ptr<const CpuParticleProgram> program, std::unique_ptr<CpuParticleWorld>& out) noexcept;
    // #384: another world of the group's program that uses its working columns too; the group must live as long as this one.
    // The worlds of a group may advance at the same time only on different workers (prepareWorkers).
    static Result create(const CpuParticleWorld& group, std::unique_ptr<CpuParticleWorld>& out) noexcept;
    // One with a program of its own.
    static Result create(const std::uint8_t* payload, std::size_t bytes,
        const CustomNodeDescriptor* registry, std::size_t registryCount,
        std::unique_ptr<CpuParticleWorld>& out, bool enableBatching = true) noexcept;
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
    // The numbers of Fields that nodes give (docs/design/field-inputs.md), before captureWorldFields. The scope that owns a Field
    // reads them: its Local Fields, and the World Fields at the root of an effect (world). age: of the scope; clock: the time of
    // bindWorldFields. The scopes below take them over (depth: how far up the owner is; world: from the root of the effect).
    struct FieldValues final
    {
        const void* scope = nullptr;
        // What a node of the scope gave in its last step.
        Result (*read)(const void* scope, const std::uint8_t node[16], double out[4], std::uint8_t& width) noexcept = nullptr;
        const ValueNotePlace* notes = nullptr;
    };
    bool hasFieldNumbers() const noexcept;
    void readFieldNumbers(const FieldValues& values, bool world, double age, double clock) noexcept;
    void takeFieldNumbers(const CpuParticleWorld& owner, bool world, std::size_t depth);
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
    // #581: the package whose notes the nodes of the systems add to, and the Spawnable Group they run in (null at the root).
    void tellsValuesTo(const SpawnablePackage& package, PointSetMessages* messages, const std::uint8_t* group) noexcept;
    void usePointSetMeshes(const std::shared_ptr<const PointSetMeshes>* slot, PointSetMessages* messages = nullptr) noexcept;
    // #437: where the host says that the owner jumped, so this step's births are not spread along its way (must outlive this world).
    // wayShare: the time of this step by the time in which the owner went its way (#632): 1, less when time was dropped, more after a jump, 0 in
    // a jump and when it went while the effect stood still. The Emitter Delta of Spawn is the way of the step's own time; Update has the whole.
    // step: the number of the host's step that runs; the births of a system's first one are not spread over it (#624).
    void useEmitterJump(const bool* jumped, const double* wayShare, const std::uint64_t* step) noexcept;
    // #515: this world alone stood still and its emitters are elsewhere now: a jump with a wayShare of 0, for the next advance.
    void noteEmitterRest() noexcept;
    // #579 (SpawnableHostOptions::rehearsal): each system has kLbRehearsalBirths at least in its first step, whatever its emission says.
    void rehearse(bool on) noexcept;
    // The meshes and textures of the engine that this world's Point Sets need, in table order.
    std::vector<PointSetAsset> pointSetAssets() const;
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
    // #573: which particles count of them from first on are (same order; liberafx/engine/Renderer/LbDrawnPlaces.h).
    Result readPlaces(const std::uint8_t systemId[16], std::size_t first, std::size_t count, CpuParticlePlace* places,
        std::size_t& written) const noexcept;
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
    // A system whose id is in `systems` receives another seed (math::receivedSeed, with the numbers drawn for the play).
    void setInstanceSeed(std::uint32_t seed, const std::vector<SystemSeed>& systems = {},
        const math::DrawnSeeds& drawn = {}) noexcept;
private:
    static Result make(std::shared_ptr<const CpuParticleProgram> program, const CpuParticleWorld* group, std::unique_ptr<CpuParticleWorld>& out) noexcept;
    friend struct SpawnableHostTestAccess;
    struct Impl;
    explicit CpuParticleWorld(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// Only the two effect-level emitter nodes belong to the global registry.
LIBERA_RUNTIME_CORE_API const CustomNodeDescriptor* cpuEmitterNodes(std::size_t& count) noexcept;
}
