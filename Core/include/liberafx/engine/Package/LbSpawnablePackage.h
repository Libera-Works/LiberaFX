#pragma once

#include "liberafx/engine/Math/LbSeeds.h"
#include "liberafx/engine/Vm/LbValueNotes.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::vertex_animation { struct Animation; }

namespace liberafx {

struct SpawnablePackageCapture final {
    std::array<std::uint8_t, 16> targetNodeId{};
    std::uint32_t width = 0;
    std::optional<std::array<std::uint8_t, 16>> sourceContainerId;
    std::array<std::uint8_t, 16> sourceNodeId{};
    // The source node's output port (#144: a Break Vector lane is its own port); the capture takes `width`
    // lanes from the start of that port's value.
    std::uint32_t sourceComponent = 0;
};

// #262: SpawnablePackageTemplate::instanceMatrixInput of a template without an Instance Matrix (header flag 256).
inline constexpr std::uint16_t kLbNoInstanceMatrix = 0xFFFFu;

struct SpawnablePackageInput final {
    std::string portId;
    std::array<std::uint8_t, 16> templateNodeId{};
    std::string portType;
    std::uint32_t width = 0;
    bool isColor = false;
    bool isLive = false;
};

struct SpawnablePackageOutput final {
    std::string portId;
    std::array<std::uint8_t, 16> templateNodeId{};
    std::string portType;
};

struct SpawnablePackageSignalPort final {
    std::string portId;
    std::array<std::uint8_t, 16> templateNodeId{};
    std::array<std::uint8_t, 16> proxyNodeId{};
};

struct SpawnablePackageLifecycle final {
    std::optional<std::array<std::uint8_t, 16>> onStartNodeId;
    std::optional<std::array<std::uint8_t, 16>> lifeNodeId;
    std::optional<std::array<std::uint8_t, 16>> ownerDestroyNodeId;
};

// How long a scope's GPU particles, which the CPU cannot count, can outlive its emission: with the children of their
// events still to come (seconds), and after Finish, when no child is born (finishSeconds). Not known: some of them may
// live forever or a fluid runs there; the seconds cover the others.
struct SpawnablePackageGpuLifetime final {
    double seconds = 0;
    bool known = false;
    double finishSeconds = 0;
    bool finishKnown = false;
};

struct SpawnablePackageTemplate final {
    std::array<std::uint8_t, 16> containerId{};
    std::array<std::uint8_t, 16> signalTypeId{};
    std::optional<std::array<std::uint8_t, 16>> parentContainerId;
    std::vector<std::uint8_t> bytecode;
    std::vector<std::uint8_t> renderConfiguration;
    std::vector<std::uint8_t> gpuBlock; // the LFGE block (LbPackageBlocks.generated.h), checked; empty: no GPU work
    std::vector<std::uint8_t> cpuPrograms;
    bool dynamicEmissionKeepAlive = false;
    // #180: an Effect node's template (a whole effect played inside another): an instance ends naturally once it is
    // idle, like an effect root with End automatically when idle.
    bool endWhenIdle = false;
    // #369: an Effect node's GPU particles or fluids; its Destroy (natural) waits for them. Unset: none, or an ordinary
    // Spawnable Group, which does not wait.
    std::optional<SpawnablePackageGpuLifetime> gpuLifetime;
    // #654: the length in seconds of the longest Trail of its CPU particles; 0: none. An instance is drawn so long after its end.
    double trailSeconds = 0;
    // #369: On Destroy of the template's own graph: once, when nothing of the instance is left, before its Destroy (natural).
    std::optional<std::array<std::uint8_t, 16>> onDestroyNodeId;
    // #377: a placed effect with Fields of its own; they stand at the node's Matrix (or at the world origin).
    bool ownFields = false;
    bool fieldsAtMatrix = false;
    // #416: Fixed: every instance of the template has this seed. Else each its own, from its slot and the play it belongs to, or from a
    // number of its own at every play (Truly Random).
    GroupSeed seed;
    // #515: the Bool of the owner that holds the instances of the template still. Unset: nothing does.
    struct Pause final {
        std::array<std::uint8_t, 16> nodeId{};
        std::uint8_t component = 0;
    };
    std::optional<Pause> pausedBy;
    // #262: the index in inputs of the Instance Matrix's row 0, kLbNoInstanceMatrix without one.
    std::uint16_t instanceMatrixInput = kLbNoInstanceMatrix;
    std::vector<SpawnablePackageInput> inputs;
    std::optional<std::vector<SpawnablePackageOutput>> outputs;
    std::optional<std::vector<SpawnablePackageCapture>> liveInputs;
    std::optional<std::vector<SpawnablePackageCapture>> capturedInputs;
    std::optional<std::vector<SpawnablePackageSignalPort>> signalInputs;
    std::optional<std::vector<SpawnablePackageSignalPort>> signalOutputs;
    std::optional<SpawnablePackageLifecycle> lifecycle;
};

struct SpawnablePackageGameIoPort final {
    std::array<std::uint8_t, 16> nodeId{};
    std::string name;
    std::uint8_t kind = 0;
    std::uint32_t width = 0;
    bool isColor = false;
    std::optional<std::vector<std::array<std::uint8_t, 16>>> runtimeNodeIds;
};

// #424: a root Game I/O port as an engine's editor needs it, read without a host.
struct PackageGameIoPort final {
    std::string name;
    std::uint8_t kind = 0; // NamedIoKind
    std::uint8_t width = 0; // 1, 2, 3, 4 or 16; 0 for a Signal
    bool isColor = false;
    bool isBool = false;
    bool isWorld = false;
    bool signalValue = false; // the value of the Signal of this name, right before it
    // An Input Property that a placed effect can give a value of its own: no global, no value of a Signal, none the engine
    // fills in, and no place in the world (a World Position, a Matrix), which only the game knows.
    bool settable = false;
    std::array<double, 16> initial{}; // of an Input Property, as the package has it (a World Position: from the effect's place)
};
// Of a package that plays or may play, ask its plan: EffectPlan::gameIoPorts reads them once.
struct SpawnablePackage;
LIBERA_RUNTIME_CORE_API auto readPackageGameIo(const SpawnablePackage& package, std::vector<PackageGameIoPort>& out) -> Result;

// #391 (docs/design/target-renderers.md, section 6): what a package needs of an engine's renderer, read without a host. An importer
// compares it with the project's settings. The names are those of Editor/Assets/Engines/EngineFeatures.json.
enum PackageNeeds : std::uint32_t {
    kLbNeedsGpuParticles = 1,
    kLbNeedsFluids = 2,
    kLbNeedsMovingTextures = 4, // a Procedural Texture that changes while the effect plays
    kLbNeedsDepthFade = 8,
    kLbNeedsDecals = 16,
    kLbNeedsPostProcess = 32,
    kLbNeedsRenderTargets = 64,
    kLbNeedsSceneDepth = 128 // particles that collide with what the camera sees
};
// renderer: its id as the engine reports it (SpawnableHost::setRenderer; "urp"). What is off at the Feature Level the package gives it is not needed there. Empty:
// everything counts.
LIBERA_RUNTIME_CORE_API auto readPackageNeeds(const SpawnablePackage& package, std::string_view renderer, std::uint32_t& out) -> Result;

struct SpawnablePackageDestroyRoute final {
    std::array<std::uint8_t, 16> sourceContainerId{};
    std::array<std::uint8_t, 16> targetContainerId{};
    std::optional<std::array<std::uint8_t, 16>> delayNodeId;
    std::vector<SpawnablePackageCapture> captures;
};

struct SpawnablePackageSignalRoute final {
    std::array<std::uint8_t, 16> sourceContainerId{};
    std::array<std::uint8_t, 16> sourceNodeId{};
    std::array<std::uint8_t, 16> targetNodeId{};
};

// #369: a value of a group's instance that goes up into its parent scope, to a node nothing there computes (at the root
// the node a Game I/O output reads, which may have a wire of its own when signalNodeId is set). With a Signal: the value of
// the instance that fired, just before that Signal reaches the parent. Without: that of the youngest running instance of
// all groups that write the target, after each step.
struct SpawnablePackageValueRoute final {
    std::array<std::uint8_t, 16> sourceContainerId{};
    std::array<std::uint8_t, 16> sourceNodeId{};
    std::array<std::uint8_t, 16> targetNodeId{};
    std::uint32_t width = 0; // 1..4; a Matrix is four routes
    std::optional<std::array<std::uint8_t, 16>> signalNodeId;
};

// #290: a Game I/O port that is global (docs/design/global-game-io.md §3). The value of a Signal is the port after it.
struct SpawnablePackageGlobal final {
    std::uint32_t port = 0; // index into gameIoPorts
    std::array<std::uint8_t, 16> id{};
    std::string name; // the last known one, for messages
    std::uint8_t type = 255; // the Property Value Types (Float 0 .. World Position 7); 255: a Signal without a value
    std::vector<double> initial; // of an Input Property
};

// #141: header flag (the u32 after packageVersion): the package ends with the 16-byte identity of the saved asset it
// was exported from. Every other header flag bit is invalid.
inline constexpr std::uint32_t kLbPackageHeaderAssetId = 1u;
// #147: header flag: a fixed-step block (u16 rate in Hz, u8 most steps per advance) follows the keep-alive flags,
// before the asset identity. Without it the effect steps once per advance (fixedStepRate 0).
inline constexpr std::uint32_t kLbPackageHeaderFixedStep = 2u;
// #180: header flag: one boolean per template (endWhenIdle) follows the fixed-step block, before the asset identity.
inline constexpr std::uint32_t kLbPackageHeaderTemplateEndWhenIdle = 4u;
// #180: header flag: one u16 per template follows the end-when-idle flags: kLbTemplateOwnBody, or the index of an
// earlier template (with its own body) whose bytecode, render configuration, GPU containers and programs and CPU
// programs it shares. A sharing template stores those blobs empty; loading copies the body in.
inline constexpr std::uint32_t kLbPackageHeaderTemplateBodies = 8u;
inline constexpr std::uint16_t kLbTemplateOwnBody = 0xFFFFu;
// #203: header flag: the effect's dependency table (docs/design/dependency-graph.md §7) follows the template-bodies
// block, before the asset identity (which always closes the package).
inline constexpr std::uint32_t kLbPackageHeaderDependencies = 16u;
// #416: header flag: the seeds typed in the effect (docs/design/game-seed.md) follow the library block, before the asset
// identity: the effect's own (u32), then per template its math::SystemSeedSource (u8, not Shared) and, when it is Fixed, its seed (u32). Not
// all of them 0.
inline constexpr std::uint32_t kLbPackageHeaderSeeds = 32u;
// #215/#227: header flag: the library block (docs/design/shared-libraries.md §3) follows the dependency table, before
// the seeds. Each entry (kind, 16-byte key = SHA-256(kind ‖ payload)[0..16], payload) is stored once; a
// sprite timeline of a block names its numbers by the key, and loading puts them in place.
inline constexpr std::uint32_t kLbPackageHeaderLibraries = 64u;
// #251: header flag: the compiler's cost weight (u64, docs/design/thread-provider.md §6b) follows the seeds,
// before the asset identity. EffectWorld orders an effect it has not timed yet by it; never 0 when present.
inline constexpr std::uint32_t kLbPackageHeaderCostWeight = 128u;
// #262: header flag: one u16 per template follows the cost weight, before the asset identity: the index in the
// template's inputs of its Instance Matrix's row 0 (rows 0..3 are consecutive width-4 inputs), or
// kLbNoInstanceMatrix (docs/design/instance-matrix.md).
inline constexpr std::uint32_t kLbPackageHeaderInstanceMatrix = 256u;
// #290: header flag: two pairs of f64 seconds (finite, 0 or more) and one boolean, after the Instance Matrix rows. How
// long the root's GPU particles can outlive emission, children of their events included, and whether that is known for
// every root GPU program; then the same after Finish, when no child is born (docs/design/game-api.md §6).
inline constexpr std::uint32_t kLbPackageHeaderRootGpuLifetime = 512u;
// #290: header flag: the global ports (1 or more, in ascending port order; global-game-io.md §3), after the root's GPU
// lifetime.
inline constexpr std::uint32_t kLbPackageHeaderGlobalGameIo = 1024u;
// #369: header flag: per template one byte of kLbTemplateLife bits (not all zero), each followed by what its bits name,
// after the root's GPU lifetime. GpuLifetime: f64, boolean, f64, boolean as for the root. OnDestroy: the node's id.
inline constexpr std::uint32_t kLbPackageHeaderTemplateLife = 2048u;
inline constexpr std::uint8_t kLbTemplateLifeGpuLifetime = 1u;
inline constexpr std::uint8_t kLbTemplateLifeOnDestroy = 2u;
// #377, neither followed by data. OwnFields: a placed effect that has Fields, or tags a Field can collect, is an effect of its
// own for them ("this effect", their time, their place). FieldsAtMatrix: the origin of the placed effect is where the node's
// Matrix was at the start, because the effect reads its owner, and not the world origin; used for its Fields today, so it is
// only valid with OwnFields.
inline constexpr std::uint8_t kLbTemplateLifeOwnFields = 4u;
inline constexpr std::uint8_t kLbTemplateLifeFieldsAtMatrix = 8u;
// #654: f64 seconds (finite, more than 0): the longest Trail of the template's CPU particles.
inline constexpr std::uint8_t kLbTemplateLifeTrail = 16u;
inline constexpr std::uint8_t kLbTemplateLifeBits = 31u;
// #369: header flag: the id of the effect's own Life Time node, after the templates' life.
inline constexpr std::uint32_t kLbPackageHeaderRootLife = 4096u;
// #369: header flag: a list of value routes (1 or more; SpawnablePackageValueRoute in its order) after the effect's Life Time.
inline constexpr std::uint32_t kLbPackageHeaderValueRoutes = 8192u;
// #376: header flag: per template its group's (or Effect node's) name for messages, u8 length and UTF-8 without control
// characters, length 0 = none (not all of them), after the value routes.
inline constexpr std::uint32_t kLbPackageHeaderGroupNames = 16384u;
// #416: header flags without data, so an engine can read them at the Play call before anything is loaded or made
// (packageSeedSource). Where the effect's seed comes from: neither of the first two is the effect's own number. TakesShared:
// something in the effect asks the game's shared source, so the play takes one seed from it; always set with SeedShared.
inline constexpr std::uint32_t kLbPackageHeaderSeedShared = 32768u;
inline constexpr std::uint32_t kLbPackageHeaderSeedTrulyRandom = 65536u;
inline constexpr std::uint32_t kLbPackageHeaderTakesShared = 131072u;
// #419: header flag: the effect's warm-up (f64 seconds, u16 steps per second) after the group names.
inline constexpr std::uint32_t kLbPackageHeaderWarmup = 262144u;
// #416: the particle systems that do not follow the effect's seed, after the warm-up: u32 count (1 or more), then in ascending
// order of the ids each system's node id and its math::SystemSeedSource (u8, not Effect).
inline constexpr std::uint32_t kLbPackageHeaderSystemSeeds = 524288u;
// #416: no data: a system, a group or a Random node is set to Truly Random, so the play takes one number from the truly random source
// (as it does with SeedTrulyRandom).
inline constexpr std::uint32_t kLbPackageHeaderTakesTrulyRandom = 1048576u;
// #391: no data: a row is off at a Feature Level, so a runtime that does not know the levels refuses the package
// (docs/design/target-renderers.md §12). The levels are in the render configurations.
inline constexpr std::uint32_t kLbPackageHeaderFeatureLevels = 2097152u;
// #515: the groups that their owner can pause, after the system seeds: u32 count (1 or more), then in ascending order the
// template's index (u32), the owner's node that gives the Bool and its component (u8, 0..3).
inline constexpr std::uint32_t kLbPackageHeaderPauses = 4194304u;
// #654: header flag: f64 seconds (finite, more than 0) after the effect's Life Time: the longest Trail of the root's CPU particles.
inline constexpr std::uint32_t kLbPackageHeaderRootTrail = 8388608u;
// Every header flag this build reads; a package with another one is refused.
inline constexpr std::uint32_t kLbPackageHeaderKnown = kLbPackageHeaderAssetId | kLbPackageHeaderFixedStep |
    kLbPackageHeaderTemplateEndWhenIdle | kLbPackageHeaderTemplateBodies | kLbPackageHeaderDependencies |
    kLbPackageHeaderSeeds | kLbPackageHeaderLibraries | kLbPackageHeaderCostWeight | kLbPackageHeaderInstanceMatrix |
    kLbPackageHeaderRootGpuLifetime | kLbPackageHeaderGlobalGameIo | kLbPackageHeaderTemplateLife |
    kLbPackageHeaderRootLife | kLbPackageHeaderValueRoutes | kLbPackageHeaderGroupNames | kLbPackageHeaderSeedShared |
    kLbPackageHeaderSeedTrulyRandom | kLbPackageHeaderTakesShared | kLbPackageHeaderWarmup |
    kLbPackageHeaderSystemSeeds | kLbPackageHeaderTakesTrulyRandom | kLbPackageHeaderFeatureLevels |
    kLbPackageHeaderPauses | kLbPackageHeaderRootTrail;

// #416: where an effect's seed comes from when its placement gives none.
enum class SeedSource : std::uint8_t { Fixed = 0, Shared = 1, TrulyRandom = 2 };
struct PackageSeedSource final {
    SeedSource source = SeedSource::Fixed;
    bool takesShared = false;
    bool takesTrulyRandom = false;
};
constexpr auto seedFlagsValid(std::uint32_t flags) noexcept -> bool
{
    const auto shared = (flags & kLbPackageHeaderSeedShared) != 0;
    const auto trulyRandom = (flags & kLbPackageHeaderSeedTrulyRandom) != 0;
    return !(shared && trulyRandom) && (!shared || (flags & kLbPackageHeaderTakesShared));
}
constexpr auto seedSourceOf(std::uint32_t flags) noexcept -> PackageSeedSource
{
    return {(flags & kLbPackageHeaderSeedShared) ? SeedSource::Shared
            : (flags & kLbPackageHeaderSeedTrulyRandom) ? SeedSource::TrulyRandom : SeedSource::Fixed,
        (flags & kLbPackageHeaderTakesShared) != 0,
        (flags & (kLbPackageHeaderSeedTrulyRandom | kLbPackageHeaderTakesTrulyRandom)) != 0};
}
// From the first 24 bytes alone; false when they are no package header. The rest of the package is not checked.
LIBERA_RUNTIME_CORE_API bool readPackageSeedSource(const std::uint8_t* bytes, std::size_t byteCount, PackageSeedSource& out) noexcept;
// #215: a Point Set table source (table kind 17 + key); flag kLbPackageLibrarySoft: no payload, the engine registers
// the library's .lfxpts file (libera_library_register).
inline constexpr std::uint8_t kLbPackageLibraryPointSet = 2u;
inline constexpr std::uint8_t kLbPackageLibrarySoft = 1u;
// #351: the file of a Vertex Animation (LFBK kind 5). A render configuration names it by its key, and that stays
// after loading. SpawnablePackage::vertexAnimations has them by key.
inline constexpr std::uint8_t kLbPackageLibraryVertexAnimation = 3u;
// #589 the values of a sprite animation in a block: numbers of 8 bytes.
inline constexpr std::uint8_t kLbPackageLibrarySpriteValues = 4u;
// #244: a soft entry's payload is its slot: u8 point kind, u8[3] 0, 16-byte library id, u32 + UTF-8 library name,
// u32 + UTF-8 output name (each 1..1024 bytes). Point kind 1: points, a mesh or lines (Procedural Model, Engine Mesh,
// frozen data); 2: a curve (Procedural Spline).
inline constexpr std::uint8_t kLbLibraryPointKindPoints = 1u;
inline constexpr std::uint8_t kLbLibraryPointKindCurve = 2u;
inline constexpr std::uint32_t kLbLibraryMaxNameBytes = 1024u;
inline constexpr std::uint32_t kLbLibraryMaxColumnNameBytes = 64u;

// #244: one attribute column of a soft Point Set library (shared-libraries.md §5.4): a name and 1..4 float lanes.
struct LibraryColumn final {
    std::string name;
    std::uint8_t width = 0;
};
inline constexpr std::uint32_t kLbPackageMaxLibraries = 4096u;
inline constexpr std::uint32_t kLbPackageMaxLibraryPayloadBytes = 64u * 1024u * 1024u;
inline constexpr std::uint32_t kLbPackageMaxDependencies = 4096u;
inline constexpr std::uint32_t kLbPackageMaxDependencyNameBytes = 512u;

// #203: one entry of the dependency table. kind 1 = embedded effect, 2 = resource, 3 = read, 4 = publish, 5 = library
// asset (#215/#227; a hard one is inside the package's library block); strength
// 0 = hard, 1 = soft, 2 = copy; category 0 = none, 1 = particles, 2 = fields, 3 = fluids, 4 = game, 5 = points (#201). id is a big-endian
// GUID (all zero for a channel or a path fallback); name is a channel's tag or a reference's display name.
struct SpawnablePackageDependency final {
    std::uint8_t kind = 0;
    std::uint8_t strength = 0;
    std::uint8_t category = 0;
    std::array<std::uint8_t, 16> id{};
    std::string name;
};
// #147: the fixed-step rates an effect may choose (whole tick counts, Core/Source/Host/LbTicks.h) and the steps-per-advance cap.
inline constexpr std::uint16_t kLbFixedStepRates[] = {30, 60, 120};
inline constexpr std::uint8_t kLbFixedStepMaxStepsLimit = 16;
inline constexpr std::uint8_t kLbFixedStepDefaultMaxSteps = 4;
// #419: the most steps a warm-up may take (WarmupSettings.MaxSteps in the editor).
inline constexpr std::uint32_t kLbWarmupMaxSteps = 1200;
inline constexpr std::uint16_t kLbWarmupMaxRate = 240;

// #215/#244 (docs/design/shared-libraries.md §5.3): one soft Point Set library slot. The package names the content key
// of the library it was built with; the engine binds any .lfxpts file of the same shape (output name and point kind)
// to the slot (libera_package_bind_library), which rewrites the key the package names.
struct SpawnablePackageLibrarySlot final {
    std::array<std::uint8_t, 16> key{};
    std::array<std::uint8_t, 16> id{};  // the library asset id it was built with (big-endian GUID bytes)
    std::string name;                   // the library's name (for messages)
    std::string output;                 // the Point Set Output the effect reads
    std::uint8_t pointKind = 0;         // kLbLibraryPointKindPoints or kLbLibraryPointKindCurve
    std::vector<LibraryColumn> columns; // the library's attribute columns the effect reads (a bound file gives each)
};

// autoDestroyWhenIdle cannot end an effect whose root has GPU work without a known end (#290): what its player says.
inline constexpr const char* kLbNoLongestLifetime = "GPU particles or a fluid at the effect root have no known longest lifetime, so the effect "
    "cannot end automatically when idle. Give them one, or turn that setting off and call Finish or Stop.";

struct SpawnablePackage final {
    std::uint32_t packageVersion = 0;
    // #141: the editor asset (.lfxproj) the package was exported from, as big-endian GUID bytes; all zero when the
    // package carries none (never saved, a live preview, a hand-built package). Asset overrides are keyed by it.
    std::array<std::uint8_t, 16> assetId{};
    // #97: the engine id the package was exported for ("Unreal", "Unity", "Godot", or an engine added by a
    // definition file); empty when the package is not engine-specific. Hosts refuse a package for another engine.
    // It follows the 24-byte header (u32 length, UTF-8), so with no engine autoDestroyWhenIdle is byte 28.
    std::string targetEngine;
    bool autoDestroyWhenIdle = true;
    bool hasDeferredSignals = false;
    bool hasChildDeferredSignals = false;
    bool dynamicEmissionKeepAlive = false;
    // #147: 0 = one simulation step per advance (the frame delta); 30/60/120 = fixed steps of 1/rate s of effect
    // time, at most fixedStepMaxSteps (1-16) per advance; time beyond that is dropped.
    std::uint16_t fixedStepRate = 0;
    std::uint8_t fixedStepMaxSteps = 0;
    // #419: the seconds of effect time run in the first advance (0 = none), in steps of 1/warmupRate s, or of the fixed
    // step when the effect has one.
    std::uint16_t warmupRate = 0;
    double warmupTime = 0;
    // #416: the effect's own seed, which its root starts with until the game gives another (0 unless one is typed), and
    // where the engine is to take another one from at the start of a play.
    std::uint32_t seed = 0;
    PackageSeedSource seedSource;
    std::vector<SystemSeed> systemSeeds; // CPU and GPU systems that do not follow it, sorted by id
    // #251: the compiler's static cost weight (0 = none): orders the first frames before measured time exists.
    std::uint64_t costWeight = 0;
    // #290: an effect that ends by itself keeps its root this long after emission ends, for GPU particles the CPU cannot
    // count and the children of their events still to come. Not known: some may live forever or a fluid runs there.
    double rootGpuLifetime = 0;
    bool rootGpuLifetimeKnown = false;
    // The same for Finish: after it no child is born, so this is the longest own life of any root GPU particle.
    double rootGpuFinishLifetime = 0;
    bool rootGpuFinishLifetimeKnown = false;
    bool rootGpu = false; // The block is there: the root has GPU particles or fluids.
    std::optional<std::array<std::uint8_t, 16>> onStartNodeId;
    std::optional<std::array<std::uint8_t, 16>> onDestroyNodeId;
    double rootTrailSeconds = 0; // #654: as of a template
    std::optional<std::array<std::uint8_t, 16>> rootLifeNodeId; // #369: the effect's own Life Time, in seconds
    std::vector<SpawnablePackageGameIoPort> gameIoPorts;
    std::vector<SpawnablePackageGlobal> globals; // #290: in ascending port order
    std::vector<std::uint8_t> groupNames; // #376: the block as stored, empty without one; read only for messages
    std::vector<std::uint8_t> parentBytecode;
    std::vector<std::uint8_t> rootRenderConfiguration;
    std::vector<std::uint8_t> rootGpuBlock;
    std::vector<std::uint8_t> cpuPrograms;
    std::vector<SpawnablePackageTemplate> templates;
    std::vector<SpawnablePackageDestroyRoute> destroyRoutes;
    std::vector<SpawnablePackageSignalRoute> signalRoutes;
    std::vector<SpawnablePackageValueRoute> valueRoutes; // #369
    // #203: what the effect references, reads and publishes; empty when the package carries no table.
    std::vector<SpawnablePackageDependency> dependencies;
    // #215: the package's Point Set library sources (held in the process library registry while the package lives)
    // and its soft library slots, whose .lfxpts files the engine must register before an instance can start.
    std::vector<std::shared_ptr<const std::vector<std::uint8_t>>> pointSetLibraries;
    std::vector<SpawnablePackageLibrarySlot> softLibraries;
    // #351: the models that move from a texture, which the render configurations name by key. Packages with the same file share it.
    struct VertexAnimation final {
        std::array<std::uint8_t, 16> key{};
        std::shared_ptr<const vertex_animation::Animation> animation;
    };
    std::vector<VertexAnimation> vertexAnimations;
    std::shared_ptr<ValueNotes> valueNotes = std::make_shared<ValueNotes>(); // #581: told while it plays
};

// #376: the name of a Spawnable Group for a message, its owners before it ("Rocket / Burst"); its id as text when the
// package has no name for it. NodeNotFound: no such group.
LIBERA_RUNTIME_CORE_API auto spawnableGroupName(const SpawnablePackage& package, const std::uint8_t containerId[16], std::string& out)
    -> Result;

// Loads an LFXP package without engine or JSON dependencies, and checks the blocks of its scopes (LbPackageBlock.h). The output
// changes only on success.
LIBERA_RUNTIME_CORE_API auto loadSpawnablePackage(
    const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out) noexcept -> Result;

// The reading for bytes that an engine's import has checked (packageMayBeImported) and that the engine has kept since, as its asset. It leaves out the
// one check that is made of every byte: that each embedded library has the content its key says. All else is checked as above, so damaged bytes are
// refused or play as they are. Whoever has the bytes from elsewhere (a live preview, a game's own file) uses loadSpawnablePackage.
// Both: effects with the same library share it by its key. One that has other data under a key that is in use is refused; problem then names both
// effects, this one by name.
struct PackageReading final
{
    std::string_view name{};        // of the effect, for the message
    std::string* problem = nullptr; // what a refusal has to say beside its result, or left empty
};
LIBERA_RUNTIME_CORE_API auto loadImportedPackage(
    const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out, const PackageReading& reading = {}) noexcept -> Result;
LIBERA_RUNTIME_CORE_API auto loadSpawnablePackage(
    const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out, const PackageReading& reading) noexcept -> Result;

// How many packages this process has read so far, for a test: an effect is read once, however often it starts or is asked.
LIBERA_RUNTIME_CORE_API auto packageReadings() noexcept -> std::uint64_t;

}
