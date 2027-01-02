#include "ProceduralModelInternal.h"
#include "../Math/LbDeterministicMath.h"
#include <unordered_map>

namespace liberafx::procedural_model {

static auto edgeKey(std::uint32_t a, std::uint32_t b) -> std::uint64_t
{
    return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

auto copiedTopology(const Topology& source, std::uint32_t copies, bool mirror) -> std::shared_ptr<const Topology>
{
    auto out = std::make_shared<Topology>();
    out->vertexCount = source.vertexCount * copies;
    out->weldCount = source.weldCount * copies;
    out->normalGroupCount = source.normalGroupCount * copies;
    out->welds.reserve(out->vertexCount);
    out->normalGroups.reserve(out->vertexCount);
    out->indices.reserve(source.indices.size() * copies);
    for (auto copy = 0u; copy < copies; ++copy)
    {
        for (auto vertex = 0u; vertex < source.vertexCount; ++vertex)
        {
            out->welds.push_back(source.welds[vertex] + copy * source.weldCount);
            out->normalGroups.push_back(source.normalGroups[vertex] + copy * source.normalGroupCount);
        }
        for (auto triangle = std::size_t{}; triangle < source.triangles(); ++triangle)
        {
            const auto offset = triangle * 3;
            const auto reverse = mirror && copy != 0;
            out->indices.push_back(source.indices[offset] + copy * source.vertexCount);
            out->indices.push_back(source.indices[offset + (reverse ? 2 : 1)] + copy * source.vertexCount);
            out->indices.push_back(source.indices[offset + (reverse ? 1 : 2)] + copy * source.vertexCount);
        }
    }
    return out;
}

auto subdividedTopology(const Topology& source, Stage& stage) -> std::shared_ptr<const Topology>
{
    auto out = std::make_shared<Topology>();
    out->welds = source.welds;
    out->normalGroups = source.normalGroups;
    out->weldCount = source.weldCount;
    out->normalGroupCount = source.normalGroupCount;
    out->indices.reserve(source.indices.size() * 4);
    auto edges = std::unordered_map<std::uint64_t, std::uint32_t>{};
    auto weldEdges = std::unordered_map<std::uint64_t, std::uint32_t>{};
    auto normalEdges = std::unordered_map<std::uint64_t, std::uint32_t>{};
    const auto midpoint = [&](std::uint32_t a, std::uint32_t b)
    {
        const auto key = edgeKey(a, b);
        const auto found = edges.find(key);
        if (found != edges.end())
        {
            return found->second;
        }
        const auto index = source.vertexCount + static_cast<std::uint32_t>(stage.edges.size());
        edges.emplace(key, index);
        stage.edges.push_back({a, b});
        const auto wa = source.welds[a], wb = source.welds[b];
        if (wa == wb)
        {
            out->welds.push_back(wa);
        }
        else
        {
            const auto inserted = weldEdges.emplace(edgeKey(wa, wb), out->weldCount);
            out->welds.push_back(inserted.first->second);
            if (inserted.second)
            {
                ++out->weldCount;
            }
        }
        const auto ga = source.normalGroups[a], gb = source.normalGroups[b];
        if (ga == gb)
        {
            out->normalGroups.push_back(ga);
        }
        else
        {
            const auto inserted = normalEdges.emplace(edgeKey(ga, gb), out->normalGroupCount);
            out->normalGroups.push_back(inserted.first->second);
            if (inserted.second)
            {
                ++out->normalGroupCount;
            }
        }
        return index;
    };
    const auto triangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c)
    {
        out->indices.push_back(a);
        out->indices.push_back(b);
        out->indices.push_back(c);
    };
    for (auto i = std::size_t{}; i < source.triangles(); ++i)
    {
        const auto a = source.indices[i * 3], b = source.indices[i * 3 + 1], c = source.indices[i * 3 + 2];
        const auto ab = midpoint(a, b), bc = midpoint(b, c), ca = midpoint(c, a);
        triangle(a, ab, ca);
        triangle(ab, b, bc);
        triangle(ca, bc, c);
        triangle(ab, bc, ca);
    }
    out->vertexCount = static_cast<std::uint32_t>(out->welds.size());
    return out;
}

struct BoundaryEdge {
    std::uint32_t a = 0, b = 0, triangle = 0, uses = 0;
};

// Which corner of the border each side face shares with its neighbour: two numbers a face, for its edge's start and end, the
// same number on both sides of a smooth corner. kLbHard where the border turns by more, ends, or meets itself.
constexpr auto kLbHard = ~std::uint32_t{};
struct Corners {
    std::vector<std::uint32_t> smooth;
    std::uint32_t count = 0;
};

static auto smoothCorners(const Topology& source, const Vec3* positions, std::uint32_t degrees, const Stage& stage) -> Corners
{
    auto out = Corners{};
    out.smooth.assign(stage.edges.size() * 2, kLbHard);
    if (positions == nullptr || degrees == 0)
    {
        return out;
    }
    struct Meeting {
        std::uint32_t starts = 0, ends = 0, start = 0, end = 0; // how many edges, and the last one
    };
    auto meetings = std::unordered_map<std::uint32_t, Meeting>{};
    auto facing = std::vector<Vec3>(stage.edges.size()); // where each side face looks: away from its triangle, in its plane
    for (auto i = 0u; i < stage.edges.size(); ++i)
    {
        const auto& edge = stage.edges[i];
        auto& start = meetings[source.welds[edge[0]]];
        ++start.starts;
        start.start = i;
        auto& end = meetings[source.welds[edge[1]]];
        ++end.ends;
        end.end = i;
        const auto* t = source.indices.data() + std::size_t{stage.edgeTriangles[i]} * 3;
        const auto face = cross(positions[t[1]] - positions[t[0]], positions[t[2]] - positions[t[0]]);
        facing[i] = normalized(cross(positions[edge[1]] - positions[edge[0]], face), {0, 0, 0});
    }
    // A little more than the angle, so that a corner of exactly so many degrees is smooth with every compiler.
    const auto least = math::deterministic::cos(static_cast<float>(degrees * .017453292519943295)) - 1.e-4f;
    for (auto before = 0u; before < stage.edges.size(); ++before)
    {
        const auto& meeting = meetings[source.welds[stage.edges[before][1]]];
        const auto known = dot(facing[before], facing[before]) > .5f && dot(facing[meeting.start], facing[meeting.start]) > .5f;
        if (meeting.starts == 1 && meeting.ends == 1 && known && dot(facing[before], facing[meeting.start]) >= least)
        {
            out.smooth[before * 2 + 1] = out.smooth[meeting.start * 2] = out.count++;
        }
    }
    return out;
}

auto solidifiedTopology(const Topology& source, const Vec3* positions, std::uint32_t smoothBelow, Stage& stage)
    -> std::shared_ptr<const Topology>
{
    auto boundary = std::unordered_map<std::uint64_t, BoundaryEdge>{};
    for (auto i = std::size_t{}; i < source.triangles(); ++i)
    {
        const auto* triangle = source.indices.data() + i * 3;
        if (source.welds[triangle[0]] == source.welds[triangle[1]] ||
            source.welds[triangle[1]] == source.welds[triangle[2]] ||
            source.welds[triangle[2]] == source.welds[triangle[0]])
        {
            continue;
        }
        for (auto edge = 0u; edge < 3; ++edge)
        {
            const auto a = triangle[edge], b = triangle[(edge + 1) % 3];
            const auto key = edgeKey(source.welds[a], source.welds[b]);
            auto& item = boundary[key];
            if (item.uses == 0)
            {
                item.a = a;
                item.b = b;
                item.triangle = static_cast<std::uint32_t>(i);
            }
            ++item.uses;
        }
    }
    // Stable ordering makes construction and exported diagnostic indices
    // independent of unordered-map iteration order.
    auto ordered = std::vector<std::pair<std::uint64_t, BoundaryEdge>>{};
    for (const auto& edge : boundary)
    {
        if (edge.second.uses == 1)
        {
            ordered.push_back(edge);
        }
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& edge : ordered)
    {
        stage.edges.push_back({edge.second.a, edge.second.b});
        stage.edgeTriangles.push_back(edge.second.triangle);
    }
    const auto corners = smoothCorners(source, positions, smoothBelow, stage);
    const auto firstSide = source.normalGroupCount * 2, firstCorner = firstSide + static_cast<std::uint32_t>(ordered.size());
    auto out = std::make_shared<Topology>();
    out->vertexCount = source.vertexCount * 2 + static_cast<std::uint32_t>(ordered.size()) * 4;
    out->weldCount = source.weldCount * 2;
    out->normalGroupCount = firstCorner + corners.count;
    out->welds.reserve(out->vertexCount);
    out->normalGroups.reserve(out->vertexCount);
    out->indices.reserve(source.indices.size() * 2 + ordered.size() * 6);
    for (auto shell = 0u; shell < 2; ++shell)
    {
        for (auto vertex = 0u; vertex < source.vertexCount; ++vertex)
        {
            out->welds.push_back(source.welds[vertex] + shell * source.weldCount);
            out->normalGroups.push_back(source.normalGroups[vertex] + shell * source.normalGroupCount);
        }
        for (auto i = std::size_t{}; i < source.triangles(); ++i)
        {
            out->indices.push_back(source.indices[i * 3] + shell * source.vertexCount);
            out->indices.push_back(source.indices[i * 3 + (shell == 0 ? 1 : 2)] + shell * source.vertexCount);
            out->indices.push_back(source.indices[i * 3 + (shell == 0 ? 2 : 1)] + shell * source.vertexCount);
        }
    }
    for (auto i = std::size_t{}; i < ordered.size(); ++i)
    {
        const auto& edge = ordered[i].second;
        const auto a = source.welds[edge.a], b = source.welds[edge.b];
        out->welds.insert(out->welds.end(), {a, a + source.weldCount, b + source.weldCount, b});
        for (const auto end : {0u, 0u, 1u, 1u}) // in the order of the welds
        {
            const auto corner = corners.smooth[i * 2 + end];
            out->normalGroups.push_back(corner == kLbHard ? firstSide + static_cast<std::uint32_t>(i) : firstCorner + corner);
        }
        const auto start = source.vertexCount * 2 + static_cast<std::uint32_t>(i) * 4;
        out->indices.insert(out->indices.end(), {start, start + 1, start + 2, start, start + 2, start + 3});
    }
    return out;
}

}
