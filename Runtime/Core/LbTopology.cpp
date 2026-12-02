#include "liberafx/LbTopology.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::topology {

int compare(NodeRef a, NodeRef b) noexcept
{
    if (a.scope != b.scope)
    {
        return a.scope < b.scope ? -1 : 1;
    }
    auto owner = std::memcmp(a.owner, b.owner, sizeof(a.owner));
    if (owner != 0)
    {
        return owner < 0 ? -1 : 1;
    }
    if (a.instance != b.instance)
    {
        return a.instance < b.instance ? -1 : 1;
    }
    if (a.generation != b.generation)
    {
        return a.generation < b.generation ? -1 : 1;
    }
    auto system = std::memcmp(a.system, b.system, sizeof(a.system));
    if (system != 0)
    {
        return system < 0 ? -1 : 1;
    }
    if (a.particle != b.particle)
    {
        return a.particle < b.particle ? -1 : 1;
    }
    return 0;
}

Result validateNodes(const Node* nodes, std::size_t count) noexcept
{
    if (count != 0 && !nodes)
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (nodes[i].ref.scope == 0 || nodes[i].ref.generation == 0 ||
            nodes[i].ref.particle == 0 || (i != 0 && compare(nodes[i - 1].ref, nodes[i].ref) >= 0))
        {
            return Result::InvalidHandle;
        }
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!std::isfinite(nodes[i].position[axis]))
            {
                return Result::NonFinite;
            }
        }
    }
    return Result::Ok;
}

Result validate(View view) noexcept
{
    auto result = validateNodes(view.nodes, view.nodeCount);
    if (result != Result::Ok)
    {
        return result;
    }
    if (view.edgeCount != 0 && !view.edges)
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < view.edgeCount; ++i)
    {
        const auto& edge = view.edges[i];
        if (edge.source >= view.nodeCount || edge.target >= view.nodeCount || edge.source == edge.target)
        {
            return Result::InvalidHandle;
        }
        if (compare(edge.sourceRef, view.nodes[edge.source].ref) != 0 ||
            compare(edge.targetRef, view.nodes[edge.target].ref) != 0)
        {
            return Result::InvalidHandle;
        }
        if (!std::isfinite(edge.weight))
        {
            return Result::NonFinite;
        }
        if (edge.weight < 0)
        {
            return Result::InvalidArgument;
        }
    }
    return Result::Ok;
}

Result findNode(View view, NodeRef ref, std::size_t& index) noexcept
{
    index = 0;
    auto result = validateNodes(view.nodes, view.nodeCount);
    if (result != Result::Ok)
    {
        return result;
    }
    auto first = std::size_t{};
    auto last = view.nodeCount;
    while (first < last)
    {
        auto middle = first + (last - first) / 2;
        if (compare(view.nodes[middle].ref, ref) < 0)
        {
            first = middle + 1;
        }
        else
        {
            last = middle;
        }
    }
    if (first == view.nodeCount || compare(view.nodes[first].ref, ref) != 0)
    {
        return Result::InvalidHandle;
    }
    index = first;
    return Result::Ok;
}

Result buildSequential(const Node* nodes, std::size_t count, std::size_t* scratch,
    std::size_t scratchCount, Edge* edges, std::size_t capacity,
    std::size_t& written, std::uint32_t relation, bool directed) noexcept
{
    written = 0;
    auto result = validateNodes(nodes, count);
    if (result != Result::Ok)
    {
        return result;
    }
    if (scratchCount < count)
    {
        return Result::InsufficientWork;
    }
    if ((count && !scratch) || (capacity && !edges))
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < count; ++i)
    {
        scratch[i] = i;
    }
    if (count > 1)
    {
        std::sort(scratch, scratch + count, [nodes](auto a, auto b) {
            if (nodes[a].group != nodes[b].group)
            {
                return nodes[a].group < nodes[b].group;
            }
            if (nodes[a].order != nodes[b].order)
            {
                return nodes[a].order < nodes[b].order;
            }
            return a < b;
        });
    }
    auto needed = std::size_t{};
    for (auto i = std::size_t{1}; i < count; ++i)
    {
        if (nodes[scratch[i - 1]].group == nodes[scratch[i]].group)
        {
            ++needed;
        }
    }
    if (needed > capacity)
    {
        return Result::InsufficientWork;
    }
    for (auto i = std::size_t{1}; i < count; ++i)
    {
        if (nodes[scratch[i - 1]].group == nodes[scratch[i]].group)
        {
            auto source = scratch[i - 1];
            auto target = scratch[i];
            edges[written++] = Edge{source, target, relation, 1, directed, nodes[source].ref, nodes[target].ref};
        }
    }
    return Result::Ok;
}

