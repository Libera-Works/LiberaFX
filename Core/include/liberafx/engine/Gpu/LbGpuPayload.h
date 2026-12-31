#pragma once

// #139 GPU payloads: Core reads one scope's packaged GPU block (LFGE, docs/design/effect-ir.md 4.3) and the scope's render
// configuration once and returns what the engine runs, with every engine-neutral rule applied: LGPK packet validation, resource and Field contracts, renderer bindings
// (Render Graph contracts, Target and Sort Group, bounds), topology draws (Custom Topology and Ribbon Render Graph
// packets), Field sources, Particle Fields, constraints, Fluid 2D / 3D programs, generated draw bindings, Local Field
// ancestors and the per-program bindings of the render configuration (Draw / Emitter Matrix rows, dynamic spawn
// rates, burst triggers, Owner Discontinuity rows). Adapters create buffers, dispatches and draws from a
// ScopePayload; they do not read the block.
//
// Textures, materials and meshes stay identity strings (engine paths or builtin: tokens): the engine resolves them.
// Malformed or out-of-range data is an error that names the place. The C ABI view is
// liberafx/Gpu.h; docs/design/custom-engine-core.md lists the rules.

#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Fields/LbFluid3D.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
#include "liberafx/engine/Fields/LbFluidField.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {
struct SpawnablePackage;
}

