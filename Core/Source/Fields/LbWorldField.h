#pragma once
#include "LbTagList.h"
#include "liberafx/engine/Host/LbKeptLists.h"
#include "../Collision/LbSceneDepthCollide.h"
#include "liberafx/engine/Fields/LbField.h"
#include "../Package/LbBake.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// World Field (#82, world-layers.md W2): Fields that span every effect instance
// in one EffectWorld. At the start of each frame (before any host ticks) the
// world collects every tagged CPU particle system and every published field of
// every instance into a read-only snapshot. Hosts then sample it while they run,
// possibly on worker threads, so the result never depends on execution order.
namespace liberafx::world_field
{
enum class Kind : std::uint8_t
{
    None = 0, // only in a binding: a Field that gives nothing now
    CollectParticles = 1,
    PublishAttractor = 2,
    CollectFields = 3,
    // W7a: shapes the engine registers (Libera Field Source components): spheres,
    // capsules and boxes with tags and velocity, read by signed distance.
    CollectExternal = 4,
    // Field kinds (docs/design/field-kinds.md, package v11). Derived Fields lower to CollectParticles
    // (a Ribbon over the effect's own particles or Topology Points), so they need no kind of their own.
    Composite = 5,  // other Fields of the table combined: first, then each step folds one more in
    Procedural = 6, // a formula of the position: noise, a gradient between two points, or radial
    Simulation = 7, // a velocity grid the consumer steps every bind (advected, diffused; Fluid also projects)
    // Fluid Field (field-kinds.md §7.1): the coarse velocity and density grids the engines read back from
    // tagged Fluid 2D / 3D simulations, matched by tags like Collect Libera Particles.
    CollectFluids = 8,
    // SDF Field (#111, docs/design/sdf.md): a signed distance to analytic shapes or a baked grid, sampled like
    // the External shapes (distance, outward normal, nearest surface point).
    Sdf = 9,
    // Particle Field (#120, field-kinds.md §10.6): one particle system's density, velocity or custom attribute
    // gathered into a grid (fixed-point cloud-in-cell, liberafx/engine/Fields/LbParticleField.h). Read like a Fluid Field grid.
    Gather = 10,
};

enum class GatherSource : std::uint8_t
{
    Cpu = 0, // a CPU particle system of the scope, carrying the Field's internal tag (captured at the frame start)
    Gpu = 1, // a GPU particle system: the engine gathers on the GPU and hands the grid back (2-3 frames late)
};

enum class SdfForce : std::uint8_t
{
    Repel = 0,   // out along the normal
    Attract = 1, // toward the surface, holding at hover metres outside it
    Flow = 2,    // along the surface: direction projected onto the tangent plane
    None = 3,
};

enum class SdfOp : std::uint8_t
{
    Union = 0,
    Subtract = 1,
    Intersect = 2,
    SmoothUnion = 3,
    SmoothSubtract = 4,
    SmoothIntersect = 5,
};

enum class SdfPrimitive : std::uint8_t
{
    Sphere = 0,  // size.x = radius
    Box = 1,     // size = half size
    Capsule = 2, // size.x = radius, size.y = half length along local Y
    Torus = 3,   // size.x = major radius, size.y = minor radius, in the local XZ plane
    Plane = 4,   // the local XZ plane, normal +Y
    Grid = 5,    // distances in cells (#513, docs/design/shape-fields.md)
};

// One shape of an SDF Field, in the Field's local space (offset = its origin in the effect).
struct SdfShape final
{
    SdfOp op = SdfOp::Union;
    SdfPrimitive primitive = SdfPrimitive::Sphere;
    double smooth = 0;
    std::array<double, 3> center{};
    std::array<double, 4> rotation{0, 0, 0, 1}; // unit quaternion xyzw, local shape -> field
    std::array<double, 3> size{0.5, 0.5, 0.5};
    std::shared_ptr<const bake::Data> grid; // Grid: a one-channel LFBK Sdf with cubic cells
    std::uint32_t gridKey = 0;              // sdfGridKey of it
};
inline constexpr std::size_t kLbMaxSdfShapes = 32;
// Of one grid along an axis, and of all grids of a Field.
inline constexpr std::int64_t kLbMaxSdfAxisCells = 256, kLbMaxSdfCells = 262144;

enum class CompositeOp : std::uint8_t
{
    Add = 0,      // forces add up; influence is the strongest
    Multiply = 1, // A masked by B's influence
    Blend = 2,    // A to B by the blend (or the weight Field's influence)
    Max = 3,      // the sample with the stronger influence
    Min = 4,      // the sample with the weaker influence
    Carry = 5,    // everything before this step is read where the velocity of b has carried it from (Carry Field, #455)
};

// The answer of a Field that masks (Multiply, its b) or weighs (Blend, its weight).
enum class CompositeBy : std::uint8_t
{
    Influence = 0,
    Density = 1,
    Temperature = 2,
};

inline constexpr std::uint32_t kLbNoField = 0xffffffffu;
// One reading of a Composite Field: result = op(result, sample of b), at what weight answers (Blend) when
// weight is a Field, else at blend. b and weight are never Composite (the compiler flattens chains through A).
// Carry: blend is its seconds, and the bind sets phase, how far it is through them (0..1), and turn, how often it
// went through them. At most one step of a list is a
// Carry, as everything before it is read twice.
struct CompositeStep final
{
    CompositeOp op = CompositeOp::Add;
    std::uint32_t b = 0, weight = kLbNoField;
    double blend = 0.5;
    CompositeBy by = CompositeBy::Influence;
    double phase = 0;
    std::uint32_t turn = 0;
};
inline constexpr std::size_t kLbMaxCompositeSteps = 8;
inline constexpr double kLbMaxCarrySeconds = 60;

enum class Pattern : std::uint8_t
{
    Noise = 0,    // curl noise force (divergence-free), FBM influence
    Gradient = 1, // 0 at offset to 1 at offset + end, pushing along end
    Radial = 2,   // from offset outward, (1 - d / radius)^falloff
};

enum class Solver : std::uint8_t
{
    Velocity = 0, // advected and diffused wind that decays
    Fluid = 1,    // also made divergence-free each step (swirls instead of piling up)
    Baked = 2,    // plays a baked Field Sequence (LFBK, docs/design/bake.md) instead of stepping
};

// Published Fields (world-layers.md §4.6): the core of the Field and how it pushes.
enum class PublishShape : std::uint8_t
{
    Sphere = 0, // a point core: the reach is the radius around it
    Box = 1,    // a box core (half size = extent): the reach is the radius outside it
    Capsule = 2, // a segment core along the effect's Y (half length = extent[1]): the reach is the radius around it
};

enum class ForceMode : std::uint8_t
{
    Attract = 0,   // toward the core
    Direction = 1, // along a fixed direction (wind)
    Vortex = 2,    // around the direction through the center
};

// How a published Field lives in time, from the start of its effect instance.
enum class TimeShape : std::uint8_t
{
    Always = 0,
    Burst = 1, // full strength for duration seconds, then gone (one impulse for physics)
    Fade = 2,  // fades linearly to zero over duration seconds
};

// How a reader combines several published Fields or external shapes. Only
// order-independent rules, so the result never depends on who wrote first.
enum class Combine : std::uint8_t
{
    Add = 0, // forces add up; influence is the strongest
    Max = 1, // the single strongest wins
    Min = 2, // the single weakest wins
};

enum class ExternalType : std::uint8_t
{
    Sphere = 0,  // extent.x = radius
    Capsule = 1, // extent.x = radius, extent.z = half length of the segment along axis z
    Box = 2,     // extent = half size along the three axes
};

// How collected particles are read: as separate points, or as ribbons that
// connect consecutive particle ids of each system (birth order, like a trail).
enum class Shape : std::uint8_t
{
    Points = 0,
    Ribbon = 1,
};

enum class QueryMode : std::uint8_t
{
    Any = 0,
    All = 1,
    None = 2,
};

// Whose a source, a published Field or a reader is ("this effect"): the host (its address), and in it the instance of a
// placed effect with Fields of its own (#377: its scope tag; 0 = the effect that the host plays).
struct EffectId final
{
    constexpr EffectId(std::uintptr_t hostOf = 0, std::uint64_t placedIn = 0) noexcept : host(hostOf), placed(placedIn) {}
    std::uintptr_t host;
    std::uint64_t placed;
    constexpr bool operator==(const EffectId &other) const noexcept { return host == other.host && placed == other.placed; }
    constexpr bool operator!=(const EffectId &other) const noexcept { return !(*this == other); }
};

// Row-major 4x4 with column vectors: translation at [3], [7], [11].
using Matrix = std::array<double, 16>;
inline constexpr Matrix kLbIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

// A number of a Field that a node gives (docs/design/field-inputs.md). The package names them by these values.
enum class Number : std::uint8_t
{
    Radius = 1, Strength, Offset, Extent, Shell, Growth, Delay, Direction, Duration, Linger, Forget, Flow, Swirl, Hover,
    Frequency, Octaves, Speed, Seed, End, Falloff, Decay, Diffusion, FullDensity,
    Seconds, Blend, // of the step `index`: a Carry's, a Blend's
    ShapeSmooth, ShapeCenter, ShapeRotation, ShapeSize, // of the SDF shape `index`; the rotation in degrees
};
struct LiveNumber final
{
    Number number = Number::Radius;
    std::uint8_t index = 0;
    std::array<std::uint8_t, 16> node{}, card{}; // the node that gives it, and the card that it belongs to
};
// What a Field remembers of its own past. The scope that owns it keeps it; a reader in a scope below takes it over.
struct Play final
{
    double age = -1; // of its owner at the last capture; below 0: none yet
    bool begun = false, over = false; // a Primitive Field: its Delay has passed; its Duration has
    bool pushed = false;              // §4.6: a Burst with physics sent its impulse
    bool changed = false;             // the pattern did not always move as it does now: moved and movedFrom count
    double begin = 0;
    double grown = 0, grownFrom = 0; // metres of an earlier Growth, and the age from which the present one counts
    double moved = 0, movedFrom = 0; // the same for a pattern: metres of Speed, or turns of a Carry, in effect time
};

struct Definition final
{
    Kind kind = Kind::CollectParticles;
    QueryMode mode = QueryMode::Any;
    TagList publishTags, queryTags;
    double radius = 1, strength = 1;
    bool excludeSelf = true;
    Shape shape = Shape::Points;
    std::uint32_t maxSources = 4096;
    std::array<double, 3> offset{};
    // Memory (W4, world-layers.md §4.5), Collect Libera Particles only: the
    // Field remembers each collected particle that came within radius of its
    // center (offset): when it came in and in which order. A particle that has
    // been outside (or gone) for longer than forget seconds is forgotten.
    bool memory = false;
    double forget = 0.5;
    // W6-1: GPU particles of the effect read this Field, so each bind also
    // packs the consumer's bindings for upload (see pack()).
    bool gpu = false;
    // #455: something on the CPU of this scope reads this Field (a CPU particle, a Constraint, a Simulation Field), so a
    // fluid that it collects is read back. markReaders sets it, and gpu, on what a Composite or a Simulation reads.
    bool cpu = false;
    // §4.6 (package v8). Publish: core shape and extent (effect space), force
    // mode and direction, time shape and duration, and whether the engine's
    // physics also receives it. Readers (Collect Libera Fields / External): combine.
    PublishShape publishShape = PublishShape::Sphere;
    std::array<double, 3> extent{0.5, 0.5, 0.5};
    ForceMode forceMode = ForceMode::Attract;
    std::array<double, 3> direction{1, 0, 0};
    TimeShape timeShape = TimeShape::Always;
    double duration = 1;
    Combine combine = Combine::Add;
    bool physics = false;
    // Publish: seconds the push stays in the world's shared wind grid after it
    // passes (lingering wind, §4.6); 0 = off.
    double linger = 0;
    // Primitive Field (docs/design/field-kinds.md, package v11): a shell this thick just inside the reach
    // (0 = the whole reach), the reach growing by growth m/s, and delay seconds before the Field starts.
    double shell = 0, growth = 0, delay = 0;
    // Collect Libera Particles: only this instance's own sources (Derived Fields read the effect's own lines).
    // Collect Libera Fluids: the one fluid of the scope that owns this Local Field (#455): a wire from a Fluid 2D / 3D.
    bool selfOnly = false;
    // Curve Field (#105): flow along and swirl around the nearest line (selfOnly collects only).
    double flow = 0, swirl = 0;
    // Line Velocity Field (#350, docs/design/line-velocity-field.md; a selfOnly ribbon): Velocity is that of the nearest
    // place on the lines and Force = Velocity * strength, instead of the pull.
    bool lineVelocity = false;
    // Composite: the first Field, then the folds.
    std::uint32_t first = 0;
    std::vector<CompositeStep> steps;
    // Procedural (offset, radius and strength above): the pattern, noise frequency per metre, octaves,
    // flow speed and seed; the gradient's end (from offset); the radial falloff power.
    Pattern pattern = Pattern::Noise;
    double frequency = 0.5, speed = 0.2, falloff = 1;
    std::uint32_t octaves = 2, seed = 0;
    std::array<double, 3> end{0, 1, 0};
    // Simulation (offset, extent and strength above): the grid of cells this size, how its velocity fades
    // (seconds; 0 keeps it) and spreads (0..1 a step), and the Field whose force drives it (kLbNoField: none).
    Solver solver = Solver::Velocity;
    double cell = 0.5, decay = 1, diffusion = 0.1;
    std::uint32_t source = kLbNoField;
    // Baked solver: the Field Sequence it plays (velocity xyz [+ density] per cell, cubic cells, box in local space).
    std::shared_ptr<const bake::Data> baked;
    // SDF (offset, radius = reach and strength above; direction = Flow's direction): the shapes, the force mode and the hover
    // distance of Attract.
    SdfForce sdfForce = SdfForce::Repel;
    double hover = 0;
    std::vector<SdfShape> sdfShapes;
    // Particle Field (offset, extent, cell and strength above; queryTags[0] = the internal tag of a CPU source): where
    // the particles come from, the channel (liberafx::particle_field::Channel), a CPU source's first custom channel and
    // lane count (Attribute), and the particles a cell that read as Influence 1.
    GatherSource gatherSource = GatherSource::Cpu;
    std::uint8_t gatherChannel = 0, gatherWidth = 0;
    std::uint32_t gatherAttribute = 0;
    double fullDensity = 1;
    // Local Field (#120, field-kinds.md §10): a row of a scope's Local Field graph, never published. Collect Libera
    // Fields and engine queries skip it. localDepth: how many scopes up from this package's scope its owner is
    // (0 = this scope; kLbLocalHidden = this scope cannot read it). localId: its node id.
    bool local = false;
    std::uint8_t localDepth = 0;
    std::array<std::uint8_t, 16> localId{};
    // The numbers above that nodes give. They are written over at each capture; waiting: no node has had a value yet, and the
    // Field gives nothing.
    std::vector<LiveNumber> live;
    bool waiting = false;
    Play play;
};
inline constexpr std::uint8_t kLbLocalHidden = 0xff;

// #455: marks the Fields that others read through a wire: what a Composite folds has the readers of the Composite, and the
// source of a Simulation is read on the CPU. cpuRows: the rows that CPU programs name (kLbNoField: any of them).
void markReaders(std::vector<Definition> &definitions, const std::vector<std::uint32_t> &cpuRows) noexcept;

// How many numbers it has: 1, or 3.
std::uint8_t numberWidth(Number number) noexcept;
// Whether this Field has the number, and it may change during play.
bool numberFits(const Definition &definition, Number number, std::uint8_t index) noexcept;
// Puts the value into its range. False: it was outside, or no number.
bool allowNumber(Number number, double *value) noexcept;
// Writes an allowed number, before passTime. age: of its owner, as there; clock: the effect time of bind.
void setNumber(Definition &definition, Number number, std::uint8_t index, const double *value, double age, double clock) noexcept;
// The numbers and the past of the same Field in the scope that owns it.
void takeNumbers(Definition &reader, const Definition &owner);
// Once at each capture, with the age of the owner: begins a Primitive Field and ends it. Time that goes back starts again.
void passTime(Definition &definition, double age) noexcept;
bool startAgain(Definition &definition, double age) noexcept; // only that; true when it did

// Strength factor of a published Field at effect time `time` (0 when it is gone, or before its delay).
double timeScale(const Definition &definition, double time) noexcept;
// Its reach at effect time `time`: radius and the metres grown since it began, never below 0.
double reachAt(const Definition &definition, double time) noexcept;

bool queryMatches(QueryMode mode, const TagList &query, const TagList &tags) noexcept;
void transformPoint(const Matrix &matrix, const double in[3], double out[3]) noexcept;
// left x right (affine, row 3 kept (0, 0, 0, 1)), in double.
Matrix multiply(const Matrix &left, const Matrix &right) noexcept;
void transformVector(const Matrix &matrix, const double in[3], double out[3]) noexcept;
bool invert(const Matrix &matrix, Matrix &inverse) noexcept;

// Points of one tagged CPU particle system, in world space.
struct SourceSet final
{
    EffectId instance;
    std::uintptr_t system = 0; // identifies the particle system within the instance
    const TagList *tags = nullptr;
    std::vector<double> points;
    std::vector<std::uint64_t> ids; // one per point
    // #103 carried colour: RGBA8 (packColor) per point; empty means white.
    std::vector<std::uint32_t> colors;
    // W6-3: set when a Collect Libera Particles definition matched this source in a
    // bind (GPU sources reduce and read back only while something collects them).
    bool *collected = nullptr;
    // #350: 3 a point (Field space, m/s) when a Line Velocity Field reads this source, else empty.
    std::vector<double> velocities;
    // Particle Field (§10.6): per Field table row this source feeds, 3 values a point (effect-world velocity or a
    // custom attribute), captured with the points.
    std::vector<std::pair<std::uint32_t, std::vector<double>>> gatherValues;
};

// Particle Field (§10.6): a GPU particle system's grid for one Field table row, gathered on the GPU and read back by
// the engine (liberafx::particle_field::kLbWordsPerCell fixed-point words a cell, x fastest).
struct ParticleGrid final
{
    EffectId instance;
    std::uint32_t field = 0;
    std::array<std::uint32_t, 3> dims{};
    std::vector<std::uint32_t> cells;
    bool *collected = nullptr; // set when a Particle Field definition took it in a bind
};

inline constexpr std::uint32_t kLbNoFieldRow = 0xFFFFFFFFu;
// A published Field this frame, in world space. axes are unit vectors.
struct Attractor final
{
    EffectId instance;
    const TagList *tags = nullptr;
    std::array<double, 3> position{};
    double radius = 1, strength = 1;
    PublishShape shape = PublishShape::Sphere;
    std::array<std::array<double, 3>, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    std::array<double, 3> extent{};
    ForceMode forceMode = ForceMode::Attract;
    std::array<double, 3> direction{1, 0, 0};
    double linger = 0;
    std::vector<std::uint32_t> *tooLargeToLinger = nullptr; // the publisher's: takes `row` when the wind grid refuses the Field
    double shell = 0; // 0 = the whole reach
    // The definition that published it: a Composite of the same effect reads its own Primitive Fields directly.
    const Definition *definition = nullptr;
    // Its row in the effect's Field table, which every scope has: a group reads the one that the root published.
    std::uint32_t row = kLbNoFieldRow;
    bool local = false; // a Local Field (#120): only its own consumer reads it
};

// A tagged engine fluid this frame (§7.1): a coarse grid, cell centers at grid coordinates i + 0.5.
// cells: 4 floats a cell (velocity xyz along the world axes in m/s, density), x fastest; empty: it stands still. When
// `packed`, the fourth holds density and temperature (gpu::packFluidCell).
// The CPU reads these cells. A GPU reader gets the grid by a copy on the GPU (#455): `grid` names it in the whole process
// (0: the engine makes none), and the block of a reader only keeps a place for gpuDims cells.
struct Fluid final
{
    EffectId instance;
    TagList tags;
    Matrix worldToGrid = kLbIdentity; // world position -> continuous grid coordinates (0..dims)
    std::array<std::int64_t, 3> dims{};
    std::vector<float> cells;
    bool packed = false;
    std::uint64_t scope = 0; // the instance of a Spawnable Group that it plays in (its scope tag; 0 = the root)
    std::uint32_t *readers = nullptr; // takes FluidReader bits when a Collect Libera Fluids definition took it in a bind
    std::uint32_t grid = 0;
    std::array<std::uint32_t, 3> gpuDims{};
    std::array<double, 3> shift{}; // from the fluid's effect space to this frame's Field space (O - F)
};
inline constexpr std::uint32_t kLbMaxFluidsPerField = 8;

// A shape the engine registered (W7a), in world space. axes are unit vectors.
// #100 (actor-field.md): strength multiplies the reader's; channels go to readers from the nearest
// shape; ignored lists the effect instances (host addresses) that never collect it.
struct External final
{
    const TagList *tags = nullptr;
    const std::vector<std::uintptr_t> *ignored = nullptr;
    ExternalType type = ExternalType::Sphere;
    std::array<double, 3> center{}, extent{}, velocity{};
    std::array<std::array<double, 3>, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    double strength = 1;
    std::array<double, 4> channels{};
};

// What a published Field with physics sends to the engine (§8, part 3), world space.
// impulse: one instant push (Burst); otherwise a force for this frame.
struct PhysicsEvent final
{
    std::array<double, 3> position{}, direction{};
    double radius = 1, strength = 0;
    ForceMode forceMode = ForceMode::Attract;
    bool impulse = false;
    EffectId instance{};
};

// Signed distance from p to an external shape (negative inside), with the
// outward normal and the nearest surface point.
double signedDistance(const External &shape, const double p[3], double normal[3], double nearest[3], double centre = 0) noexcept;

// What one Field definition of one consumer resolved to this frame.
struct Binding final
{
    Kind kind = Kind::CollectParticles;
    double radius = 1;
    bool truncated = false;
    std::size_t leftOut = 0; // CollectParticles: the points beyond Max Sources, when truncated
    // CollectParticles: world points in a uniform grid with cell size = radius.
    std::vector<double> points;
    std::array<double, 3> origin{};
    double cell = 1;
    std::array<std::int64_t, 3> dims{};
    std::vector<std::uint32_t> cellStart, cellItems;
    // Memory, Points shape: per point, its capture order among the captured
    // (kLbNotCaptured when outside) and the time it was captured.
    std::vector<std::uint32_t> captureRank;
    std::vector<double> capturedAt;
    // CollectParticles, Points shape: the carried colour of each point (packColor).
    std::vector<std::uint32_t> colors;
    double time = 0;
    // CollectParticles, Ribbon shape: polylines of consecutive ids.
    Shape shape = Shape::Points;
    field::PolylineIndex polyline;
    // Line Velocity Field (#350): 8 floats a segment (velocity at a.xyz, 0, at b.xyz, 0); empty for every other Field.
    std::vector<float> lineVelocities;
    // CollectFields.
    std::vector<Attractor> attractors;
    // CollectFields: the lingering wind of the matching tags as a dense block
    // (cell centers at origin + (i + 0.5) * cell), added to Force by trilinear lookup.
    std::array<double, 3> lingerOrigin{};
    double lingerCell = 1;
    std::array<std::int64_t, 3> lingerDims{};
    std::vector<float> linger; // xyz per cell, x fastest
    // CollectExternal. forceMode: Attract = out along the normal, Vortex = around the shape's axis (#100).
    std::vector<External> externals;
    ForceMode forceMode = ForceMode::Attract;
    double strength = 1;
    Combine combine = Combine::Add;
    // Derived Field (selfOnly Collect Libera Particles): Force pulls toward the nearest point / line,
    // (direction * strength + tangent * flow + (tangent x direction) * swirl) * influence (pack flag 4, words 21
    // flow and 22 swirl; flow and swirl are a Curve Field's, #105). Other collects leave Force at 0.
    bool pulls = false;
    double flow = 0, swirl = 0;
    // Composite: copied from the definition.
    std::uint32_t first = 0;
    std::vector<CompositeStep> steps;
    // Procedural: origin = offset in the bind's world; end = the gradient vector there.
    Pattern pattern = Pattern::Noise;
    std::array<double, 3> end{};
    double frequency = 0.5, speed = 0.2, falloff = 1;
    std::uint32_t octaves = 2, seed = 0;
    // Simulation: the velocity grid as the linger block above (lingerOrigin / lingerCell / lingerDims / linger).
    // CollectFluids: the matching fluids of this frame (shared: the frame keeps them alive). Gather: its one grid.
    std::vector<std::shared_ptr<const Fluid>> fluids;
    std::uint32_t otherEffects = 0; // bit i: fluids[i] plays in another effect (#455)
    bool gpu = false;               // Definition::gpu: the block keeps room for the grids of the fluids
    // SDF: world-to-local rows 0..2, world metres per local metre, Flow's world direction (unit), and how far from a place the
    // distances lie that its normal is made of (local metres).
    std::array<double, 12> sdfWorldToLocal{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    double sdfScale = 1, hover = 0, sdfStep = 1e-3;
    std::array<double, 3> sdfDirection{1, 0, 0};
    SdfForce sdfForce = SdfForce::Repel;
    std::vector<SdfShape> sdfShapes;

    KeptLists kept;
    // #388: as a new one, with the memory of the lists that are filled in every frame.
    void reuse() noexcept;
};

inline constexpr std::uint32_t kLbNotCaptured = 0xffffffffu;

struct MemoryKey final
{
    EffectId instance;
    std::uintptr_t system = 0;
    std::uint64_t id = 0;
    bool operator==(const MemoryKey &other) const noexcept
    {
        return instance == other.instance && system == other.system && id == other.id;
    }
};

struct MemoryKeyHash final
{
    std::size_t operator()(const MemoryKey &key) const noexcept
    {
        auto h = std::hash<std::uint64_t>{}(key.id);
        h ^= std::hash<std::uintptr_t>{}(key.instance.host) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h ^= std::hash<std::uintptr_t>{}(key.system) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }
};

// What one Field with memory remembers, kept by its consumer across frames.
// captured* describe the particles inside the Field this frame, in capture
// order (the Field topology reads them).
struct Memory final
{
    struct Entry final
    {
        double capturedAt = 0, lastSeen = 0;
        std::uint64_t order = 0;
        std::uint64_t binding = 0; // the last bind (Memory::binding) that found it inside, and its rank there
        std::uint32_t rank = 0;
    };
    std::unordered_map<MemoryKey, Entry, MemoryKeyHash> entries;
    std::uint64_t nextOrder = 1;
    std::uint64_t binding = 0; // counts the binds; never goes back
    double time = 0;
    bool started = false;
    std::vector<double> capturedPoints; // effect space, xyz
    std::vector<double> capturedAt;
    std::vector<std::uint64_t> capturedOrder; // stable, increasing with capture order
    std::vector<std::uint32_t> capturedColors; // #654 packColor: of the particle now, for the lines that are drawn through them
    std::array<double, 3> center{};          // effect space
    // Simulation Field: the velocity grid (xyz per cell, x fastest) and the time it was last stepped.
    std::vector<float> velocity;
    std::array<std::int64_t, 3> velocityDims{};
    double velocityTime = 0;
    void clear() noexcept;
};

// Ribbon shape: a place with more segments than this in reach reads as outside (WorldField.lsl has the same number), so that
// one dense ribbon does not stall the frame. The CPU tells it where it samples (Sample::overBudget). The GPU cannot tell, so
// what it reads is looked at when it is packed (#559): the segments in reach of the densest place when they are too many,
// else 0. Whether a particle is there is not known.
inline constexpr std::size_t kLbMostSegmentsInReach = 4096;
auto crowdedSegments(const Binding &binding) noexcept -> std::size_t;
auto crowdedText(const Definition &definition, std::size_t segments) -> std::string;
// What its author reads when a Collect Libera Particles, a Derived Field or a Line Velocity Field leaves points out (#559).
auto leftOutText(const Definition &definition, std::size_t points) -> std::string;

// A consumer's view: its bindings (one per definition, same order) and the
// effect-to-world matrix used to move particle positions into world space.
struct View final
{
    const std::vector<Binding> *bindings = nullptr;
    Matrix world = kLbIdentity, inverse = kLbIdentity;
};

struct Sample final
{
    double influence = 0, inside = 0, distance = 0, count = 0;
    double direction[3]{}, nearest[3]{}, force[3]{};
    // Ribbon shape: 0..1 along all collected ribbons, and their direction there.
    double along = 0, tangent[3]{};
    // Ribbon shape: a query that would visit too many segments fails loudly.
    bool overBudget = false;
    // Memory, Points shape: the nearest particle's capture state.
    double captured = 0, sinceCaptured = 0, captureOrder = 0;
    // CollectExternal: the velocity and the channels (#100) of the nearest shape. Line Velocity Field: of the nearest
    // place on the lines. Simulation, Fluid and Particle Fields: of the grid.
    double velocity[3]{};
    double channels[4]{};
    // CollectParticles, Points shape: the nearest point's carried colour (8 bits a lane, as on the GPU).
    double color[4]{};
    // Fluid and Particle Fields: the density, not cut at 1. Every other kind: its influence.
    double density = 0;
    // Fluids that burn; 0 for every other kind.
    double temperature = 0;
};

// Carried colours travel as RGBA8 on the CPU and the GPU alike, so both read the same values.
std::uint32_t packColor(const double rgba[4]) noexcept;
void unpackColor(std::uint32_t packed, double rgba[4]) noexcept;

// W6-1: a consumer's bindings as one flat array of 32-bit words for the GPU
// (WorldField shader module). All positions are world space; floats are stored
// as their bits. Layout (word offsets):
//   0 kLbPackMagic, 1 field count N (and above 16 bits N again when words that never change follow the rows, world_field_pack::stillWords), 2..13 effect-to-world rows 0..2,
//   14..25 world-to-effect rows 0..2, 26 Point Set block (point_set::kLbGpuBlockWord), 27 first GPU-written word
//   (#140, 0 = none), 28..30 the effect's offset into the Field space (O - F, #144 stage 5), 31 the fluid grids that
//   the engine copies on the GPU (#455, 0 = none; LbWorldFieldPack.h),
//   32 + 24 * i: field i —
//     0 kind, 1 shape, 2 flags (1 capture data, 2 truncated, 4 pulls: Derived Field, 8 line velocity, #350), 3 radius,
//     4 count (points / segments / attractors), 5 data offset,
//     6 cell-start offset, 7 cell-item offset, 8..10 grid origin, 11 cell size,
//     12..14 cell counts, 15 total ribbon length, 16 capture offset, 17 time,
//     18 combine, 19 strength, 20 lingering wind block offset (0 none), 21 flow, 22 swirl (Derived),
//     23 velocities of the segments (flag 8): 8 floats each (at a.xyz, 0, at b.xyz, 0). A lingering wind block:
//     origin.xyz, cell, dims.xyz (words), 0, then 4 floats per cell (xyz, 0).
//   Composite: 4 step count, 5 steps (4 words: op + 256 * by, b, weight or kLbNoField, blend; Carry: 5 + 256 * turn, b, phase,
//     seconds),
//     6 first, 7 the number of the Carry step (from 1, 0 = none).
//   Procedural: 1 pattern, 3 radius, 4..6 end, 8..10 origin, 11 frequency, 12 octaves, 13 seed,
//     14 speed, 15 falloff, 17 time, 19 strength.
//   Simulation: 19 strength, 20 the velocity grid as a lingering wind block.
//   CollectExternal: 4 shape count, 5 shapes, 19 strength, 21 force mode (0 out, 2 around the shape axis).
//   Gather (Particle Field) packs as CollectFluids (kind word 8) with its one grid.
//   CollectFluids: 4 fluid count, 5 fluid headers (28 words each, world_field_pack::kLbFluidHeaderWords: world-to-grid
//     rows 0..2 as 12 floats, dims.xyz, cells offset (0: it stands still), then the rows that turn a cell's velocity to
//     the world, 3 floats and a word each: kLbFluidPackedWord, 0, 0), 19 strength; cells 4 floats each (velocity xyz, density
//     or packFluidCell).
//   Data: points 4 words (xyz, carried colour RGBA8); segments 8 floats (a.xyz, start length,
//   b.xyz, 0); attractors 24 floats (xyz, radius, axis0.xyz, strength,
//   axis1.xyz, shape, axis2.xyz, force mode, extent.xyz, shell, direction.xyz, 0
//   — strength already scaled by time, radius already grown); externals 24 floats (center.xyz, type,
//   axis0.xyz, extent.x, axis1.xyz, extent.y, axis2.xyz, extent.z,
//   velocity.xyz, strength, channels.xyzw); capture 2 words per point (rank or kLbNotCaptured, time).
inline constexpr std::uint32_t kLbPackMagic = 0x3146574Cu; // "LWF1"; the shaders ask for it
inline constexpr std::uint32_t kLbPackHeaderWords = 32, kLbPackFieldWords = 24, kLbPackAttractorWords = 24, kLbPackShapeWords = 24;
// out: give the words of the last call again; those that never change stay where they are.
void pack(const View &view, std::vector<std::uint32_t> &out);

// #292: the parts of a Sample its reader uses. sample() may leave the others at any value; the parts asked for and
// overBudget have the same bits whatever else is asked for.
enum Needs : std::uint32_t
{
    NeedInfluence = 1,
    NeedInside = 2,
    NeedDistance = 4,
    NeedCount = 8,
    NeedDirection = 16,
    NeedNearest = 32,
    NeedForce = 64,
    NeedAlong = 128,
    NeedTangent = 256,
    NeedCapture = 512, // captured, sinceCaptured, captureOrder
    NeedVelocity = 1024,
    NeedColor = 2048,
    NeedChannels = 4096,
    NeedDensity = 8192,
    NeedTemperature = 16384,
    NeedAll = 32767,
};

// Samples at a position in the consumer's effect space. Directions, points and
// forces are returned in the same effect space.
Sample sample(const View &view, std::size_t definition, const double effectPosition[3], std::uint32_t needs = NeedAll) noexcept;

// #521: what a reader gets that does not want the Field: as with nothing near, and no search runs. The distance is the Field's radius (of a
// Composite its first Field's), the nearest point the place itself, and the rest is 0. The shaders' LiberaWorldFieldNothingNear does the same.
Sample nothingNear(const View &view, std::size_t definition, const double effectPosition[3]) noexcept;

// The world's shared wind grid (§4.6 "lingering wind"): published Fields with
// Linger write their push into coarse cells; a cell keeps it and fades with the
// writer's linger time, spreading to its neighbours. Kept across frames by the
// EffectWorld; only exists where something wrote.
class LingerGrid final
{
  public:
    explicit LingerGrid(double cell = 1) : cell_(cell) {}
    double cell() const noexcept { return cell_; }
    // No Field blows any more: every cell fades from the next step on.
    void letGo() noexcept
    {
        for (auto &row : rows_) row.held = 0;
    }
    std::size_t size() const noexcept { return cells_; } // cells that hold wind
    void clear() noexcept;
    // #419: the wind of another grid on top of this one's. offset: where the other's origin is in this grid's space, to
    // the nearest cell.
    void add(const LingerGrid &other, const std::array<double, 3> &offset);
    // Fades and spreads every cell over dt seconds.
    void step(double dt);
    // Steers the cells within a published Field's reach toward its push within about
    // 0.1 s (at most kMaxDeposit cells per Field); a held cell does not fade, so a
    // steady Field leaves its push. False: the Field covers more cells than that and leaves nothing.
    bool deposit(const Attractor &attractor, const TagList &tags, double dt);
    // The summed lingering push of the cells whose tags match, as a dense block. When it cannot hold them all, it is cut out
    // around at, the world position of the reader.
    void block(QueryMode mode, const TagList &query, const double at[3], Binding &binding) const;
    // Trilinear lookup of the matching cells' push at a world position.
    void sample(QueryMode mode, const TagList &query, const double p[3], double out[3]) const;
    static constexpr std::size_t kMaxDeposit = 32768, kMaxBlock = 65536;

