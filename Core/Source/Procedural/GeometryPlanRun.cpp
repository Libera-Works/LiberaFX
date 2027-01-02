#include "GeometryPlanInternal.h"
#include "../Math/LbDeterministicMath.h"
#include "LbProceduralNoise.h"

namespace liberafx::geometry_plan {

struct NodeRun {
    const Run& run;
    const Node& node;
    const Mesh& mesh;  // its own
    const Mesh& input; // of input 0
    const Values& in;  // of input 0
    Changes moved;     // by any input; the pivot by input 0
    auto group() const -> std::uint32_t { return static_cast<std::uint32_t>(run.step.group); }
    auto groupMoved() const -> bool { return run.step.group >= 0 && has(moved.groups, group()); }
};

static auto triangleCount(const Mesh& mesh) -> std::uint32_t
{
    return mesh.topology->triangles();
}

// What rebuildNormalsOf reads and writes.
struct Columns {
    const model::Vec3* positions;
    const Uv* uvs;
    model::Vec3* normals;
    const model::Vec3* kept; // MeshColumns::normals, or null
    // The normal of vertex i: the one it came with, or else the one its triangles make.
    auto normalOf(std::uint32_t i, model::Vec3 made) const -> model::Vec3
    {
        return kept != nullptr && model::dot(kept[i], kept[i]) != 0 ? kept[i] : made;
    }
    auto positionOf(std::uint32_t i) const -> model::Vec3 { return positions[i]; }
    auto uOf(std::uint32_t i) const -> float { return uvs[i][0]; }
    auto vOf(std::uint32_t i) const -> float { return uvs[i][1]; }
    void store(std::uint32_t i, model::Vec3 n, model::Vec3, float) { normals[i] = normalOf(i, n); }
};

static auto columnsOf(const Mesh& mesh, const Values& values, model::Vec3* normals) -> Columns
{
    return {values.positions, mesh.uvs->data(), normals, mesh.columns.normals ? mesh.columns.normals->data() : nullptr};
}

// scratch.normals = the smooth normals of an input.
static void smoothNormals(const Mesh& mesh, const Values& values, Scratch& scratch)
{
    const auto* flips = values.flips;
    model::rebuildNormalsOf(*mesh.topology, scratch.sums, false,
        columnsOf(mesh, values, scratch.normals.data()),
        [=](std::size_t triangle) { return flips != nullptr && flips[triangle] != 0; });
}

static void inputNormals(const NodeRun& n) { smoothNormals(n.input, n.in, n.run.scratch); }

// scratch.points = the input's points a modifier moves; null: all of them. A point that shares its place with a
// selected one goes along, or a deformation would open the seam.
static auto selectPoints(const NodeRun& n) -> const std::uint8_t*
{
    if (n.run.step.group < 0)
    {
        return nullptr;
    }
    const auto& topology = *n.input.topology;
    const auto* group = n.in.groups[n.group()];
    auto& points = n.run.scratch.points;
    auto& welds = n.run.scratch.welds;
    if (has(n.node.triangleGroups, n.group()))
    {
        std::fill_n(welds.begin(), topology.weldCount, std::uint8_t{});
        for (auto i = std::size_t{}; i < topology.indices.size(); ++i)
        {
            welds[topology.welds[topology.indices[i]]] |= group[i / 3];
        }
        for (auto i = 0u; i < topology.vertexCount; ++i)
        {
            points[i] = welds[topology.welds[i]];
        }
    }
    else
    {
        std::copy_n(group, topology.vertexCount, points.begin());
    }
    const auto invert = static_cast<std::uint8_t>(n.run.step.invertGroup);
    for (auto i = 0u; invert != 0 && i < topology.vertexCount; ++i)
    {
        points[i] ^= invert;
    }
    return points.data();
}

static auto boundsOf(const model::Vec3* positions, std::uint32_t count, model::Bounds& bounds) -> Result
{
    bounds = {};
    for (auto i = 0u; i < count; ++i)
    {
        if (!model::finite(positions[i]))
        {
            return Result::NonFinite;
        }
        bounds.add(positions[i]);
    }
    return Result::Ok;
}

static void runCopies(const NodeRun& n, model::Vec3 center, std::vector<model::Vec3>& out)
{
    const auto& m = n.run.step.modifier;
    const auto inputCount = n.input.topology->vertexCount;
    if (m.kind == LIBERA_MOD_MIRROR)
    {
        std::copy_n(n.in.positions, inputCount, out.begin());
        model::deformPositions(m, n.in.positions, n.input.uvs->data(), nullptr, inputCount, n.in.bounds, center,
            n.run.time, out.data() + inputCount);
        return;
    }
    for (auto copy = 0u; copy < m.count; ++copy)
    {
        const auto matrix = model::copyTransform(m, copy, center);
        for (auto i = 0u; i < inputCount; ++i)
        {
            out[copy * inputCount + i] = matrix.apply(n.in.positions[i]);
        }
    }
}

// Inflate and Solidify: along the shared displacement of each weld.
static void runSurface(const NodeRun& n, const std::uint8_t* selected, std::vector<model::Vec3>& out)
{
    const auto& m = n.run.step.modifier;
    const auto& topology = *n.input.topology;
    const auto* positions = n.in.positions;
    auto& sums = n.run.scratch.sums;
    const auto& normals = n.run.scratch.normals;
    inputNormals(n);
    model::weldDisplacements(topology, sums, [&](std::uint32_t i) { return normals[i]; });
    const auto inputCount = topology.vertexCount;
    if (m.kind == LIBERA_MOD_INFLATE)
    {
        const auto varied = n.run.rowValues != nullptr && has(n.run.step.varies, 0);
        for (auto i = 0u; i < inputCount; ++i)
        {
            const auto distance = varied ? n.run.rowValues[std::size_t{n.mesh.rowOf[i]} * 16] : m.values[0];
            out[i] = selected == nullptr || selected[i] != 0 ?
                positions[i] + sums.normalSums[topology.welds[i]] * distance : positions[i];
        }
        return;
    }
    const auto outer = model::solidifyDistance(m, true), inner = model::solidifyDistance(m, false);
    for (auto i = 0u; i < inputCount; ++i)
    {
        const auto displacement = sums.normalSums[topology.welds[i]];
        out[i] = positions[i] + displacement * outer;
        out[i + inputCount] = positions[i] + displacement * inner;
    }
    auto side = out.begin() + inputCount * 2;
    for (const auto& edge : n.mesh.stage.edges)
    {
        for (const auto corner : {edge[0], edge[0] + inputCount, edge[1] + inputCount, edge[1]})
        {
            *side++ = out[corner];
        }
    }
}

// The modifier with the values of this row (Step::varies).
static auto modifierOf(const NodeRun& n, std::uint32_t row) -> LiberaProceduralModelModifier
{
    auto out = n.run.step.modifier;
    for (auto value = 0u; value < 16; ++value)
    {
        out.values[value] = has(n.run.step.varies, value) ? n.run.rowValues[std::size_t{row} * 16 + value] : out.values[value];
    }
    return out;
}

static void runModifier(const NodeRun& n, std::vector<model::Vec3>& out)
{
    const auto& m = n.run.step.modifier;
    const auto* positions = n.in.positions;
    const auto inputCount = n.input.topology->vertexCount;
    const auto center = (m.flags & LIBERA_MOD_CUSTOM_PIVOT) != 0 ?
        model::Vec3{m.values[12], m.values[13], m.values[14]} : n.in.pivot;
    if (m.kind == LIBERA_MOD_SUBDIVIDE)
    {
        std::copy_n(positions, inputCount, out.begin());
        auto middle = out.begin() + inputCount;
        for (const auto& edge : n.mesh.stage.edges)
        {
            *middle++ = (positions[edge[0]] + positions[edge[1]]) * .5f;
        }
        return;
    }
    if (m.kind == LIBERA_MOD_ARRAY || n.node.mapping == Mapping::Copies)
    {
        runCopies(n, center, out);
        return;
    }
    const auto* selected = selectPoints(n);
    if (n.node.readsNormals)
    {
        runSurface(n, selected, out);
        return;
    }
    auto bounds = n.in.bounds;
    if (selected != nullptr)
    {
        // A group is deformed over its own length, as if it were a mesh of its own.
        bounds = {};
        for (auto i = 0u; i < inputCount; ++i)
        {
            if (selected[i] != 0)
            {
                bounds.add(positions[i]);
            }
        }
    }
    if (n.run.rowValues == nullptr)
    {
        model::deformPositions(m, positions, n.input.uvs->data(), selected, inputCount, bounds, center, n.run.time, out.data());
        return;
    }
    // The vertices of a letter stand together, so its values are taken, and its angles worked out, once for all of them.
    for (auto first = 0u; first < inputCount;)
    {
        const auto row = n.mesh.rowOf[first];
        auto end = first + 1;
        while (end < inputCount && n.mesh.rowOf[end] == row)
        {
            ++end;
        }
        const auto own = modifierOf(n, row);
        const auto custom = (m.flags & LIBERA_MOD_CUSTOM_PIVOT) != 0;
        model::deformPositions(own, positions + first, n.input.uvs->data() + first, selected != nullptr ? selected + first : nullptr, end - first,
            bounds, custom ? model::Vec3{own.values[12], own.values[13], own.values[14]} : center, n.run.time, out.data() + first);
        first = end;
    }
}

// scratch.sums.normalSums = one normal a place of the mesh: the middle of the normals its vertices have.
static void placeNormals(const Mesh& mesh, const Values& values, Scratch& scratch)
{
    smoothNormals(mesh, values, scratch);
    const auto& topology = *mesh.topology;
    auto& sums = scratch.sums.normalSums;
    std::fill_n(sums.begin(), topology.weldCount, model::Vec3{});
    for (auto i = 0u; i < topology.vertexCount; ++i)
    {
        auto& sum = sums[topology.welds[i]];
        sum = sum + scratch.normals[i];
    }
}

// 0 to 1 for a number of a copy (0 to 2: the angles, 3: the scale). More points leave those before them as they were.
static auto randomOf(std::uint32_t point, std::uint32_t number, std::uint32_t seed) -> float
{
    return procedural_noise::unit(procedural_noise::hash(static_cast<std::int32_t>(point & 4095u),
        static_cast<std::int32_t>(point >> 12), static_cast<std::int32_t>(number), seed));
}

static void runCopyToPoints(const NodeRun& n, std::vector<model::Vec3>& out)
{
    const auto& rule = n.run.step.copies;
    const auto given = rule.source == PointSource::Given;
    const auto* positions = given ? n.run.given->positions.data() : n.run.values[n.node.inputs[1]].positions;
    const auto* normals = given ? n.run.given->normals.data() : n.run.scratch.sums.normalSums.data();
    if (n.node.readsNormals)
    {
        placeNormals(n.run.plan.meshes[n.node.inputs[1]], n.run.values[n.node.inputs[1]], n.run.scratch);
    }
    const auto count = given ? rule.count : static_cast<std::uint32_t>(n.mesh.points.size());
    const auto inputCount = n.input.topology->vertexCount;
    auto next = out.begin();
    for (auto point = 0u; point < count; ++point)
    {
        auto degrees = model::Vec3{};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            degrees[axis] = procedural_noise::mix(rule.rotationFrom[axis], rule.rotationTo[axis], randomOf(point, axis, rule.seed));
        }
        const auto matrix = model::placeTransform(positions[given ? point : n.mesh.points[point]],
            rule.align != 0 ? model::normalized(normals[point]) : model::Vec3{0, 1, 0}, degrees,
            procedural_noise::mix(rule.scale[0], rule.scale[1], randomOf(point, 3, rule.seed)), n.in.pivot);
        for (auto i = 0u; i < inputCount; ++i)
        {
            *next++ = matrix.apply(n.in.positions[i]);
        }
    }
}