Result buildExplicit(const Node* nodes, std::size_t count, const Edge* input,
    std::size_t inputCount, std::size_t* scratch, std::size_t scratchCount,
    Edge* edges, std::size_t capacity, std::size_t& written) noexcept
{
    written = 0;
    auto result = validate(View{nodes, count, input, inputCount});
    if (result != Result::Ok)
    {
        return result;
    }
    if (capacity < inputCount || scratchCount < inputCount)
    {
        return Result::InsufficientWork;
    }
    if (inputCount && (!edges || !scratch))
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < inputCount; ++i)
    {
        scratch[i] = i;
    }
    auto keyLess = [input](auto left, auto right) {
        const auto& a = input[left];
        const auto& b = input[right];
        auto aSource = a.directed ? a.source : std::min(a.source, a.target);
        auto aTarget = a.directed ? a.target : std::max(a.source, a.target);
        auto bSource = b.directed ? b.source : std::min(b.source, b.target);
        auto bTarget = b.directed ? b.target : std::max(b.source, b.target);
        if (a.relation != b.relation)
        {
            return a.relation < b.relation;
        }
        if (a.directed != b.directed)
        {
            return a.directed < b.directed;
        }
        if (aSource != bSource)
        {
            return aSource < bSource;
        }
        return aTarget < bTarget;
    };
    if (inputCount > 1)
    {
        std::sort(scratch, scratch + inputCount, keyLess);
    }
    for (auto i = std::size_t{1}; i < inputCount; ++i)
    {
        if (!keyLess(scratch[i - 1], scratch[i]) && !keyLess(scratch[i], scratch[i - 1]))
        {
            return Result::InvalidArgument;
        }
    }
    for (auto i = std::size_t{}; i < inputCount; ++i)
    {
        edges[i] = input[i];
    }
    written = inputCount;
    return Result::Ok;
}

Result rebindSurvivors(View previous, const Node* nextNodes, std::size_t nextCount,
    Edge* edges, std::size_t capacity, std::size_t& written) noexcept
{
    written = 0;
    auto result = validate(previous);
    if (result != Result::Ok)
    {
        return result;
    }
    result = validateNodes(nextNodes, nextCount);
    if (result != Result::Ok)
    {
        return result;
    }
    if (capacity && !edges)
    {
        return Result::InvalidArgument;
    }
    auto find = [nextNodes, nextCount](NodeRef ref) {
        auto first = std::size_t{};
        auto last = nextCount;
        while (first < last)
        {
            auto middle = first + (last - first) / 2;
            if (compare(nextNodes[middle].ref, ref) < 0)
            {
                first = middle + 1;
            }
            else
            {
                last = middle;
            }
        }
        return first < nextCount && compare(nextNodes[first].ref, ref) == 0 ? first : nextCount;
    };
    auto count = std::size_t{};
    for (auto i = std::size_t{}; i < previous.edgeCount; ++i)
    {
        auto edge = previous.edges[i];
        auto source = find(edge.sourceRef);
        auto target = find(edge.targetRef);
        if (source == nextCount || target == nextCount)
        {
            continue;
        }
        if (count == capacity)
        {
            return Result::InsufficientWork;
        }
        edge.source = source;
        edge.target = target;
        edges[count++] = edge;
    }
    written = count;
    return Result::Ok;
}

Result euclidean(View view, std::size_t a, std::size_t b, double& distance) noexcept
{
    distance = 0;
    auto result = validateNodes(view.nodes, view.nodeCount);
    if (result != Result::Ok)
    {
        return result;
    }
    if (a >= view.nodeCount || b >= view.nodeCount)
    {
        return Result::InvalidHandle;
    }
    distance = std::hypot(view.nodes[a].position[0] - view.nodes[b].position[0],
        view.nodes[a].position[1] - view.nodes[b].position[1],
        view.nodes[a].position[2] - view.nodes[b].position[2]);
    return std::isfinite(distance) ? Result::Ok : Result::ArithmeticOverflow;
}

