#include "GeometryPlanInternal.h"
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

static auto publishedBytes(const Published& published) -> std::uint64_t
{
    return vectorBytes(published.vertices) + vectorBytes(published.indices);
}

static auto planBytes(const PlanData& plan) -> std::uint64_t
{
    auto bytes = sizeof(plan) + vectorBytes(plan.layout.nodes) + vectorBytes(plan.steps) + vectorBytes(plan.values) +
        vectorBytes(plan.meshes) + buffersBytes(plan.buffers) + publishedBytes(plan.initial);
    for (auto i = std::size_t{}; i < plan.meshes.size(); ++i)
    {
        const auto& mesh = plan.meshes[i];
        if (mesh.topology && plan.layout.nodes[i].mapping != Mapping::Same)
        {
            const auto& t = *mesh.topology;
            bytes += (t.indices.size() + t.welds.size() + t.normalGroups.size() + t.triangleParity.size()) * 4 +
                vectorBytes(*mesh.uvs) + vectorBytes(mesh.stage.edges) + vectorBytes(mesh.stage.edgeTriangles) +
                vectorBytes(mesh.points) + vectorBytes(mesh.triangles) + mesh.samples.size() * sizeof(model::SourceSample);
        }
    }
    return bytes;
}

static auto failureOf(Result status, std::uint32_t step) -> Failure
{
    return {status == Result::NonFinite ? Problem::NotFinite : Problem::Parameters, step};
}

static auto build(const Step* steps, std::uint32_t count, const Limits& limits, Failure& failure,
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
        const auto built = buildMesh(*plan, i, step, scratch, plan->meshes[i]);
        if (built != Result::Ok)
        {
            failure = {Problem::Limit, node.step};
            return built;
        }
        auto changed = Changes{};
        const auto run = Run{*plan, step, nullptr, 0, true, true, plan->values.data(), changes.data(), scratch};
        const auto status = runNode(run, i, plan->buffers[i], plan->values[i], changed);
        if (status != Result::Ok)
        {
            failure = failureOf(status, node.step);
            return status;
        }
    }
    publishFixed(plan->meshes[layout.result], plan->initial);
    publish(layout, plan->meshes[layout.result], plan->values[layout.result], true, scratch, plan->initial);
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
    plan->id = model::nextDefinitionId();
    plan->bytes = planBytes(*plan);
    result = std::move(plan);
    return Result::Ok;
}

// Plans in use, by a hash of their steps, so that many copies of one effect build and keep one plan.
static auto planMutex = std::mutex{};
static auto livePlans = std::unordered_multimap<std::uint64_t, std::weak_ptr<const PlanData>>{};

static auto hashOf(const Step* steps, std::uint32_t count) -> std::uint64_t
{
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(steps);
    auto hash = std::uint64_t{14695981039346656037u};
    for (auto i = std::size_t{}; i < count * sizeof(Step); i += 4)
    {
        auto word = std::uint32_t{};
        std::memcpy(&word, bytes + i, 4);
        hash = (hash ^ word) * 1099511628211u;
    }
    return hash;
}

static auto findPlan(std::uint64_t hash, const Step* steps, std::uint32_t count, const Limits& limits)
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
            std::memcmp(&plan->limits, &limits, sizeof(limits)) == 0)
        {
            return plan;
        }
        ++item;
    }
    return nullptr;
}

static auto obtain(const Step* steps, std::uint32_t count, const Limits& limits, Failure& failure,
    std::shared_ptr<const PlanData>& result) -> Result
{
    if (steps == nullptr || count == 0 || count > kLbMaxGeometrySteps)
    {
        failure = {Problem::Order, 0};
        return Result::InvalidArgument;
    }
    const auto hash = hashOf(steps, count);
    {
        const auto lock = std::lock_guard<std::mutex>{planMutex};
        if (auto found = findPlan(hash, steps, count, limits))
        {
            result = std::move(found);
            return Result::Ok;
        }
    }
    auto built = std::shared_ptr<const PlanData>{};
    const auto status = build(steps, count, limits, failure, built);
    if (status != Result::Ok)
    {
        return status;
    }
    const auto lock = std::lock_guard<std::mutex>{planMutex};
    // Another thread may have built the same plan meanwhile.
    if (auto found = findPlan(hash, steps, count, limits))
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
        buffersBytes(data.buffers) + publishedBytes(data.published) + vectorBytes(scratch.sums.normalSums) +
        vectorBytes(scratch.sums.tangentSums) + vectorBytes(scratch.sums.bitangentSums) + vectorBytes(scratch.normals) +
        vectorBytes(scratch.points) + vectorBytes(scratch.elements) + vectorBytes(scratch.welds);
    for (const auto& group : data.groups)
    {
        bytes += vectorBytes(group);
    }
    return bytes;
}