static void runPositions(const NodeRun& n, std::vector<model::Vec3>& out)
{
    if (n.run.step.operation == Operation::CopyToPoints)
    {
        runCopyToPoints(n, out);
        return;
    }
    if (n.run.step.operation == Operation::Sweep)
    {
        runSweep(n.run.step.sweep, n.run.given->curve ? *n.run.given->curve : *n.mesh.path, *n.run.given,
            {n.run.step.varies, n.run.rowValues, n.mesh.rowOf.data()}, out);
        return;
    }
    if (n.run.step.operation == Operation::PointSet)
    {
        runPointSet(*n.run.given->mesh, out);
        return;
    }
    switch (n.node.mapping)
    {
    case Mapping::Source:
        for (auto i = std::size_t{}; i < out.size(); ++i)
        {
            out[i] = model::basePosition(n.run.step.shape, n.mesh.samples[i]);
        }
        break;
    case Mapping::Listed:
        for (auto i = std::size_t{}; i < out.size(); ++i)
        {
            out[i] = n.in.positions[n.mesh.points[i]];
        }
        break;
    case Mapping::Joined:
    {
        auto next = out.begin();
        for (auto i = 0u; i < n.node.inputCount; ++i)
        {
            const auto input = n.node.inputs[i];
            next = std::copy_n(n.run.values[input].positions, n.run.plan.meshes[input].topology->vertexCount, next);
        }
        break;
    }
    default: runModifier(n, out); break;
    }
}