namespace liberafx::gpu_payload {

using Id = draw::Id; // compiler big-endian GUID bytes
using MatrixRows = std::array<Id, 4>;

inline constexpr std::uint32_t kLbMaxScopeContainers = 16;     // GPU containers (programs and fluids) per scope
inline constexpr std::uint32_t kLbMaxResources = 4;            // resource slots per program (kLbGpuMaxFlowResources)
inline constexpr std::uint32_t kLbMaxTopologyDraws = 8;        // Ribbon renderers of one program's particles
inline constexpr std::uint32_t kLbMaxParticleFields = 256;
inline constexpr std::uint32_t kLbMaxPointSetPublishes = 8; // #140 Point Sets a program publishes
inline constexpr std::uint32_t kLbNoTopologyDraw = 0xffffffffu;
inline constexpr std::uint32_t kLbMaxGeneratedDrawBindings = 64;
inline constexpr std::uint32_t kLbMaxParentScopes = 128;
inline constexpr std::uint32_t kLbMaxIdentityBytes = 1024;     // texture, material and asset identities
inline constexpr std::uint32_t kLbMaxTagBytes = 256;
inline constexpr std::uint32_t kLbFieldSourceSlots = 1024;     // World Field readback hash slots
inline constexpr std::uint32_t kLbMaxCustomTopologyInputs = 32;

enum class Stage : std::uint32_t { Spawn = 0, Update = 1 };

// A simulation kernel: a validated LGPK packet (little-endian, 64-byte blocks) the GpuParticle interpreter runs.
struct Kernel final {
    std::string id;
    std::vector<std::uint8_t> packet;
    std::uint32_t instructions = 0, registers = 0;
    std::uint32_t threadsX = 64, dispatchGroupsX = 0; // dispatchGroupsX = ceil(capacity / 64)
};

enum class ResourceKind : std::uint32_t { Texture2D = 0, SceneDepth = 1 };
// The fluid output a generated resource or draw binding reads.
enum class GeneratedOutput : std::uint32_t { None = 0, Dye = 1, Color = 2, Field = 3 };
struct Resource final {
    std::string id;
    ResourceKind kind = ResourceKind::Texture2D;
    std::uint32_t slot = 0; // its register: the index in Program::resources
    // The engine texture identity from resourceAssetPaths ("builtin:sceneDepth" for SceneDepth); empty when generated.
    std::string path;
    // A generated resource: the fluid producer whose output the engine binds.
    std::optional<Id> producer;
    GeneratedOutput output = GeneratedOutput::None;
    std::uint32_t stages = 0; // bit 0 Spawn, bit 1 Update: the kernels whose instructions read this slot
};

// One entry of metadata.constraints (#108, #193, #469): a Constraint of the system, in the order they run. Offsets are words of the particle
// (restScaleOffset and tensionOffset are kLbNoConstraintOffset when the program has no RestScale or Tension). Its links
// come from the program's link topology draws (TopologyDraw::links, constraint). linkOffset and restOffset are its own words, the others
// belong to the particle and are the same for all.
inline constexpr std::uint32_t kLbNoConstraintOffset = 0xffffffffu;
struct Constraints final {
    std::uint32_t iterations = 8, substeps = 1;
    float compliance = 0, bendCompliance = 0.001f, damping = 0.01f, breakStretch = 0;
    // For all shapes: the metres a particle keeps from a surface, and the share of its sliding a substep takes.
    float collideRadius = 0, collideFriction = 0;
    // Constraint Shapes, eight floats each, as GpuConstraint.lsl reads them: center and kind (0 Plane, 1 Sphere, 2 Box;
    // + 4 inside), then the size and 0.
    std::uint32_t shapeCount = 0;
    std::array<float, 64> shapes{};
    std::uint32_t idOffset = 0, prevOffset = 0, linkOffset = 0, restOffset = 0, invMassOffset = 0;
    std::uint32_t restScaleOffset = kLbNoConstraintOffset, tensionOffset = kLbNoConstraintOffset;
    std::uint32_t scratchFloat4PerParticle = 5, linkWordsPerParticle = 9;
};

// A Render-stage LGPK packet (stage 2) with its output row. slots are the offsets of the outputs the consumer needs,
// in this order (-1 past them):
//   Sprite:   position 3, right 3, up 3, size 2, color 4
//   Model:    position 3, xAxis 3, yAxis 3, zAxis 3, scale 3, color 4
//   Metaball: position 3, radius 1, weight 1, color 4
//   Decal:    position 3, xAxis 3, yAxis 3, zAxis 3, size 3, color 4 (#175, read back for engine decals)
//   Light:    position 3, color 4, brightness 1, radius 1 (#150: drawn as fake lights, or read back for engine lights)
//   Ribbon:   position 3 at 0, size 2 at 3, color 4 at 5, normal 3 at 9 (stride 12); with widthDirection 3 at 12 (#494) stride 15
struct RenderProgram final {
    std::vector<std::uint8_t> packet;
    std::uint32_t stride = 0, instructions = 0, registers = 0;
    std::uint32_t reads = 0; // bit s: the packet reads the fixed attribute of slot s (Editor/Assets/Gpu/Layout.json)
    std::uint32_t particleLayout = 0; // the rows of the particle that its attribute slots belong to; 0 for a ribbon
    std::array<std::int32_t, 6> slots{-1, -1, -1, -1, -1, -1};
};

enum class RendererKind : std::uint32_t { Sprite = 0, Model = 1, Metaball = 2, Decal = 3, Light = 4 };

// A renderer binding (rendererBindings): one per RenderSprite flow step, in flow order.
struct Renderer final {
    std::string flowId;
    bool leftOut = false; // #391: off at the Feature Level: a sprite without a texture that no tier draws
    RendererKind kind = RendererKind::Sprite;
    // "builtin:default-sprite-alpha", "builtin:default-metaball", "builtin:default-decal",
    // "builtin:procedural-material", "builtin:engine-material" (with materials); a model's own text is kept as is.
    std::string material;
    std::optional<Id> proceduralMaterial, proceduralTexture;
    std::vector<draw::MaterialSlot> materials; // Engine Material slots
    std::vector<draw::Texture> textures;
    std::vector<draw::Input> inputs;
    double sizeScale = 1; // optional in the JSON (default 1), (0, 10000]
    bool frameBlend = false;
    // #168 Sprite / Model: the order the GPU draws its particle slots in (liberafx/engine/Particles/LbParticleSort.h).
    ParticleSortMode sortMode = ParticleSortMode::None;
    // #226 how: Exact, or Cells / Buckets over the Fixed bounds box (resolution: cells per axis or buckets).
    ParticleSortMethod sortMethod = ParticleSortMethod::Exact;
    std::uint32_t sortResolution = 0;
    // #285 why the renderer depends on the camera (draw::ViewDependence bits); 0 = evaluated once and shared.
    std::uint32_t viewDependent = 0;
    std::optional<draw::SpriteAnimation> spriteAnimation; // checked with ParticleSpriteAnimation (GPU precision too)
    RenderProgram renderGraph;
    draw::Metaball metaball;          // Metaball
    // #175 Decal: Max angle. The engine reads the Render Graph rows back (2-3 frames late) and places one engine decal
    // per live particle, as for the CPU Decal Renderer (docs/site/decal-renderer.md).
    draw::Decal decal;
    draw::LightSettings light; // #150 Light: fake lights from the rows on the GPU, engine lights from the rows read back
    draw::MaterialParameters materialParameters; // #300 Sprite, Model
    draw::SoftParticles soft; // #219 Sprite with a built-in default material: soft particles and camera fade
    std::optional<draw::Model> model; // Model: the model with its Material pin already applied by the compiler
    // #181 Model: a Procedural Model of the scope on the Model pin (then model has no asset path, and the material is
    // "builtin:procedural-material" with proceduralMaterial, or white).
    std::optional<Id> proceduralModel;
    draw::Target target;              // Global Order resolved from the scope's Sort Groups
    std::optional<draw::Bounds> bounds; // absent: the engine's own bounds
};

enum class TopologyRule : std::uint32_t {
    Chain = 0, Trail = 1, Radial = 2, Spatial = 3, ShortestPath = 4, Propagation = 5, Sequential = 6, Custom = 7,
    SurfaceEdges = 9 // as on the CPU (LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES)
};

// A Custom Topology rule graph: a Render-stage packet run once per particle, its output row (Link To, Width, Color
// offsets) and its inputs (kind, pick, parameter, 0).
struct CustomTopology final {
    std::vector<std::uint8_t> packet;
    std::uint32_t stride = 0, linkTo = 0, width = 0, color = 0, instructions = 0, registers = 0;
    bool wrap = false;
    std::vector<std::array<float, 4>> inputs;
};

// A Ribbon renderer of the program's particles, built on the GPU.
// #181: at most 65,536 quads (393,216 vertices) of a GPU ribbon drawn as a surface with a material.
inline constexpr std::uint32_t kLbRibbonSurfaceMaxVertices = 6u * 65536u;
// #409: the most points Interpolate makes for one GPU ribbon (about 55 MB), before a Loop's seams.
inline constexpr std::uint32_t kLbMaxInterpolatedPoints = 1024u * 1024u;

struct TopologyDraw final {
    Id nodeId{};
    TopologyRule rule = TopologyRule::Chain;
    std::uint32_t trailPoints = 0;
    // #409 Interpolate: the pieces of every link (1: no added points) and the curve they lie on (LIBERA_RIBBON_CURVE_*).
    std::uint32_t subdivisions = 1, curve = 0;
    float radius = 0, maxDistance = 0, blendWeight = 0, filterLength = 0;
    std::uint32_t maxNeighbors = 0, metric = 0, falloff = 0, aggregate = 0, passes = 0;
    bool includeSelf = false;
    float maxAge = 0, maxSegment = 0, tailWidth = 0, tailAlpha = 0, minDistance = 0, width = 1, sizeScale = 1;
    float maxLength = 0;      // #149 Trail: the tail is cut to this length (0 off); the kernels' Center.w
    std::int32_t surfaceSet = -1; // #479 Surface Edges: the Point Set of the scope whose edges join the particles
    // Of a ribbon without a material: 0 follows the camera's exposure, 1 looks the same at every exposure (docs/design/fluid-3d.md §5.3).
    float exposureCompensation = 0;
    std::uint32_t uvMode = 0; // LIBERA_RIBBON_UV_*
    std::array<float, 4> uv{};
    std::array<float, 3> center{}, up{};
    std::array<float, 4> tint{};
    bool cameraFacing = true, crossRibbon = false;
    // #140: built only to publish GPU Topology Points (a pointSetPublishes entry names it); never drawn.
    bool publishOnly = false;
    // #193: a Constraint Solver's link topology (publish-only, never drawn): 0 none, 1 Stretch links, 2 Bend links.
    std::uint32_t links = 0;
    // #469: of a link topology, the Constraint it feeds, and how many Constraints run before it is built (0: before Update; at most `constraint`).
    std::uint32_t constraint = 0, group = 0;
    // #186 Loop: every strip of three or more points is closed (one more segment, last -> first; GpuTopology's Build
    // marks the strip closed in its points and adds a seam point).
    bool loop = false;
    // #286: drawn by a Direct Draw's card: built with drawMatrix alone (identity when absent), not on top of the system's
    // Draw Matrix (one Draw Matrix per point, the drawer's).
    bool direct = false;
    // #285 why the ribbon depends on the camera (draw::ViewDependence bits); 0 = evaluated once and shared.
    std::uint32_t viewDependent = 0;
    // #181: the Material pin. "builtin:default-ribbon" draws with the fixed strip shader (white, blended as alpha);
    // "builtin:engine-material" (exactly one material) and "builtin:procedural-material" (proceduralMaterial) draw the
    // built strips as a surface with that material.
    std::string material = "builtin:default-ribbon";
    std::optional<Id> proceduralMaterial;
    // #225: the attributes that material and the Render Graph read, a lane each (gpu::kLbGpuPointValue...): the slot, and its
    // scalar type from bit 16. The material's channel 8 + n and the graph's attribute word n are lane n.
    std::vector<std::uint32_t> pointValues;
    // #341: the float4 rows GpuTopology writes behind the points, one set a point: 0 none, 1 the standard values (which
    // libera_procedural_pixel_particle_rows finds in the material), then a row per four lanes of pointValues.
    std::uint32_t valueRows = 0;
    std::vector<draw::MaterialSlot> materials;
    std::vector<draw::Texture> textures;
    std::vector<draw::Input> inputs;
    auto surface() const noexcept -> bool { return material != "builtin:default-ribbon"; }

