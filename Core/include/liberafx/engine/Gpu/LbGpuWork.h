#pragma once

// #574 (docs/design/shared-plugin-code.md §2.1): the GPU work of a feature as a plain list. Core decides what runs, in which order, on which
// buffers and with which constants; each engine has one executor that makes the buffers and records the dispatches.
// The C ABI is liberafx/GpuWork.h.
//
// A list is valid until its builder is reset. It has no "if": every condition is decided before.

#include "liberafx/engine/Gpu/LbGpuStepOrder.h"
#include "liberafx/engine/Particles/LbParticleSort.h"

#include <cstdint>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx::draw { struct MaterialParameterPass; } // Renderer/LbDrawDescription.h
namespace liberafx::gpu_payload { struct Constraints; struct Program; struct TopologyDraw; } // Gpu/LbGpuPayload.h

struct LiberaTopologyComputeFrame;

namespace liberafx::gpu_work {

// The shader modules (Core/Shared/Shaders) whose kernels a list may name.
enum class Module : std::uint32_t { ParticleSort = 0, InstanceParameters = 1, SpriteInstances = 2, ModelInstances = 3, RenderGraph = 4, RenderGraphBatch = 5,
    PointSetParticles = 6, PointSetTopology = 7, PointSetInstall = 8,
    DrawBox = 9, StripBox = 10, Constraint = 11, FieldReduce = 12, FieldGather = 13,
    Topology = 14, TopologyCustom = 15, TopologyInterpolate = 16, TopologyRender = 17, TopologySurface = 18, Metaball = 19, ParticleBlend = 20, Reach = 21, Particles = 22, LiveInstances = 23,
    FakeLightRows = 24, TopologyJoined = 25, MirroredModels = 26, ModelPlaces = 27,
    Fluid3D = 32, Fluid3DSurfaceEvents = 33, Fluid3DVolumeTexture = 34, Fluid2D = 35, Fluid3DLight = 36,
    Procedural = 37, Fluid3DLightPoints = 38 };

// The dispatches of one stage and step never read what another of them writes, so an executor may record those of several systems together (#336).
// None: work that is never shared.
enum class Stage : std::uint32_t { RenderGraph = 0, Sort = 1, SpriteInstances = 2, ModelInstances = 3, InstanceParameters = 4, None = 5, ModelPlaces = 6 };

inline constexpr std::uint32_t kLbUnbound = 0xffffffffu; // a binding that the kernel does not read
inline constexpr std::uint32_t kLbTexture = 1;           // Resource::kind

// A structured buffer: one the executor was given (external is its index), or one that lives for this list.
struct Resource {
    std::uint32_t external = kLbUnbound;
    std::uint32_t stride = 0, count = 0;
    std::uint32_t module = 0, slot = 0;       // the module and its resource that it is made for: its debug name
    std::uint32_t dataOffset = 0, dataSize = 0; // its first contents, in List::data; size 0: none
    std::uint32_t clear = 0;                  // 1: starts as zeros, an external one too: stride and count then say how much of it, which is all of it
    std::uint32_t owner = 0;                  // Builder::owner when it was added: a list has one buffer of its own for each owner, module, slot and number
    std::uint32_t kind = 0;                   // 0: a buffer; kLbTexture: an external texture. An executor refuses what it does not know
    std::uint32_t number = 0;                 // which of several for one owner, module and slot (PooledWork)
};

struct Dispatch {
    std::uint32_t module = 0, kernel = 0; // the kernel's index in *.shader.json
    std::uint32_t stage = 0, step = 0;
    std::uint32_t bindings = 0;           // the first in List::bindings; one for each resource of the module, in its order
    std::uint32_t constants = 0, constantsSize = 0; // in List::data, as the module's constants lie in memory
    std::uint32_t groups[3] = {1, 1, 1};
    // A resource of the list with the three group counts at this byte, written on the GPU before, or kLbUnbound. groups is the full number then
    // and right by itself, only more work. An executor that has no indirect dispatch refuses the list: it says so and records nothing.
    std::uint32_t indirect = kLbUnbound, indirectOffset = 0;
};

// Dispatches that run several times, one round after the other: round r reads its constants r * constantsStride bytes further. Every round
// reads what the one before wrote. Not nested.
struct Repeat {
    std::uint32_t first = 0, count = 0; // dispatches
    std::uint32_t rounds = 0, constantsStride = 0;
};

// A copy for the CPU, taken when `after` dispatches of the list have run (a Repeat is over by then). An executor may not reorder around it.
struct Readback {
    std::uint32_t after = 0, resource = 0;
    std::uint32_t bytes = 0; // from its start; 0: the whole buffer
    std::uint32_t tag = 0;   // the caller's: which of its read-backs
};

struct List {
    std::uint32_t structSize = sizeof(List);
    std::uint32_t resourceCount = 0, bindingCount = 0, dispatchCount = 0;
    std::uint64_t dataSize = 0;
    const Resource* resources = nullptr;
    const std::uint32_t* bindings = nullptr;
    const Dispatch* dispatches = nullptr;
    const std::uint8_t* data = nullptr;
    // An executor that does not know these refuses a list that has any.
    std::uint32_t repeatCount = 0, readbackCount = 0;
    const Repeat* repeats = nullptr;
    const Readback* readbacks = nullptr;
};

// Where a function takes an external buffer, a resource that the list has already: what an earlier pass of it made.
inline constexpr std::uint32_t kLbInList = 0x80000000u;
constexpr auto inList(std::uint32_t resource) noexcept -> std::uint32_t { return resource == kLbUnbound ? kLbUnbound : resource | kLbInList; }

// Keeps its memory between lists.
struct Builder final {
    std::vector<Resource> resources;
    std::vector<std::uint32_t> bindings;
    std::vector<Dispatch> dispatches;
    std::vector<std::uint8_t> data;
    std::vector<Repeat> repeats;
    std::vector<Readback> readbacks;
    std::uint32_t owner = 0; // of the resources added from now on: a renderer and camera, so that an executor can keep their buffers