static auto sourceTriangle(const NodeRun& n, std::uint32_t t) -> std::uint32_t
{
    return sourceTriangle(n.node.mapping, *n.input.topology, n.mesh, t);
}

static auto sourcePoints(const NodeRun& n, std::uint32_t i) -> std::array<std::uint32_t, 2>
{
    return sourcePoints(n.node.mapping, n.input.topology->vertexCount, n.mesh, i);
}

// Writes a column of 0 and 1 and says whether it differs from `before` (null: all 0; may be the same memory).
template<typename Value>
static auto writeColumn(std::vector<std::uint8_t>& out, const std::uint8_t* before, Value value) -> bool
{
    auto changed = false;
    for (auto i = 0u; i < out.size(); ++i)
    {
        const auto next = static_cast<std::uint8_t>(value(i) ? 1 : 0);
        changed |= next != (before != nullptr ? before[i] : 0);
        out[i] = next;
    }
    return changed;
}

// The columns of a Merge's inputs after one another; an input without the column counts as 0.
template<typename ColumnOf>
static auto joinColumns(const NodeRun& n, bool onTriangles, std::vector<std::uint8_t>& out, const std::uint8_t* before,
    ColumnOf columnOf) -> bool
{
    auto input = 0u, start = 0u;
    const auto sizeOf = [&](std::uint32_t i)
    {
        const auto& mesh = n.run.plan.meshes[n.node.inputs[i]];
        return onTriangles ? triangleCount(mesh) : mesh.topology->vertexCount;
    };
    return writeColumn(out, before, [&](std::uint32_t i)
    {
        while (i - start >= sizeOf(input))
        {
            start += sizeOf(input++);
        }
        const std::uint8_t* column = columnOf(n.run.values[n.node.inputs[input]]);
        return column != nullptr && column[i - start] != 0;
    });
}

