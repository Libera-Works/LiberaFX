#include "GeometryPlanInternal.h"
#include <functional>

namespace liberafx::geometry_plan {

// Steps are compared with memcmp, so nothing in them may be padding: each struct is as large as its members together.
// A new member fails here until it is added to the sum, and then belongs in validParameters and movesAnimatedNumbers.
static_assert(sizeof(GroupRule) == sizeof(GroupRule::domain) + sizeof(GroupRule::test) + sizeof(GroupRule::combine) +
    sizeof(GroupRule::invert) + sizeof(GroupRule::animated) + sizeof(GroupRule::minimum) + sizeof(GroupRule::maximum) +
    sizeof(GroupRule::direction) + sizeof(GroupRule::angleDegrees) + sizeof(GroupRule::first) + sizeof(GroupRule::every) +
    sizeof(GroupRule::run), "GroupRule has padding or a member that is not in this sum");
static_assert(sizeof(CopyRule) == sizeof(CopyRule::source) + sizeof(CopyRule::slot) + sizeof(CopyRule::count) +
    sizeof(CopyRule::moving) + sizeof(CopyRule::align) + sizeof(CopyRule::animated) + sizeof(CopyRule::seed) +
    sizeof(CopyRule::scale) + sizeof(CopyRule::rotationFrom) + sizeof(CopyRule::rotationTo) + sizeof(CopyRule::copyColumn) +
    sizeof(CopyRule::centerColumn),
    "CopyRule has padding or a member that is not in this sum");
static_assert(sizeof(SweepRule) == sizeof(SweepRule::path) + sizeof(SweepRule::section) + sizeof(SweepRule::segments) +
    sizeof(SweepRule::sides) + sizeof(SweepRule::capped) + sizeof(SweepRule::tile) + sizeof(SweepRule::animated) +
    sizeof(SweepRule::slot) + sizeof(SweepRule::strips) + sizeof(SweepRule::closed) + sizeof(SweepRule::corners) + sizeof(SweepRule::columns) + sizeof(SweepRule::moving) +
    sizeof(SweepRule::length) + sizeof(SweepRule::pathRadius) + sizeof(SweepRule::turns) + sizeof(SweepRule::sweepDegrees) +
    sizeof(SweepRule::tileLength) + sizeof(SweepRule::values) + sizeof(SweepRule::radiusCurve) + sizeof(SweepRule::twistCurve),
    "SweepRule has padding or a member that is not in this sum");
static_assert(sizeof(MeshRule) == sizeof(MeshRule::slot) + sizeof(MeshRule::points) + sizeof(MeshRule::triangles) +
    sizeof(MeshRule::columns) + sizeof(MeshRule::edges) + sizeof(MeshRule::boundary) + sizeof(MeshRule::places) +
    sizeof(MeshRule::fill) + sizeof(MeshRule::everyInnerLine) + sizeof(MeshRule::flip) + sizeof(MeshRule::precision) + sizeof(MeshRule::distance),
    "MeshRule has padding or a member that is not in this sum");
static_assert(sizeof(RowColumns) == sizeof(RowColumns::count) + sizeof(RowColumns::columns) && kLbRowUv0 >= point_set::kLbMaxUserColumns,
    "RowColumns has padding, or the number of a user column is that of another one");
static_assert(sizeof(Step) == sizeof(Step::operation) + sizeof(Step::inputCount) + sizeof(Step::inputs) +
    sizeof(Step::group) + sizeof(Step::invertGroup) + sizeof(Step::shape) + sizeof(Step::modifier) + sizeof(Step::rule) +
    sizeof(Step::copies) + sizeof(Step::sweep) + sizeof(Step::mesh) + sizeof(Step::varies) + sizeof(Step::rowColumns),
    "Step has padding or a member that is not in this sum");

static auto within(const float* values, std::uint32_t count, float limit) -> bool
{
    for (auto i = 0u; i < count; ++i)
    {
        if (!std::isfinite(values[i]) || std::abs(values[i]) > limit)
        {
            return false;
        }
    }
    return true;
}

static auto validRule(const GroupRule& rule) -> bool
{
    if (rule.domain > GroupDomain::Triangle || rule.test > GroupTest::Every || rule.combine > GroupCombine::Subtract ||
        rule.invert > 1 || rule.animated > 1 || !within(rule.minimum, 3, model::kLbMaximumCoordinate) ||
        !within(rule.maximum, 3, model::kLbMaximumCoordinate) || !within(rule.direction, 3, model::kLbMaximumCoordinate) ||
        !within(&rule.angleDegrees, 1, 180) || rule.angleDegrees < 0 || rule.every == 0 || rule.run == 0 ||
        rule.run > rule.every)
    {
        return false;
    }
    const auto direction = model::Vec3{rule.direction[0], rule.direction[1], rule.direction[2]};
    return rule.test != GroupTest::Normal || model::dot(direction, direction) > 1.e-12f;
}

static auto validCopies(const CopyRule& rule) -> bool
{
    const auto given = rule.source == PointSource::Given;
    const auto last = std::max(rule.copyColumn, rule.centerColumn);
    return std::min(rule.copyColumn, rule.centerColumn) >= -1 && last < static_cast<std::int32_t>(point_set::kLbMaxUserColumns) &&
        (last < 0 || rule.copyColumn != rule.centerColumn) && (rule.moving == 0 || rule.centerColumn < 0) && rule.source <= PointSource::Given && rule.moving <= 1 && rule.align <= 1 && rule.animated <= 1 &&
        (given ? rule.count <= LIBERA_PROCEDURAL_MAX_VERTICES &&
                (rule.count != 0 || rule.moving == 0) :
            rule.slot == 0 && rule.count == 0 && rule.moving == 0) &&
        within(rule.scale, 2, model::kLbMaximumCoordinate) && rule.scale[0] >= 0 && rule.scale[1] >= 0 &&
        within(rule.rotationFrom, 3, model::kLbMaximumCoordinate) && within(rule.rotationTo, 3, model::kLbMaximumCoordinate);
}

auto takesPoints(const Step& step, bool moving) -> bool
{
    return step.operation == Operation::CopyToPoints && step.copies.source == PointSource::Given &&
        (step.copies.moving != 0) == moving;
}

auto takesCurve(const Step& step, bool moving) -> bool
{
    return step.operation == Operation::Sweep && step.sweep.path == SweepPath::Given && (step.sweep.moving != 0) == moving;
}

auto takesMesh(const Step& step) -> bool { return step.operation == Operation::PointSet; }

// Each column once, rising, all before `end`, and nothing in the places that are not used.
static auto validColumns(const RowColumns& columns, std::uint32_t end) -> bool
{
    if (columns.count == 0 || columns.count > kLbMaxRowColumns)
    {
        return false;
    }
    const auto known = [=](std::uint32_t column) { return column < end && (column < point_set::kLbMaxUserColumns || column >= kLbRowUv0); };
    return std::all_of(columns.begin(), columns.end(), known) &&
        std::adjacent_find(columns.begin(), columns.end(), std::greater_equal<>{}) == columns.end() &&
        std::all_of(columns.end(), columns.columns + kLbMaxRowColumns, [](std::uint16_t rest) { return rest == 0; });
}

// Only a modifier that moves the points that are there can have other values from vertex to vertex, and a Sweep from curve to curve.
static auto validRows(const Step& step) -> bool
{
    const auto& m = step.modifier;
    const auto& sweep = step.sweep;
    if (step.operation == Operation::Sweep && step.varies != 0)
    {
        return step.varies < 1u << 4 && validColumns(step.rowColumns, kLbRowUv0) && takesCurve(step, false) &&
            sweep.section <= SweepSection::Strip && ((step.varies & 3u) == 0 || (sweep.animated & 1u) != 0) &&
            ((step.varies & 12u) == 0 || (sweep.animated & 2u) != 0);
    }
    if (step.varies == 0)
    {
        const auto none = RowColumns{};
        return std::memcmp(&step.rowColumns, &none, sizeof(none)) == 0;
    }
    return step.varies < 1u << 15 && validColumns(step.rowColumns, kLbRowColor + 1) && (m.flags & LIBERA_MOD_ANIMATED) != 0 && m.kind < LIBERA_MOD_MIRROR;
}

auto validParameters(const Step& step) -> bool
{
    if (step.operation > Operation::PointSet || step.inputCount > kLbMaxGeometryInputs || step.invertGroup > 1 ||
        step.group < kLbNoGeometryGroup || step.group >= static_cast<std::int32_t>(kLbMaxGeometryGroups))
    {
        return false;
    }
    auto expected = Step{};
    expected.operation = step.operation;
    expected.inputCount = step.inputCount;
    std::copy_n(step.inputs, step.inputCount, expected.inputs);
    auto valid = step.inputCount == 1;
    switch (step.operation)
    {
    case Operation::Shape:
        expected.shape = step.shape;
        valid = step.inputCount == 0 && model::validShape(step.shape);
        break;
    case Operation::Modifier:
        expected.modifier = step.modifier;
        expected.group = step.group;
        expected.invertGroup = step.group >= 0 ? step.invertGroup : 0;
        expected.varies = step.varies;
        expected.rowColumns = step.rowColumns;
        valid = valid && model::validModifier(step.modifier) && validRows(step);
        break;
    case Operation::Merge: valid = step.inputCount >= 1; break;
    case Operation::Group:
        expected.rule = step.rule;
        expected.group = step.group;
        valid = valid && step.group >= 0 && validRule(step.rule);
        break;
    case Operation::Keep:
        expected.group = step.group;
        expected.invertGroup = step.invertGroup;
        valid = valid && step.group >= 0;
        break;
    case Operation::CopyToPoints:
        expected.copies = step.copies;
        valid = step.inputCount == (step.copies.source == PointSource::Mesh ? 2u : 1u) && validCopies(step.copies);
        break;
    case Operation::Sweep:
        expected.sweep = step.sweep;
        expected.varies = step.varies;
        expected.rowColumns = step.rowColumns;
        valid = step.inputCount == 0 && validSweep(step.sweep) && validRows(step);
        break;
    case Operation::PointSet:
        expected.mesh = step.mesh;
        valid = step.inputCount == 0 && validMesh(step.mesh);
        break;
    }
    return valid && std::memcmp(&expected, &step, sizeof(step)) == 0;
}

static auto timed(const Step& step) -> bool
{
    const auto& m = step.modifier;
    if (step.operation != Operation::Modifier)
    {
        return false;
    }
    return m.kind == LIBERA_MOD_TWIST ? m.values[1] != 0 || has(step.varies, 1) :
        (m.kind == LIBERA_MOD_WAVE || m.kind == LIBERA_MOD_NOISE) && (m.values[3] != 0 || has(step.varies, 3));
}

auto readsTime(const Step& step) -> bool
{
    // A Wave or Noise without an amplitude does nothing; a Twist without an angle still turns.
    return timed(step) && (step.modifier.kind == LIBERA_MOD_TWIST || step.modifier.values[0] != 0 || has(step.varies, 0));
}

static auto addsPoints(const LiberaProceduralModelModifier& m) -> bool
{
    return m.kind == LIBERA_MOD_ARRAY || m.kind == LIBERA_MOD_SUBDIVIDE || m.kind == LIBERA_MOD_SOLIDIFY ||
        (m.kind == LIBERA_MOD_MIRROR && (m.flags & LIBERA_MOD_MIRROR_KEEP_ORIGINAL) != 0);
}

static auto usesPivot(const LiberaProceduralModelModifier& m) -> bool
{
    return (m.flags & LIBERA_MOD_CUSTOM_PIVOT) == 0 && m.kind != LIBERA_MOD_WAVE && m.kind != LIBERA_MOD_INFLATE &&
        m.kind != LIBERA_MOD_SUBDIVIDE && m.kind != LIBERA_MOD_SOLIDIFY;
}

// Everything the first `inputCount` inputs, whose meshes the node takes over, decide about it; its own step adds to it
// after this.
// What the columns of a mesh take for a vertex at most.
static auto bytesOfColumns(std::uint32_t user) -> std::uint32_t
{
    return static_cast<std::uint32_t>(sizeof(Uv) + sizeof(Rgba) + sizeof(model::Vec3) + user * sizeof(Rgba));
}

static auto joinInputs(const std::vector<Node>& nodes, std::uint32_t inputCount, Node& node) -> Problem
{
    for (auto i = 0u; i < inputCount; ++i)
    {
        const auto& input = nodes[node.inputs[i]];
        if (((input.triangleGroups ^ node.triangleGroups) & input.groups & node.groups) != 0)
        {
            return Problem::Group;
        }
        node.groups |= input.groups;
        node.triangleGroups |= input.triangleGroups;
        node.changingGroups |= input.changingGroups;
        node.changesPositions |= input.changesPositions;
        node.changesFlips |= input.changesFlips;
        node.columnBytes = std::max(node.columnBytes, input.columnBytes);
        node.counts.vertices += input.counts.vertices;
        node.counts.triangles += input.counts.triangles;
        node.counts.edges += input.counts.edges;
        node.counts.boundary += input.counts.boundary;
        node.counts.places += input.counts.places;
    }
    if (node.inputCount != 0)
    {
        node.pivotShape = nodes[node.inputs[0]].pivotShape;
        node.changesPivot = nodes[node.inputs[0]].changesPivot;
    }
    return Problem::None;
}

static void describeModifier(const Step& step, Node& node)
{
    const auto& m = step.modifier;
    const auto live = (m.flags & LIBERA_MOD_ANIMATED) != 0 || timed(step);
    const auto groupChanges = step.group >= 0 && has(node.changingGroups, static_cast<std::uint32_t>(step.group));
    node.writesPositions = true;
    node.readsPivot = usesPivot(m);
    node.readsNormals = m.kind == LIBERA_MOD_INFLATE || m.kind == LIBERA_MOD_SOLIDIFY;
    node.writesFlips = m.kind == LIBERA_MOD_TRANSFORM || m.kind == LIBERA_MOD_MIRROR;
    if (m.kind == LIBERA_MOD_SUBDIVIDE)
    {
        node.mapping = Mapping::Split;
        node.counts = model::subdividedCounts(node.counts);
    }
    else if (m.kind == LIBERA_MOD_SOLIDIFY)
    {
        node.mapping = Mapping::Shell;
        node.counts = model::solidifiedCounts(node.counts);
    }
    else if (addsPoints(m) && (m.kind == LIBERA_MOD_MIRROR || m.count > 1))
    {
        node.mapping = Mapping::Copies;
        node.counts = model::copiedCounts(node.counts, m.kind == LIBERA_MOD_MIRROR ? 2 : m.count);
    }
    node.changesFlips |= (node.writesFlips || m.kind == LIBERA_MOD_ARRAY) && (live || groupChanges);
    node.changesPositions |= live || groupChanges || (node.readsPivot && node.changesPivot) ||
        (node.readsNormals && node.changesFlips);
    node.writesFlips |= node.mapping != Mapping::Same;
    node.writesGroups = node.mapping != Mapping::Same ? node.groups : 0;
}

static auto describeGroup(const Step& step, Node& node) -> Problem
{
    const auto bit = 1u << step.group;
    const auto& rule = step.rule;
    const auto onTriangles = rule.domain == GroupDomain::Triangle;
    const auto extends = rule.combine != GroupCombine::Replace;
    if (extends && (node.groups & bit) != 0 && ((node.triangleGroups & bit) != 0) != onTriangles)
    {
        return Problem::Group;
    }
    const auto changing = rule.animated != 0 || (rule.test == GroupTest::Box && node.changesPositions) ||
        (rule.test == GroupTest::Normal && (node.changesPositions || node.changesFlips)) ||
        (extends && (node.changingGroups & bit) != 0);
    node.groups |= bit;
    node.writesGroups = bit;
    node.triangleGroups = onTriangles ? node.triangleGroups | bit : node.triangleGroups & ~bit;
    node.changingGroups = changing ? node.changingGroups | bit : node.changingGroups & ~bit;
    node.readsNormals = rule.test == GroupTest::Normal && !onTriangles;
    return Problem::None;
}

static void describeCopies(const Step& step, const std::vector<Node>& nodes, Node& node)
{
    const auto& rule = step.copies;
    node.mapping = Mapping::Copies;
    node.readsPivot = true;
    node.changesPositions |= rule.animated != 0 || rule.moving != 0 || node.changesPivot;
    node.points = std::max(rule.count, 1u); // 0: not known yet, so the counts are the least it can make
    if (rule.source == PointSource::Mesh)
    {
        const auto& points = nodes[node.inputs[1]];
        node.points = static_cast<std::uint32_t>(points.counts.places);
        node.readsNormals = rule.align != 0;
        node.changesPositions |= points.changesPositions || (node.readsNormals && points.changesFlips);
        node.pivotShape = points.pivotShape;
        node.changesPivot = points.changesPivot;
    }
    node.counts = model::copiedCounts(node.counts, node.points);
    if (const auto last = std::max(rule.copyColumn, rule.centerColumn); last >= 0)
    {
        node.columnBytes = std::max(node.columnBytes, bytesOfColumns(static_cast<std::uint32_t>(last) + 1));
    }
}

static auto describe(const Step& step, const std::vector<Node>& nodes, Node& node) -> Problem
{
    const auto joined = joinInputs(nodes, step.operation == Operation::CopyToPoints ? 1 : node.inputCount, node);
    if (joined != Problem::None)
    {
        return joined;
    }
    const auto bit = step.group >= 0 ? 1u << step.group : 0u;
    switch (step.operation)
    {
    case Operation::Shape:
        node.mapping = Mapping::Source;
        node.counts = model::shapeCounts(step.shape);
        node.pivotShape = static_cast<std::uint32_t>(nodes.size());
        node.writesPositions = true;
        node.changesPositions = node.changesPivot = (step.shape.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) != 0;
        return step.shape.pivotMode == LIBERA_PIVOT_VERTEX && step.shape.pivotVertex >= node.counts.vertices ?
            Problem::Parameters : Problem::None;
    case Operation::Sweep:
        node.mapping = Mapping::Source;
        node.counts = sweepCounts(step.sweep);
        node.pivotShape = static_cast<std::uint32_t>(nodes.size());
        node.writesPositions = true;
        node.changesPositions = step.sweep.animated != 0 || step.sweep.moving != 0;
        node.columnBytes = step.sweep.columns != 0 ? bytesOfColumns(step.sweep.columns) : 0;
        return Problem::None;
    case Operation::PointSet:
        node.mapping = Mapping::Source;
        node.counts = meshCounts(step.mesh);
        node.pivotShape = static_cast<std::uint32_t>(nodes.size());
        node.writesPositions = true;
        node.columnBytes = bytesOfColumns(step.mesh.columns);
        return Problem::None;
    case Operation::Modifier:
        if ((node.groups & bit) != bit)
        {
            return Problem::Group;
        }
        if (bit != 0 && addsPoints(step.modifier))
        {
            return Problem::GroupOnPointCount;
        }
        describeModifier(step, node);
        return Problem::None;
    case Operation::Group: return describeGroup(step, node);
    case Operation::Keep:
        if ((node.groups & bit) == 0)
        {
            return Problem::Group;
        }
        if ((node.changingGroups & bit) != 0)
        {
            return Problem::ChangingPointCount;
        }
        node.mapping = Mapping::Listed;
        node.counts.boundary = node.counts.edges; // a cut opens edges that were inside
        break;
    case Operation::Merge: node.mapping = Mapping::Joined; break;
    case Operation::CopyToPoints: describeCopies(step, nodes, node); break;
    }
    node.writesPositions = node.writesFlips = true;
    node.writesGroups = node.groups;
    return Problem::None;
}

static void markUsed(std::vector<Node>& nodes, std::uint32_t result)
{
    nodes[result].used = true;
    for (auto i = result + 1; i-- > 0;)
    {
        for (auto input = 0u; nodes[i].used && input < nodes[i].inputCount; ++input)
        {
            nodes[nodes[i].inputs[input]].used = true;
        }
    }
}

// The plan keeps the columns that a changing node, or the result, reads or starts from.
static void keepColumns(std::vector<Node>& nodes, std::uint32_t index)
{
    const auto keep = [&](const auto& writes)
    {
        auto owner = index;
        while (!writes(nodes[owner]) && nodes[owner].inputCount != 0)
        {
            owner = nodes[owner].inputs[0];
        }
        nodes[owner].keepsValues = true;
    };
    keep([](const Node& node) { return node.writesPositions; });
    keep([](const Node& node) { return node.writesFlips; });
    for (auto group = 0u; group < kLbMaxGeometryGroups; ++group)
    {
        if (has(nodes[index].groups, group))
        {
            keep([&](const Node& node) { return has(node.writesGroups, group); });
        }
    }
    nodes[index].keepsMesh = true;
}

static auto meshBytes(const Node& node, bool rings) -> std::uint64_t
{
    const auto& c = node.counts;
    const auto topologyAndUvs = c.triangles * 12 + c.vertices * (rings ? 26 : 18) + // with `repeats` and `rings`, which few meshes have
        c.vertices * node.columnBytes + (node.columnBytes != 0 ? c.triangles * 4 : 0);
    switch (node.mapping)
    {
    case Mapping::Same: return 0;
    case Mapping::Source: return topologyAndUvs + c.vertices * sizeof(model::SourceSample);
    case Mapping::Split: return topologyAndUvs + c.vertices * 8; // one edge a new point
    case Mapping::Shell: return topologyAndUvs + c.vertices * 3; // twelve bytes a boundary edge of four points
    case Mapping::Listed: return topologyAndUvs + c.vertices * 4 + c.triangles * 4;
    default: return topologyAndUvs + std::uint64_t{node.points} * 4;
    }
}

static auto groupBytes(const Node& node, std::uint32_t mask) -> std::uint64_t
{
    auto bytes = std::uint64_t{};
    for (auto group = 0u; group < kLbMaxGeometryGroups; ++group)
    {
        bytes += !has(mask, group) ? 0 : has(node.triangleGroups, group) ? node.counts.triangles : node.counts.vertices;
    }
    return bytes;
}

// The most user columns that a mesh of the plan has.
static auto userColumns(const Step* steps, std::uint32_t stepCount) -> std::uint64_t
{
    auto out = std::uint32_t{};
    for (auto i = 0u; i < stepCount; ++i)
    {
        const auto& step = steps[i];
        out = std::max({out, step.mesh.columns, step.sweep.columns,
            static_cast<std::uint32_t>(std::max(step.copies.copyColumn, step.copies.centerColumn) + 1)});
    }
    return out;
}

static auto retainedBytes(const Layout& layout, const Step* steps, std::uint32_t stepCount) -> std::uint64_t
{
    // A step: the plan's and the instance's, its values of the rows, whether it is needed, its mark and its repeats.
    auto bytes = std::uint64_t{stepCount} * (2 * sizeof(Step) + sizeof(std::vector<float>) + 2 + sizeof(double)) + sizeof(PlanData) + sizeof(InstanceData) +
        layout.nodes.size() * (sizeof(Node) + sizeof(Mesh) + 2 * sizeof(Buffers) + 2 * sizeof(Values) + sizeof(Changes) +
            2 * sizeof(GivenPoints) + 2 * userColumns(steps, stepCount) * sizeof(Shared<Rgba>));
    const auto& result = layout.nodes[layout.result];
    for (const auto& node : layout.nodes)
    {
        const auto& c = node.counts;
        if (node.keepsValues)
        {
            bytes += (node.writesPositions ? c.vertices * sizeof(model::Vec3) : 0) +
                (node.writesFlips ? c.triangles : 0) + groupBytes(node, node.writesGroups);
        }
        // The rows and the number of each vertex, and the instance's 16 values a row: at most as many as vertices.
        bytes += node.used && steps[node.step].varies != 0 ? c.vertices * (sizeof(std::uint32_t) + 16 * sizeof(float) +
            steps[node.step].rowColumns.count * sizeof(Rgba)) : 0;
        // A mesh belongs to the node that made it: its readers count it once too often at most.
        bytes += node.used && node.keepsMesh ? meshBytes(node, layout.rings != 0) : 0;
        bytes += node.used && steps[node.step].operation == Operation::Sweep ? sweepPathBytes(steps[node.step].sweep) : 0;
        bytes += node.used && takesMesh(steps[node.step]) ? fillBytes(steps[node.step].mesh) : 0;
        bytes += takesCurve(steps[node.step], true) ? steps[node.step].sweep.corners * sizeof(std::uint32_t) : 0;
        // Given points: the plan's, and the instance's when they move.
        bytes += node.used && node.inputCount == 1 ? std::uint64_t{node.points} * 2 * 2 * sizeof(model::Vec3) : 0;
        bytes += (node.used && node.writesPositions && node.changesPositions ? c.vertices * sizeof(model::Vec3) : 0) +
            (node.used && node.writesFlips && node.changesFlips ? c.triangles : 0) +
            (node.used ? groupBytes(node, node.writesGroups & node.changingGroups) : 0);
    }
    const auto published = result.counts.vertices * sizeof(LiberaProceduralModelVertex) +
        result.counts.triangles * 3 * sizeof(std::uint32_t);
    bytes += published;
    if (result.changes())
    {
        bytes += published + groupBytes(result, result.changingGroups) +
            std::uint64_t{layout.maximumVertices} * (4 * sizeof(model::Vec3) + 2) +
            std::max(layout.maximumVertices, layout.maximumTriangles);
    }
    return bytes;
}

// Which nodes keep their columns and meshes, and the size of the scratch memory.
static void planMemory(Layout& layout)
{
    auto& nodes = layout.nodes;
    keepColumns(nodes, layout.result);
    for (auto i = 0u; i < nodes.size(); ++i)
    {
        if (!nodes[i].used)
        {
            continue;
        }
        layout.maximumVertices = std::max(layout.maximumVertices, static_cast<std::uint32_t>(nodes[i].counts.vertices));
        layout.maximumTriangles = std::max(layout.maximumTriangles, static_cast<std::uint32_t>(nodes[i].counts.triangles));
        if (nodes[i].changes())
        {
            keepColumns(nodes, i);
            for (auto input = 0u; input < nodes[i].inputCount; ++input)
            {
                keepColumns(nodes, nodes[i].inputs[input]);
            }
        }
    }
    // The pivot of the result may move alone, which reads the shape's points again.
    nodes[nodes[layout.result].pivotShape].keepsMesh |= nodes[layout.result].changes();
    for (auto i = static_cast<std::uint32_t>(nodes.size()); i-- > 0;)
    {
        if (nodes[i].keepsMesh && nodes[i].mapping == Mapping::Same)
        {
            nodes[nodes[i].inputs[0]].keepsMesh = true;
        }
    }
}

static auto withinLimits(const Step& step, const Node& node, const Limits& limits) -> bool
{
    const auto tightest = [&](std::uint32_t common, std::uint32_t animated, std::uint32_t plan, std::uint32_t shape)
    {
        auto value = node.changes() ? animated : common;
        value = plan != 0 ? std::min(value, plan) : value;
        return step.operation == Operation::Shape && shape != 0 ? std::min(value, shape) : value;
    };
    return node.counts.vertices <= tightest(LIBERA_PROCEDURAL_MAX_VERTICES, LIBERA_PROCEDURAL_MAX_ANIMATED_VERTICES,
            limits.maxVertices, step.shape.maxVertices) &&
        node.counts.triangles <= tightest(LIBERA_PROCEDURAL_MAX_TRIANGLES, LIBERA_PROCEDURAL_MAX_ANIMATED_TRIANGLES,
            limits.maxTriangles, step.shape.maxTriangles);
}

auto compileLayout(const Step* steps, std::uint32_t count, const Limits& limits, Layout& layout, Failure& failure) -> Result
{
    const auto fail = [&](Problem problem, std::uint32_t step)
    {
        failure = {problem, step};
        return problem == Problem::Limit ? Result::InsufficientWork : Result::InvalidArgument;
    };
    if (steps == nullptr || count == 0)
    {
        return fail(Problem::Order, 0);
    }
    auto nodeOfStep = std::vector<std::uint32_t>(count);
    layout.steps.resize(count);
    layout.nodes.reserve(count);
    for (auto i = 0u; i < count; ++i)
    {
        const auto& step = steps[i];
        if (!validParameters(step))
        {
            return fail(Problem::Parameters, i);
        }
        auto inputs = std::array<std::uint32_t, kLbMaxGeometryInputs>{};
        for (auto input = 0u; input < step.inputCount; ++input)
        {
            if (step.inputs[input] >= i)
            {
                return fail(Problem::Order, i);
            }
            inputs[input] = nodeOfStep[step.inputs[input]];
        }
        const auto isModifier = step.operation == Operation::Modifier;
        const auto passes = (isModifier && (step.modifier.flags & LIBERA_MOD_ENABLED) == 0) ||
            (step.operation == Operation::Merge && step.inputCount == 1);
        const auto levels = passes ? 0u : isModifier && step.modifier.kind == LIBERA_MOD_SUBDIVIDE ? step.modifier.count : 1u;
        nodeOfStep[i] = inputs[0];
        for (auto level = 0u; level < levels; ++level)
        {
            auto node = Node{};
            node.step = i;
            node.inputCount = step.inputCount;
            node.inputs = inputs;
            const auto problem = describe(step, layout.nodes, node);
            if (problem != Problem::None)
            {
                return fail(problem, i);
            }
            // Refused before the next step multiplies the counts again.
            if (!withinLimits(step, node, limits))
            {
                return fail(Problem::Limit, i);
            }
            inputs[0] = nodeOfStep[i] = static_cast<std::uint32_t>(layout.nodes.size());
            layout.nodes.push_back(node);
        }
    }
    layout.nodes.shrink_to_fit();
    layout.result = nodeOfStep[count - 1];
    markUsed(layout.nodes, layout.result);
    planMemory(layout);
    for (const auto& node : layout.nodes)
    {
        const auto& step = steps[node.step];
        if (node.used)
        {
            layout.steps[node.step] = 1;
        }
        layout.tangents |= node.used && (step.operation == Operation::Sweep || takesMesh(step) ||
            (step.operation == Operation::Shape && (step.shape.flags & LIBERA_PROCEDURAL_TANGENTS) != 0));
    }
    for (auto i = 0u; i < count; ++i)
    {
        layout.rings += steps[i].operation == Operation::Sweep ? sweepMovingRings(steps[i]) : 0;
    }
    const auto& result = layout.nodes[layout.result];
    layout.counts.vertices = static_cast<std::uint32_t>(result.counts.vertices);
    layout.counts.indices = static_cast<std::uint32_t>(result.counts.triangles * 3);
    layout.counts.changing = result.changes() ? 1 : 0;
    layout.counts.retainedBytes = retainedBytes(layout, steps, count);
    return layout.counts.retainedBytes > LIBERA_PROCEDURAL_MAX_WORK_BYTES ? fail(Problem::Limit, count - 1) : Result::Ok;
}

}