  private:
    // #298: the cells in short rows along x, in the order (tag set, z, y, x). A step walks the rows in that order and
    // adds each cell's neighbours in one fixed order, so the result does not depend on a hash table's order (which
    // differs between standard libraries), and nothing is allocated once the buffers have grown.
    static constexpr std::int32_t kRowCells = 16;
    struct Key final
    {
        std::uint64_t high = 0, low = 0; // (tag set, z) and (y, row), each 32 bits; signed values offset by 2^31
        static Key of(std::uint32_t tags, std::int64_t z, std::int64_t y, std::int64_t row) noexcept;
        std::uint32_t tags() const noexcept { return static_cast<std::uint32_t>(high >> 32); }
        std::int64_t z() const noexcept;
        std::int64_t y() const noexcept;
        std::int64_t row() const noexcept;
        bool operator<(const Key &other) const noexcept { return high != other.high ? high < other.high : low < other.low; }
        bool operator==(const Key &other) const noexcept { return high == other.high && low == other.low; }
    };
    struct Row final
    {
        Key key;
        double v[3][kRowCells];
        double tau[kRowCells]; // 0: no cell here
        std::uint32_t held;    // a bit per cell: written last frame, so it spreads but does not fade
    };
    // What a row's cells keep and give to each neighbour this step.
    struct Share final
    {
        double keep[3][kRowCells], give[3][kRowCells];
    };
    Row &rowAt(const Key &key);
    void mergeAdded();
    std::uint32_t intern(const TagList &tags);
    double cell_ = 1;
    std::vector<TagList> tagSets_;
    std::vector<Row> rows_, next_; // sorted by key; next_ is the step's output and deposit's merge buffer
    std::vector<Row> added_;       // rows a deposit makes, in key order
    std::vector<Share> shares_;
    std::size_t cells_ = 0;
};

// Working memory of the Simulation Fields' steps (LbWorldFieldSimulation.cpp), kept between frames so a step does not
// allocate. Nothing in it outlives a step.
struct SimulationScratch final
{
    std::array<std::vector<double>, 3> center; // cell centres per axis
    std::vector<float> moved, spread;
    std::vector<double> divergence, pressure, next;
};

// What a bind needs while it runs; binds run one after another.
struct GatherItem final
{
    std::uint64_t id;
    std::uint32_t source, point;
};

struct BindScratch final
{
    struct Present final
    {
        double capturedAt = 0;
        const double *point = nullptr;
        Memory::Entry *entry = nullptr;
        std::uint32_t color = 0xFFFFFFFFu;
    };
    std::vector<const SourceSet *> matched;
    std::vector<Present> present;
    std::vector<std::uint32_t> cellOfPoint, cursor, strips, order;
    KeptLists kept;
    void reuse() noexcept { kept.reuse(matched, present, cellOfPoint, cursor, strips, order); }
};

class Frame final
{
  public:
    void clear() noexcept;
    // #144 stage 5: the World Field origin F (effect coordinates, double). Each effect's points cross into the frame
    // with its offset O - F; the EffectWorld sets F (by default the first effect's origin), a host alone uses its O.
    // clear() keeps it.
    void setOrigin(const std::array<double, 3> &origin) noexcept { origin_ = origin; }
    const std::array<double, 3> &origin() const noexcept { return origin_; }
    // #647 what comes now is a host that steps alone, as at its start and in a warm-up: nobody reads its physics events, so a Burst
    // keeps its push for the host's first frame in the world.
    void setAlone(bool alone) noexcept { alone_ = alone; }
    bool alone() const noexcept { return alone_; }
    void addSource(EffectId instance, std::uintptr_t system, const TagList &tags,
                   std::vector<double> &&worldPoints, std::vector<std::uint64_t> &&ids, bool *collected = nullptr,
                   std::vector<std::uint32_t> &&colors = {});
    // The same source, copied into storage recycled from earlier frames' sources (clear() keeps their buffers).
    // A caller that fills its own reserved scratch and passes it here does not allocate once the frame has held
    // as many sources and points before. colors: one per point, or empty for white.
    void addSourceCopy(EffectId instance, std::uintptr_t system, const TagList &tags,
                       const std::vector<double> &worldPoints, const std::vector<std::uint64_t> &ids,
                       const std::vector<std::uint32_t> &colors, bool *collected = nullptr);
    // #153: a source the caller fills in place: a recycled slot with empty points, ids and colours (their buffers
    // kept from earlier frames), so no per-world staging copy is needed. Fill colours one per point, or leave them
    // empty for white. The reference stays valid until the next source is added or the frame is cleared.
    SourceSet &beginSource(EffectId instance, std::uintptr_t system, const TagList &tags,
                           bool *collected = nullptr);
    // A published Field at effect time `time`; nothing when its time shape is over.
    // firstBurst: this is the frame a Burst with physics sends its one impulse. row: its row in the effect's Field table.
    void addAttractor(EffectId instance, const Definition &definition, const Matrix &world, double time = 0,
                      bool firstBurst = false, std::uint32_t row = kLbNoFieldRow, std::vector<std::uint32_t> *tooLargeToLinger = nullptr);
    // Keeps a pointer to tags: they must outlive this frame (EffectWorld passes its registered entries).
    void addExternal(const TagList &tags, const External &shape);
    // A tagged engine fluid (§7.1), already in world space.
    void addFluid(std::shared_ptr<const Fluid> fluid);
    // Particle Field (§10.6): values for Field table row `field` of the source added last; a GPU-gathered grid.
    void addGatherValues(std::uint32_t field, std::vector<double> &&values);
    // An empty list for it, with the memory of one of the last frame.
    auto gatherValues() -> std::vector<double>;
    void addParticleGrid(std::shared_ptr<const ParticleGrid> grid);
    // Resolves every definition of one consumer (one CPU particle world) at
    // effect time `time`. memory (one per definition) is updated for the
    // definitions that remember. place: where the definitions stand, when that is not the consumer's own space (#377: a
    // placed effect's Fields stay where it started). scopes: the scope tags of the consumer, nearest first up to the root
    // (null: it is the root).
    const View *bind(const void *consumer, EffectId instance, const std::vector<Definition> &definitions, const Matrix &world,
                     double time = 0, std::vector<Memory> *memory = nullptr, const Matrix *place = nullptr,
                     const std::vector<std::uint64_t> *scopes = nullptr);
    std::size_t sourceCount() const noexcept { return sourceCount_; }
    // W7b: published Fields matching the tags, read at a world position (engine
    // queries between frames; Libera Field Receiver). World space.
    Sample query(QueryMode mode, const TagList &tags, Combine combine, const double worldPosition[3]) const;
    const std::vector<PhysicsEvent> &physicsEvents() const noexcept { return physics_; }
    // #175: the engine's scene depth in this frame's Field space (owned by the EffectWorld; null = none). clear()
    // keeps it.
    void setSceneDepth(const scene_depth::Image *image) noexcept { sceneDepth_ = image; }
    const scene_depth::Image *sceneDepth() const noexcept { return sceneDepth_; }
    // After every capture, before binding: the lingering wind steps dt and takes this
    // frame's writes; bindings and queries then read it. Null = no lingering wind.
    void settle(LingerGrid *grid, double dt);