static auto turnedByRow(const NodeRun& n, std::uint32_t row) -> bool
{
    const auto m = modifierOf(n, row);
    return m.values[6] * m.values[7] * m.values[8] < 0;
}

static auto runFlips(const NodeRun& n, std::vector<std::uint8_t>& out, const std::uint8_t* before) -> bool
{
    if (n.node.mapping == Mapping::Joined)
    {
        return joinColumns(n, true, out, before, [](const Values& values) { return values.flips; });
    }
    const auto* flips = n.in.flips;
    const auto& m = n.run.step.modifier;
    const auto isModifier = n.run.step.operation == Operation::Modifier;
    const auto negative = m.values[6] * m.values[7] * m.values[8] < 0;
    const auto varied = n.run.rowValues != nullptr && (n.run.step.varies & 7u << 6) != 0;
    const auto turns = isModifier && n.node.mapping == Mapping::Same && (m.kind == LIBERA_MOD_MIRROR || negative || varied);
    const auto turnsCopies = isModifier && m.kind == LIBERA_MOD_ARRAY && negative;
    const auto* selected = turns ? selectPoints(n) : nullptr;
    const auto* corners = n.input.topology->indices.data();
    const auto inputCount = triangleCount(n.input);
    return writeColumn(out, before, [&](std::uint32_t t)
    {
        const auto turned = (turns && (!varied || turnedByRow(n, n.mesh.rowOf[corners[t * 3]])) && (selected == nullptr ||
            (selected[corners[t * 3]] & selected[corners[t * 3 + 1]] & selected[corners[t * 3 + 2]]) != 0)) ||
            (turnsCopies && (t / inputCount & 1u) != 0);
        return (flips != nullptr && flips[sourceTriangle(n, t)] != 0) != turned;
    });
}