    LIBERA_RUNTIME_CORE_API void reset() noexcept;
    LIBERA_RUNTIME_CORE_API auto view() const noexcept -> List;
};

// ---- The sort of a renderer's particles (#168, #226; GpuParticleSort.lsl) ----

inline constexpr std::uint32_t kLbSortPlanWords = 528;

struct SortInput {
    std::uint32_t structSize = sizeof(SortInput);
    std::uint32_t count = 0;        // slots
    std::uint32_t particleBase = 0; // #278: the first in the pool
    std::uint32_t particleLayout = 0; // which rows a particle has (LbGpuLayout.generated.h)
    std::uint32_t outputStride = 0, positionSlot = 0, mode = 0;
    std::uint32_t method = 0, resolution = 0; // ParticleSortMethod, ParticleSortSettings::resolution
    std::uint32_t hasBox = 0;                 // Cells and Buckets need the renderer's Fixed box; without one the sort is exact
    float view[16] = {};                      // camera to effect space, row-major, columns Right, Up, Forward, Position
    double boxCenter[3] = {}, boxExtent[3] = {};
    const std::uint32_t* plan = nullptr;      // tests: kLbSortPlanWords in place of the plan made from the values above
};

// The entries of the table that the sort writes.
LIBERA_RUNTIME_CORE_API auto sortTableSize(std::uint32_t count) noexcept -> std::uint32_t;

// GpuParticleSortPlan as the shader reads it.
LIBERA_RUNTIME_CORE_API void sortPlanWords(const GpuParticleSortPlan& plan, std::uint32_t (&words)[kLbSortPlanWords]) noexcept;

// Adds the passes. particles and outputs: external buffers. Returns the resource that holds (key, slot) by rank, or kLbUnbound when there is
// nothing to sort (no sort mode, or fewer than two slots): the slots are then drawn as they are.
LIBERA_RUNTIME_CORE_API auto addParticleSort(Builder& builder, const SortInput& input, std::uint32_t particles, std::uint32_t outputs) -> std::uint32_t;

// Group counts that the GPU wrote before (Dispatch::indirect): an external buffer and the byte. Without one the groups cover every instance.
struct IndirectGroups { std::uint32_t buffer = kLbUnbound, offset = 0; };

// ---- The material parameters of every instance of a draw (#300, #375; GpuInstanceParameters.lsl) ----

// Adds the pass. outputs and order: external buffers; order kLbUnbound: the draw is not sorted. Returns the resource with the draw's blocks, float4 each, for every instance, or kLbUnbound
// when the draw passes no parameters (draw::materialParameterConstants).
LIBERA_RUNTIME_CORE_API auto addInstanceParameters(Builder& builder, const draw::MaterialParameterPass& pass, std::uint32_t outputs, std::uint32_t order,
    const IndirectGroups& indirect = {}) -> std::uint32_t;

// ---- The Render Graph of a renderer, for one camera (GpuRenderGraph.lsl, GpuRenderGraphBatch.lsl) ----

struct RenderGraphInput {
    std::uint32_t structSize = sizeof(RenderGraphInput);
    std::uint32_t count = 0;                  // particles
    std::uint32_t particleBase = 0, particleLayout = 0; // as in SortInput
    std::uint32_t outputStride = 0, positionSlot = 0;
    std::uint32_t qualityTier = 0;            // tier + 1; 0: not given
    std::uint32_t registers = 0;              // of the program, for a particle; 0: read from the packet
    std::uint64_t packetSize = 0;
    const std::uint8_t* packet = nullptr;     // the program, which the buffer "program" holds too
    float time = 0, sizeScale = 1, finishTime = 0, finishProgress = 0;
    float clock[5] = {};                      // #562: ScopeClock::shared
    float view[16] = {}, draw[16] = {};       // row-major; view as in SortInput
    float projection[4] = {};
};

// The external buffers, by index.
struct RenderGraphBuffers {
    std::uint32_t particles = 0, program = 0;
    std::uint32_t segments = kLbUnbound, segmentOf = kLbUnbound; // #265: both, for a batch of several effects' draws
};

// Adds the pass. Returns the resource with outputStride floats for each particle, or kLbUnbound when the program is not one, there are no
// particles or the registers need more than one effect may hold (LbEffectMemory.h). A GPU system counted them at its start; for CPU particles,
// whose buffers grow as they play, the engine asks renderGraphBytes first and says effectMemoryRefusal.
LIBERA_RUNTIME_CORE_API auto renderGraphBytes(const RenderGraphInput& input) noexcept -> std::uint64_t; // the registers; 0: not a program
LIBERA_RUNTIME_CORE_API auto addRenderGraph(Builder& builder, const RenderGraphInput& input, const RenderGraphBuffers& buffers) -> std::uint32_t;

// ---- The instances of a sprite or model renderer (GpuSpriteInstances.lsl, GpuModelInstances.lsl) ----

struct InstancesInput {
    std::uint32_t structSize = sizeof(InstancesInput);
    std::uint32_t count = 0;                  // particles
    std::uint32_t particleBase = 0, particleLayout = 0; // as in SortInput
    std::uint32_t outputStride = 0;
    std::uint32_t sorted = 0;                 // 1: the order buffer names the slots
    // Places in the output row; negative: the renderer does not have it.
    std::int32_t position = -1, right = -1, up = -1, color = -1;
    std::int32_t size = -1;                   // sprites
    std::int32_t zAxis = -1, scale = -1;      // models
    std::uint32_t parts = 1, cpuSprite = 0, frameBlend = 0, animation = 0; // sprites
    float rows[6][4] = {};                    // effect to host, and for models its inverse
};

// The external buffers, by index.
struct InstanceBuffers {
    std::uint32_t particles = 0, outputs = 0;
    std::uint32_t order = 0;                  // kLbUnbound: not sorted
    std::uint32_t instances = 0;
    std::uint32_t timeline = kLbUnbound;      // sprites; none: one row of zeros
};

struct SpriteResources { std::uint32_t channels = kLbUnbound, drawnSlots = kLbUnbound; }; // four float4 and one uint for each instance

LIBERA_RUNTIME_CORE_API auto addSpriteInstances(Builder& builder, const InstancesInput& input, const InstanceBuffers& buffers,
    const IndirectGroups& indirect = {}) -> SpriteResources;
LIBERA_RUNTIME_CORE_API void addModelInstances(Builder& builder, const InstancesInput& input, const InstanceBuffers& buffers,
    const IndirectGroups& indirect = {});

// ---- The models that mirror their mesh (#631; GpuMirroredModels.lsl) ----
// An engine draws the instances of a draw with one front side. Only the GPU knows which models are mirrored: until the first one is seen the list
// looks for it now and then, and the engine reads the answer back. From then on they are moved to a second draw with the other front side.

struct MirroredModelsInput {
    std::uint32_t structSize = sizeof(MirroredModelsInput);
    std::uint32_t instances = 0;
    std::uint32_t split = 0;                  // 1: move them; 0: look whether there are any
    float firstRow = 1;                       // -1: the second draw stands in a space that is mirrored along its x axis
    std::uint32_t turn = 0;                   // looking: counts the lists of this draw from 0 on; most of them do not look
};
inline constexpr std::uint32_t kLbMirrorLookTurns = 8; // after the first ones, one list of so many looks

// After everything that reads the instances of both draws. instances and mirrored: external buffers, four float4 each; mirrored only with split,
// zeros at first. Returns one word, 1 when a model is mirrored, or kLbUnbound when this list does not look.
LIBERA_RUNTIME_CORE_API auto addMirroredModels(Builder& builder, const MirroredModelsInput& input, std::uint32_t instances, std::uint32_t mirrored,
    const IndirectGroups& indirect = {}) -> std::uint32_t;

// ---- Where the models of a draw were in the frame before (#573; GpuModelPlaces.lsl, docs/design/model-velocity.md) ----
// For the engine's motion vectors. Asked for only while a view wants them, and never for a draw whose materials all blend: then there is
// no step, and the engine keeps none of these buffers. The rule is that of LbDrawnPlaces.h.

inline constexpr std::uint32_t kLbPlaceEntryBytes = 64;    // of an entry of a table
inline constexpr std::uint32_t kLbInstancePlaceBytes = 48; // of an instance in places: the three rows of a matrix

struct ModelPlacesInput {
    std::uint32_t structSize = sizeof(ModelPlacesInput);
    std::uint32_t count = 0;                  // instances, one for each particle
    std::uint32_t particleBase = 0, particleLayout = 0; // as in SortInput
    std::uint32_t entries = 0;                // in each of the two tables: the slots of the system, or the rows of addPlaceEntries
    std::uint32_t discontinuity = 0;          // 1: the game said that the draw did not move here but was put here: no movement in this frame
    std::uint64_t frame = 0;                  // of the engine: one more for each
    double origin[3] = {};                    // that the instances are relative to, in the units of the host
};

// The external buffers, by index. The two tables are of the same size, and the draw keeps them. After new ones its state is {} again.
struct ModelPlacesBuffers {
    std::uint32_t particles = 0, instances = 0;
    std::uint32_t order = kLbUnbound;         // as in InstanceBuffers
    std::uint32_t placeEntries = kLbUnbound;  // CPU particles: liberafx::PlaceEntry for each; GPU particles: none
    std::uint32_t tables[2] = {};
    std::uint32_t places = 0;                 // written: kLbInstancePlaceBytes for each instance, relative to origin
};

// Of one draw and its two tables. Zero at first.
struct ModelPlacesState {
    std::uint64_t frame = 0;
    std::uint32_t started = 0, follows = 0, table = 0, reserved = 0;
    double origin[2][3] = {};
};

// Adds the pass, after addModelInstances.
LIBERA_RUNTIME_CORE_API void addModelPlaces(Builder& builder, const ModelPlacesInput& input, const ModelPlacesBuffers& buffers,
    ModelPlacesState& state, const IndirectGroups& indirect = {});

// ---- Only the live instances of a draw (#295; GpuLiveInstances.lsl) ----
// For an engine that draws one instance for each slot otherwise and can take the number of instances from a buffer. The counts are the
// caller's, kept from frame to frame and zeros at first: the instance passes also cover the rows of the last time, so that a row past the
// live ones is always zero.

inline constexpr std::uint32_t kLbLiveCountWords = 8;
// Bytes in the counts: group counts for the instances (64 threads) and for four texels of each (64 threads), then the number of instances.
inline constexpr std::uint32_t kLbLiveInstanceGroups = 0, kLbLiveChannelGroups = 12, kLbLiveInstances = 28;

struct LiveInstancesInput {
    std::uint32_t structSize = sizeof(LiveInstancesInput);
    std::uint32_t capacity = 0, particleBase = 0, particleLayout = 0; // as in SortInput
    std::uint32_t parts = 1;                      // instances for each particle
    std::uint32_t sorted = 0;                     // 1: the order is that of a sort, which has the live slots first already
};
// The external buffers, by index. order: (0, slot) by rank, written when the draw is not sorted.
struct LiveInstancesBuffers { std::uint32_t particles = 0, order = 0, counts = 0; };

// Adds the passes. IndirectGroups{counts, kLbLiveInstanceGroups} is then for the instances and the material parameters.
LIBERA_RUNTIME_CORE_API void addLiveInstances(Builder& builder, const LiveInstancesInput& input, const LiveInstancesBuffers& buffers);

// ---- GPU Point Set sources (#140; GpuPointSetParticles.lsl, GpuPointSetTopology.lsl, GpuPointSetInstall.lsl) ----
// The region and the scratch of a source are the caller's and live as long as it: gpu_point_set::regionWords, scratchWords.

struct PointSetParticlesInput {
    std::uint32_t structSize = sizeof(PointSetParticlesInput);
    std::uint32_t slots = 0;                  // of the particles, or of the copies of an events buffer
    std::uint32_t points = 0, events = 0;     // of the publish
    std::uint32_t particleLayout = 0;         // as in SortInput; of the copies of events it is not read, they have every row
};
struct PointSetTopologyInput {
    std::uint32_t structSize = sizeof(PointSetTopologyInput);
    std::uint32_t slots = 0;                  // the points that the topology's buffers hold
    std::uint32_t points = 0, primitives = 0; // of the publish
};

// The external buffers, by index.
struct PointSetParticlesBuffers { std::uint32_t particles = 0, region = 0, scratch = 0; };
struct PointSetTopologyBuffers { std::uint32_t points = 0, segments = 0, counters = 0, region = 0, scratch = 0; };

LIBERA_RUNTIME_CORE_API void addPointSetParticles(Builder& builder, const PointSetParticlesInput& input, const PointSetParticlesBuffers& buffers);
LIBERA_RUNTIME_CORE_API void addPointSetTopology(Builder& builder, const PointSetTopologyInput& input, const PointSetTopologyBuffers& buffers);
// Copies a source's region into the World Field data of a reader. set: its index in the scope's table.
LIBERA_RUNTIME_CORE_API void addPointSetInstall(Builder& builder, std::uint32_t set, std::uint32_t regionWords, std::uint32_t region,
    std::uint32_t worldFields);

// ---- The box that a draw really covers (GpuDrawBox.lsl, GpuStripBox.lsl; host::decodeDrawnBox reads it) ----

struct DrawBoxInput {
    std::uint32_t structSize = sizeof(DrawBoxInput);
    std::uint32_t instances = 0;
    float meshCentre[3] = {}, meshExtent[3] = {}; // of the drawn shape, in the space of the instance rows
    float toBox[3][4] = {};                       // rows: from the instances' space to the box's
};
struct StripBoxInput {
    std::uint32_t structSize = sizeof(StripBoxInput);
    std::uint32_t segments = 0;                   // that the topology's buffers hold
    float halfWidth = 0;                          // of a strip of width 1, in the box's space
    float toBox[3][4] = {};                       // rows: from the points' space to the box's
};
// The external buffers, by index.
struct StripBoxBuffers { std::uint32_t points = 0, segments = 0, counters = 0; };

// Return the resource with host::kLbDrawnBoxWords words to read back, or kLbUnbound when there is nothing to measure. instances: an external buffer.
LIBERA_RUNTIME_CORE_API auto addDrawBox(Builder& builder, const DrawBoxInput& input, std::uint32_t instances,
    const IndirectGroups& indirect = {}) -> std::uint32_t;
LIBERA_RUNTIME_CORE_API auto addStripBox(Builder& builder, const StripBoxInput& input, const StripBoxBuffers& buffers) -> std::uint32_t;

// ---- The constraint solver of a system's particles (#108, #193, #469; GpuConstraint.lsl) ----
// In a step, between the interpreter's passes: Spawn, Begin, the links of the first Constraint, Update, the first Constraint, then for each
// further one its links and the Constraint. The topologies of a Constraint are built before its links.

struct ConstraintSettings { // of one Constraint, from the package
    std::uint32_t structSize = sizeof(ConstraintSettings);
    std::uint32_t iterations = 0, substeps = 0;
    std::uint32_t idOffset = 0, prevOffset = 0, restOffset = 0, invMassOffset = 0, linkOffset = 0; // words of the particle
    std::uint32_t restScaleOffset = kLbUnbound, tensionOffset = kLbUnbound;
    std::uint32_t shapeCount = 0;
    float compliance = 0, bendCompliance = 0, damping = 0, breakStretch = 0, collideRadius = 0, collideFriction = 0, tetherLength = 1;
};
struct ConstraintStep {
    std::uint32_t structSize = sizeof(ConstraintStep);
    std::uint32_t capacity = 0;                    // 0: nothing runs
    std::uint32_t particleLayout = 0;              // as in SortInput
    std::uint32_t spawnTotal = 0, spawnCount = 0;  // constraintSpawnTotal after this step's spawns, and how many they are
    std::uint32_t constraint = 0;                  // its place among those of the system
    std::uint32_t breakEvents = 0;                 // the first broken link copy in events; 0: nobody reads them
    float deltaTime = 0;
};
// The external buffers, by index. positions: 5 float4 a particle, for this step only. links: constraintLinkWords, kept, zeros at first.
// noPoints (one float4) and noWords (two words) are zeros, for the kernels that read no topology.
struct ConstraintBuffers {
    std::uint32_t particles = 0, positions = 0, links = 0, noPoints = 0, noWords = 0, events = 0;
    std::uint32_t shapes = kLbUnbound;
};
// A built topology whose segments are links of the Constraint.
struct ConstraintGather {
    std::uint32_t points = 0, segments = 0, counters = 0; // external buffers
    std::uint32_t segmentCapacity = 0, pointCapacity = 0;
    std::uint32_t kind = 0;                               // 0: Stretch links, 1: Bend links, 2: Tethers
};

// Of Constraint `constraint` of the program, which has it; and the break events for a step of `capacity` particles (ConstraintStep::breakEvents):
// a program that publishes no links has 0.
LIBERA_RUNTIME_CORE_API auto constraintSettings(const gpu_payload::Constraints& from) noexcept -> ConstraintSettings;
LIBERA_RUNTIME_CORE_API auto constraintBreakEvents(const gpu_payload::Program& program, std::uint32_t capacity) noexcept -> std::uint32_t;

inline constexpr auto constraintLinkWords(std::uint32_t capacity) noexcept -> std::uint32_t { return 4 + 9 * capacity; }

// The absolute spawn count of the system after a step's spawns. The ring cursor equals it modulo capacity; when something else moved the
// cursor, the count is aligned to it again.
LIBERA_RUNTIME_CORE_API auto constraintSpawnTotal(std::uint32_t previousTotal, std::uint32_t spawnStart, std::uint32_t spawnCount,
    std::uint32_t capacity) noexcept -> std::uint32_t;

LIBERA_RUNTIME_CORE_API void addConstraintBegin(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step,
    const ConstraintBuffers& buffers);
LIBERA_RUNTIME_CORE_API void addConstraintLinks(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step,
    const ConstraintBuffers& buffers, const ConstraintGather* gathers, std::uint32_t gatherCount);
LIBERA_RUNTIME_CORE_API void addConstraintSolve(Builder& builder, const ConstraintSettings& settings, const ConstraintStep& step,
    const ConstraintBuffers& buffers);

// ---- GPU particles as sources of Fields (GpuFieldReduce.lsl, GpuFieldGather.lsl) ----

struct FieldReduceInput {
    std::uint32_t structSize = sizeof(FieldReduceInput);
    std::uint32_t capacity = 0; // particles; 0: nothing runs
    std::uint32_t slots = 0;    // of the table
    float cell = 0;             // metres
    std::uint32_t particleLayout = 0; // as in SortInput
};
struct FieldGatherInput {
    std::uint32_t structSize = sizeof(FieldGatherInput);
    std::uint32_t particles = 0; // 0: nothing runs
    std::uint32_t words = 0;     // of the grid
    std::uint32_t channel = 0, customOffset = 0, customWidth = 0, particleLayout = 0; // particleLayout: as in SortInput
    std::uint32_t dims[3] = {};
    float cell = 0;              // metres
    float gridRows[3][4] = {};   // world to grid
};

// World Field: the particles' coarse cells in a table that is all zero before.
LIBERA_RUNTIME_CORE_API void addFieldReduce(Builder& builder, const FieldReduceInput& input, std::uint32_t particles, std::uint32_t cells);
// Particle Field: returns the grid, a new buffer.
LIBERA_RUNTIME_CORE_API auto addFieldGather(Builder& builder, const FieldGatherInput& input, std::uint32_t particles) -> std::uint32_t;

// ---- The strips between particles (#82, #277, #409; GpuTopology.lsl, GpuTopologyCustom.lsl, GpuTopologyInterpolate.lsl) ----

inline constexpr std::uint32_t kLbTopologyInputs = 32;

// All: a step of an effect without a fixed step. With one, Step after each step (which particles join) and Frame once per drawn frame
// (points and arguments, from the drawn particles).
enum class TopologyStage : std::uint32_t { All = 0, Step = 1, Frame = 2 };

struct CustomTopologyInput { // rule 7
    const std::uint8_t* packet = nullptr; // the rule graph's program
    std::uint32_t packetSize = 0, outputStride = 0, linkTo = 0, width = 0, color = 0, wrap = 0;
    std::uint32_t inputCount = 0;         // at most kLbTopologyInputs of them count
    const float* inputs = nullptr;        // four each
    // External: a buffer that holds the packet; without one the list brings it. registers: of the program, for a particle; 0: read from the packet.
    std::uint32_t program = kLbUnbound, registers = 0;
};
// The settings of gpu::TopologyDraw with the values of this step.
struct TopologyInput {
    std::uint32_t structSize = sizeof(TopologyInput);
    TopologyStage stage = TopologyStage::All;
    std::uint32_t capacity = 0;      // particles; 0: nothing runs
    std::uint32_t particleLayout = 0; // as in SortInput
    std::uint32_t builtCapacity = 0; // gpu::TopologyDraw::builtCapacity
    std::uint32_t reset = 0;         // 1: History and Meta are new
    std::uint32_t joinGroup = 0;     // gpu::TopologyDraw::joinGroup
    std::uint32_t rule = 0, metric = 0, falloff = 0, aggregate = 0, passes = 0, includeSelf = 0, links = 0;
    std::uint32_t trailPoints = 0, maxNeighbors = 0, subdivisions = 1, curve = 0, crossRibbon = 0, loop = 0, valueRows = 0, uvMode = 0;
    float time = 0, maxAge = 0, minDistance = 0, maxSegment = 0, maxLength = 0, tailWidth = 0, tailAlpha = 0, width = 0;
    float radius = 0, maxDistance = 0, blendWeight = 0, filterLength = 0;
    float uv[4] = {}, tint[4] = {}, center[3] = {};
    float pointRows[3][4] = {};      // simulation space to effect world (#92)
    // #225: gpu::TopologyDraw::pointValues, the lanes of the value rows behind the first.
    const std::uint32_t* pointValues = nullptr;
    std::uint32_t pointValueCount = 0;
    CustomTopologyInput custom;
};
// How many elements the buffers have; 0: the topology has no such buffer. Points and history: float4. Meta: uint4. The rest: words.
struct TopologySizes {
    std::uint32_t history = 0, meta = 0, points = 0, segments = 0, counters = 0;
    std::uint32_t drawnPoints = 0, drawnSegments = 0, drawnCounters = 0, starts = 0; // subdivisions > 1: what is drawn, made of the ones above
    std::uint32_t ranks = 0, outputs = 0;                                            // rule 7: zeros before a step, kept for its frames
};
// External buffers. Before a step the counters are all zero; before a frame only the first two.
struct TopologyBuffers {
    std::uint32_t particles = 0, drawn = 0; // drawn: the particles that the points show
    std::uint32_t pointRows = 0;            // the three rows, the surface's row (#479) and the surface
    std::uint32_t history = 0, meta = 0, points = 0, segments = 0, counters = 0;
    std::uint32_t drawnPoints = kLbUnbound, drawnSegments = kLbUnbound, drawnCounters = kLbUnbound, starts = kLbUnbound;
    std::uint32_t ranks = kLbUnbound, outputs = kLbUnbound;
};

// Everything of the description, for `capacity` particles. What a step adds: stage, particleLayout, reset, time, pointRows, custom.program, and width
// and tint when the ribbon reads them in every frame (TopologyDraw::look). It points into the description.
LIBERA_RUNTIME_CORE_API auto topologyInput(const gpu_payload::TopologyDraw& from, std::uint32_t capacity) noexcept -> TopologyInput;
LIBERA_RUNTIME_CORE_API auto topologySizes(const TopologyInput& input) noexcept -> TopologySizes;
// #634: the words of what Count hands to Build (GpuStripPlaces.lsl), for so many slots. They start as zeros.
constexpr auto stripPlaceWords(std::uint32_t capacity) noexcept -> std::uint32_t
{
    auto words = capacity > 1 ? capacity : 1u;
    for (auto entries = capacity; entries > 16;)
    {
        entries = (entries + 15) / 16;
        words += 2 * entries;
    }
    return words;
}
// #650: Shortest Path on GPU particles follows a way for at most so many links; what is further away is not joined. A pass is a link,
// and the passes after the last change do nothing. TopologyInput::passes is for Neighbor Propagation alone.
inline constexpr std::uint32_t kLbMostPathLinks = 128;
constexpr auto shortestPathPasses(std::uint32_t capacity) noexcept -> std::uint32_t
{
    return capacity <= 2 ? 1 : capacity <= kLbMostPathLinks ? capacity - 1 : kLbMostPathLinks;
}
// The registers a particle that the rule graph needs; 0: no rule graph, or one that needs too much memory and does not run.
LIBERA_RUNTIME_CORE_API auto customTopologyRegisters(const TopologyInput& input) noexcept -> std::uint32_t;
// The draw arguments are then in words 4 to 7 of the counters that are drawn.
LIBERA_RUNTIME_CORE_API void addTopology(Builder& builder, const TopologyInput& input, const TopologyBuffers& buffers);
// The same kernels for a CPU ribbon (#88), as its frame lists them.
LIBERA_RUNTIME_CORE_API void addTopologyFrame(Builder& builder, const LiberaTopologyComputeFrame& frame, const TopologyBuffers& buffers);

// ---- A ribbon for one camera (#128, #181; GpuTopologyRender.lsl, GpuTopologySurface.lsl) ----

struct TopologyRenderInput {
    std::uint32_t structSize = sizeof(TopologyRenderInput);
    std::uint32_t pointCapacity = 0, outputStride = 0, qualityTier = 0;
    std::uint32_t curvePieces = 1;        // gpu::TopologyDraw::curvePieces
    std::uint32_t valueRows = 0;          // gpu::TopologyDraw::valueRows, behind the points
    const std::uint8_t* packet = nullptr; // the ribbon's Render Graph
    std::uint32_t packetSize = 0;
    float time = 0, finishTime = 0, finishProgress = 0;
    float clock[5] = {};                  // as in RenderGraphInput
    float view[4][4] = {};                // effect world to camera
    float projection[4] = {};
    std::uint32_t program = kLbUnbound, registers = 0; // as in CustomTopologyInput
};
// Whether the ribbon has a Render Graph that can run.
LIBERA_RUNTIME_CORE_API auto topologyRenders(const TopologyRenderInput& input) noexcept -> bool;
// Evaluates it in place. points: an external copy of the built points (3 float4 each) and their value rows, so that every camera starts from the same ones.
LIBERA_RUNTIME_CORE_API void addTopologyRender(Builder& builder, const TopologyRenderInput& input, std::uint32_t points, std::uint32_t counters);

struct TopologySurfaceInput {
    std::uint32_t structSize = sizeof(TopologySurfaceInput);
    std::uint32_t facing = 0, crossRibbon = 0, curvePieces = 1, segmentCapacity = 0;
    std::uint32_t maxVertices = 0;   // a multiple of 6; 0: nothing runs
    float widthToHost = 0;
    float simToHost[4][4] = {};      // for column vectors
    float camera[4] = {}, up[3] = {}; // camera: w 1 its place, w 0 the direction to it (#124)
};
struct SurfaceResources { std::uint32_t vertices = kLbUnbound, drawArgs = kLbUnbound; }; // 64 bytes a vertex; four words
LIBERA_RUNTIME_CORE_API auto addTopologySurface(Builder& builder, const TopologySurfaceInput& input, std::uint32_t points, std::uint32_t segments,
    std::uint32_t counters) -> SurfaceResources;

// ---- The fused surface of particles (GpuMetaball.lsl) ----

struct MetaballInput {
    std::uint32_t structSize = sizeof(MetaballInput);
    std::uint32_t count = 0;                    // particles; 0: nothing runs
    std::uint32_t particleBase = 0, particleLayout = 0; // as in SortInput
    std::uint32_t outputStride = 0, positionSlot = 0, rightSlot = 0, upSlot = 0, colorSlot = 0; // of the Render Graph's outputs
    std::uint32_t shapeSlot = 0;                // where the fourteen floats of a shape start in the row (RenderProgram::slots[4]); 0: all are balls
    std::uint32_t maxGridResolution = 0;        // taken as 8 to 96
    std::uint32_t maxVertices = 0;
    float isoLevel = 0, voxelSize = 0;
    float rows[3][4] = {};                      // effect to host
};
struct MetaballBuffers { std::uint32_t particles = 0, outputs = 0, triangleTable = 0; }; // external; metaball::TriTable
LIBERA_RUNTIME_CORE_API auto addMetaballs(Builder& builder, const MetaballInput& input, const MetaballBuffers& buffers) -> SurfaceResources;

// ---- Particles between two steps (#250; GpuParticleBlend.lsl) ----

struct ParticleBlendInput {
    std::uint32_t structSize = sizeof(ParticleBlendInput);
    std::uint32_t capacity = 0, particleBase = 0; // #278: the system's first particle in its pool
    std::uint32_t particleLayout = 0;             // as in SortInput, of all three buffers
    float alpha = 0;                              // FixedStepInfo::alpha; 1 or more: drawn is a copy of particles, word for word, and previous is not read
};
// particles: after the last step; previous: before it, from its own particle 0 as drawn. All external.
LIBERA_RUNTIME_CORE_API void addParticleBlend(Builder& builder, const ParticleBlendInput& input, std::uint32_t particles, std::uint32_t previous,
    std::uint32_t drawn);

// ---- How far instances reach out of the box of their positions (GpuInstanceReach.lsl) ----

struct ReachInput {
    std::uint32_t structSize = sizeof(ReachInput);
    std::uint32_t instances = 0;                             // 0: nothing runs
    std::uint32_t particles = 0, outputStride = 0, offsetSlot = 0; // of the outputs, for World Offset (#375)
    float unitsPerMetre = 1;
    float boxMin[3] = {}, boxMax[3] = {};                    // of the positions, in the instances' space
    float meshCentre[3] = {}, meshExtent[3] = {};
};
// instances: external, 4 float4 each. outputs: external, or kLbUnbound for a draw without World Offset. Gives the two words to read back.
LIBERA_RUNTIME_CORE_API auto addReach(Builder& builder, const ReachInput& input, std::uint32_t instances, std::uint32_t outputs) -> std::uint32_t;
// Of the words read back: the reach in host units, or -1 when no instance was drawn.
LIBERA_RUNTIME_CORE_API auto reachOf(const std::uint32_t words[2]) noexcept -> double;

// ---- The particles of GPU Light Renderers as the fake lights of one camera (#150; FakeLightRows.lsl) ----

inline constexpr std::uint32_t kLbLightCountWords = 12;                              // of the counts, a buffer that indirect draws take
inline constexpr std::uint32_t kLbLightBallArguments = 16, kLbLightPictureArguments = 32; // bytes: the draw of the balls, and of a whole picture

struct LightRowsCard { // one card in one scope instance
    std::uint32_t outputs = 0;                     // external: the rows of its Render Graph
    std::uint32_t count = 0, outputStride = 0;     // particles; 0: it gives none
    std::uint32_t position = 0, color = 0, brightness = 0, radius = 0; // places in the output row
    float toCamera[3][4] = {};                     // the rows' space to the camera's: x right, y up, z forward, host units
    float unitsPerMetre = 1;                       // host units in a metre of the rows
};
struct LightRowsInput {
    std::uint32_t structSize = sizeof(LightRowsInput);
    std::uint32_t cpuLights = 0, room = 0;         // the lights that the CPU wrote, and how many the buffer holds: draw::fakeLightRoom
    std::uint32_t cardCount = 0;                   // 0: nothing runs
    const LightRowsCard* cards = nullptr;
};
// lights: external, 2 float4 each (FakeLight.shader.json); the particles come behind the CPU's. counts: external, kLbLightCountWords words, which the
// list clears; afterwards it holds the arguments of both draws.
LIBERA_RUNTIME_CORE_API void addLightRows(Builder& builder, const LightRowsInput& input, std::uint32_t lights, std::uint32_t counts);

// ---- The picture of a Procedural Texture (Procedural.lsl, compute profile) ----

// One band of lines. A long bake is several bands (libera_procedural_pixel_bake_lines), a list for each, and the engine submits every list by
// itself, so that none holds the GPU too long.
struct ProceduralBandInput {
    std::uint32_t structSize = sizeof(ProceduralBandInput);
    std::uint32_t stepCount = 0;
    std::int32_t result = 0;                       // a register, or -1 - n for constant row n
    std::uint32_t resolution = 0;                  // of the square picture
    float localTime = 0;
    std::uint32_t firstLine = 0, lines = 0;        // lines may reach past the end of the picture
    std::uint32_t rows = 0, output = 0;            // external: the program, and the texture to write
    const std::uint32_t* textures = nullptr;       // external: LIBERA_PIXEL_MAX_TEXTURES of them; a slot without one has a white texture
};
// The sampler of the textures is linear and repeats: its binding is kLbUnbound. Adds nothing for a band without lines.
LIBERA_RUNTIME_CORE_API void addProceduralBand(Builder& builder, const ProceduralBandInput& input);

// ---- A step of GPU particle systems (GpuParticle.lsl) ----
// The particle and the event buffers have elements of 16 bytes (kLbGpuParticleRowBytes), however many rows a particle keeps.

struct ParticleStepInput {
    std::uint32_t structSize = sizeof(ParticleStepInput);
    std::uint32_t capacity = 0;                   // particles; 0: nothing runs
    std::uint32_t particleBase = 0;               // #278: the first in the pool; of a batch it follows from the slot
    std::uint32_t worldFieldWords = 0, qualityTier = 0; // tier + 1; 0: not given
    std::uint32_t spawnStart = 0, spawnCount = 0; // the host's range of the ring, not wrapped
    std::uint32_t spawnTotal = 0, emitterSeed = 0; // births before this step
    std::uint32_t eventSpawn = 0, takeEvents = 0; // #212: the GPU decides the range; this step takes the events
    std::uint32_t clearEvents = 0;                // the events begin as zeros: the first step after their snapshot was read
    std::uint32_t spawnPerSlot = 0;               // tests: Spawn has one thread a slot, not one a spawn (#309)
    std::uint32_t remembers = 0;                  // #562: a bit for each stage whose packet reads other particles by their ID (packetRemembers)
    float deltaTime = 0, time = 0;
    float emitterPosition[3] = {}, emitterRows[4][4] = {};
    const float* fieldMappings = nullptr;         // gpu_batch::kLbFieldMappingRows rows of four; none: zeros
};
// ParticleStepInput::remembers of the Spawn and the Update packet (LGPK header word 14, bit 1).
inline auto packetRemembers(const std::uint8_t* spawn, const std::uint8_t* update) noexcept -> std::uint32_t
{
    return (spawn[56] >> 1 & 1u) | (update[56] >> 1 & 1u) << 1;
}
// The external buffers and the texture, by index. The sampler of the texture is linear and clamps: its binding is kLbUnbound.
struct ParticleStepBuffers {
    std::uint32_t particles = 0;
    std::uint32_t registers = kLbUnbound;         // a batch may do without: its own buffer then
    std::uint32_t worldFields = 0;
    std::uint32_t spawnProgram = 0, updateProgram = 0;
    std::uint32_t sceneDepth = 0;                 // a texture; a black one when the program does not read Scene Depth
    std::uint32_t events = kLbUnbound, spawnState = kLbUnbound; // none: zeros that nobody reads
    std::uint32_t fieldMappings = kLbUnbound;     // of the Spawn part, for the Update part
};
// Spawn and Update in two lists when something stands between them (addConstraintBegin). The resources of the first list are the external
// buffers of the second, so that nothing is made twice.
enum class ParticleStepPart : std::uint32_t { All = 0, Spawn = 1, Update = 2 };
struct ParticleStepResources { std::uint32_t events = kLbUnbound, spawnState = kLbUnbound, fieldMappings = kLbUnbound; };

LIBERA_RUNTIME_CORE_API auto addParticleStep(Builder& builder, const ParticleStepInput& input, const ParticleStepBuffers& buffers,
    ParticleStepPart part = ParticleStepPart::All) -> ParticleStepResources;

// Zeros in the first `copies` (an even number) of an events buffer, by a kernel: for an engine without a buffer clear.
LIBERA_RUNTIME_CORE_API void addEventsClear(Builder& builder, std::uint32_t events, std::uint32_t copies);

// Systems of one pool and one program in one dispatch for each kernel (#274, #278).
struct ParticleBatchMember {
    std::uint32_t slot = 0;                  // in the chunk
    const ParticleStepInput* step = nullptr; // its time, births, emitter and field mappings; the rest is the batch's
};
struct ParticleBatchInput {
    std::uint32_t structSize = sizeof(ParticleBatchInput);
    std::uint32_t capacity = 0;              // of each slot
    std::uint32_t registerWords = 0;         // of a particle, the most that a member needs
    std::uint32_t spawnPerSlot = 0;          // as in ParticleStepInput
    std::uint32_t memberCount = 0;
    const ParticleBatchMember* members = nullptr; // by slot, each slot once; all of one chunk (LbGpuPool.h)
};
LIBERA_RUNTIME_CORE_API void addParticleBatch(Builder& builder, const ParticleBatchInput& input, const ParticleStepBuffers& buffers);

// What a system in a pool does with its particles, put off until all effects of a frame have reported theirs (foundation-2.md, F4).
enum class PooledKind : std::uint32_t {
    Step = 0,
    Copy = 1, // #250, before the last step of a frame: `drawn` gets the particles as they are then
    Blend = 2 // after it: `drawn` gets the mix of `previous` and the particles by step.alpha
};
struct PooledWork {
    std::uint32_t structSize = sizeof(PooledWork);
    std::uint32_t owner = 0;                          // one for a chunk: it has the buffers that the list makes for it
    std::uint32_t kind = 0;
    std::uint32_t chunk = 0, slot = 0, slots = 0;     // gpu_pool::Place, and the slots of the chunk
    std::uint32_t registerWords = 0;                  // of a particle
    std::uint32_t particleLayout = 0;
    float alpha = 0;                                  // Blend
    std::uint32_t previous = kLbUnbound, drawn = kLbUnbound; // external, each from its own particle 0
    ParticleStepBuffers buffers;                      // Step: all but registers and fieldMappings, which the list makes. Else particles
    std::uint64_t shows = 0;                          // Step: a number of the Scene Depth texture; a batch binds one
    ParticleStepInput step;                           // Copy and Blend read capacity alone; particleBase follows from the slot
};

// All of it as one list: what one system does stays in its order, and the steps that can be one batch are one (gpu_batch::StepOrder).
class PooledSteps final {
public:
    // items: in the order in which they happened.
    LIBERA_RUNTIME_CORE_API void add(Builder& builder, const PooledWork* items, std::uint32_t count);

private:
    struct Chunk { std::uint32_t chunk, registers, made; };
    // They keep their memory.
    gpu_batch::StepOrder order_;
    std::vector<ParticleBatchMember> members_;
    std::vector<Chunk> chunks_;
};

} // namespace liberafx::gpu_work