    // #181: the triangles of a ribbon drawn as a surface (GpuTopologySurface): six vertices per quad (segment, plane)
    // up to kLbRibbonSurfaceMaxVertices; quads past it are not drawn.
    auto surfaceVertices(std::uint32_t capacity) const noexcept -> std::uint32_t
    {
        const auto quads = std::uint64_t{pointCapacity(capacity)} * (crossRibbon ? 2u : 1u);
        return static_cast<std::uint32_t>(quads * 6u < kLbRibbonSurfaceMaxVertices ? quads * 6u : kLbRibbonSurfaceMaxVertices);
    }
    std::optional<CustomTopology> custom;     // rule Custom
    std::optional<RenderProgram> renderGraph; // the Ribbon renderer's own Render Graph; absent = the default graph
    std::optional<MatrixRows> drawMatrix;     // its own Draw Matrix rows, on top of the system's
    std::optional<std::array<Id, 2>> look;    // #562: read these nodes for width (Float) and tint (FloatX4) in every frame
    draw::Target target;
    std::optional<draw::Bounds> bounds;

    // Worst-case points Build makes (the engines' point and segment buffers): a trail's history plus its head, two per radial
    // line, path link or custom link, two per neighbour pair, six per corner of a surface (a closed surface has three edges a
    // corner), one per chain point; at least 2. A Loop (#186) adds a
    // seam point per ring, and a ring has at least three points.
    auto builtCapacity(std::uint32_t capacity) const noexcept -> std::uint32_t
    {
        const auto kind = static_cast<std::uint32_t>(rule);
        auto points = capacity * (kind == 1 ? trailPoints + 1u : kind == 2 || kind == 4 || kind == 7 ? 2u :
            kind == 3 || kind == 5 ? 2u * maxNeighbors : kind == 9 ? 6u : 1u);
        if (loop) points += points / 3u + 1u;
        return points < 2u ? 2u : points;
    }
    // Worst-case points that are drawn and published: with Interpolate (#409) GpuTopologyInterpolate's.
    auto pointCapacity(std::uint32_t capacity) const noexcept -> std::uint32_t { return builtCapacity(capacity) * subdivisions; }
    // The CurvePieces constant of the draw and of the Render Graph: only Catmull-Rom swings (GpuTopologyStrip.lsl).
    auto curvePieces() const noexcept -> std::uint32_t { return curve == 0 ? subdivisions : 1u; }
    // The GpuTopology Planes constant of the Build and Args kernels: the planes, with bit 8 the Loop (#186).
    auto buildPlanes() const noexcept -> std::uint32_t
    {
        return (crossRibbon ? 2u : 1u) | (loop ? 256u : 0u);
    }
    auto neighbours() const noexcept -> bool
    {
        return rule == TopologyRule::Spatial || rule == TopologyRule::ShortestPath || rule == TopologyRule::Propagation;
    }
};

// A World Field source through GPU readback: the tags it publishes and the reduction cell (simulation units).
struct FieldSource final {
    std::vector<std::string> tags; // 1..64
    double cell = 0.5;             // 0.001..10000
    std::uint32_t slots = kLbFieldSourceSlots;
};

// #140 a Point Set this program publishes (docs/design/gpu-point-set-sources.md): Point Set table index `set` of its
// scope, from its particles (topology = kLbNoTopologyDraw) or from topologyDraws[topology]. points / primitives are the
// region's capacities; regionWords and scratchWords (computed at load) size the engine's snapshot buffer, and slots is
// the element count the publish kernels walk (particle capacity or the topology's point buffer).
struct PointSetPublish final {
    std::uint32_t set = 0, topology = kLbNoTopologyDraw, points = 0, primitives = 0;
    std::uint32_t slots = 0, regionWords = 0, scratchWords = 0;
    // #175 Event Points: the kinds published (1 deaths | 2 Emit Event; 0 = the live particles). The kernels then walk
    // the system's Events buffer (slots = 2 x capacity copies) and the packets record events (header word 14).
    std::uint32_t events = 0;
};

// A Particle Field row this system feeds (GPU gather and readback).
struct ParticleField final {
    std::uint32_t field = 0; // the effect's World Field table row, 0..255
    std::array<double, 3> boxMin{};
    double cell = 0.5;
    std::array<std::uint32_t, 3> dims{1, 1, 1};
    std::uint32_t channel = 0; // 0 density, 1 velocity, 2 custom attribute
    std::uint32_t customOffset = 0, customWidth = 0;
};

// A fluid's coarse grid for Collect Libera Fluids Fields (empty tags: not a source).
struct FluidField final {
    std::vector<std::string> tags;
    gpu::FluidFieldGrid grid{}, gpuGrid{}; // for the CPU, for GPU readers
};

struct BurstTrigger final {
    Id countNode{}, valueNode{};
};

// One GPU particle program.
// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): K children per GPU event of an Event Points set of the
// scope; the program's ring then lives on the GPU (SpawnState, PrepareSpawn).
struct EventSpawn final {
    std::uint32_t set = 0, perEvent = 0;
};

// #326 (docs/design/shared-contracts.md 8.8): a project's node pack whose shader functions a program runs. The functions are the ones in the
// engine's shaders, whatever the package was exported with; this tells an author when they are others. Never a reason to refuse.
struct NodePackUse final {
    std::string id, exported, running; // the pack's version at the export and in the engine's shaders
    bool changed = false;              // the pack's shader files are not the ones of the export
};

struct Program final {
    Id nodeId{};
    std::string programId, contentHash;
    std::uint32_t capacity = 0;
    std::uint32_t particleLayout = 0; // which rows of 16 bytes a particle has, those of its named attributes too (LbGpuLayout.generated.h)
    std::optional<double> spawnRate; // the authored rate (metadata.hasSpawnRate)
    // A rate wired from the graph (metadata.dynamicSpawnRate with the scope's gpuSpawnRates binding).
    bool dynamicSpawnRate = false;
    Id spawnRateSource{};
    std::uint32_t spawnRateComponent = 0;
    std::array<Kernel, 2> kernels; // indexed by Stage
    std::vector<Resource> resources;
    std::vector<Constraints> constraints; // in the order they run (#469)
    std::vector<Renderer> renderers;
    std::vector<TopologyDraw> topologyDraws;
    std::optional<FieldSource> fieldSource;
    std::vector<ParticleField> particleFields;
    std::vector<PointSetPublish> pointSetPublishes; // #140
    std::optional<EventSpawn> eventSpawn; // #212
    std::vector<NodePackUse> nodePacks; // #326, each pack once
    // The render configuration's bindings of this program.
    std::optional<MatrixRows> drawMatrix;    // gpuDrawTransforms
    std::optional<MatrixRows> emitterMatrix; // gpuEmitterTransforms
    std::optional<std::array<Id, 6>> discontinuity; // gpuDiscontinuity: Happened/Kind/Distance, Offset, Delta rows 0-3
    std::optional<BurstTrigger> burstTrigger; // gpuBurstTriggers