// A group the mesh had already, on a mesh with other points. A new point between two others is in the group with both.
static auto carryGroup(const NodeRun& n, std::uint32_t group, std::vector<std::uint8_t>& out, const std::uint8_t* before) -> bool
{
    const auto onTriangles = has(n.node.triangleGroups, group);
    if (n.node.mapping == Mapping::Joined)
    {
        return joinColumns(n, onTriangles, out, before, [=](const Values& values) { return values.groups[group]; });
    }
    const auto* held = n.in.groups[group];
    if (onTriangles)
    {
        return writeColumn(out, before, [&](std::uint32_t t) { return held[sourceTriangle(n, t)] != 0; });
    }
    return writeColumn(out, before, [&](std::uint32_t i)
    {
        const auto source = sourcePoints(n, i);
        return (held[source[0]] & held[source[1]]) != 0;
    });
}

static auto inside(const float* value, const GroupRule& rule, std::uint32_t axes) -> bool
{
    auto result = true;
    for (auto axis = 0u; axis < axes; ++axis)
    {
        result = result && value[axis] >= rule.minimum[axis] && value[axis] <= rule.maximum[axis];
    }
    return result;
}

// scratch.elements = 1 for each element the rule's test takes.
static void testElements(const NodeRun& n, std::uint32_t count)
{
    const auto& rule = n.run.step.rule;
    const auto& topology = *n.input.topology;
    const auto& uvs = *n.input.uvs; // V of a Sweep whose repeats change is 0 to 1 over the drawn part
    auto& scratch = n.run.scratch;
    const auto* positions = n.in.positions;
    const auto* flips = n.in.flips;
    const auto onTriangles = rule.domain == GroupDomain::Triangle;
    const auto direction = model::normalized({rule.direction[0], rule.direction[1], rule.direction[2]});
    const auto cosine = math::deterministic::cos(rule.angleDegrees * model::kLbDegrees);
    const auto third = 1.0f / 3.0f;
    if (n.node.readsNormals)
    {
        inputNormals(n);
    }
    const auto passes = [&](std::uint32_t i)
    {
        const auto* corners = onTriangles ? topology.indices.data() + i * 3 : nullptr;
        switch (rule.test)
        {
        case GroupTest::Every: return i >= rule.first && (i - rule.first) % rule.every < rule.run;
        case GroupTest::Uv:
        {
            const auto uv = !onTriangles ? uvs[i] :
                Uv{(uvs[corners[0]][0] + uvs[corners[1]][0] + uvs[corners[2]][0]) * third,
                    (uvs[corners[0]][1] + uvs[corners[1]][1] + uvs[corners[2]][1]) * third};
            return inside(uv.data(), rule, 2);
        }
        case GroupTest::Box:
        {
            const auto p = !onTriangles ? positions[i] :
                (positions[corners[0]] + positions[corners[1]] + positions[corners[2]]) * third;
            const float value[3]{p.x, p.y, p.z};
            return inside(value, rule, 3);
        }
        default: break;
        }
        if (!onTriangles)
        {
            return model::dot(scratch.normals[i], direction) >= cosine;
        }
        const auto face = model::cross(positions[corners[1]] - positions[corners[0]],
            positions[corners[2]] - positions[corners[0]]);
        const auto sign = flips != nullptr && flips[i] != 0 ? -1.0f : 1.0f;
        return model::dot(model::normalized(face * sign), direction) >= cosine;
    };
    for (auto i = 0u; i < count; ++i)
    {
        scratch.elements[i] = passes(i) ? 1 : 0;
    }
}

