#pragma once

#include "liberafx/LbCpuRibbonOwner.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/LbTopologyRibbon.h"

namespace liberafx::topology::internal {

// Private root-only sequential CPU experiment. This is not a supported package
// or an authoring capability. The adapter must resolve the binding, validate
// the complete Host and suppress all other rendering before starting playback.
// LFRD policy 1 is CPU root/group 0, journal-ordered births/deaths with
// incident-edge removal and dead-tail breaks, fixed up Y, stretch UV,
// effect-local. It is not the GPU policy with the same numeric value.
// It requires a translucent material verified to consume UV and linear vertex
// RGBA, with channels in [0,1]; a successful lookup alone is not proof.
// The private loader validates CPU programs without a project-node registry,
// so project-specific CPU nodes are not accepted by this subset.
// v7 wraps a length-prefixed v5/v6 package and a length-prefixed LFRD
// section. Schema 1 implies the legacy contract; schema 2 appends a nonempty
// short UTF-8 material contract. Schema 3 has the same layout but names the
// Unreal PIE vertex-color diagnostic and is accepted only by its own reader,
// never by the normal private reader. Schemas 1/2/3 require flags=0 and Single.
// Schema 4 (direct material) and 5 (color-only diagnostic) require flags=1
// and Cross; all other flag bits are rejected. The contract is unchanged.
// Schema 6/7 carry an explicit static distance profile after the contract:
// u32 key count (1..32), followed by six f64 and one u32 interpolation per
// key in RibbonProfileKey field order. Flags bit 0 selects Cross. Width scale
// is explicit, and the fixed sampling is 1 segment/edge, max step 1/16.
// Schema 8/9 add an explicitly enabled wave after the same profile: four
// little-endian f64 (amplitude, distanceCycles, cyclesPerSecond, phaseCycles).
// Schema 10/11 use Trail policy 2, never sequential Chain policy 1. Bit 0
// selects Cross, bit 1 enables the profile block, bit 2 enables the wave
// block (only with a profile); other bits are invalid. After those optional
// blocks: u32 maxParticles, u32 maxPoints, f64 minDistance. No trailing data.
// The host must explicitly match a material contract
// against independent authority before playback. Integers and f64 are
// little-endian; UUIDs use canonical byte order.
struct CpuRibbonPackageDescriptor final {
    std::array<std::uint8_t, 16> systemId{}, rendererId{}, materialResourceId{}, projectId{};
    std::uint16_t schemaVersion = 0;
    RibbonMode mode = RibbonMode::Single;
    std::uint32_t relation = 0;
    double widthScale = 0;
    std::vector<RibbonProfileKey> profileKeys;
    bool waveEnabled = false;
    RibbonWidthWave wave{};
    bool trailEnabled = false;
    std::uint32_t trailMaxParticles = 0, trailMaxPoints = 0;
    double trailMinDistance = 0;
    bool spatialEnabled = false;
    bool shortestPathEnabled = false;
    bool neighborPropEnabled = false;
    double spatialRadius = 100.0;
    std::uint32_t spatialMaxNeighbors = 4, spatialBudget = 1024;
    double shortestPathMaxDistance = 500.0;
    std::uint32_t shortestPathMetric = 0, shortestPathFalloff = 0;
    std::uint32_t neighborPropAggregate = 1, neighborPropPasses = 1;
    bool neighborPropIncludeSelf = true;
    double neighborPropBlendWeight = 0.5;
    CpuTopologyConfig resolvedTopology() const noexcept
    {
        CpuTopologyConfig cfg{};
        if (trailEnabled)
        {
            cfg.kind = CpuTopologyKind::Trail;
            cfg.maxParticles = trailMaxParticles;
            cfg.maxPoints = trailMaxPoints;
            cfg.minDistance = trailMinDistance;
        }
        else if (neighborPropEnabled)
        {
            cfg.kind = CpuTopologyKind::NeighborPropagation;
            cfg.radius = spatialRadius;
            cfg.maxNeighbors = spatialMaxNeighbors;
            cfg.budget = spatialBudget;
            cfg.aggregate = static_cast<Aggregate>(neighborPropAggregate);
            cfg.includeSelf = neighborPropIncludeSelf;
            cfg.passes = neighborPropPasses;
            cfg.blendWeight = neighborPropBlendWeight;
        }
        else if (shortestPathEnabled)
        {
            cfg.kind = CpuTopologyKind::ShortestPath;
            cfg.radius = spatialRadius;
            cfg.maxNeighbors = spatialMaxNeighbors;
            cfg.budget = spatialBudget;
            cfg.maxDistance = shortestPathMaxDistance;
            cfg.metric = static_cast<Metric>(shortestPathMetric);
            cfg.falloff = static_cast<Falloff>(shortestPathFalloff);
        }
        else if (spatialEnabled)
        {
            cfg.kind = CpuTopologyKind::Spatial;
            cfg.radius = spatialRadius;
            cfg.maxNeighbors = spatialMaxNeighbors;
            cfg.budget = spatialBudget;
        }
        return cfg;
    }
    std::string engine, bindingFormat, materialBinding, materialContract;
    bool hasProceduralMaterial = false;
    std::array<std::uint32_t, 16> materialCustomSlots{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    // Schema 16, or schema 17 with flags bit 3 (then inside the Ribbon
    // template; each instance's particles feed both draws). The author
    // explicitly selected a second, distinct Sprite Draw on the same system. The scene is opaque bounded UTF-8 here;
    // the engine adapter must validate it as exactly one builtin:white-texture
    // billboard Sprite whose nodeId/rendererId match systemId/spriteRendererId,
    // with the builtin Sprite material or one slot-0 engine material path.
    bool sharedSprite = false;
    std::array<std::uint8_t, 16> spriteRendererId{};
    std::string spriteScene;
    // Schema 17 only (experimental, Unreal artifact reader only). The CPU
    // system lives in exactly one Spawnable template whose container UUID is
    // stored after the optional profile/wave/Trail blocks. Every live
    // instance of that template owns a separate Ribbon owner, journal, Trail
    // history and clock; the root graph has no CPU system, render nodes or
    // GPU programs.
    bool childScope = false;
    std::array<std::uint8_t, 16> templateContainerId{};
    // Schema 18 only: the author's engine-neutral Topology UUID (nonzero,
    // unique in the effect). Zero for single-entry schemas 16/17. Display
    // names are never stored here and never replace scope/epoch identity.
    std::array<std::uint8_t, 16> topologyId{};
};

inline constexpr auto cpuRibbonSharedSpriteSceneMaxBytes = std::size_t{4096};
inline constexpr auto cpuRibbonEffectMaxEntries = std::size_t{8};
inline constexpr auto cpuRibbonEffectSectionMaxBytes = std::size_t{65536};

inline constexpr auto cpuRibbonProfileMaxKeys = std::size_t{32};
inline constexpr auto cpuRibbonProfileSampling = RibbonProfileSampling{1, 1.0 / 16.0, 0};

LIBRA_RUNTIME_CORE_API auto loadCpuRibbonPrivatePackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& package,
    CpuRibbonPackageDescriptor& descriptor) noexcept -> Result;

// Unreal cooked artifact reader. Accepts everything the private reader above
// accepts plus LFRD schema 16: policy 1 Chain or 2 Trail, flags bit 0 Cross,
// bit 1 profile, bit 2 wave (requires profile), the schema 10 optional blocks
// (profile, wave, Trail limits), unreal.cpu-unlit-translucent-rgba-uv0-v1,
// followed by the explicitly selected Sprite renderer UUID, u32 scene byte
// length (1..4096) and the Sprite-only render scene bytes. The Sprite reads
// the shared particles, never Ribbon geometry, so it combines with every
// Ribbon shape. The Sprite renderer must be nonzero and
// differ from the Ribbon renderer. The ordinary private reader rejects 16 so
// no caller can silently ignore the Sprite consumer. Parsing is not approval.
// It also accepts experimental LFRD schema 17 (Spawnable child Ribbon):
// policy 1 Chain or 2 Trail, flags bit 0 Cross, bit 1 profile and bit 2 wave
// (wave requires profile), the same optional block order as schema 10
// (profile, wave, Trail limits), then the 16-byte template container UUID.
// Flags bit 3 (with any policy/shape above) adds the schema 16 Sprite block (renderer UUID, u32 length, scene)
// before the template UUID; the scene's material path is the one resolved
// for the template's full Spawnable instance path. Exactly one template (at any Spawnable depth) carries
// CPU programs, and only for the described system; every template scene/GPU
// and the root CPU/scene/GPU are empty. Routes, nesting, OnDestroy and child
// Delay are allowed; Game I/O is not. Ordinary readers reject 17.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonUnrealArtifactPackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& package,
    CpuRibbonPackageDescriptor& descriptor) noexcept -> Result;