    // #391: false when everything that this program draws is off at the Feature Level. An engine that cannot run GPU particles
    // in that renderer then leaves the program out.
    auto drawn() const noexcept -> bool
    {
        for (const auto& renderer : renderers)
            if (!renderer.leftOut) return true;
        for (const auto& draw : topologyDraws)
            if (!draw.publishOnly) return true;
        return false;
    }
};

struct Fluid2D final {
    Id nodeId{};
    gpu::Fluid2DSettings settings{};
    std::string material; // builtin:fluid-alpha, builtin:fluid-water or builtin:fluid-fire (the model's)
    std::string texture;  // model 4 (Flow Map): the engine asset that fills it
    double sizeScale = 100;
    bool automaticPlane = true;
    std::optional<MatrixRows> drawMatrix;
    FluidField field;
};

// #399 (docs/design/fluid-spray.md): a Point Set that the water's surface fills. `events` go to makeFluid3DEvents; `publish` is
// the snapshot that GpuPointSetParticles makes from the kernel's records (slots = points = the blocks, events 0: every live
// record counts). For an event spawn it is a set of Event Points like a program's.
struct SurfaceEvents final {
    gpu::Fluid3DEvents events{};
    PointSetPublish publish{};
};

struct Fluid3D final {
    Id nodeId{};
    gpu::Fluid3DSettings settings{};
    std::vector<SurfaceEvents> surfaceEvents; // at most kLbMaxPointSetPublishes
    std::optional<MatrixRows> drawMatrix;
    std::optional<FieldSource> fieldSource; // dense cells as World Field points
    FluidField field;
};

// A draw texture slot fed by a fluid output of this scope (generatedDrawBindings).
struct GeneratedDrawBinding final {
    Id nodeId{}, producer{};
    std::int32_t slot = 0, association = 2, index = -1;
    std::string name;
    GeneratedOutput output = GeneratedOutput::Color;
    bool mainTexture = false; // a Ribbon renderer's main texture (ColorOutput)
};

enum class ProducerKind : std::uint32_t { Fluid2D = 0, Fluid3D = 1 };

// A fluid of an ancestor scope that this scope's programs read (Local Field).
struct AncestorProducer final {
    Id nodeId{};
    ProducerKind kind = ProducerKind::Fluid2D;
    std::optional<Id> container; // the Spawnable Group that owns it; absent for the root
};

struct ScopePayload final {
    // Of an EffectPlan: the package that it was read from, and which scope of it (0: the effect, 1 + i: templates[i]). Null: read on its own.
    std::shared_ptr<const SpawnablePackage> package;
    std::size_t scope = 0;
    std::vector<Id> containers; // the scope's GPU container snapshots
    std::string renderView = "Game";
    std::vector<std::int32_t> sortGroups;
    // #146/#185 the scope's quality and LOD of draws ("drawLevels"); renderer targets name its entries.
    levels::DrawLevels levels;
    std::vector<Program> programs; // in manifest order
    std::vector<Fluid2D> fluids2D;
    std::vector<Fluid3D> fluids3D;
    std::vector<GeneratedDrawBinding> generatedDrawBindings;
    std::vector<AncestorProducer> ancestorProducers;
    // With ancestor producers: the scopes above this one, nearest first; the root is a zero Id and only last.
    std::vector<Id> parentScopes;