static auto runGroup(const NodeRun& n, std::vector<std::uint8_t>& out, const std::uint8_t* before) -> bool
{
    const auto& rule = n.run.step.rule;
    const auto& topology = *n.input.topology;
    auto& elements = n.run.scratch.elements;
    auto& welds = n.run.scratch.welds;
    testElements(n, static_cast<std::uint32_t>(out.size()));
    if (rule.domain == GroupDomain::Point)
    {
        // The corners a UV or hard-edge seam splits belong to one point, so they are in the group together.
        std::fill_n(welds.begin(), topology.weldCount, std::uint8_t{});
        for (auto i = 0u; i < topology.vertexCount; ++i)
        {
            welds[topology.welds[i]] |= elements[i];
        }
        for (auto i = 0u; i < topology.vertexCount; ++i)
        {
            elements[i] = welds[topology.welds[i]];
        }
    }
    const auto* held = n.in.groups[n.group()];
    return writeColumn(out, before, [&](std::uint32_t i)
    {
        const auto passed = (elements[i] != 0) != (rule.invert != 0);
        switch (rule.combine)
        {
        case GroupCombine::Union: return passed || (held != nullptr && held[i] != 0);
        case GroupCombine::Intersect: return passed && held != nullptr && held[i] != 0;
        case GroupCombine::Subtract: return !passed && held != nullptr && held[i] != 0;
        default: return passed;
        }
    });
}

static void runGroups(const NodeRun& n, Buffers& own, Values& out, Changes& changed)
{
    const auto& run = n.run;
    const auto makes = run.step.operation == Operation::Group;
    const auto& rule = run.step.rule;
    const auto testMoved = makes && (run.dirty ||
        (n.moved.positions && (rule.test == GroupTest::Box || rule.test == GroupTest::Normal)) ||
        (n.moved.flips && rule.test == GroupTest::Normal));
    for (auto group = 0u; group < kLbMaxGeometryGroups; ++group)
    {
        const auto bit = 1u << group;
        if (!has(n.node.writesGroups, group))
        {
            out.groups[group] = n.in.groups[group];
            changed.groups |= n.moved.groups & bit;
            continue;
        }
        if ((!run.building && !has(n.node.changingGroups, group)) ||
            (run.previous != nullptr && !testMoved && !has(n.moved.groups, group)))
        {
            continue;
        }
        auto& column = own.groups[group];
        column.resize(has(n.node.triangleGroups, group) ? triangleCount(n.mesh) : n.mesh.topology->vertexCount);
        const auto* before = out.groups[group];
        changed.groups |= (makes ? runGroup(n, column, before) : carryGroup(n, group, column, before)) ? bit : 0u;
        changed.ran = true;
        out.groups[group] = column.data();
    }
}