// Unreal cooked multi-system reader (experimental). LFRD schema 18 lists
// 1..8 CPU Ribbon entries of ONE effect sharing one Host:
//   u32 magic, u16 18, u16 0, GUID project, short engine ("Unreal"),
//   short binding format ("unreal.object-path"), u32 entryCount, then per
//   entry: GUID topology, u32 policy (1 Chain, 2 Trail), u32 flags (bit 0
//   Cross, 1 profile, 2 wave (needs profile), 3 shared Sprite, 4 template
//   owner), GUID system, GUID Ribbon renderer, GUID material resource,
//   u32 relation (1), f64 width, short material binding, short contract
//   (unreal.cpu-unlit-translucent-rgba-uv0-v1), [profile], [wave],
//   [Trail limits], [Sprite renderer GUID, short scene], [template GUID].
// Every CPU system of the root and of every template must be listed under
// its owner (root, or the template it is compiled in) and nothing else may
// render: no scene nodes, GPU programs or Game I/O anywhere. Root-only lists
// keep the root-only lifecycle restrictions; any template entry allows the
// Spawnable lifecycle (routes, nesting, OnDestroy, Delay). Topology, system
// and renderer UUIDs are all distinct; system UUIDs are therefore unique
// across owners. Any other schema falls back to the single-entry artifact
// reader (16/17 as one entry with zero topologyId). Parsing is not approval.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonUnrealEffectPackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& package,
    std::vector<CpuRibbonPackageDescriptor>& entries) noexcept -> Result;