Result buildSpatial(const Node* nodes, std::size_t count, double radius,
    std::size_t maxNeighbors, std::size_t budget, Cell* cells,
    std::size_t cellCapacity, Candidate* candidates, std::size_t candidateCapacity,
    Edge* edges, std::size_t edgeCapacity, std::size_t& written,
    std::uint32_t relation) noexcept
{
    written = 0;
    auto result = validateNodes(nodes, count);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!std::isfinite(radius))
    {
        return Result::NonFinite;
    }
    if (radius <= 0 || maxNeighbors == 0)
    {
        return Result::InvalidArgument;
    }
    if (cellCapacity < count || candidateCapacity < count)
    {
        return Result::InsufficientWork;
    }
    if ((count && (!cells || !candidates)) || (edgeCapacity && !edges))
    {
        return Result::InvalidArgument;
    }
    constexpr auto cellLimit = 4611686018427387904.0; // 2^62, leaves room for adjacent cells.
    for (auto i = std::size_t{}; i < count; ++i)
    {
        auto coordinate = std::array<std::int64_t, 3>{};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            auto value = std::floor(nodes[i].position[axis] / radius);
            if (!std::isfinite(value) || value <= -cellLimit || value >= cellLimit)
            {
                return Result::ArithmeticOverflow;
            }
            coordinate[axis] = static_cast<std::int64_t>(value);
        }
        cells[i] = Cell{coordinate[0], coordinate[1], coordinate[2], i};
    }
    auto cellLess = [](const Cell& a, const Cell& b) {
        if (a.x != b.x)
        {
            return a.x < b.x;
        }
        if (a.y != b.y)
        {
            return a.y < b.y;
        }
        if (a.z != b.z)
        {
            return a.z < b.z;
        }
        return a.node < b.node;
    };
    if (count > 1)
    {
        std::sort(cells, cells + count, cellLess);
    }
    auto used = std::size_t{};
    auto edgeCount = std::size_t{};
    for (auto i = std::size_t{}; i < count; ++i)
    {
        auto center = std::array<std::int64_t, 3>{};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            center[axis] = static_cast<std::int64_t>(std::floor(nodes[i].position[axis] / radius));
        }
        auto candidateCount = std::size_t{};
        for (auto dx = -1; dx <= 1; ++dx)
        {
            for (auto dy = -1; dy <= 1; ++dy)
            {
                for (auto dz = -1; dz <= 1; ++dz)
                {
                    auto key = Cell{center[0] + dx, center[1] + dy, center[2] + dz, 0};
                    auto entry = std::lower_bound(cells, cells + count, key, cellLess);
                    while (entry != cells + count && entry->x == key.x &&
                        entry->y == key.y && entry->z == key.z)
                    {
                        if (used == budget)
                        {
                            return Result::InstructionBudgetExceeded;
                        }
                        ++used;
                        auto other = entry->node;
                        if (other != i)
                        {
                            auto distance = std::hypot(nodes[i].position[0] - nodes[other].position[0],
                                nodes[i].position[1] - nodes[other].position[1],
                                nodes[i].position[2] - nodes[other].position[2]);
                            if (!std::isfinite(distance))
                            {
                                return Result::ArithmeticOverflow;
                            }
                            if (distance <= radius)
                            {
                                candidates[candidateCount++] = Candidate{other, distance};
                            }
                        }
                        ++entry;
                    }
                }
            }
        }
        if (candidateCount > 1)
        {
            std::sort(candidates, candidates + candidateCount, [](const Candidate& a, const Candidate& b) {
                return a.distance != b.distance ? a.distance < b.distance : a.node < b.node;
            });
        }
        auto selected = std::min(maxNeighbors, candidateCount);
        if (selected > edgeCapacity - edgeCount)
        {
            return Result::InsufficientWork;
        }
        for (auto j = std::size_t{}; j < selected; ++j)
        {
            auto target = candidates[j].node;
            edges[edgeCount++] = Edge{i, target, relation, candidates[j].distance, true, nodes[i].ref, nodes[target].ref};
        }
    }
    written = edgeCount;
    return Result::Ok;
}

