#include "liberafx/engine/Topology/LbTopology.h"
#include "../Math/LbDeterministicMath.h"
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
    distance = liberafx::math::deterministic::hypot(view.nodes[a].position[0] - view.nodes[b].position[0],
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
                            auto distance = liberafx::math::deterministic::hypot(nodes[i].position[0] - nodes[other].position[0],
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

}
