#include "liberafx/LbTopologySequential.h"
#include "liberafx/internal/LbTopologySequentialScratchInternal.h"
#include <algorithm>
#include <limits>

namespace liberafx::topology {
namespace sequential_detail {

auto sameDomain(NodeRef ref, NodeRef domain) noexcept -> bool
{
    ref.particle = 0;
    return compare(ref, domain) == 0;
}

auto findNodeIndex(const Node* nodes, std::size_t count, NodeRef ref) noexcept -> std::size_t
{
    auto first = std::size_t{};
    auto last = count;
    while (first < last)
    {
        auto middle = first + (last - first) / 2;
        if (compare(nodes[middle].ref, ref) < 0)
        {
            first = middle + 1;
        }
        else
        {
            last = middle;
        }
    }
    return first;
}

auto findTailIndex(const SequentialTail* tails, std::size_t count, std::uint64_t group) noexcept
    -> std::size_t
{
    auto first = std::size_t{};
    auto last = count;
    while (first < last)
    {
        auto middle = first + (last - first) / 2;
        if (tails[middle].group < group)
        {
            first = middle + 1;
        }
        else
        {
            last = middle;
        }
    }
    return first;
}

auto keyLess(std::int64_t leftOrder, NodeRef leftRef,
    std::int64_t rightOrder, NodeRef rightRef) noexcept -> bool
{
    return leftOrder < rightOrder ||
        (leftOrder == rightOrder && compare(leftRef, rightRef) < 0);
}

auto validateState(const SequentialState& state) noexcept -> Result
{
    if (!state.domain.scope || !state.domain.generation || state.domain.particle ||
        (state.tailCount && !state.tails))
    {
        return Result::InvalidArgument;
    }
    auto result = validate(state.view);
    if (result != Result::Ok)
    {
        return result;
    }
    for (auto i = std::size_t{}; i < state.tailCount; ++i)
    {
        const auto& tail = state.tails[i];
        if ((i && state.tails[i - 1].group >= tail.group) ||
            !sameDomain(tail.ref, state.domain) || !tail.ref.particle ||
            tail.ref.particle > state.lastParticle)
        {
            return Result::InvalidHandle;
        }
    }
    for (auto i = std::size_t{}; i < state.view.nodeCount; ++i)
    {
        const auto& node = state.view.nodes[i];
        auto tailIndex = findTailIndex(state.tails, state.tailCount, node.group);
        if (!sameDomain(node.ref, state.domain) || node.ref.particle > state.lastParticle ||
            tailIndex == state.tailCount || state.tails[tailIndex].group != node.group ||
            keyLess(state.tails[tailIndex].order, state.tails[tailIndex].ref, node.order, node.ref))
        {
            return Result::InvalidHandle;
        }
        if (compare(state.tails[tailIndex].ref, node.ref) == 0 &&
            state.tails[tailIndex].order != node.order)
        {
            return Result::InvalidHandle;
        }
    }
    for (auto i = std::size_t{}; i < state.view.edgeCount; ++i)
    {
        const auto& edge = state.view.edges[i];
        const auto& source = state.view.nodes[edge.source];
        const auto& target = state.view.nodes[edge.target];
        if (!edge.directed || edge.relation != state.relation || edge.weight != 1 ||
            source.group != target.group || !keyLess(source.order, source.ref, target.order, target.ref))
        {
            return Result::InvalidArgument;
        }
    }
    return Result::Ok;
}

}

Result resetSequential(NodeRef domain, std::uint32_t relation, SequentialState& state) noexcept
{
    state = {};
    if (!domain.scope || !domain.generation || domain.particle)
    {
        return Result::InvalidArgument;
    }
    state.domain = domain;
    state.relation = relation;
    return Result::Ok;
}

static auto updateSequentialImpl(const SequentialState& previous,
    const SequentialEvent* events, std::size_t eventCount,
    const Node* finalNodes, std::size_t finalCount, SequentialStorage output,
    std::size_t* scratch, std::size_t scratchCapacity, bool useScratch,
    SequentialState& next) noexcept -> Result
{
    using namespace sequential_detail;
    if (&previous == &next)
    {
        return Result::InvalidArgument;
    }
    next = {};
    if ((eventCount && !events) || (output.nodeCapacity && !output.nodes) ||
        (output.edgeCapacity && !output.edges) || (output.tailCapacity && !output.tails))
    {
        return Result::InvalidArgument;
    }
    if (useScratch && ((scratchCapacity && !scratch) || scratchCapacity < output.nodeCapacity))
    {
        return scratchCapacity && !scratch ? Result::InvalidArgument : Result::InsufficientWork;
    }
    auto result = validateState(previous);
    if (result != Result::Ok)
    {
        return result;
    }
    result = validateNodes(finalNodes, finalCount);
    if (result != Result::Ok)
    {
        return result;
    }
    if (output.nodeCapacity < previous.view.nodeCount ||
        output.edgeCapacity < previous.view.edgeCount || output.tailCapacity < previous.tailCount)
    {
        return Result::InsufficientWork;
    }
    auto nodeCount = previous.view.nodeCount;
    auto edgeCount = previous.view.edgeCount;
    auto tailCount = previous.tailCount;
    auto lastParticle = previous.lastParticle;
    for (auto i = std::size_t{}; i < nodeCount; ++i)
    {
        output.nodes[i] = previous.view.nodes[i];
    }
    for (auto i = std::size_t{}; i < edgeCount; ++i)
    {
        output.edges[i] = previous.view.edges[i];
    }
    for (auto i = std::size_t{}; i < tailCount; ++i)
    {
        output.tails[i] = previous.tails[i];
    }
    for (auto i = std::size_t{}; i < eventCount; ++i)
    {
        const auto& event = events[i];
        const auto& ref = event.node.ref;
        if (!ref.particle || !sameDomain(ref, previous.domain))
        {
            return Result::InvalidHandle;
        }
        if (event.kind == SequentialEventKind::Death)
        {
            if (useScratch && i + 1 < eventCount &&
                events[i + 1].kind == SequentialEventKind::Death)
            {
                const auto removed = (std::numeric_limits<std::size_t>::max)();
                if (nodeCount)
                {
                    std::fill_n(scratch, nodeCount, std::size_t{});
                }
                auto end = i;
                while (end < eventCount && events[end].kind == SequentialEventKind::Death)
                {
                    const auto& deadRef = events[end].node.ref;
                    if (!deadRef.particle || !sameDomain(deadRef, previous.domain))
                    {
                        return Result::InvalidHandle;
                    }
                    const auto deadIndex = findNodeIndex(output.nodes, nodeCount, deadRef);
                    if (deadIndex == nodeCount || compare(output.nodes[deadIndex].ref, deadRef) != 0 ||
                        scratch[deadIndex] == removed)
                    {
                        return Result::InvalidHandle;
                    }
                    // This is the logical death, in journal order. Its tail
                    // remains a tombstone; no later spawn is processed until
                    // the physical compaction below has completed.
                    scratch[deadIndex] = removed;
                    ++end;
                }
                auto survivors = std::size_t{};
                for (auto node = std::size_t{}; node < nodeCount; ++node)
                {
                    if (scratch[node] != removed)
                    {
                        scratch[node] = survivors++;
                    }
                }
                auto kept = std::size_t{};
                for (auto edgeIndex = std::size_t{}; edgeIndex < edgeCount; ++edgeIndex)
                {
                    auto edge = output.edges[edgeIndex];
                    if (scratch[edge.source] == removed || scratch[edge.target] == removed)
                    {
                        continue;
                    }
                    edge.source = scratch[edge.source];
                    edge.target = scratch[edge.target];
                    output.edges[kept++] = edge;
                }
                for (auto node = std::size_t{}; node < nodeCount; ++node)
                {
                    if (scratch[node] != removed)
                    {
                        output.nodes[scratch[node]] = output.nodes[node];
                    }
                }
                nodeCount = survivors;
                edgeCount = kept;
                i = end - 1;
                continue;
            }
            const auto index = findNodeIndex(output.nodes, nodeCount, ref);
            if (index == nodeCount || compare(output.nodes[index].ref, ref) != 0)
            {
                return Result::InvalidHandle;
            }
            auto kept = std::size_t{};
            for (auto e = std::size_t{}; e < edgeCount; ++e)
            {
                auto edge = output.edges[e];
                if (edge.source == index || edge.target == index)
                {
                    continue;
                }
                if (edge.source > index)
                {
                    --edge.source;
                }
                if (edge.target > index)
                {
                    --edge.target;
                }
                output.edges[kept++] = edge;
            }
            edgeCount = kept;
            for (auto j = index + 1; j < nodeCount; ++j)
            {
                output.nodes[j - 1] = output.nodes[j];
            }
            --nodeCount;
            continue;
        }
        if (event.kind != SequentialEventKind::Spawn)
        {
            return Result::InvalidArgument;
        }
        const auto index = findNodeIndex(output.nodes, nodeCount, ref);
        result = validateNodes(&event.node, 1);
        if (result != Result::Ok)
        {
            return result;
        }
        if (ref.particle <= lastParticle ||
            (index < nodeCount && compare(output.nodes[index].ref, ref) == 0))
        {
            return Result::InvalidHandle;
        }
        auto tailIndex = findTailIndex(output.tails, tailCount, event.node.group);
        auto hasTail = tailIndex < tailCount && output.tails[tailIndex].group == event.node.group;
        if (hasTail && !keyLess(output.tails[tailIndex].order, output.tails[tailIndex].ref,
            event.node.order, ref))
        {
            return Result::InvalidArgument;
        }
        if (nodeCount == output.nodeCapacity || (!hasTail && tailCount == output.tailCapacity))
        {
            return Result::InsufficientWork;
        }
        auto previousTailIndex = nodeCount;
        if (hasTail)
        {
            previousTailIndex = findNodeIndex(output.nodes, nodeCount, output.tails[tailIndex].ref);
            if (previousTailIndex == nodeCount ||
                compare(output.nodes[previousTailIndex].ref, output.tails[tailIndex].ref) != 0)
            {
                previousTailIndex = nodeCount;
            }
        }
        if (previousTailIndex != nodeCount && edgeCount == output.edgeCapacity)
        {
            return Result::InsufficientWork;
        }
        for (auto j = nodeCount; j > index; --j)
        {
            output.nodes[j] = output.nodes[j - 1];
        }
        output.nodes[index] = event.node;
        // Monotonic spawn IDs normally append to the sorted node array.
        // In that case no existing edge index can need rebasing.
        if (index < nodeCount)
        {
            for (auto e = std::size_t{}; e < edgeCount; ++e)
            {
                if (output.edges[e].source >= index)
                {
                    ++output.edges[e].source;
                }
                if (output.edges[e].target >= index)
                {
                    ++output.edges[e].target;
                }
            }
        }
        if (previousTailIndex != nodeCount)
        {
            if (previousTailIndex >= index)
            {
                ++previousTailIndex;
            }
            output.edges[edgeCount++] = Edge{previousTailIndex, index, previous.relation, 1, true,
                output.nodes[previousTailIndex].ref, ref};
        }
        ++nodeCount;
        if (!hasTail)
        {
            for (auto j = tailCount; j > tailIndex; --j)
            {
                output.tails[j] = output.tails[j - 1];
            }
            ++tailCount;
        }
        output.tails[tailIndex] = {event.node.group, event.node.order, ref};
        lastParticle = ref.particle;
    }
    if (nodeCount != finalCount)
    {
        return Result::InvalidHandle;
    }
    for (auto i = std::size_t{}; i < nodeCount; ++i)
    {
        if (compare(output.nodes[i].ref, finalNodes[i].ref) != 0 ||
            output.nodes[i].group != finalNodes[i].group || output.nodes[i].order != finalNodes[i].order)
        {
            return Result::InvalidHandle;
        }
        output.nodes[i] = finalNodes[i];
    }
    next.domain = previous.domain;
    next.relation = previous.relation;
    next.lastParticle = lastParticle;
    next.view = {output.nodes, nodeCount, output.edges, edgeCount};
    next.tails = output.tails;
    next.tailCount = tailCount;
    return Result::Ok;
}

Result updateSequential(const SequentialState& previous,
    const SequentialEvent* events, std::size_t eventCount,
    const Node* finalNodes, std::size_t finalCount, SequentialStorage output,
    SequentialState& next) noexcept
{
    return updateSequentialImpl(previous, events, eventCount, finalNodes, finalCount,
        output, nullptr, 0, false, next);
}

Result internal::updateSequentialWithScratch(const SequentialState& previous,
    const SequentialEvent* events, std::size_t eventCount,
    const Node* finalNodes, std::size_t finalCount, SequentialStorage output,
    std::size_t* scratch, std::size_t scratchCapacity, SequentialState& next) noexcept
{
    return updateSequentialImpl(previous, events, eventCount, finalNodes, finalCount,
        output, scratch, scratchCapacity, true, next);
}

}
