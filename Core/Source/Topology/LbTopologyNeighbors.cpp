// Topology neighbourhood queries: neighbours, groups, distances, influence, blending, aggregation and propagation.
#include "liberafx/engine/Topology/LbTopology.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::topology {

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
