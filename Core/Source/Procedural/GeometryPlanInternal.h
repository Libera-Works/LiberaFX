#pragma once

#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "ProceduralModelKernels.h"

namespace liberafx::geometry_plan {

namespace model = liberafx::procedural_model;

// How the points and triangles of a step that changes their count come from its input.
enum class Mapping : std::uint32_t {
    Same,   // the input's mesh, shared
    Copies, // Array, Mirror beside the original, Copy to Points: i modulo the input's count
    Split,  // Subdivide: the input's points, then one a edge; four triangles a triangle
    Shell,  // Solidify: two copies, then four points and two triangles a boundary edge
    Listed, // Keep: Mesh::points and Mesh::triangles
    Joined, // Merge: the inputs after one another
    Source, // Shape, Sweep and PointSet
};

// One thing to run. A step is one node, except Subdivide (one a level) and steps that do nothing (none).
struct Node {
    std::uint32_t step = 0, inputCount = 0;
    std::array<std::uint32_t, kLbMaxGeometryInputs> inputs{}; // nodes
    Mapping mapping = Mapping::Same;
    model::MeshCounts counts;
    // One bit a group: those the mesh has, those on triangles, those this node writes and those that change.
    std::uint32_t groups = 0, triangleGroups = 0, writesGroups = 0, changingGroups = 0;
    bool writesPositions = false, writesFlips = false;
    bool changesPositions = false, changesFlips = false, changesPivot = false; // while playing
    bool readsPivot = false, readsNormals = false;
    std::uint32_t pivotShape = 0; // the node the pivot comes from
    std::uint32_t points = 0;     // Copy to Points: at most so many
    std::uint32_t columnBytes = 0; // a vertex: MeshColumns; 0: the mesh has none
    bool used = false;            // the result needs it
    bool keepsValues = false, keepsMesh = false; // kept after the plan is built
    auto changes() const -> bool { return changesPositions || changesFlips || changesPivot || changingGroups != 0; }
};

struct Layout {
    std::vector<Node> nodes;
    std::uint32_t result = 0;
    std::uint32_t maximumVertices = 0, maximumTriangles = 0;
    std::vector<std::uint8_t> steps; // 1 for a step that the result needs
    bool tangents = false;
    std::uint32_t rings = 0; // of all Sweeps whose rings move along the path (sweepMovingRings)
    Counts counts;
};

using Uv = model::Uv;

using Rgba = std::array<float, 4>;
template<typename T>
using Shared = std::shared_ptr<const std::vector<T>>;

// What the mesh of a Point Set has beside a shape's. Null: UV1 repeats UV0, white, normals made from the triangles, section 0,
// no such user column.
struct MeshColumns {
    Shared<Uv> uv1;
    Shared<Rgba> colors;
    Shared<model::Vec3> normals; // zero for a vertex: made from the triangles. Dropped by the first step that moves a point
    Shared<std::uint32_t> sections; // a triangle
    std::vector<Shared<Rgba>> user;
    auto any() const -> bool { return uv1 != nullptr; }
};

// 1 + the number of a step. The steps alone keep more than the memory of a model before this is too small.
using RepeatStep = std::uint16_t;
static_assert(LIBERA_PROCEDURAL_MAX_WORK_BYTES / (2 * sizeof(Step)) < 65535);

// What does not change while playing.
struct Mesh {
    std::shared_ptr<const model::Topology> topology;
    std::shared_ptr<const std::vector<Uv>> uvs;
    // A Sweep that tiles a length that changes has V from 0 to 1 in `uvs`. For each vertex 0, or 1 + the Sweep step whose
    // number of repeats multiplies V when the result is published. Null: none.
    std::shared_ptr<const std::vector<RepeatStep>> repeats;
    // Of those, the vertices whose rings do not stay at equal distances (SweepRule::corners): {the ring in Scratch::ringV, 1}. A
    // point between two rings has the number between theirs. {0, 0}: another vertex. Null: none.
    std::shared_ptr<const std::vector<Uv>> rings;
    model::Stage stage;                           // Split and Shell: the edges
    std::vector<std::uint32_t> points, triangles; // Listed; Copy to Points: the first vertex of each place of input 1
    std::vector<model::SourceSample> samples;     // Shape
    std::shared_ptr<const point_set::PointSet> path; // Sweep
    std::vector<std::uint32_t> rowOf; // Step::varies: the row of each vertex of the input, or of each curve that has knots
    std::vector<Rgba> rows;           // and the rows
    MeshColumns columns;
};

// What can change. Columns belong to the node that wrote them last; the others point at them.
struct Values {
    const model::Vec3* positions = nullptr;
    const std::uint8_t* flips = nullptr; // 1 a triangle wound the other way than the topology has it; null: none
    std::array<const std::uint8_t*, kLbMaxGeometryGroups> groups{};
    model::Bounds bounds;
    model::Vec3 pivot;
};

// Points from outside, in the order of the Point Set.
struct GivenPoints {
    std::vector<model::Vec3> positions, normals;
    std::shared_ptr<point_set::PointSet> curve; // of a Sweep, instead
    std::vector<std::uint32_t> corners; // of a moving curve: the knots that have a ring, and the number of knots they belong to
    std::uint32_t knots = 0;
    std::shared_ptr<const point_set::PointSet> mesh; // of a PointSet step, instead; a filled one has its lines in curve
};

struct Buffers {
    std::vector<model::Vec3> positions;
    std::vector<std::uint8_t> flips;
    std::array<std::vector<std::uint8_t>, kLbMaxGeometryGroups> groups;
};

struct Changes {
    bool positions = false, flips = false, pivot = false;
    std::uint32_t groups = 0;
    bool ran = false; // the node worked something out itself
};

struct Scratch {
    model::EvaluationWork sums;
    std::vector<model::Vec3> normals;
    std::vector<std::uint8_t> points, elements, welds;
    std::vector<double> ringV; // V of each ring for Mesh::rings
    std::vector<double> repeats; // by step, for Mesh::repeats
};

// The result as the engines read it.
struct Published {
    std::vector<LiberaProceduralModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    model::Bounds bounds;
    model::Vec3 pivot;
};

struct PlanData {
    Limits limits;
    Layout layout;
    std::vector<Step> steps;
    std::vector<Mesh> meshes; // a node
    std::vector<Buffers> buffers;
    std::vector<Values> values; // at time 0
    std::vector<GivenPoints> given; // a node; moving ones stand at the origin, a moving curve is missing
    Published initial;
    std::uint64_t id = 0, bytes = 0;
};

// What an evaluate found out about a step.
inline constexpr std::uint8_t kLbStepDirty = 1, // other numbers than in the last evaluate, other points, or time moves it
    kLbStepRan = 2,
    kLbStepRowsMoved = 4; // its rowValues were set since the last evaluate

struct InstanceData {
    std::shared_ptr<const PlanData> plan;
    std::vector<Step> steps; // of the last evaluate
    double time = 0;
    std::vector<Buffers> buffers;
    std::vector<Values> values;
    std::vector<Changes> changes;
    std::vector<std::uint8_t> marks; // a step: kLbStep*; empty for a plan that stays fixed
    std::vector<GivenPoints> given; // a node: the moving ones
    std::vector<std::vector<float>> rowValues; // a step with `varies`: 16 a row; empty: not set yet. No such step: an empty list
    bool waitsForPoints = false;
    Scratch scratch;
    Published published;
    std::array<std::vector<std::uint8_t>, kLbMaxGeometryGroups> groups;
    std::uint32_t ownGroups = 0;
    bool ownGeometry = false;
    bool rebuild = false; // an evaluate failed halfway
    std::uint64_t vertexRevision = 1, indexRevision = 1;
    Statistics statistics;
};

auto compileLayout(const Step* steps, std::uint32_t count, const Limits& limits, Layout& layout, Failure& failure) -> Result;
auto validParameters(const Step& step) -> bool;
// The step takes points, or the curve of a Sweep, from outside: those that move, or those that do not.
auto takesPoints(const Step& step, bool moving) -> bool;
auto takesCurve(const Step& step, bool moving) -> bool;
auto takesMesh(const Step& step) -> bool;
// The step moves by itself as time goes on.
auto readsTime(const Step& step) -> bool;

auto buildMesh(const PlanData& plan, std::uint32_t node, const Step& step, Scratch& scratch, Mesh& mesh) -> Result;

// The input triangle that output triangle t came from, for every mapping with one input.
auto sourceTriangle(Mapping mapping, const model::Topology& input, const Mesh& mesh, std::uint32_t t) -> std::uint32_t;
// The input point of output point i, twice; a point in the middle of an edge has the two ends.
auto sourcePoints(Mapping mapping, std::uint32_t inputCount, const Mesh& mesh, std::uint32_t i) -> std::array<std::uint32_t, 2>;

auto validMesh(const MeshRule& rule) -> bool;
auto meshCounts(const MeshRule& rule) -> model::MeshCounts;
auto sameLines(const point_set::PointSet& a, const point_set::PointSet& b) -> bool; // and the same parts
auto fillBytes(const MeshRule& rule) -> std::uint64_t; // of the surface that a plan keeps; 0 for the mesh of somebody else
auto buildPointSet(const MeshRule& rule, const point_set::PointSet& set, Mesh& mesh) -> Result;
void runPointSet(const point_set::PointSet& set, std::vector<model::Vec3>& out);
// The columns of a node from those of its inputs, whose meshes it has built already.
void buildColumns(const PlanData& plan, const Node& node, const Step& step, Mesh& mesh);
auto columnsBytes(const MeshColumns& columns) -> std::uint64_t;
void buildRows(const Mesh& input, std::uint32_t columns, Mesh& mesh);
// Numbers the different rows, each by the first element that has it: Mesh::rows, and Mesh::rowOf for one element after another.
class RowNumbers {
public:
    explicit RowNumbers(Mesh& mesh) : mesh_(mesh) {}
    void add(std::vector<Rgba>& row);

private:
    Mesh& mesh_;
    std::unordered_multimap<std::uint64_t, std::uint32_t> known_;
};
inline auto columnCount(std::uint32_t mask) -> std::uint32_t
{
    auto count = 0u;
    for (; mask != 0; mask &= mask - 1)
    {
        ++count;
    }
    return count;
}

struct Run {
    const PlanData& plan;
    const Step& step;
    const Step* previous; // the numbers the columns hold now; null: work everything out
    double time;
    bool dirty;    // the step's own numbers changed, or time moved it
    bool building; // the plan itself: fixed columns too
    const Values* values;
    const Changes* changes;
    const GivenPoints* given;
    const float* rowValues; // 16 for each row (Mesh::rows), or null
    Scratch& scratch;
};
auto runNode(const Run& run, std::uint32_t node, Buffers& own, Values& out, Changes& changed) -> Result;

// The pivot of a step without an input.
auto sourcePivot(const Step& step, const Mesh& mesh, const model::Bounds& bounds, model::Vec3& pivot) -> Result;

// The numbers of a Sweep that differ from curve to curve (Step::varies): 16 a row, and the row of each curve that has knots.
struct CurveValues {
    std::uint32_t varies = 0;
    const float* rows = nullptr; // null: every curve has the numbers of the rule
    const std::uint32_t* rowOf = nullptr;
};
auto validSweep(const SweepRule& rule) -> bool;
auto sweepCounts(const SweepRule& rule) -> model::MeshCounts;
auto sweepPathBytes(const SweepRule& rule) -> std::uint64_t;
// The rings whose V changes in another way than all by one factor; 0 for most Sweeps.
auto sweepMovingRings(const Step& step) -> std::uint32_t;
// firstRing: the place of its rings in Scratch::ringV.
auto buildSweep(const Step& step, const GivenPoints& given, std::uint32_t number, std::uint32_t firstRing, Mesh& mesh) -> Result;
// A curve that moves keeps the corners of its first pose. As many as the step has room for; no memory is taken.
void holdCorners(const SweepRule& rule, GivenPoints& given);
// The length of the part that is drawn, in repeats of the texture.
auto sweepRepeats(const SweepRule& rule, const point_set::PointSet& path) -> double;
void runSweep(const SweepRule& rule, const point_set::PointSet& path, const GivenPoints& given, const CurveValues& own, std::vector<model::Vec3>& out);
void runRingV(const SweepRule& rule, const point_set::PointSet& path, const GivenPoints& given, const CurveValues& own, double* out);

void allocateScratch(const Layout& layout, Scratch& scratch);
void publishFixed(const Mesh& mesh, Published& out); // UVs and colours
// Scratch::repeats and ringV are those of now.
void publish(const Layout& layout, const Mesh& mesh, const Values& values, bool indices, Scratch& scratch, Published& out);

// Bit s of `mask` for s = 0..15.
inline auto has(std::uint32_t mask, std::uint32_t group) -> bool { return (mask >> group & 1u) != 0; }

}