static void allocateInstance(InstanceData& data)
{
    const auto& plan = *data.plan;
    const auto& layout = plan.layout;
    data.steps = plan.steps;
    data.values = plan.values;
    if (layout.counts.changing != 0)
    {
        data.buffers.resize(layout.nodes.size());
        data.changes.resize(layout.nodes.size());
        allocateScratch(layout, data.scratch);
        data.published = plan.initial;
    }
    data.published.pivot = plan.initial.pivot;
    for (auto i = std::size_t{}; i < data.buffers.size(); ++i)
    {
        const auto& node = layout.nodes[i];
        if (!node.used || !node.changes())
        {
            continue;
        }
        const auto& topology = *plan.meshes[i].topology;
        const auto triangles = topology.triangleParity.size();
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
    return std::memcmp(&expected, &planned, sizeof(planned)) == 0;
}

// The pivot of a fixed shape may move while no modifier turns around it, as in a procedural model.
static auto movesFreePivot(const Layout& layout, std::uint32_t index, const Step& planned, const Step& now) -> bool
{
    auto expected = now;
    expected.shape.pivotMode = planned.shape.pivotMode;
    expected.shape.pivotVertex = planned.shape.pivotVertex;
    std::copy_n(planned.shape.pivot, 3, expected.shape.pivot);
    return planned.operation == Operation::Shape && std::memcmp(&expected, &planned, sizeof(planned)) == 0 &&
        std::none_of(layout.nodes.begin(), layout.nodes.end(), [&](const Node& node)
        {
            return node.used && node.readsPivot && layout.nodes[node.pivotShape].step == index;
        });
}

// `dirty` = one bit for each used step with other numbers than in the last evaluate, or that time moves.
static auto findDirtySteps(const InstanceData& data, const Step* steps, double time, std::uint64_t& dirty,
    Failure& failure) -> Result
{
    const auto& plan = *data.plan;
    for (auto i = 0u; i < plan.steps.size(); ++i)
    {
        const auto differs = std::memcmp(&data.steps[i], &steps[i], sizeof(Step)) != 0;
        if (differs && !validParameters(steps[i]))
        {
            failure = {Problem::Parameters, i};
            return Result::InvalidArgument;
        }
        if (differs && !movesAnimatedNumbers(plan.steps[i], steps[i]) &&
            !movesFreePivot(plan.layout, i, plan.steps[i], steps[i]))
        {
            failure = {Problem::NotAnimated, i};
            return Result::InvalidArgument;
        }
        const auto moves = differs || (time != data.time && readsTime(steps[i]));
        dirty |= moves && (plan.layout.steps >> i & 1u) != 0 ? std::uint64_t{1} << i : 0;
    }
    return Result::Ok;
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
            (dirty >> node.step & 1u) != 0, false, data.values.data(), data.changes.data(), data.scratch};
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

static auto publishChanges(InstanceData& data, const Changes& moved) -> std::uint32_t
{
    const auto& layout = data.plan->layout;
    const auto& values = data.values[layout.result];
    auto changed = std::uint32_t{};
    if (moved.positions || moved.flips)
    {
        publish(layout, data.plan->meshes[layout.result], values, moved.flips, data.scratch, data.published);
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

static auto evaluateSteps(InstanceData& data, const Step* steps, double time, std::uint32_t& changed, Failure& failure) -> Result
{
    auto dirty = std::uint64_t{};
    const auto found = findDirtySteps(data, steps, time, dirty, failure);
    if (found != Result::Ok)
    {
        return found;
    }
    const auto& layout = data.plan->layout;
    const auto& result = layout.nodes[layout.result];
    data.statistics.lastSteps = 0;
    auto published = std::uint32_t{};
    if (dirty != 0 || data.rebuild)
    {
        auto status = runChanging(data, steps, time, dirty, failure);
        auto pivot = model::Vec3{};
        if (status == Result::Ok)
        {
            // From the shape's numbers of now: a fixed shape is not run, yet its pivot may move.
            const auto shapeStep = layout.nodes[result.pivotShape].step;
            status = shapePivot(steps[shapeStep].shape, data.plan->meshes[result.pivotShape],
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
        published = publishChanges(data, moved);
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

Result Plan::create(const Step* steps, std::uint32_t count, const Limits& limits, Plan& plan, Failure* failure) noexcept
{
    return guarded(failure, [&](Failure& found) { return obtain(steps, count, limits, found, plan.data_); });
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

Result Instance::evaluate(const Step* steps, std::uint32_t count, double time, std::uint32_t& changed, Failure* failure) noexcept
{
    return guarded(failure, [&](Failure& found)
    {
        if (!data_ || steps == nullptr || count != data_->steps.size() || !std::isfinite(time) || std::abs(time) > 1.e9)
        {
            found = {Problem::Parameters, 0};
            return Result::InvalidArgument;
        }
        return evaluateSteps(*data_, steps, time, changed, found);
    });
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
        out.count = static_cast<std::uint32_t>(onTriangles ? topology.triangleParity.size() : topology.vertexCount);
        out.domain = onTriangles ? GroupDomain::Triangle : GroupDomain::Point;
    }
    return out;
}

Statistics Instance::statistics() const noexcept
{
    return data_ ? data_->statistics : Statistics{};
}

}