static bool validDirection(Direction direction) noexcept
{
    return direction == Direction::Outgoing || direction == Direction::Incoming || direction == Direction::Either;
}

static bool validAggregate(Aggregate operation) noexcept
{
    return operation == Aggregate::Sum || operation == Aggregate::Average ||
        operation == Aggregate::Minimum || operation == Aggregate::Maximum;
}

static bool adjacent(const Edge& edge, std::size_t node, Direction direction, std::size_t& other) noexcept
{
    if (edge.source == node && (!edge.directed || direction != Direction::Incoming))
    {
        other = edge.target;
        return true;
    }
    if (edge.target == node && (!edge.directed || direction != Direction::Outgoing))
    {
        other = edge.source;
        return true;
    }
    return false;
}

// Caller validates the immutable view, options and scratch pointer once.
// Capacity is checked before deduplication, including parallel edges.
static Result collectNeighborIndices(View view, std::size_t node, Direction direction,
    bool filterRelation, std::uint32_t relation, bool includeSelf, std::size_t* scratch,
    std::size_t scratchCount, std::size_t& candidateCount, std::size_t* remaining = nullptr) noexcept
{
    candidateCount = 0;
    if (includeSelf)
    {
        if (candidateCount == scratchCount)
        {
            return Result::InsufficientWork;
        }
        scratch[candidateCount++] = node;
    }
    for (auto i = std::size_t{}; i < view.edgeCount; ++i)
    {
        if (remaining)
        {
            if (*remaining == 0)
            {
                return Result::InstructionBudgetExceeded;
            }
            --*remaining;
        }
        const auto& edge = view.edges[i];
        auto other = std::size_t{};
        if ((filterRelation && edge.relation != relation) || !adjacent(edge, node, direction, other))
        {
            continue;
        }
        if (candidateCount == scratchCount)
        {
            return Result::InsufficientWork;
        }
        scratch[candidateCount++] = other;
    }
    if (candidateCount > 1)
    {
        std::sort(scratch, scratch + candidateCount);
    }
    return Result::Ok;
}

Result neighbors(View view, std::size_t node, Direction direction,
    bool filterRelation, std::uint32_t relation, std::size_t* scratch,
    std::size_t scratchCount, std::size_t* output,
    std::size_t capacity, std::size_t& written) noexcept
{
    written = 0;
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    if (node >= view.nodeCount)
    {
        return Result::InvalidHandle;
    }
    if (!validDirection(direction) || (capacity && !output) || (scratchCount && !scratch))
    {
        return Result::InvalidArgument;
    }
    auto candidateCount = std::size_t{};
    result = collectNeighborIndices(view, node, direction, filterRelation, relation, false,
        scratch, scratchCount, candidateCount);
    if (result != Result::Ok)
    {
        return result;
    }
    auto count = std::size_t{};
    for (auto i = std::size_t{}; i < candidateCount; ++i)
    {
        if (i != 0 && scratch[i] == scratch[i - 1])
        {
            continue;
        }
        if (count == capacity)
        {
            return Result::InsufficientWork;
        }
        output[count++] = scratch[i];
    }
    written = count;
    return Result::Ok;
}

Result groupMembers(View view, std::uint64_t group, std::size_t* output,
    std::size_t capacity, std::size_t& written) noexcept
{
    written = 0;
    auto result = validateNodes(view.nodes, view.nodeCount);
    if (result != Result::Ok)
    {
        return result;
    }
    if (capacity && !output)
    {
        return Result::InvalidArgument;
    }
    auto count = std::size_t{};
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        if (view.nodes[i].group == group)
        {
            if (count == capacity)
            {
                return Result::InsufficientWork;
            }
            output[count++] = i;
        }
    }
    written = count;
    return Result::Ok;
}

