#pragma once

#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Render Graph (#94). A renderer's Render Graph is an ordinary VFX VM program
// with a host-sampled input table and a declared output table ("LFRG" binary).
// It is evaluated per Renderer x View x Particle, never writes simulation state
// and is independent of any engine: an engine only supplies the view, the draw
// context and particle attributes, then reads the renderer's declared output
// slots (for example Sprite: position, right, up, size, color). New renderer
// types need no Core change: their outputs are discovered from the binary.
namespace liberafx {

// Host conversion declared per output slot. Matches the C# RenderGraphSpace.
enum class RenderGraphSpace : std::uint8_t { None = 0, Position = 1, Direction = 2, Vector = 3, Length = 4 };

// Where a Render Graph input is sampled from. Matches the C# RenderGraphInputSource.
// ViewProjection (#124) is the Render View's projection, one Float4 (see RenderProjection). Clock (#562) is one number of ScopeClock::shared.
enum class RenderGraphInputSource : std::uint8_t {
    Particle = 0, ParticleCustom = 1, ViewRow = 2, DrawRow = 3, ViewProjection = 4, Clock = 5
};

// #562: the clocks of the scope that a renderer draws (the effect or a Spawnable instance), at the last step (SpawnableHost::scopeClock).
struct ScopeClock {
    static constexpr std::uint32_t kLbShared = 5;
    double age = 0;                        // seconds that the scope has run: Time and Instance Age
    double effectAge = 0, realEffectAge = 0; // "real": without the time scale
    double realAge = 0;
    double frameDelta = 0;                 // of the last step
    double normalizedAge = 0;              // 0..1 of the scope's Life Time; 0 without one
    // The values but the age, by the index of an input (RenderGraphInputSource::Clock) and of a shader's uniform.
    template <class Number> void shared(Number out[kLbShared]) const noexcept
    {
        const double values[kLbShared]{effectAge, realEffectAge, realAge, frameDelta, normalizedAge};
        for (auto index = 0u; index < kLbShared; ++index) out[index] = static_cast<Number>(values[index]);
    }
};

// The camera projection of a view (#124, docs/design/camera-views.md): four doubles
// (mode, vertical size, aspect, near). Mode 0 perspective: vertical size is the vertical field of
// view in radians (0 < fov < pi). Mode 1 orthographic: vertical size is the full view height.
// Aspect is width / height (> 0); near is the near plane distance (>= 0). In effect space the
// height and near are metres; a host projection (renderProjectionFromHost) uses host units.
enum class RenderProjectionMode : std::uint8_t { Perspective = 0, Orthographic = 1 };
inline constexpr std::size_t kLbRenderProjectionLanes = 4;
// What an evaluator reads before the engine sets a view: 90 degrees, square, 0.1 m near.
inline constexpr double kLbDefaultRenderProjection[kLbRenderProjectionLanes]{0, 1.5707963267948966, 1, 0.1};
LIBERA_RUNTIME_CORE_API bool validRenderProjection(const double projection[4]) noexcept;

// Particle attribute indices of RenderGraphInputSource::Particle (C# RenderGraphContract.ParticleAttributes).
// #127: Rotation is the roll in radians (sprites roll their facing axes by it); Orientation is the
// particle's quaternion (x, y, z, w) in simulation space, normalized on read (a zero one reads identity).
// #128: Tangent is a ribbon point's direction along its strip (simulation space; the draw matrix turns it and
// the evaluator normalizes it; zero stays zero). Only ribbon hosts fill it; other particles leave it zero.
enum class RenderParticleAttribute : std::uint8_t {
    Position = 0, LocalPosition = 1, Velocity = 2, Color = 3, Size = 4,
    Age = 5, Life = 6, NormalizedAge = 7, Id = 8, Seed = 9, Rotation = 10, Orientation = 11, Tangent = 12
};

// One particle as simulated (simulation space). The evaluator derives world
// position/velocity with the draw matrix and applies the draw scale to size.
struct RenderParticle final {
    double position[3]{};
    double velocity[3]{};
    double color[4]{1, 1, 1, 1};
    double size[2]{1, 1};
    double age = 0;
    double life = 0;
    std::uint64_t id = 0;
    // #127: roll in radians and the orientation quaternion (x, y, z, w), both in simulation space.
    double rotation = 0;
    double orientation[4]{0, 0, 0, 1};
    // #128: a ribbon point's strip direction (libera_ribbon_tangents); zero for other renderers.
    double tangent[3]{};
    // #562: the particle's own random value, 0 to 1 (Render Particle Seed, and Random in a material), as a GPU particle has it.
    double random = 0;
};
static_assert(sizeof(RenderParticle) == 192, "RenderParticle ABI size must match LiberaRenderParticle.");

// #487: particles that agree, bit for bit, in everything but age, life, id, tangent and their custom values, as the line ends that meet
// at one point do. What a graph makes only from the common values is then computed once for each group. particle -> group
// (0..count - 1) and group -> one of its particles.
struct RenderParticleGroups final {
    const std::uint32_t* group = nullptr;
    const std::uint32_t* first = nullptr;
    std::size_t count = 0;
};

// How many steps of a graph run once a call, once a group and once a particle (all 0 when it does not run in blocks).
struct RenderGraphStepCounts final {
    std::uint32_t once = 0, group = 0, particle = 0;
};

struct RenderGraphOutput final {
    char id[64]{};
    std::uint8_t width = 0;
    RenderGraphSpace space = RenderGraphSpace::None;
    std::uint32_t offset = 0;
};

// Immutable, validated LFRG program. Shareable across threads and evaluators.
class LIBERA_RUNTIME_CORE_API RenderGraphProgram final {
public:
    static Result load(const void* bytes, std::size_t size, std::shared_ptr<const RenderGraphProgram>& out) noexcept;
    ~RenderGraphProgram();
    std::size_t outputCount() const noexcept;
    const RenderGraphOutput* output(std::size_t index) const noexcept;
    // Index of the slot with this id, or -1.
    std::ptrdiff_t find(const char* id) const noexcept;
    // Doubles per evaluated particle; outputs are packed at their offsets.
    std::uint32_t stride() const noexcept;
    // Highest custom attribute slot read plus one (0 when none is read).
    std::uint32_t customSlotCount() const noexcept;
    // The custom attribute slots that are read, ascending, each once.
    const std::vector<std::uint32_t>& customSlots() const noexcept;
    bool readsParticleAttribute(RenderParticleAttribute attribute) const noexcept;
    bool readsView() const noexcept;
    // The graph reads a clock: the engine gives the evaluator the clocks (setClock). Others need none.
    bool readsTime() const noexcept;