  private:
    struct Consumer final
    {
        std::vector<Binding> bindings;
        View view;
        std::uint64_t boundIn = 0; // frame_
    };
    // Particle Field (LbWorldFieldGather.cpp): the grid of row `field` for this instance, gathered once a frame.
    std::shared_ptr<const Fluid> gather(const Definition &definition, std::uint32_t field, EffectId instance, const Matrix &world,
                                        bool &truncated);
    // This frame's sources are the first sourceCount_ entries. clear() empties them in place and keeps the rest of
    // the slots, so a later addSourceCopy reuses their buffers without constructing (or moving) any container: with
    // MSVC iterator debugging even an empty vector allocates when it is constructed or moved.
    std::vector<SourceSet> sources_;
    std::size_t sourceCount_ = 0;
    SourceSet &nextSourceSlot();
    std::vector<Attractor> attractors_;
    std::vector<External> externals_;
    std::vector<std::shared_ptr<const Fluid>> fluids_;
    std::vector<std::shared_ptr<const ParticleGrid>> particleGrids_;
    // Particle Fields gathered this frame, by (instance, row): every consumer of an instance reads the same grid.
    struct Gathered final
    {
        EffectId instance;
        std::uint32_t field = 0;
        bool truncated = false;
        std::shared_ptr<Fluid> grid;
    };
    std::vector<Gathered> gathered_;
    // #388: what the last frame used, for this one; what it does not take goes.
    std::vector<std::shared_ptr<Fluid>> spareGrids_;
    std::vector<std::vector<double>> spareValues_;
    struct GatherScratch final
    {
        std::vector<std::uint32_t> cells;
        std::vector<double> density;
        std::vector<GatherItem> items;
        KeptLists kept;
    };
    GatherScratch gatherScratch_;
    std::vector<PhysicsEvent> physics_;
    SimulationScratch simulationScratch_; // binds run one after another
    // Published tags are copied: the engine may query after an instance is gone.
    std::deque<TagList> tagStore_; // the first tagCount_ are of this frame, the others keep their memory
    std::size_t tagCount_ = 0;
    std::uint32_t fewTags_ = 0; // frames in a row in which at most a quarter was used
    LingerGrid *linger_ = nullptr;
    // #388: a consumer keeps its bindings from frame to frame; one that did not bind for kLbSpareFrames frames goes.
    std::unordered_map<const void *, Consumer> consumers_;
    std::uint64_t frame_ = 1;
    BindScratch bindScratch_;
    std::array<double, 3> origin_{};
    bool alone_ = false;
    const scene_depth::Image *sceneDepth_ = nullptr;
};
} // namespace liberafx::world_field