Result distances(View view, const std::size_t* sources, std::size_t sourceCount,
    Metric metric, Direction direction, bool filterRelation, std::uint32_t relation,
    double maxDistance, std::size_t budget, Distance* output,
    std::uint8_t* visited, std::size_t capacity) noexcept
{
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    if (!std::isfinite(maxDistance))
    {
        return Result::NonFinite;
    }
    if (maxDistance < 0 || !validDirection(direction) ||
        (metric != Metric::Hops && metric != Metric::Weighted) ||
        sourceCount == 0 || !sources)
    {
        return Result::InvalidArgument;
    }
    if (capacity < view.nodeCount)
    {
        return Result::InsufficientWork;
    }
    if (view.nodeCount && (!output || !visited))
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < sourceCount; ++i)
    {
        if (sources[i] >= view.nodeCount)
        {
            return Result::InvalidHandle;
        }
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        output[i] = Distance{};
        visited[i] = 0;
    }
    for (auto i = std::size_t{}; i < sourceCount; ++i)
    {
        output[sources[i]] = Distance{0, sources[i], true};
    }
    auto used = std::size_t{};
    for (;;)
    {
        auto best = view.nodeCount;
        for (auto i = std::size_t{}; i < view.nodeCount; ++i)
        {
            if (used == budget)
            {
                return Result::InstructionBudgetExceeded;
            }
            ++used;
            if (!visited[i] && output[i].reachable &&
                (best == view.nodeCount || output[i].value < output[best].value ||
                 (output[i].value == output[best].value && output[i].source < output[best].source)))
            {
                best = i;
            }
        }
        if (best == view.nodeCount)
        {
            return Result::Ok;
        }
        visited[best] = 1;
        for (auto i = std::size_t{}; i < view.edgeCount; ++i)
        {
            if (used == budget)
            {
                return Result::InstructionBudgetExceeded;
            }
            ++used;
            const auto& edge = view.edges[i];
            auto other = std::size_t{};
            if ((filterRelation && edge.relation != relation) ||
                !adjacent(edge, best, direction, other) || visited[other])
            {
                continue;
            }
            auto value = output[best].value + (metric == Metric::Hops ? 1 : edge.weight);
            if (!std::isfinite(value))
            {
                return Result::ArithmeticOverflow;
            }
            if (value <= maxDistance && (!output[other].reachable || value < output[other].value ||
                (value == output[other].value && output[best].source < output[other].source)))
            {
                output[other] = Distance{value, output[best].source, true};
            }
        }
    }
}

Result influence(double distance, double range, Falloff mode, double& output) noexcept
{
    output = 0;
    if (!std::isfinite(distance) || !std::isfinite(range))
    {
        return Result::NonFinite;
    }
    if (distance < 0 || range <= 0 ||
        (mode != Falloff::Linear && mode != Falloff::Smoothstep && mode != Falloff::Constant))
    {
        return Result::InvalidArgument;
    }
    if (distance > range)
    {
        return Result::Ok;
    }
    if (mode == Falloff::Constant)
    {
        output = 1;
        return Result::Ok;
    }
    auto value = 1 - distance / range;
    output = mode == Falloff::Smoothstep ? value * value * (3 - 2 * value) : value;
    return Result::Ok;
}

Result blend(const double* values, const double* weights, std::size_t count,
    bool normalize, double& output) noexcept
{
    output = 0;
    if (count == 0 || !values || !weights)
    {
        return Result::InvalidArgument;
    }
    auto sum = double{};
    auto weightSum = double{};
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (!std::isfinite(values[i]) || !std::isfinite(weights[i]))
        {
            return Result::NonFinite;
        }
        if (weights[i] < 0)
        {
            return Result::InvalidArgument;
        }
        sum += values[i] * weights[i];
        weightSum += weights[i];
        if (!std::isfinite(sum) || !std::isfinite(weightSum))
        {
            return Result::ArithmeticOverflow;
        }
    }
    if (normalize && weightSum == 0)
    {
        return Result::InvalidArgument;
    }
    output = normalize ? sum / weightSum : sum;
    return std::isfinite(output) ? Result::Ok : Result::ArithmeticOverflow;
}