    auto empty() const noexcept -> bool { return programs.empty() && fluids2D.empty() && fluids3D.empty(); }
};

// One scope, as SpawnablePackage carries it (gpu and renderConfiguration; root or template). Empty spans are allowed: a scope without
// GPU work reads empty.
struct ScopeSource final {
    const std::uint8_t* gpu = nullptr; // the LFGE block
    std::size_t gpuBytes = 0;
    const std::uint8_t* renderConfiguration = nullptr; // the LFDR block
    std::size_t renderConfigurationBytes = 0;
    // #391 the Feature Level of the renderer in use (SpawnableHost::featureLevel): the renderers that are off at it are left out.
    std::uint32_t featureLevel = levels::kLbNoFeatureLevel;
    // #394 the render configuration's block, when the caller has checked it already; then its bytes are not read.
    const blocks::Block* render = nullptr;
};

// Reads one scope. On failure out is unchanged and error (when given) says why: InvalidBinary for malformed or
// out-of-range data, UnsupportedBinary for another format version, InsufficientWork when a program exceeds the GPU
// memory budget.
LIBERA_RUNTIME_CORE_API auto readGpuPayload(const ScopeSource& scope, ScopePayload& out,
    draw::DescribeError* error = nullptr) -> Result;

// Reads one GPU program on its own (a standalone .lfxgpu bundle: an LFGE block with one program and nothing else) with the
// program rules of readGpuPayload. There is no scope: no container match, Sort Groups or render configuration
// bindings (those members stay empty). nodeId may be zero.
LIBERA_RUNTIME_CORE_API auto readGpuProgram(const std::uint8_t* gpu, std::size_t byteCount, Program& out,
    draw::DescribeError* error = nullptr) -> Result;

// #294 (docs/design/shared-contracts.md 8.6): the GPU operators of an engine's shaders, by node pack. A pack's table
// hash covers its operators' names and numbers and the packet layout. A project's pack has no such hash: a packet's entry for it
// covers the calls of the operators that the packet uses (operatorCallsHash).
struct OperatorPack final {
    std::string id;                                              // "libera.nodes.gpu"
    std::uint32_t table = 0;                                     // instruction table hash
    std::vector<std::pair<std::string, std::uint32_t>> operators; // operator id, the number the shaders dispatch on
    // A project's pack (#326): its version, the hash of its shader files, and how operators[i] is called ("Step FloatBroadcast edge:Float").
    std::string version, source;
    std::vector<std::string> calls;
};
using OperatorTable = std::vector<OperatorPack>;

// The operators every shipped shader runs: the one pack libera.nodes.gpu (LbGpuInstructions.generated.h).
LIBERA_RUNTIME_CORE_API auto builtInOperatorTable() -> const OperatorTable&;
// #326 (docs/design/shared-contracts.md 8.7): the operators a project's own interpreter runs besides the shipped ones.
// block is the list written with that interpreter (LFSH, #589); null or empty removes them. Called by an engine that has such an
// interpreter, before it reads packages. A list that is not valid changes nothing.
LIBERA_RUNTIME_CORE_API auto setProjectOperators(const void* block, std::size_t length, draw::DescribeError* error = nullptr) -> Result;
// What an engine needs of the same list to know that it fits, and for its compiler.
struct ProjectShaders final {
    std::string shipped;            // the hash of the plugin's own shader that it was made from
    std::string table;              // the hash of the list (Unity: the shader has a kernel of that name)
    std::string simulate;           // the text of the shader (Godot)
    std::vector<std::string> files; // the project's shader files, for the compiler's messages: "ERROR: 2:14" is line 14 of files[1]
};
LIBERA_RUNTIME_CORE_API auto readProjectShaders(const void* block, std::size_t length, ProjectShaders& out, draw::DescribeError* error = nullptr) -> Result;
// The shipped operators and the project's: what readGpuPayload and readGpuProgram resolve names against.
LIBERA_RUNTIME_CORE_API auto engineOperatorTable() -> OperatorTable;
// Whether a packet has an instruction of a project's operator (after its names were resolved).
LIBERA_RUNTIME_CORE_API auto usesProjectOperators(const std::uint8_t* packet, std::size_t byteCount) noexcept -> bool;
// A table hash as packages write it: 8 lowercase hex digits.
LIBERA_RUNTIME_CORE_API auto operatorTableText(std::uint32_t table) -> std::string;
// The table hash of a project's pack in a packet: FNV-1a over the lines of the operators the packet uses, in ordinal order.
LIBERA_RUNTIME_CORE_API auto operatorCallsHash(std::vector<std::string> calls) -> std::uint32_t;
// What an engine logs, once for each pack, when a package runs functions that changed since its export.
LIBERA_RUNTIME_CORE_API auto nodePackNotice(const NodePackUse& pack, const std::string& effect) -> std::string;
// LGPK header word 6 (kLbGpuBuiltInPacketHash for the built-in pack alone): FNV-1a over "id=table\n" of the packs (id, table hash) a packet uses, in ordinal order.
LIBERA_RUNTIME_CORE_API auto packetTableHash(std::vector<std::pair<std::string, std::uint32_t>> packs) -> std::uint32_t;

// The names beside a packet: the numbers in its instructions with their full operator names, and the packs they come from.
struct PacketNames final {
    struct Operator final { std::uint32_t number = 0; std::string_view name; };
    // table: the hash of the pack as the package has it. version and source: of a project's pack.
    struct Pack final { std::string_view id, table, version, source; };
    std::vector<Operator> operators;
    std::vector<Pack> packs;
};
// Checks the names against table and the packet's header, then writes the table's numbers into the packet's instructions.
// readGpuPayload, readGpuProgram and the draw description do this for every packet they read. A pack or an operator that is missing,
// or that is called in another way: UnsupportedBinary, and the message names it.
LIBERA_RUNTIME_CORE_API auto resolvePacketOperators(const PacketNames& names, std::vector<std::uint8_t>& packet,
    const OperatorTable& table, draw::DescribeError* error = nullptr) -> Result;

// What a simulation packet reads, per resource slot.
struct PacketUse final {
    std::array<bool, kLbMaxResources> sceneDepth{};
    std::uint32_t writes = 0;         // the fixed attributes it writes, a bit for each slot
    std::map<std::uint32_t, std::uint32_t> named; // the named ones: the first word in the particle, and how many numbers
    std::uint32_t particleLayout = 0; // which rows its header says a particle has (LbGpuLayout.generated.h)
};

// Validates one simulation LGPK packet against its kernel id, stage (0 Spawn, 1 Update):
// header, SSA layout, opcodes, operand types, attribute and uniform slots, immediates, the default age flag. use
// receives the resource slots it reads, and what the caller needs to work out the layout of the particle. On failure message (when given) says which instruction is wrong.
LIBERA_RUNTIME_CORE_API auto validateKernelPacket(const std::uint8_t* packet, std::size_t byteCount,
    const std::string& kernelId, std::uint32_t stage, PacketUse& use,
    std::string* message = nullptr) -> Result;

// The 16-byte key an LGPK header carries for a kernel id: the GUID bytes of a 36- or 32-digit GUID, else the first
// 16 bytes of the SHA-256 of the id's UTF-8 text.
LIBERA_RUNTIME_CORE_API auto kernelKey(const std::string& kernelId) -> Id;

// SHA-256 of bytes as 64 lowercase hex digits (the form of contentHash).
LIBERA_RUNTIME_CORE_API auto sha256Hex(const std::uint8_t* bytes, std::size_t byteCount) -> std::string;

// Strict canonical Base64 (standard alphabet, required padding, zero unused bits, no whitespace).
LIBERA_RUNTIME_CORE_API auto decodeBase64(const char* text, std::size_t length, std::vector<std::uint8_t>& out) -> bool;

} // namespace liberafx::gpu_payload