// EditorPreview live-transfer only: parses schema 18 Unreal CPU Ribbon effects
// without requiring a pre-bound ProjectId authority. Never use for cooked/PIE.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonEditorPreviewEffectPackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    SpawnablePackage& package,
    std::vector<CpuRibbonPackageDescriptor>& entries) noexcept -> Result;

// Dedicated editor diagnostic only. Accepts schema 3/5/7/9 and the exact diagnostic
// contract, project and narrow relation/width profile; never approves material.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonColorPreviewPackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& package,
    CpuRibbonPackageDescriptor& descriptor) noexcept -> Result;

// Experimental Unity/Godot material descriptors only (LFRD 12/13).
// Schema 12 is Chain/policy 1; schema 13 is Trail/policy 2. Flags are
// bit 0 Cross, bit 1 profile and bit 2 wave; wave requires profile.
// Optional blocks have the same ordering and fixed sampling as schema 10.
// Only Trail appends u32 maxParticles, u32 maxPoints, f64 minDistance.
// Relation is 1. The engine/format/contract tuple must be exactly:
// Unity / unity.asset-guid-local-id.v1 / unity.cpu-unlit-translucent-rgba-uv0-v1
// Godot / godot.res-path.v1 / godot.cpu-unlit-translucent-rgba-uv0-v1
// The project ID must match; bytes contain no authority or permission.
// Parsing is not project/material approval or evidence of scene support.
// The ordinary and Unreal readers do not accept these schemas. The adapter
// must independently authorize the exact project, material and contract.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonEngineMaterialPackage(
    const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& package,
    CpuRibbonPackageDescriptor& descriptor) noexcept -> Result;

// Separate LFRD 14/15 vertex-color-only diagnostic. Resource fields are
// graph provenance, never material authorization or an engine asset lookup.
LIBRA_RUNTIME_CORE_API auto loadCpuRibbonEngineDiagnosticPackage(
    const std::uint8_t* bytes, std::size_t byteCount, const char* expectedEngine,
    const char* expectedBindingFormat, const std::uint8_t expectedProjectId[16],
    SpawnablePackage& package, CpuRibbonPackageDescriptor& descriptor) noexcept -> Result;

}