static Result reduceNeighborValues(const double* values, const std::size_t* scratch,
    std::size_t candidateCount, Aggregate operation, double& output) noexcept
{
    auto count = std::size_t{};
    auto accumulator = double{};
    for (auto i = std::size_t{}; i < candidateCount; ++i)
    {
        if (i != 0 && scratch[i] == scratch[i - 1])
        {
            continue;
        }
        auto value = values[scratch[i]];
        if (!std::isfinite(value))
        {
            return Result::NonFinite;
        }
        if (count == 0)
        {
            accumulator = value;
        }
        else if (operation == Aggregate::Minimum)
        {
            accumulator = std::min(accumulator, value);
        }
        else if (operation == Aggregate::Maximum)
        {
            accumulator = std::max(accumulator, value);
        }
        else
        {
            accumulator += value;
        }
        if (!std::isfinite(accumulator))
        {
            return Result::ArithmeticOverflow;
        }
        ++count;
    }
    if (count == 0)
    {
        return Result::InvalidArgument;
    }
    output = operation == Aggregate::Average ? accumulator / static_cast<double>(count) : accumulator;
    return Result::Ok;
}

Result aggregateNeighbors(View view, const double* values, std::size_t valueCount,
    std::size_t node, Direction direction, Aggregate operation, bool includeSelf,
    std::size_t* scratch, std::size_t scratchCount, double& output) noexcept
{
    output = 0;
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    if (node >= view.nodeCount)
    {
        return Result::InvalidHandle;
    }
    if (!validDirection(direction) || !validAggregate(operation) ||
        valueCount < view.nodeCount || (view.nodeCount && !values) || (scratchCount && !scratch))
    {
        return Result::InvalidArgument;
    }
    auto candidateCount = std::size_t{};
    result = collectNeighborIndices(view, node, direction, false, 0, includeSelf,
        scratch, scratchCount, candidateCount);
    return result == Result::Ok ?
        reduceNeighborValues(values, scratch, candidateCount, operation, output) : result;
}

static bool disjointPropagationBuffers(View view, const double* values,
    std::size_t* scratch, std::size_t scratchCount, double* output) noexcept
{
    auto pointers = std::array<const void*, 5>{view.nodes, view.edges, values, scratch, output};
    auto counts = std::array<std::size_t, 5>{view.nodeCount, view.edgeCount,
        view.nodeCount, scratchCount, view.nodeCount};
    auto sizes = std::array<std::size_t, 5>{sizeof(Node), sizeof(Edge),
        sizeof(double), sizeof(std::size_t), sizeof(double)};
    auto starts = std::array<std::uintptr_t, 5>{};
    auto ends = std::array<std::uintptr_t, 5>{};
    for (auto i = std::size_t{}; i < pointers.size(); ++i)
    {
        starts[i] = reinterpret_cast<std::uintptr_t>(pointers[i]);
        if (counts[i] > (std::numeric_limits<std::size_t>::max)() / sizes[i])
        {
            return false;
        }
        auto bytes = counts[i] * sizes[i];
        if (bytes > (std::numeric_limits<std::uintptr_t>::max)() - starts[i])
        {
            return false;
        }
        ends[i] = starts[i] + bytes;
        for (auto j = std::size_t{}; j < i; ++j)
        {
            if (counts[i] && counts[j] && starts[i] < ends[j] && starts[j] < ends[i])
            {
                return false;
            }
        }
    }
    return true;
}

// Both endpoint columns must be monotone in the original edge order. This
// permits merging the incident ranges while retaining edge-order failures.
static bool orderedPropagationEdges(View view) noexcept
{
    for (auto i = std::size_t{1}; i < view.edgeCount; ++i)
    {
        if (view.edges[i - 1].source > view.edges[i].source ||
            view.edges[i - 1].target > view.edges[i].target)
        {
            return false;
        }
    }
    return true;
}

