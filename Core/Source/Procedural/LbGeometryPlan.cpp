#include "GeometryPlanInternal.h"
#include <atomic>
#include <mutex>
#include <new>
#include <unordered_map>

namespace liberafx::geometry_plan {

template<typename T>
static auto vectorBytes(const std::vector<T>& values) -> std::uint64_t
{
    return values.capacity() * sizeof(T);
}

static auto buffersBytes(const std::vector<Buffers>& all) -> std::uint64_t
{
    auto bytes = vectorBytes(all);
    for (const auto& buffers : all)
    {
        bytes += vectorBytes(buffers.positions) + vectorBytes(buffers.flips);
        for (const auto& group : buffers.groups)
        {
            bytes += vectorBytes(group);
        }
    }
    return bytes;
}

static auto givenBytes(const std::vector<GivenPoints>& all) -> std::uint64_t
{
    auto bytes = vectorBytes(all);
    for (const auto& given : all)
    {
        bytes += vectorBytes(given.positions) + vectorBytes(given.normals) + vectorBytes(given.corners); // the lines: fillBytes
    }
    return bytes;
}

static auto publishedBytes(const Published& published) -> std::uint64_t
{
    return vectorBytes(published.vertices) + vectorBytes(published.indices);
}

static auto planBytes(const PlanData& plan) -> std::uint64_t
{
    auto bytes = sizeof(plan) + vectorBytes(plan.layout.nodes) + vectorBytes(plan.steps) + vectorBytes(plan.values) +
        vectorBytes(plan.meshes) + buffersBytes(plan.buffers) + publishedBytes(plan.initial) + givenBytes(plan.given);
    for (auto i = std::size_t{}; i < plan.meshes.size(); ++i)
    {
        const auto& mesh = plan.meshes[i];
        const auto& step = plan.steps[plan.layout.nodes[i].step];
        bytes += plan.given[i].mesh ? fillBytes(step.mesh) : 0;
        bytes += mesh.path ? sweepPathBytes(step.sweep) : 0;
        bytes += vectorBytes(mesh.rowOf) + vectorBytes(mesh.rows);
        if (mesh.topology && plan.layout.nodes[i].mapping != Mapping::Same)
        {
            const auto& t = *mesh.topology;
            bytes += (t.indices.size() + t.welds.size() + t.normalGroups.size()) * 4 +
                vectorBytes(*mesh.uvs) + (mesh.repeats ? vectorBytes(*mesh.repeats) : 0) + (mesh.rings ? vectorBytes(*mesh.rings) : 0) +
                vectorBytes(mesh.stage.edges) + vectorBytes(mesh.stage.edgeTriangles) +
                columnsBytes(mesh.columns) + vectorBytes(mesh.points) + vectorBytes(mesh.triangles) + mesh.samples.size() * sizeof(model::SourceSample);
        }
    }
    return bytes;
}

// What the caller hands over, by CopyRule::slot and SweepRule::slot.
struct PointSets {
    const Points* sets;
    std::uint32_t count;
    static auto slotOf(const Step& step) -> std::uint32_t
    {
        return step.operation == Operation::Sweep ? step.sweep.slot : takesMesh(step) ? step.mesh.slot : step.copies.slot;
    }
    auto of(const Step& step) const -> const Points& { return sets[slotOf(step)]; }
    // The lines of a Fill, or null where one of its sets has none. Returns how many.
    auto linesOf(const MeshRule& rule, const point_set::PointSet* (&lines)[kLbMaxGeometryPointSets]) const -> std::uint32_t
    {
        auto found = 0u;
        for (auto slot = 0u; slot < kLbMaxGeometryPointSets; ++slot)
        {
            if ((rule.fill >> slot & 1u) != 0)
            {
                lines[found++] = sets != nullptr && slot < count ? sets[slot].curve : nullptr;
            }
        }
        return found;
    }
};

// Whether the mesh is the one that the rule was described with.
static auto fits(const MeshRule& rule, const point_set::PointSet& mesh) -> bool
{
    return !mesh.lines() && !mesh.animated() && mesh.count(point_set::Domain::Point) == rule.points &&
        mesh.count(point_set::Domain::Primitive) == rule.triangles;
}

static auto giveMesh(const Step& step, const PointSets& points, GivenPoints& given) -> Result
{
    const auto& rule = step.mesh;
    if (rule.fill == 0)
    {
        given.mesh = std::make_shared<const point_set::PointSet>(*points.of(step).mesh);
        return Result::Ok;
    }
    auto notes = FillNotes{};
    const point_set::PointSet* lines[kLbMaxGeometryPointSets]{};
    const auto count = points.linesOf(rule, lines);
    for (auto i = 0u; i < count; ++i)
    {
        given.lines.push_back(*lines[i]);
    }
    const auto status = fillCurves(lines, count, rule, given.mesh, notes);
    return status != Result::Ok || fits(rule, *given.mesh) ? status : Result::InvalidArgument;
}

static auto vectorAt(const float* values, std::uint32_t i) -> model::Vec3
{
    return {values[i * 3], values[i * 3 + 1], values[i * 3 + 2]};
}

// Every step that takes such points finds them, as many as it says and finite. The steps are valid.
static auto checkPoints(const Step* steps, std::uint32_t count, bool moving, const PointSets& points, Failure& failure) -> Result
{
    for (auto i = 0u; i < count; ++i)
    {
        if (takesMesh(steps[i]) && !moving)
        {
            const auto& rule = steps[i].mesh;
            const auto* mesh = points.sets != nullptr && rule.slot < points.count ? points.of(steps[i]).mesh : nullptr;
            const point_set::PointSet* lines[kLbMaxGeometryPointSets]{};
            const auto lineSets = points.linesOf(rule, lines);
            const auto curves = std::all_of(lines, lines + lineSets, [](const auto* set) { return set != nullptr && set->curve(); });
            if (rule.points == 0 || (rule.fill != 0 ? !curves : mesh == nullptr || mesh->curve() || !fits(rule, *mesh)))
            {
                failure = {Problem::Points, i};
                return Result::InvalidArgument;
            }
        }
        if (takesCurve(steps[i], moving))
        {
            const auto* curve = points.sets != nullptr && steps[i].sweep.slot < points.count ? points.of(steps[i]).curve : nullptr;
            auto found = steps[i].sweep;
            if (curve == nullptr || describeCurves(*curve, found) != Result::Ok ||
                (!moving && (found.strips != steps[i].sweep.strips || found.closed != steps[i].sweep.closed ||
                    found.corners != steps[i].sweep.corners || found.columns != steps[i].sweep.columns)))
            {
                failure = {Problem::Points, i};
                return Result::InvalidArgument;
            }
        }
        if (!takesPoints(steps[i], moving))
        {
            continue;
        }
        const auto& rule = steps[i].copies;
        auto good = rule.count != 0 && points.sets != nullptr && rule.slot < points.count && points.of(steps[i]).count == rule.count &&
            points.of(steps[i]).positions != nullptr;
        for (auto point = 0u; good && point < rule.count; ++point)
        {
            const auto& set = points.of(steps[i]);
            good = model::finite(vectorAt(set.positions, point)) &&
                (set.normals == nullptr || model::finite(vectorAt(set.normals, point)));
        }
        if (!good)
        {
            failure = {Problem::Points, i};
            return Result::InvalidArgument;
        }
    }
    return Result::Ok;
}

static auto samePoints(const GivenPoints& held, const Points& points) -> bool
{
    for (auto i = 0u; i < points.count; ++i)
    {
        const auto position = vectorAt(points.positions, i);
        const auto normal = points.normals != nullptr ? vectorAt(points.normals, i) : model::Vec3{0, 1, 0};
        if (std::memcmp(&held.positions[i], &position, sizeof(position)) != 0 ||
            std::memcmp(&held.normals[i], &normal, sizeof(normal)) != 0)
        {
            return false;
        }
    }
    return held.positions.size() == points.count;
}

static void copyPoints(const Points& points, GivenPoints& out)
{
    for (auto i = 0u; i < points.count; ++i)
    {
        out.positions[i] = vectorAt(points.positions, i);
        out.normals[i] = points.normals != nullptr ? vectorAt(points.normals, i) : model::Vec3{0, 1, 0};
    }
}

// How often each Sweep step repeats its texture now, for Mesh::repeats, and V of the rings of Mesh::rings. `moving` holds the
// curves of now, `rowValues` the numbers that differ from curve to curve (InstanceData).
static auto repeatsOf(const PlanData& plan, const Step* steps, const std::vector<GivenPoints>& moving,
    const std::vector<std::vector<float>>& rowValues, Scratch& scratch) -> Repeats
{
    auto out = Repeats{};
    auto firstRings = std::array<std::uint32_t, kLbMaxGeometrySteps>{};
    for (auto i = std::size_t{1}; i < plan.steps.size(); ++i)
    {
        const auto& before = steps[i - 1];
        firstRings[i] = firstRings[i - 1] + (before.operation == Operation::Sweep ? sweepMovingRings(before) : 0);
    }
    for (auto i = std::size_t{}; i < plan.layout.nodes.size(); ++i)
    {
        const auto& node = plan.layout.nodes[i];
        if (node.used && plan.meshes[i].repeats && steps[node.step].operation == Operation::Sweep)
        {
            const auto& rule = steps[node.step].sweep;
            const auto& given = i < moving.size() ? moving[i] : plan.given[i];
            const auto& path = given.curve ? *given.curve : *plan.meshes[i].path;
            out[node.step] = sweepRepeats(rule, path);
            if (sweepMovingRings(steps[node.step]) != 0)
            {
                const auto* rows = node.step < rowValues.size() && !rowValues[node.step].empty() ? rowValues[node.step].data() : nullptr;
                runRingV(rule, path, given, {steps[node.step].varies, rows, plan.meshes[i].rowOf.data()}, scratch.ringV.data() + firstRings[node.step]);
            }
        }
    }
    return out;
}

static auto failureOf(Result status, std::uint32_t step) -> Failure
{
    return {status == Result::NonFinite ? Problem::NotFinite : Problem::Parameters, step};
}

// Engines find the meshes they made by a plan's id.
static auto nextId = std::atomic<std::uint64_t>{1};

static auto build(const Step* steps, std::uint32_t count, const Limits& limits, const PointSets& points, Failure& failure,
    std::shared_ptr<const PlanData>& result) -> Result
{
    auto plan = std::make_shared<PlanData>();
    const auto compiled = compileLayout(steps, count, limits, plan->layout, failure);
    if (compiled != Result::Ok)
    {
        return compiled;
    }
    const auto& layout = plan->layout;
    const auto nodes = layout.nodes.size();
    plan->limits = limits;
    plan->steps.assign(steps, steps + count);
    plan->meshes.resize(nodes);
    plan->buffers.resize(nodes);
    plan->values.resize(nodes);
    plan->given.resize(nodes);
    auto scratch = Scratch{};
    allocateScratch(layout, scratch);
    const auto changes = std::vector<Changes>(nodes);
    for (auto i = 0u; i < nodes; ++i)
    {
        const auto& node = layout.nodes[i];
        if (!node.used)
        {
            continue;
        }
        const auto& step = plan->steps[node.step];
        if (takesPoints(step, false) || takesPoints(step, true))
        {
            auto& given = plan->given[i];
            given.positions.resize(step.copies.count);
            given.normals.resize(step.copies.count, model::Vec3{0, 1, 0});
            if (takesPoints(step, false))
            {
                copyPoints(points.of(step), given);
            }
        }
        if (takesCurve(step, false))
        {
            plan->given[i].curve = std::make_shared<point_set::PointSet>(*points.of(step).curve);
        }
        if (takesMesh(step))
        {
            const auto given = giveMesh(step, points, plan->given[i]);
            if (given != Result::Ok)
            {
                failure = {given == Result::InsufficientWork ? Problem::Limit : Problem::Points, node.step};
                return given;
            }
        }
        const auto built = buildMesh(*plan, i, step, scratch, plan->meshes[i]);
        if (built != Result::Ok)
        {
            failure = {built == Result::InsufficientWork ? Problem::Limit : Problem::Points, node.step};
            return built;
        }
        auto changed = Changes{};
        const auto run = Run{*plan, step, nullptr, 0, true, true, plan->values.data(), changes.data(),
            &plan->given[i], nullptr, scratch};
        const auto status = runNode(run, i, plan->buffers[i], plan->values[i], changed);
        if (status != Result::Ok)
        {
            failure = failureOf(status, node.step);
            return status;
        }
    }
    publishFixed(plan->meshes[layout.result], plan->initial);
    publish(layout, plan->meshes[layout.result], plan->values[layout.result], repeatsOf(*plan, steps, plan->given, {}, scratch), true,
        scratch, plan->initial);
    plan->initial.pivot = plan->values[layout.result].pivot;
    for (auto i = std::size_t{}; i < nodes; ++i)
    {
        if (!layout.nodes[i].keepsValues)
        {
            plan->buffers[i] = {};
        }
        if (!layout.nodes[i].keepsMesh)
        {
            plan->meshes[i] = {};
        }
    }
    plan->id = nextId.fetch_add(1, std::memory_order_relaxed);
    plan->bytes = planBytes(*plan);
    result = std::move(plan);
    return Result::Ok;
}

// Plans in use, by a hash of their steps, so that many copies of one effect build and keep one plan.
static auto planMutex = std::mutex{};
static auto livePlans = std::unordered_multimap<std::uint64_t, std::weak_ptr<const PlanData>>{};

static auto hashOf(const Step* steps, std::uint32_t count, const PointSets& points) -> std::uint64_t
{
    auto hash = std::uint64_t{14695981039346656037u};
    const auto add = [&](const void* data, std::size_t size)
    {
        for (auto i = std::size_t{}; i < size; i += 4)
        {
            auto word = std::uint32_t{};
            std::memcpy(&word, static_cast<const std::uint8_t*>(data) + i, 4);
            hash = (hash ^ word) * 1099511628211u;
        }
    };
    add(steps, count * sizeof(Step));
    for (auto i = 0u; i < count; ++i)
    {
        if (takesPoints(steps[i], false))
        {
            add(points.of(steps[i]).positions, steps[i].copies.count * sizeof(model::Vec3));
        }
    }
    return hash;
}

static auto holdsPoints(const PlanData& plan, const PointSets& points) -> bool
{
    for (auto i = std::size_t{}; i < plan.given.size(); ++i)
    {
        const auto& node = plan.layout.nodes[i];
        const auto& step = plan.steps[node.step];
        if (node.used && takesPoints(step, false) && !samePoints(plan.given[i], points.of(step)))
        {
            return false;
        }
        if (node.used && takesMesh(step) && step.mesh.fill == 0 && !plan.given[i].mesh->shares(*points.of(step).mesh))
        {
            return false;
        }
        const point_set::PointSet* lines[kLbMaxGeometryPointSets]{};
        const auto lineSets = takesMesh(step) ? points.linesOf(step.mesh, lines) : 0;
        if (node.used && !sameLines(plan.given[i].lines, lines, lineSets))
        {
            return false;
        }
        if (node.used && takesCurve(step, false) && plan.given[i].curve->geometry() != points.of(step).curve->geometry())
        {
            return false;
        }
    }
    return true;
}

static auto findPlan(std::uint64_t hash, const Step* steps, std::uint32_t count, const Limits& limits, const PointSets& points)
    -> std::shared_ptr<const PlanData>
{
    auto [item, end] = livePlans.equal_range(hash);
    while (item != end)
    {
        auto plan = item->second.lock();
        if (!plan)
        {
            item = livePlans.erase(item);
            continue;
        }
        if (plan->steps.size() == count && std::memcmp(plan->steps.data(), steps, count * sizeof(Step)) == 0 &&
            std::memcmp(&plan->limits, &limits, sizeof(limits)) == 0 && holdsPoints(*plan, points))
        {
            return plan;
        }
        ++item;
    }
    return nullptr;
}

static auto obtain(const Step* steps, std::uint32_t count, const Limits& limits, const PointSets& points, Failure& failure,
    std::shared_ptr<const PlanData>& result) -> Result
{
    if (steps == nullptr || count == 0 || count > kLbMaxGeometrySteps)
    {
        failure = {Problem::Order, 0};
        return Result::InvalidArgument;
    }
    for (auto i = 0u; i < count; ++i)
    {
        if (!validParameters(steps[i]))
        {
            return build(steps, count, limits, points, failure, result); // which refuses it and says why
        }
    }
    const auto checked = checkPoints(steps, count, false, points, failure);
    if (checked != Result::Ok)
    {
        return checked;
    }
    const auto hash = hashOf(steps, count, points);
    {
        const auto lock = std::lock_guard<std::mutex>{planMutex};
        if (auto found = findPlan(hash, steps, count, limits, points))
        {
            result = std::move(found);
            return Result::Ok;
        }
    }
    auto built = std::shared_ptr<const PlanData>{};
    const auto status = build(steps, count, limits, points, failure, built);
    if (status != Result::Ok)
    {
        return status;
    }
    const auto lock = std::lock_guard<std::mutex>{planMutex};
    // Another thread may have built the same plan meanwhile.
    if (auto found = findPlan(hash, steps, count, limits, points))
    {
        result = std::move(found);
        return Result::Ok;
    }
    for (auto item = livePlans.begin(); item != livePlans.end();)
    {
        item = item->second.expired() ? livePlans.erase(item) : std::next(item);
    }
    livePlans.emplace(hash, built);
    result = std::move(built);
    return Result::Ok;
}

static auto instanceBytes(const InstanceData& data) -> std::uint64_t
{
    const auto& scratch = data.scratch;
    auto bytes = sizeof(data) + vectorBytes(data.steps) + vectorBytes(data.values) + vectorBytes(data.changes) +
        buffersBytes(data.buffers) + publishedBytes(data.published) + givenBytes(data.given) + vectorBytes(scratch.sums.normalSums) +
        vectorBytes(scratch.sums.tangentSums) + vectorBytes(scratch.sums.bitangentSums) + vectorBytes(scratch.normals) +
        vectorBytes(scratch.points) + vectorBytes(scratch.elements) + vectorBytes(scratch.welds) + vectorBytes(scratch.ringV);
    for (const auto& group : data.groups)
    {
        bytes += vectorBytes(group);
    }
    bytes += vectorBytes(data.rowValues);
    for (const auto& values : data.rowValues)
    {
        bytes += vectorBytes(values);
    }
    return bytes;
}

static auto rowCount(const PlanData& plan, std::size_t node) -> std::uint32_t
{
    return static_cast<std::uint32_t>(plan.meshes[node].rows.size() / columnCount(plan.steps[plan.layout.nodes[node].step].rowColumns));
}

static void allocateInstance(InstanceData& data)
{
    const auto& plan = *data.plan;
    const auto& layout = plan.layout;
    if (layout.counts.changing != 0)
    {
        data.steps = plan.steps;
        data.values = plan.values;
        data.buffers.resize(layout.nodes.size());
        data.changes.resize(layout.nodes.size());
        allocateScratch(layout, data.scratch);
        data.published = plan.initial;
        data.given.resize(layout.nodes.size());
    }
    data.published.pivot = plan.initial.pivot;
    for (auto i = std::size_t{}; i < data.buffers.size(); ++i)
    {
        const auto& node = layout.nodes[i];
        if (!node.used || !node.changes())
        {
            continue;
        }
        if (takesPoints(plan.steps[node.step], true))
        {
            data.given[i] = plan.given[i];
            data.waitsForPoints = true;
        }
        if (takesCurve(plan.steps[node.step], true))
        {
            data.given[i].curve = std::make_shared<point_set::PointSet>(); // its own: evaluate writes into it
            data.given[i].corners.reserve(plan.steps[node.step].sweep.corners);
            data.waitsForPoints = true;
        }
        if (plan.steps[node.step].varies != 0)
        {
            data.rowValues.resize(plan.steps.size());
            data.rowValues[node.step].reserve(rowCount(plan, i) * std::size_t{16});
        }
        const auto& topology = *plan.meshes[i].topology;
        const auto triangles = topology.triangles();
        data.buffers[i].positions.resize(node.writesPositions && node.changesPositions ? topology.vertexCount : 0);
        data.buffers[i].flips.resize(node.writesFlips && node.changesFlips ? triangles : 0);
        for (auto group = 0u; group < kLbMaxGeometryGroups; ++group)
        {
            const auto size = has(node.triangleGroups, group) ? triangles : topology.vertexCount;
            data.buffers[i].groups[group].resize(has(node.writesGroups & node.changingGroups, group) ? size : 0);
            data.groups[group].resize(i == layout.result && has(node.changingGroups, group) ? size : 0);
        }
    }
    data.statistics.planBytes = plan.bytes;
    data.statistics.instanceBytes = instanceBytes(data);
}

// `now` differs from the plan's step only in numbers the step marks as animated.
static auto movesAnimatedNumbers(const Step& planned, const Step& now) -> bool
{
    auto expected = now;
    if (planned.operation == Operation::Shape && (planned.shape.flags & LIBERA_PROCEDURAL_ANIMATED_BASE) != 0)
    {
        std::copy_n(planned.shape.size, 3, expected.shape.size);
        expected.shape.innerRadius = planned.shape.innerRadius;
        expected.shape.sweepDegrees = planned.shape.sweepDegrees;
        expected.shape.turns = planned.shape.turns;
        expected.shape.tubeRadius = planned.shape.tubeRadius;
        expected.shape.pivotMode = planned.shape.pivotMode;
        expected.shape.pivotVertex = planned.shape.pivotVertex;
        std::copy_n(planned.shape.pivot, 3, expected.shape.pivot);
    }
    else if (planned.operation == Operation::Modifier && (planned.modifier.flags & LIBERA_MOD_ANIMATED) != 0)
    {
        expected.modifier.seed = planned.modifier.seed;
        std::copy_n(planned.modifier.values, 16, expected.modifier.values);
    }
    else if (planned.operation == Operation::Group && planned.rule.animated != 0)
    {
        std::copy_n(planned.rule.minimum, 3, expected.rule.minimum);
        std::copy_n(planned.rule.maximum, 3, expected.rule.maximum);
        std::copy_n(planned.rule.direction, 3, expected.rule.direction);
        expected.rule.angleDegrees = planned.rule.angleDegrees;
        expected.rule.first = planned.rule.first;
        expected.rule.every = planned.rule.every;
        expected.rule.run = planned.rule.run;
    }
    else if (planned.operation == Operation::CopyToPoints && planned.copies.animated != 0)
    {
        expected.copies.seed = planned.copies.seed;
        std::copy_n(planned.copies.scale, 2, expected.copies.scale);
        std::copy_n(planned.copies.rotationFrom, 3, expected.copies.rotationFrom);
        std::copy_n(planned.copies.rotationTo, 3, expected.copies.rotationTo);
    }
    else if (planned.operation == Operation::Sweep)
    {
        const auto first = (planned.sweep.animated & 1u) != 0 ? 0 : 2, last = (planned.sweep.animated & 2u) != 0 ? 4 : 2;
        std::copy(planned.sweep.values + first, planned.sweep.values + last, expected.sweep.values + first);
    }
    return std::memcmp(&expected, &planned, sizeof(planned)) == 0;
}

// `dirty` = one bit for each used step with other numbers than in the last evaluate, or that time moves.
static auto findDirtySteps(const InstanceData& data, const Step* steps, double time, std::uint64_t& dirty,
    Failure& failure) -> Result
{
    const auto& plan = *data.plan;
    const auto& last = data.steps.empty() ? plan.steps : data.steps;
    for (auto i = 0u; i < plan.steps.size(); ++i)
    {
        const auto differs = std::memcmp(&last[i], &steps[i], sizeof(Step)) != 0;
        if (differs && !validParameters(steps[i]))
        {
            failure = {Problem::Parameters, i};
            return Result::InvalidArgument;
        }
        if (differs && !movesAnimatedNumbers(plan.steps[i], steps[i]))
        {
            failure = {Problem::NotAnimated, i};
            return Result::InvalidArgument;
        }
        const auto moves = differs || (time != data.time && readsTime(steps[i]));
        dirty |= moves && (plan.layout.steps >> i & 1u) != 0 ? std::uint64_t{1} << i : 0;
    }
    return Result::Ok;
}

// Takes the moving points over and adds the steps whose points differ to `dirty`. The points are checked.
static void takePoints(InstanceData& data, const PointSets& points, std::uint64_t& dirty)
{
    for (auto i = std::size_t{}; i < data.given.size(); ++i)
    {
        const auto& node = data.plan->layout.nodes[i];
        const auto& step = data.plan->steps[node.step];
        if (node.used && takesPoints(step, true) && !samePoints(data.given[i], points.of(step)))
        {
            copyPoints(points.of(step), data.given[i]);
            dirty |= std::uint64_t{1} << node.step;
        }
        if (node.used && takesCurve(step, true) && data.given[i].curve->geometry() != points.of(step).curve->geometry())
        {
            *data.given[i].curve = *points.of(step).curve;
            holdCorners(step.sweep, data.given[i]);
            dirty |= std::uint64_t{1} << node.step;
        }
    }
    data.waitsForPoints = false;
}

static auto rowValuesOf(const InstanceData& data, std::uint32_t node) -> const float*
{
    const auto step = data.plan->layout.nodes[node].step;
    return step < data.rowValues.size() && !data.rowValues[step].empty() ? data.rowValues[step].data() : nullptr;
}

static auto runChanging(InstanceData& data, const Step* steps, double time, std::uint64_t dirty, Failure& failure) -> Result
{
    const auto& plan = *data.plan;
    for (auto i = 0u; i < data.changes.size(); ++i)
    {
        const auto& node = plan.layout.nodes[i];
        if (!node.used || !node.changes())
        {
            continue;
        }
        const auto run = Run{plan, steps[node.step], data.rebuild ? nullptr : &data.steps[node.step], time,
            (dirty >> node.step & 1u) != 0, false, data.values.data(), data.changes.data(),
            takesPoints(steps[node.step], true) || takesCurve(steps[node.step], true) ? &data.given[i] : &plan.given[i],
            rowValuesOf(data, i), data.scratch};
        const auto status = runNode(run, i, data.buffers[i], data.values[i], data.changes[i]);
        if (status != Result::Ok)
        {
            failure = failureOf(status, node.step);
            return status;
        }
        data.statistics.lastSteps |= data.changes[i].ran ? std::uint64_t{1} << node.step : 0;
    }
    return Result::Ok;
}

static auto publishChanges(InstanceData& data, const Step* steps, const Changes& moved) -> std::uint32_t
{
    const auto& layout = data.plan->layout;
    const auto& values = data.values[layout.result];
    auto changed = std::uint32_t{};
    if (moved.positions || moved.flips)
    {
        publish(layout, data.plan->meshes[layout.result], values, repeatsOf(*data.plan, steps, data.given, data.rowValues, data.scratch), moved.flips,
            data.scratch, data.published);
        data.ownGeometry = true;
        ++data.vertexRevision;
        data.indexRevision += moved.flips ? 1 : 0;
        changed |= LIBERA_PROCEDURAL_CHANGED_VERTICES | LIBERA_PROCEDURAL_CHANGED_BOUNDS |
            (moved.flips ? LIBERA_PROCEDURAL_CHANGED_INDICES : 0);
    }
    for (auto group = 0u; group < kLbMaxGeometryGroups; ++group)
    {
        if (has(moved.groups, group))
        {
            std::copy_n(values.groups[group], data.groups[group].size(), data.groups[group].begin());
            data.ownGroups |= 1u << group;
            changed |= kLbGeometryChangedGroups;
        }
    }
    return changed;
}

static auto evaluateSteps(InstanceData& data, const Step* steps, double time, const PointSets& points, std::uint32_t& changed,
    Failure& failure) -> Result
{
    auto dirty = std::uint64_t{};
    const auto found = findDirtySteps(data, steps, time, dirty, failure);
    if (found != Result::Ok)
    {
        return found;
    }
    if (points.sets != nullptr || data.waitsForPoints)
    {
        const auto& planned = data.plan->steps;
        const auto status = checkPoints(planned.data(), static_cast<std::uint32_t>(planned.size()), true, points, failure);
        if (status != Result::Ok)
        {
            return status;
        }
        takePoints(data, points, dirty);
    }
    const auto& layout = data.plan->layout;
    const auto& result = layout.nodes[layout.result];
    dirty |= data.rowsMoved & layout.steps;
    data.statistics.lastSteps = 0;
    auto published = std::uint32_t{};
    if ((dirty != 0 && layout.counts.changing != 0) || data.rebuild)
    {
        auto status = runChanging(data, steps, time, dirty, failure);
        auto pivot = model::Vec3{};
        if (status == Result::Ok)
        {
            // From the shape's numbers of now.
            const auto shapeStep = layout.nodes[result.pivotShape].step;
            status = sourcePivot(steps[shapeStep], data.plan->meshes[result.pivotShape],
                data.values[result.pivotShape].bounds, pivot);
            failure = status == Result::Ok ? Failure{} : failureOf(status, shapeStep);
        }
        if (status != Result::Ok)
        {
            data.rebuild = true;
            return status;
        }
        auto moved = data.changes.empty() ? Changes{} : data.changes[layout.result];
        if (data.rebuild)
        {
            // The run that failed may have moved columns the view never got.
            moved.positions = result.changesPositions;
            moved.flips = result.changesFlips;
            moved.groups = result.changingGroups;
        }
        published = publishChanges(data, steps, moved);
        published |= std::memcmp(&pivot, &data.published.pivot, sizeof(pivot)) != 0 ? LIBERA_PROCEDURAL_CHANGED_PIVOT : 0;
        data.published.pivot = pivot;
        data.rebuild = false;
        ++data.statistics.evaluations;
    }
    else
    {
        ++data.statistics.skipped;
    }
    std::copy_n(steps, data.steps.size(), data.steps.begin());
    data.rowsMoved = 0;
    data.time = time;
    changed = published;
    return Result::Ok;
}

template<typename Work>
static auto guarded(Failure* failure, Work work) noexcept -> Result
{
    auto found = Failure{};
    auto status = Result::InsufficientWork;
    try
    {
        status = work(found);
    }
    catch (const std::bad_alloc&)
    {
        found = {Problem::Limit, 0};
    }
    catch (...)
    {
        found = {Problem::Parameters, 0};
        status = Result::InvalidArgument;
    }
    if (failure != nullptr)
    {
        *failure = found;
    }
    return status;
}

Result predict(const Step* steps, std::uint32_t count, const Limits& limits, Counts& counts, Failure* failure) noexcept
{
    return guarded(failure, [&](Failure& found)
    {
        auto layout = Layout{};
        const auto status = compileLayout(steps, count, limits, layout, found);
        if (status == Result::Ok)
        {
            counts = layout.counts;
        }
        return status;
    });
}

Result Plan::create(const Step* steps, std::uint32_t count, const Limits& limits, Plan& plan, Failure* failure,
    const Points* points, std::uint32_t pointSets) noexcept
{
    return guarded(failure, [&](Failure& found) { return obtain(steps, count, limits, {points, pointSets}, found, plan.data_); });
}

Instance::Instance() noexcept = default;
Instance::~Instance() = default;
Instance::Instance(Instance&&) noexcept = default;
Instance& Instance::operator=(Instance&&) noexcept = default;

Result Instance::create(const Plan& plan, Instance& instance) noexcept
{
    return guarded(nullptr, [&](Failure&)
    {
        if (!plan)
        {
            return Result::InvalidArgument;
        }
        auto data = std::make_unique<InstanceData>();
        data->plan = plan.data_;
        allocateInstance(*data);
        instance.data_ = std::move(data);
        return Result::Ok;
    });
}

Result Instance::evaluate(const Step* steps, std::uint32_t count, double time, std::uint32_t& changed, Failure* failure,
    const Points* points, std::uint32_t pointSets) noexcept
{
    return guarded(failure, [&](Failure& found)
    {
        if (data_ && steps == nullptr && count == 0)
        {
            steps = data_->plan->steps.data();
            count = static_cast<std::uint32_t>(data_->plan->steps.size());
        }
        if (!data_ || steps == nullptr || count != data_->plan->steps.size() || !std::isfinite(time) || std::abs(time) > 1.e9)
        {
            found = {Problem::Parameters, 0};
            return Result::InvalidArgument;
        }
        return evaluateSteps(*data_, steps, time, {points, pointSets}, changed, found);
    });
}

// The node of a step with `varies` that runs; such a step is one node.
static auto nodeWithRows(const InstanceData* data, std::uint32_t step) -> std::ptrdiff_t
{
    if (data == nullptr || step >= data->rowValues.size() || data->plan->steps[step].varies == 0)
    {
        return -1;
    }
    const auto& nodes = data->plan->layout.nodes;
    const auto found = std::find_if(nodes.begin(), nodes.end(), [=](const Node& node) { return node.used && node.step == step; });
    return found == nodes.end() ? -1 : found - nodes.begin();
}

Rows Instance::rows(std::uint32_t step) const noexcept
{
    const auto node = nodeWithRows(data_.get(), step);
    if (node < 0)
    {
        return {};
    }
    const auto& plan = *data_->plan;
    const auto index = static_cast<std::size_t>(node);
    return {plan.meshes[index].rows.data()->data(), rowCount(plan, index), columnCount(plan.steps[step].rowColumns)};
}

Result Instance::setRowValues(std::uint32_t step, const float* values, std::uint32_t count) noexcept
{
    const auto node = nodeWithRows(data_.get(), step);
    if (node < 0 || values == nullptr || count != rowCount(*data_->plan, static_cast<std::size_t>(node)))
    {
        return Result::InvalidArgument;
    }
    const auto& planned = data_->plan->steps[step];
    const auto sweeps = planned.operation == Operation::Sweep;
    auto modifier = planned.modifier;
    for (auto row = std::size_t{}; row < count; ++row)
    {
        for (auto value = 0u; value < 16; ++value)
        {
            modifier.values[value] = has(planned.varies, value) ? values[row * 16 + value] : modifier.values[value];
            if (!std::isfinite(modifier.values[value]))
            {
                return Result::NonFinite;
            }
            if (sweeps && std::abs(modifier.values[value]) > model::kLbMaximumCoordinate)
            {
                return Result::InvalidArgument;
            }
        }
        if (!sweeps && !model::validModifier(modifier))
        {
            return Result::InvalidArgument;
        }
    }
    auto& held = data_->rowValues[step];
    const auto size = std::size_t{count} * 16;
    if (held.size() != size || std::memcmp(held.data(), values, size * sizeof(float)) != 0)
    {
        held.assign(values, values + size); // the instance took the memory when it was made
        data_->rowsMoved |= std::uint64_t{1} << step;
    }
    return Result::Ok;
}

LiberaProceduralModelView Instance::view() const noexcept
{
    auto out = LiberaProceduralModelView{};
    if (!data_)
    {
        return out;
    }
    const auto& from = data_->ownGeometry ? data_->published : data_->plan->initial;
    out.vertices = from.vertices.data();
    out.indices = from.indices.data();
    out.vertexCount = static_cast<std::uint32_t>(from.vertices.size());
    out.indexCount = static_cast<std::uint32_t>(from.indices.size());
    out.definitionId = data_->plan->id;
    out.vertexRevision = data_->vertexRevision;
    out.indexRevision = data_->indexRevision;
    for (auto axis = 0u; axis < 3; ++axis)
    {
        out.boundsMin[axis] = from.bounds.minimum[axis];
        out.boundsMax[axis] = from.bounds.maximum[axis];
        out.pivot[axis] = data_->published.pivot[axis];
    }
    return out;
}

Group Instance::group(std::uint32_t number) const noexcept
{
    auto out = Group{};
    if (!data_ || number >= kLbMaxGeometryGroups)
    {
        return out;
    }
    const auto result = data_->plan->layout.result;
    const auto& node = data_->plan->layout.nodes[result];
    if (has(node.groups, number))
    {
        const auto& topology = *data_->plan->meshes[result].topology;
        const auto onTriangles = has(node.triangleGroups, number);
        out.values = has(data_->ownGroups, number) ? data_->groups[number].data() : data_->plan->values[result].groups[number];
        out.count = onTriangles ? topology.triangles() : topology.vertexCount;
        out.domain = onTriangles ? GroupDomain::Triangle : GroupDomain::Point;
    }
    return out;
}

static auto resultColumns(const InstanceData* data) -> const MeshColumns*
{
    return data != nullptr ? &data->plan->meshes[data->plan->layout.result].columns : nullptr;
}

const std::uint32_t* Instance::sections() const noexcept
{
    const auto* columns = resultColumns(data_.get());
    return columns != nullptr && columns->sections ? columns->sections->data() : nullptr;
}

const float* Instance::userColumn(std::uint32_t column) const noexcept
{
    const auto* columns = resultColumns(data_.get());
    return columns != nullptr && column < columns->user.size() && columns->user[column] ? columns->user[column]->data()->data() : nullptr;
}

auto Instance::userColumns() const -> std::vector<std::vector<float>>
{
    auto out = std::vector<std::vector<float>>{};
    for (auto column = 0u; column < kLbMaxGeometryColumns; ++column)
    {
        if (const auto* values = userColumn(column))
        {
            out.resize(column + 1);
            out[column].assign(values, values + std::size_t{view().vertexCount} * 4);
        }
    }
    return out;
}

Statistics Instance::statistics() const noexcept
{
    return data_ ? data_->statistics : Statistics{};
}

}
