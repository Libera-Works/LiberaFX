#include "liberafx/engine/Topology/LbTopology.h"
#include <cmath>
#include <cstring>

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

}
