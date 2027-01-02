#pragma once

#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

// #192 geometry plan: today's shapes and modifiers as steps of one graph with branches, Merge and groups. A plan is
// built once and may be shared; an instance holds what moves. docs/design/geometry-plan.md has the rules. The number of
// steps has no limit of its own: LIBERA_PROCEDURAL_MAX_WORK_BYTES counts what they keep (#356).
//
// Units are metres in the effect's local space. Same steps, same inputs: same bits on every engine.
namespace liberafx::point_set {
class PointSet;
}

namespace liberafx::geometry_plan {

inline constexpr std::uint32_t kLbMaxGeometryInputs = 8;
inline constexpr std::uint32_t kLbMaxGeometryGroups = 16;
inline constexpr std::int32_t kLbNoGeometryGroup = -1;
inline constexpr std::uint32_t kLbGeometryChangedGroups = 16; // beside LIBERA_PROCEDURAL_CHANGED_*

enum class Operation : std::uint32_t {
    Shape,    // no input: Step::shape
    Modifier, // Step::modifier on one input, on the whole mesh or on the points `group` touches
    Merge,    // 1 to 8 inputs after one another; nothing is welded between them
    Group,    // writes the group `group` by Step::rule
    Keep,     // keeps the triangles of `group`, and the points they use
    CopyToPoints, // one copy of input 0 at each point of input 1 or of a Point Set, by Step::copies
    Sweep,    // no input: a cross-section along a path, by Step::sweep
    PointSet, // no input: the triangles of a Point Set, for example an imported model, by Step::mesh
};

enum class GroupDomain : std::uint32_t { Point, Triangle };
enum class GroupTest : std::uint32_t {
    Box,    // position inside minimum..maximum (a triangle: its centre)
    Normal, // normal within angleDegrees of direction
    Uv,     // UV0 inside minimum[0..1]..maximum[0..1] (a triangle: its centre)
    Every,  // `run` out of every `every` elements, counted from element `first`
};
enum class GroupCombine : std::uint32_t { Replace, Union, Intersect, Subtract }; // with what the group holds already

struct GroupRule {
    GroupDomain domain = GroupDomain::Point;
    GroupTest test = GroupTest::Box;
    GroupCombine combine = GroupCombine::Replace;
    std::uint32_t invert = 0;   // 0 or 1: turns the test round, before combine
    std::uint32_t animated = 0; // 0 or 1: the numbers below may change while playing
    float minimum[3]{}, maximum[3]{};
    float direction[3]{0, 1, 0};
    float angleDegrees = 45;
    std::uint32_t first = 0, every = 1, run = 1;
};

enum class PointSource : std::uint32_t {
    Mesh,  // the places of input 1; vertices that a seam or a hard edge splits are one point
    Given, // Points handed to Plan::create or Instance::evaluate, for example a Point Set
};

// Each copy is scaled, turned about its own X, Y and Z, stood up along the point's normal, and put with its pivot on the
// point. Scale and rotation lie between two ends; where is decided by the seed and the number of the point alone.
struct CopyRule {
    PointSource source = PointSource::Mesh;
    // Given: which of the points handed over, and exactly how many it has. 0, not for moving ones: not known yet. A packet
    // and predict take that (the counts are then those of one point), create refuses it.
    std::uint32_t slot = 0, count = 0;
    std::uint32_t moving = 0;           // Given, 0 or 1: evaluate gets the points, not create
    std::uint32_t align = 1;            // 0 or 1: +Y of the mesh turns to the point's normal
    std::uint32_t animated = 0;         // 0 or 1: the numbers below may change while playing
    std::uint32_t seed = 0;
    float scale[2]{1, 1};               // not negative
    float rotationFrom[3]{}, rotationTo[3]{}; // degrees
    // The user columns that get the number of the copy and the place of its point as the mesh was built, or -1. They hide a
    // column of the input with that number. Points that move have no place to write.
    std::int32_t copyColumn = -1, centerColumn = -1;
};

enum class SweepPath : std::uint32_t {
    Line,   // up from the origin, `length` long
    Circle, // around +Y on the ground, `pathRadius[0]` wide; closed
    Helix,  // around +Y from `pathRadius[0]` to `pathRadius[1]`, `length` high, `turns` times round
    Given,  // the curve set handed to Plan::create, for example a spline Point Set; it stays where it is
    Flat,   // out from the axis on the ground, from `pathRadius[0]` to `pathRadius[1]`; for a Revolve only
};
enum class SweepSection : std::uint32_t {
    Round, // `sides` points around the path, `sweepDegrees` of a circle
    Strip, // flat, `sides` squares across
    // The path is the profile of a mesh that turns round +Y, `sweepDegrees` of a circle in `sides` steps; the twist turns each
    // ring. Line: the radius is the distance from the axis. Flat: the radius is the height, which can be negative. Given: the
    // points of the curve, with the radius as a factor of their distance from the axis. Not with Circle and Helix.
    Revolve,       // its outside is drawn, or its upper side (Flat)
    RevolveInside, // the other side
};
inline constexpr std::uint32_t kLbMaxSweepSegments = 256, kLbMaxSweepSides = 128;
inline constexpr std::uint32_t kLbSweepCurveSamples = 65; // at equal distances along the whole path, straight between two

// `segments` + 1 rings at equal distances along the part of the path that is drawn. A ring stands across the path in the
// frame of a spline Point Set (LbPointSetCurve.cpp). The pivot is the origin.
struct SweepRule {
    SweepPath path = SweepPath::Line;
    SweepSection section = SweepSection::Round;
    std::uint32_t segments = 32, sides = 12;
    std::uint32_t capped = 0; // 0 or 1: closes both ends of a full Round whose ends do not meet
    std::uint32_t tile = 0;   // 0: V is 0 to 1 over the drawn part. 1: one repeat every `tileLength` of the path
    std::uint32_t animated = 0; // bit 0: radius and twist may change while playing, bit 1: start and end
    // Given: which of the points handed over, how many curves it has (empty ones do not count) and how many of them are
    // closed. Each curve gets a skin of its own, with all segments and sides. describeCurves finds the last two; a packet says
    // closed 0 and has no strips, as nobody knows yet.
    std::uint32_t slot = 0, strips = 1, closed = 0;
    // Given: how many corners all its curves have between their ends; describeCurves finds it. Each adds a ring, so that the
    // section keeps its width there.
    std::uint32_t corners = 0;
    // Given: one more than the last user column that the parts of the curves fill (CurveParts); describeCurves finds it. The skin of a
    // curve has the values of its part, as a PointSet step has those of its mesh.
    std::uint32_t columns = 0;
    std::uint32_t moving = 0; // Given, 1: the curve may be another one at every evaluate. Whether its ends are one ring stays as built
    float length = 1, pathRadius[2]{.5f, .5f}, turns = 1;
    float sweepDegrees = 360, tileLength = 1;
    // radius (a Strip: half its width; a Revolve: see SweepSection), twist in degrees, and start and end of the drawn part, 0 to 1 of the path.
    // Changing ones are held inside their range; an end that is not after the start draws nothing.
    float values[4]{.1f, 0, 0, 1};
    float radiusCurve[kLbSweepCurveSamples]{}, twistCurve[kLbSweepCurveSamples]{}; // times radius and twist
};

// The mesh of a Point Set as it is at create: positions, normals, UV0, UV1, colours, user columns and the number of the
// material section of each triangle. Its pivot is its origin. The normals are kept while no step moves a point; after that
// they are made from the triangles, with a hard edge where vertices at one place had different normals.
inline constexpr float kLbMinimumFillLength = 1.e-5f; // of precision and distance
struct MeshRule {
    std::uint32_t slot = 0; // which of the points handed over
    // What describeMesh finds in the set. All 0: not known yet, as in a packet; create refuses that.
    std::uint32_t points = 0, triangles = 0, columns = 0; // columns: one more than the last user column
    std::uint32_t edges = 0, boundary = 0, places = 0;
    // 1: the slot holds lines (Points::curve), and the mesh is the surface inside them (#651, docs/design/fill.md).
    // Else everything from here on is 0.
    std::uint32_t fill = 0;
    std::uint32_t everyInnerLine = 0; // 1: each line inside another one turns inside and outside round; 0: only one of the other direction
    std::uint32_t flip = 0;
    float precision = 0; // how far the edge may lie beside the line
    float distance = 0;  // of the points inside; 0: only points on the edge
};

// Points from outside, three floats each. No normals: all point along +Y. Or the curve set of a Sweep, or the set of a
// PointSet step; copies share it.
struct Points {
    const float* positions = nullptr;
    const float* normals = nullptr;
    std::uint32_t count = 0;
    const point_set::PointSet* curve = nullptr;
    const point_set::PointSet* mesh = nullptr;
};

// The columns of a mesh that the values of one step read, rising: a user column by its number, and after all of these the three that every
// mesh has. Any column can be one of them; the list belongs to the step, as steps are compared as bytes. Unused places are 0.
inline constexpr std::uint32_t kLbRowUv0 = 0x4000, kLbRowUv1 = 0x4001, kLbRowColor = 0x4002, kLbMaxRowColumns = 32;
struct RowColumns {
    std::uint32_t count = 0;
    std::uint16_t columns[kLbMaxRowColumns]{};
    auto begin() const noexcept -> const std::uint16_t* { return columns; }
    auto end() const noexcept -> const std::uint16_t* { return columns + count; }
};

// The steps are in order: an input is the index of an earlier step, and the last step is the result. Steps the result
// does not need are checked but never run. Members an operation does not use stay at their defaults.
struct Step {
    Operation operation = Operation::Shape;
    std::uint32_t inputCount = 0;
    std::uint32_t inputs[kLbMaxGeometryInputs]{};
    std::int32_t group = kLbNoGeometryGroup; // 0 to 15; the converter gives each group name a number
    std::uint32_t invertGroup = 0;           // Modifier and Keep: 1 takes everything the group leaves out
    // LIBERA_PROCEDURAL_ANIMATED_BASE marks numbers that may change; ANIMATED is worked out from the steps.
    LiberaProceduralModelDescriptor shape{};
    LiberaProceduralModelModifier modifier{};
    GroupRule rule{};
    CopyRule copies{};
    SweepRule sweep{};
    MeshRule mesh{};
    // A Modifier whose values differ from vertex to vertex (docs/design/values-from-attributes.md): bit v: modifier.values[v] does, and
    // the columns of its input that decide it. Both empty: none.
    // Or a Sweep along curves that stay, whose values differ from curve to curve: bit v: sweep.values[v] does, by the user columns of its
    // curves' parts.
    std::uint32_t varies = 0;
    RowColumns rowColumns;
};
// The different rows that the columns of Step::rowColumns have: `columns` * 4 floats a row, in their order.
struct Rows {
    const float* values = nullptr;
    std::uint32_t count = 0, columns = 0;
};
static_assert(std::is_trivially_copyable<Step>::value, "steps are compared and copied as bytes");

enum class Problem : std::uint32_t {
    None,
    Order,             // no steps, or an input that is not an earlier step
    Parameters,        // a value outside its range, or a member the operation does not use
    Group,             // no such group, or merged groups of different domains
    GroupOnPointCount, // a modifier that adds points takes no group: Keep, modify, then Merge
    ChangingPointCount, // Keep on a group that changes while playing
    Limit,             // vertices, triangles or memory
    NotFinite,
    NotAnimated,       // evaluate: a value changed that its step does not mark as animated
    Packet,            // readPacket: not a packet of this version, cut off, or bytes left over
    Points,            // the points of a Copy to Points are missing, not as many as it says, or not finite; the same for the curve of a Sweep and the mesh of a PointSet step
};
struct Failure {
    Problem problem = Problem::None;
    std::uint32_t step = 0;
};

struct Counts {
    std::uint32_t vertices = 0, indices = 0; // of the result
    std::uint64_t retainedBytes = 0;         // of a plan with one instance
    std::uint32_t changing = 0;              // 1: the result can change while playing, so the lower limits apply
};

// Optional tighter limits (0: the common ones).
struct Limits {
    std::uint32_t maxVertices = 0, maxTriangles = 0;
};

// Fills everything but the slot. InvalidArgument for a set without triangles (points, lines, a curve) and for one whose points
// a skeleton or morphs move. A set over the limits gets counts that predict refuses.
LIBERA_RUNTIME_CORE_API Result describeMesh(const point_set::PointSet& set, MeshRule& rule) noexcept;

enum class FillProblem : std::uint32_t {
    None,
    NotCurves,
    NotFinite,
    TooMany, // more than the points and triangles of a model, or lines that cross almost everywhere
    NoSurface, // the lines enclose nothing
};
struct FillNotes {
    FillProblem problem = FillProblem::None;
    std::uint32_t openLines = 0;   // joined by a straight edge
    std::uint32_t hiddenLines = 0; // inside the surface, and no hole
};

// The surface inside the lines of a curve set, by the fill members of the rule. describeMesh gives the counts of it. As long as
// somebody holds it, the same lines with the same settings give the same one without work: hold it until create has the plan.
LIBERA_RUNTIME_CORE_API Result fillCurves(const point_set::PointSet& lines, const MeshRule& rule,
    std::shared_ptr<const point_set::PointSet>& mesh, FillNotes& notes) noexcept;

// Fills strips, closed, corners and columns. InvalidArgument for a set that is not a curve. A moving Sweep follows the first curve alone.
LIBERA_RUNTIME_CORE_API Result describeCurves(const point_set::PointSet& set, SweepRule& rule) noexcept;

// Upper bounds of what create would build, without building it.
LIBERA_RUNTIME_CORE_API Result predict(const Step* steps, std::uint32_t count, const Limits& limits, Counts& counts,
    Failure* failure = nullptr) noexcept;

// The steps as a package carries them: little-endian words, a header (magic, version, steps, bytes) and then each step
// with only the fields its operation uses. docs/design/geometry-plan.md has the list.
inline constexpr std::uint32_t kLbGeometryPacketMagic = 0x5047464cu; // LFGP
inline constexpr std::uint32_t kLbGeometryPacketVersion = 1;
// A packet may come from anywhere: every count, input, group and number is checked before memory is taken, and the
// steps are predicted. On an error `steps` and `counts` are unchanged.
LIBERA_RUNTIME_CORE_API Result readPacket(const std::uint8_t* bytes, std::size_t size, std::vector<Step>& steps,
    Counts& counts, Failure* failure = nullptr) noexcept;

struct PlanData;
struct InstanceData;
class Instance; // before the friend below, which could mean a class of this name in liberafx

class LIBERA_RUNTIME_CORE_API Plan final {
public:
    // Builds every mesh that stays fixed, and the result at time 0, or takes the plan of the same steps and limits that
    // is in use already. Any thread. On an error `plan` is unchanged. `points` is indexed by CopyRule::slot and SweepRule::slot; they are
    // copied, and belong to the plan like the steps. Moving ones are not read here: until the first evaluate, copies
    // stand at the origin and a Sweep follows a line.
    static Result create(const Step* steps, std::uint32_t count, const Limits& limits, Plan& plan,
        Failure* failure = nullptr, const Points* points = nullptr, std::uint32_t pointSets = 0) noexcept;
    explicit operator bool() const noexcept { return data_ != nullptr; }

private:
    friend class Instance;
    std::shared_ptr<const PlanData> data_;
};

struct Group {
    const std::uint8_t* values = nullptr; // 0 or 1 an element; null when the result has no such group
    std::uint32_t count = 0;
    GroupDomain domain = GroupDomain::Point;
};

struct Statistics {
    std::uint64_t planBytes = 0, instanceBytes = 0;
    std::uint64_t evaluations = 0, skipped = 0;
};

class LIBERA_RUNTIME_CORE_API Instance final {
public:
    Instance() noexcept;
    ~Instance();
    Instance(Instance&&) noexcept;
    Instance& operator=(Instance&&) noexcept;