auto sourcePivot(const Step& step, const Mesh& mesh, const model::Bounds& bounds, model::Vec3& pivot) -> Result
{
    if (step.operation != Operation::Shape)
    {
        pivot = {};
        return Result::Ok;
    }
    const auto& shape = step.shape;
    const auto present = shape.pivotVertex < mesh.samples.size();
    const auto chosen = present ? model::basePosition(shape, mesh.samples[shape.pivotVertex]) : model::Vec3{};
    const auto status = model::resolvePivot(shape, present ? &chosen : nullptr, bounds, pivot);
    return status == LIBERA_OK ? Result::Ok : status == LIBERA_NON_FINITE ? Result::NonFinite : Result::InvalidArgument;
}

static auto positionsMove(const NodeRun& n) -> bool
{
    const auto& run = n.run;
    if (!run.building && !n.node.changesPositions)
    {
        return false;
    }
    if (n.node.mapping == Mapping::Source)
    {
        return run.previous == nullptr || (run.dirty && (run.step.operation == Operation::Sweep ||
            !model::sameBaseValues(run.previous->shape, run.step.shape)));
    }
    return run.previous == nullptr || run.dirty || n.moved.positions || n.groupMoved() ||
        (n.node.readsPivot && n.moved.pivot) || (n.node.readsNormals && n.moved.flips);
}

auto runNode(const Run& run, std::uint32_t index, Buffers& own, Values& out, Changes& changed) -> Result
{
    const auto& node = run.plan.layout.nodes[index];
    const auto isSource = node.mapping == Mapping::Source;
    const auto copies = run.step.operation == Operation::CopyToPoints;
    const auto first = isSource ? index : node.inputs[0];
    const auto pivotFrom = copies ? node.inputs[node.inputCount - 1] : first;
    auto n = NodeRun{run, node, run.plan.meshes[index], run.plan.meshes[first], run.values[first], {}};
    for (auto i = 0u; i < node.inputCount; ++i)
    {
        const auto& input = run.changes[node.inputs[i]];
        n.moved.positions |= input.positions;
        n.moved.flips |= input.flips;
        n.moved.groups |= copies && i != 0 ? 0 : input.groups; // the points' groups do not come along
    }
    n.moved.pivot = !isSource && run.changes[first].pivot;
    changed = {};
    if (!node.writesPositions)
    {
        out.positions = n.in.positions;
        out.bounds = n.in.bounds;
        changed.positions = n.moved.positions;
    }
    else if (positionsMove(n))
    {
        const auto count = n.mesh.topology->vertexCount;
        own.positions.resize(count);
        runPositions(n, own.positions);
        const auto status = boundsOf(own.positions.data(), count, out.bounds);
        if (status != Result::Ok)
        {
            return status;
        }
        out.positions = own.positions.data();
        changed.positions = changed.ran = true;
    }
    if (isSource)
    {
        const auto before = out.pivot;
        const auto status = run.previous == nullptr || run.dirty ?
            sourcePivot(run.step, n.mesh, out.bounds, out.pivot) : Result::Ok;
        changed.pivot = std::memcmp(&before, &out.pivot, sizeof(before)) != 0;
        return status;
    }
    out.pivot = run.values[pivotFrom].pivot;
    changed.pivot = run.changes[pivotFrom].pivot;
    if (!node.writesFlips)
    {
        out.flips = n.in.flips;
        changed.flips = n.moved.flips;
    }
    else if ((run.building || node.changesFlips) &&
        (run.previous == nullptr || run.dirty || n.moved.flips || n.groupMoved()))
    {
        own.flips.resize(triangleCount(n.mesh));
        changed.flips = runFlips(n, own.flips, out.flips);
        changed.ran = true;
        const auto any = std::find(own.flips.begin(), own.flips.end(), std::uint8_t{1}) != own.flips.end();
        out.flips = any ? own.flips.data() : nullptr;
    }
    runGroups(n, own, out, changed);
    return Result::Ok;
}