static Result collectOrderedPropagationIndices(View view, std::size_t node, Direction direction,
    bool filterRelation, std::uint32_t relation, bool includeSelf, std::size_t* scratch,
    std::size_t scratchCount, std::size_t& candidateCount, std::size_t& remaining,
    std::size_t& sourceCursor, std::size_t& targetCursor) noexcept
{
    candidateCount = 0;
    if (includeSelf)
    {
        if (scratchCount == 0)
        {
            return Result::InsufficientWork;
        }
        scratch[candidateCount++] = node;
    }
    auto sourceEnd = sourceCursor;
    while (sourceEnd < view.edgeCount && view.edges[sourceEnd].source == node)
    {
        ++sourceEnd;
    }
    auto targetEnd = targetCursor;
    while (targetEnd < view.edgeCount && view.edges[targetEnd].target == node)
    {
        ++targetEnd;
    }
    auto next = std::size_t{};
    while (sourceCursor < sourceEnd || targetCursor < targetEnd)
    {
        auto edgeIndex = sourceCursor == sourceEnd ? targetCursor :
            targetCursor == targetEnd ? sourceCursor : std::min(sourceCursor, targetCursor);
        auto skipped = edgeIndex - next;
        if (remaining <= skipped)
        {
            return Result::InstructionBudgetExceeded;
        }
        remaining -= skipped + 1;
        next = edgeIndex + 1;
        if (sourceCursor < sourceEnd && sourceCursor == edgeIndex)
        {
            ++sourceCursor;
        }
        if (targetCursor < targetEnd && targetCursor == edgeIndex)
        {
            ++targetCursor;
        }
        const auto& edge = view.edges[edgeIndex];
        auto other = std::size_t{};
        if ((filterRelation && edge.relation != relation) || !adjacent(edge, node, direction, other))
        {
            continue;
        }
        if (candidateCount == scratchCount)
        {
            return Result::InsufficientWork;
        }
        scratch[candidateCount++] = other;
    }
    auto skipped = view.edgeCount - next;
    if (remaining < skipped)
    {
        return Result::InstructionBudgetExceeded;
    }
    remaining -= skipped;
    if (candidateCount > 1)
    {
        std::sort(scratch, scratch + candidateCount);
    }
    return Result::Ok;
}

Result propagateNeighbors(View view, const double* values, std::size_t valueCount,
    Direction direction, bool filterRelation, std::uint32_t relation, Aggregate operation,
    bool includeSelf, EmptyNeighbors empty, std::size_t budget, std::size_t* scratch,
    std::size_t scratchCount, double* output, std::size_t capacity, std::size_t& written) noexcept
{
    written = 0;
    if (!validDirection(direction) || !validAggregate(operation) ||
        (empty != EmptyNeighbors::Error && empty != EmptyNeighbors::KeepInput && empty != EmptyNeighbors::Zero))
    {
        return Result::InvalidArgument;
    }
    if (valueCount < view.nodeCount || capacity < view.nodeCount)
    {
        return Result::InsufficientWork;
    }
    if ((view.nodeCount && (!view.nodes || !values || !output)) ||
        (view.edgeCount && !view.edges) || (scratchCount && !scratch) ||
        !disjointPropagationBuffers(view, values, scratch, scratchCount, output))
    {
        return Result::InvalidArgument;
    }
    // Reject unrepresentable storage ranges before dereferencing the view.
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        if (!std::isfinite(values[i]))
        {
            return Result::NonFinite;
        }
    }
    // Avoid an extra edge pass for small snapshots or immediate budget failure.
    auto ordered = view.nodeCount >= 16 && view.edgeCount >= 16 &&
        budget > view.edgeCount && orderedPropagationEdges(view);
    auto sourceCursor = std::size_t{};
    auto targetCursor = std::size_t{};
    auto remaining = budget;
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        if (remaining == 0)
        {
            return Result::InstructionBudgetExceeded;
        }
        --remaining;
        auto candidateCount = std::size_t{};
        result = ordered ?
            collectOrderedPropagationIndices(view, i, direction, filterRelation, relation, includeSelf,
                scratch, scratchCount, candidateCount, remaining, sourceCursor, targetCursor) :
            collectNeighborIndices(view, i, direction, filterRelation, relation, includeSelf,
                scratch, scratchCount, candidateCount, &remaining);
        if (result != Result::Ok)
        {
            return result;
        }
        auto value = double{};
        if (candidateCount == 0)
        {
            if (empty == EmptyNeighbors::Error)
            {
                return Result::InvalidArgument;
            }
            value = empty == EmptyNeighbors::KeepInput ? values[i] : 0;
        }
        else
        {
            result = reduceNeighborValues(values, scratch, candidateCount, operation, value);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        output[i] = value;
    }
    written = view.nodeCount;
    return Result::Ok;
}

}
