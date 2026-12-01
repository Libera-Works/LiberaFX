#include "liberafx/LbTopologyComponents.h"
#include <algorithm>

namespace liberafx::topology {

Result weakComponents(View view, bool filterRelation, std::uint32_t relation,
    std::size_t budget, ComponentWork* work, std::size_t workCapacity,
    std::size_t* labels, std::size_t labelCapacity, std::size_t& componentCount) noexcept
{
    componentCount = 0;
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    if ((workCapacity && !work) || (labelCapacity && !labels))
    {
        return Result::InvalidArgument;
    }
    if (workCapacity < view.nodeCount || labelCapacity < view.nodeCount)
    {
        return Result::InsufficientWork;
    }
    if (view.edgeCount > budget)
    {
        return Result::InstructionBudgetExceeded;
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        work[i] = {i, 0, i};
    }
    auto root = [work](std::size_t node) {
        auto current = node;
        while (work[current].parent != current)
        {
            current = work[current].parent;
        }
        while (work[node].parent != node)
        {
            auto next = work[node].parent;
            work[node].parent = current;
            node = next;
        }
        return current;
    };
    for (auto i = std::size_t{}; i < view.edgeCount; ++i)
    {
        const auto& edge = view.edges[i];
        if (filterRelation && edge.relation != relation)
        {
            continue;
        }
        auto left = root(edge.source);
        auto right = root(edge.target);
        if (left == right)
        {
            continue;
        }
        if (work[left].rank < work[right].rank)
        {
            std::swap(left, right);
        }
        work[right].parent = left;
        work[left].minimum = std::min(work[left].minimum, work[right].minimum);
        if (work[left].rank == work[right].rank)
        {
            ++work[left].rank;
        }
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        labels[i] = work[root(i)].minimum;
        if (labels[i] == i)
        {
            ++componentCount;
        }
    }
    return Result::Ok;
}

}