    // Takes all the memory evaluate needs. On an error `instance` is unchanged.
    static Result create(const Plan& plan, Instance& instance) noexcept;
    // `steps` are the plan's, with new numbers in steps marked animated; null with count 0 for the plan's own numbers.
    // Works out only the steps whose numbers changed
    // and those that read what they change. `changed` takes LIBERA_PROCEDURAL_CHANGED_* and kLbGeometryChangedGroups.
    // `points` are those of the moving Copy to Points and Sweep steps, by slot; they are copied and compared. The first
    // evaluate needs them, later ones may leave them out (null) to keep the last ones.
    // On an error the view stays.
    Result evaluate(const Step* steps, std::uint32_t count, double time, std::uint32_t& changed,
        Failure* failure = nullptr, const Points* points = nullptr, std::uint32_t pointSets = 0) noexcept;
    // Valid until the next evaluate that changes something. vertexRevision counts values, indexRevision the shape.
    LiberaProceduralModelView view() const noexcept;
    Group group(std::uint32_t number) const noexcept;
    // For meshes of Point Sets; they do not change while playing. The section of each triangle of the view (null: all 0), and
    // four floats a vertex of a user column (null: the result does not have it).
    const std::uint32_t* sections() const noexcept;
    const float* userColumn(std::uint32_t column) const noexcept;
    // All of them, for a Point Set made from view().
    auto userColumns() const -> std::vector<std::vector<float>>;
    Statistics statistics() const noexcept;
    // A step with `varies`: its rows, in an order that never changes (none for a step that is off or not used), and 16 values of its
    // modifier (a Sweep: its 4, and 12 that do not count) for each row, of which those of `varies` count. The next evaluate uses them; until they are set, and where the count
    // is another one, the step has one value for all. Takes no memory after the first time.
    Rows rows(std::uint32_t step) const noexcept;
    Result setRowValues(std::uint32_t step, const float* values, std::uint32_t count) noexcept;
    // The last evaluate worked out something of this step again.
    bool ran(std::uint32_t step) const noexcept;

private:
    std::unique_ptr<InstanceData> data_;
};

}