    struct Impl;
    const Impl& impl() const noexcept { return *impl_; }

private:
    explicit RenderGraphProgram(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// Single-thread evaluator owning one VM instance. Create one per thread that
// evaluates (for example the render thread proxy). Not reentrant.
// #151: why an evaluator runs its Render Graph one particle at a time instead of in blocks of 32 (None = blocks).
// Both give the same bits; blocks are several times faster. docs/design/cpu-particle-speed.md, "Fix 2a".
enum class RenderGraphBatchFallback : std::uint8_t {
    None = 0,
    Disabled,       // setBatching(false)
    StatefulGraph,  // Enum Select, logical nodes or branch guards keep per-instance state
    NodeKind,       // a node kind that keeps per-instance state (Phase Time, Current Phase, Branch Time, Signal)
    Operation,      // a VM operation without a block kernel
    CustomNode,     // a custom node with state or set-up, or without a descriptor
    InputNode,      // an input whose parameter is not a plain float (Int32, Channel) or sits on a custom node
    Columns,        // the graph needs more columns than a block holds, or reads words no node defined
    Output,         // an output whose words are not one value
    InstanceState,  // debug hooks, curve overrides or a pending time context on the evaluator's instance
    OutOfMemory,
};
// The enumerator's name ("None", "StatefulGraph", ...); "Unknown" past the last.
LIBERA_RUNTIME_CORE_API const char* renderGraphBatchFallbackName(RenderGraphBatchFallback reason) noexcept;

class LIBERA_RUNTIME_CORE_API RenderGraphEvaluator final {
public:
    static Result create(std::shared_ptr<const RenderGraphProgram> program,
                         std::unique_ptr<RenderGraphEvaluator>& out) noexcept;
    ~RenderGraphEvaluator();
    const RenderGraphProgram& program() const noexcept;
    // The view's camera in effect world space: row-major, column-vector matrix
    // whose columns are Right, Up, Forward and Position; and its projection in
    // effect space (RenderProjection layout: orthographic height and near in metres).
    Result setView(const double cameraToWorld[16], const double projection[4]) noexcept;
    // Simulation space to effect world space, and the renderer's draw scale.
    Result setContext(const double drawMatrix[16], double drawScale) noexcept;
    // The host quality snapshot read by Scalability / Quality Tier nodes. Without
    // one (or when availability is not Known) the graph reads High, like other VM
    // programs. Engines call it once per frame next to setView/setContext.
    // SpawnableHost::hostQuality carries the effect's Finish State too; a snapshot from elsewhere resets it.
    Result setQuality(const HostQualitySnapshot& snapshot) noexcept;
    Result setFinishState(const EffectFinishState& state) noexcept; // #290, after setQuality
    // #368, #562: what Time and the ages read, as on GPU particles: the clocks of the drawn scope (SpawnableHost::scopeClock).
    // 0 until set. An engine calls it only where program().readsTime().
    Result setClock(const ScopeClock& clock) noexcept;
    // Evaluates count particles. custom holds customStride doubles per particle
    // (customStride >= program().customSlotCount(); may be null when 0).
    // out receives count * program().stride() doubles in effect space.
    // groups (may be null) saves work and never changes a result.
    Result evaluate(const RenderParticle* particles, std::size_t count,
                    const double* custom, std::size_t customStride, double* out,
                    const RenderParticleGroups* groups = nullptr) noexcept;
    // #151: evaluate runs blocks of 32 particles when the graph allows it, with the same bits as one at a time.
    // batchFallback says why it does not (InstanceState is decided per evaluate call). setBatching(false) forces
    // one particle at a time (tests and benchmarks compare the two).
    RenderGraphBatchFallback batchFallback() const noexcept;
    void setBatching(bool enabled) noexcept;
    RenderGraphStepCounts stepCounts() const noexcept;

    struct Impl;

private:
    explicit RenderGraphEvaluator(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

// Converts a host camera (row-major, column vectors) to the Render View matrix.
// The columns are the camera's Right, Up and Forward unit directions and its
// Position, in host world space and host units, whatever the engine's camera
// convention (Unreal: Y, Z, X of the view rotation; Godot: x, y, -z; Unity: x,
// y, z). The result has the same columns in effect space (#126: any effect axes).
// effectOrigin (#144 stage 5): the effect's origin O (SpawnableHost::origin); the Position column becomes relative
// to it, like every value inside the effect. Null = O at zero.
LIBERA_RUNTIME_CORE_API Result renderViewFromHost(const CoordinateBasis& basis,
    const double hostCameraToWorld[16], double out[16], const double* effectOrigin = nullptr) noexcept;

// Converts a host projection (orthographic height and near in host units) to effect space
// (metres, dividing by the basis' unitsPerMetre). Angles and aspect are unchanged.
LIBERA_RUNTIME_CORE_API Result renderProjectionFromHost(const CoordinateBasis& basis,
    const double hostProjection[4], double out[4]) noexcept;

// Converts evaluated outputs of count particles from effect space to host space
// in place, by each slot's declared RenderGraphSpace. Colours and None slots are unchanged.
// effectOrigin (#144 stage 5): O is added to Position slots in double before the conversion. Null = zero.
LIBERA_RUNTIME_CORE_API Result convertRenderOutputsToHost(const RenderGraphProgram& program,
    const CoordinateBasis& basis, double* values, std::size_t count, const double* effectOrigin = nullptr) noexcept;
}