void allocateScratch(const Layout& layout, Scratch& scratch)
{
    const auto vertices = layout.maximumVertices;
    scratch.sums.normalSums.resize(vertices);
    scratch.sums.tangentSums.resize(vertices);
    scratch.sums.bitangentSums.resize(vertices);
    scratch.normals.resize(vertices);
    scratch.points.resize(vertices);
    scratch.welds.resize(vertices);
    scratch.elements.resize(std::max(vertices, layout.maximumTriangles));
    scratch.ringV.resize(layout.rings);
    scratch.repeats.resize(layout.steps.size());
}

void publishFixed(const Mesh& mesh, Published& out)
{
    out.vertices.resize(mesh.topology->vertexCount);
    out.indices.resize(mesh.topology->indices.size());
    for (auto i = std::size_t{}; i < out.vertices.size(); ++i)
    {
        auto& vertex = out.vertices[i];
        vertex = {};
        std::copy_n((*mesh.uvs)[i].data(), 2, vertex.uv);
        std::copy_n((mesh.columns.uv1 ? *mesh.columns.uv1 : *mesh.uvs)[i].data(), 2, vertex.uv2);
        std::fill_n(vertex.color, 4, 1.0f);
        if (mesh.columns.colors)
        {
            std::copy_n((*mesh.columns.colors)[i].data(), 4, vertex.color);
        }
    }
}

struct VertexColumns {
    Columns columns;
    LiberaProceduralModelVertex* vertices;
    auto positionOf(std::uint32_t i) const -> model::Vec3 { return columns.positionOf(i); }
    auto uOf(std::uint32_t i) const -> float { return columns.uOf(i); }
    auto vOf(std::uint32_t i) const -> float { return columns.vOf(i); }
    void store(std::uint32_t i, model::Vec3 n, model::Vec3 tangent, float sign)
    {
        model::setPosition(vertices[i], columns.positions[i]);
        const auto normal = columns.normalOf(i, n);
        model::storeFrame(vertices[i], normal, columns.kept == nullptr ? tangent :
            model::normalized(tangent - normal * model::dot(normal, tangent), tangent), sign);
    }
};

void publish(const Layout& layout, const Mesh& mesh, const Values& values, bool indices, Scratch& scratch, Published& out)
{
    const auto& topology = *mesh.topology;
    const auto* flips = values.flips;
    const auto reversed = [=](std::size_t triangle) { return flips != nullptr && flips[triangle] != 0; };
    model::rebuildNormalsOf(topology, scratch.sums, layout.tangents,
        VertexColumns{columnsOf(mesh, values, nullptr), out.vertices.data()}, reversed);
    // The frames above are right with V from 0 to 1 too: a longer V does not turn them.
    for (auto i = std::size_t{}; mesh.repeats && i < out.vertices.size(); ++i)
    {
        const auto from = (*mesh.repeats)[i];
        if (from != 0)
        {
            const auto ring = mesh.rings ? (*mesh.rings)[i] : Uv{};
            const auto y = static_cast<std::size_t>(ring[0]);
            const auto part = double{ring[0]} - static_cast<double>(y); // 0 on a ring, so that no ring after the last is read
            const auto v = ring[1] == 0 ? (*mesh.uvs)[i][1] * scratch.repeats[from - 1] :
                part == 0 ? scratch.ringV[y] : scratch.ringV[y] * (1 - part) + scratch.ringV[y + 1] * part;
            out.vertices[i].uv[1] = out.vertices[i].uv2[1] = static_cast<float>(v);
        }
    }
    for (auto triangle = std::size_t{}; indices && triangle < topology.triangles(); ++triangle)
    {
        const auto* corners = topology.indices.data() + triangle * 3;
        const auto reverse = reversed(triangle);
        out.indices[triangle * 3] = corners[0];
        out.indices[triangle * 3 + 1] = corners[reverse ? 2 : 1];
        out.indices[triangle * 3 + 2] = corners[reverse ? 1 : 2];
    }
    out.bounds = values.bounds;
    if (topology.vertexCount == 0)
    {
        out.bounds = {values.pivot, values.pivot};
    }
}

}
