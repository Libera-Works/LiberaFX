#include "liberafx/engine/Topology/LbTopologyPaths.h"
#include "liberafx/engine/Topology/LbTopologyRibbon.h"
#include "liberafx/engine/Topology/LbTopologySequential.h"
#include "liberafx/LiberaFX.h"
#include "../../Source/Renderer/Ribbon/LbRibbonCountsInternal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <limits>
#include <vector>
#include "../TestCheck.h"

namespace {
using namespace liberafx;
using namespace liberafx::topology;

auto node(std::uint64_t id, double x) -> Node
{
    auto value = Node{};
    value.ref.scope = 1;
    value.ref.generation = 1;
    value.ref.particle = id;
    value.position[0] = x;
    return value;
}

auto edge(const Node* nodes, std::size_t source, std::size_t target,
    std::uint32_t relation = 7) -> Edge
{
    return {source, target, relation, 1, true, nodes[source].ref, nodes[target].ref};
}

struct Fixture {
    std::array<PathNodeWork, 8> work{};
    std::array<std::size_t, 16> edgeWork{};
    std::array<std::size_t, 8> queue{};
    std::array<Path, 16> paths{};
    std::array<std::size_t, 32> indices{};
    std::size_t pathCount = 0;
    std::size_t indexCount = 0;
    PathDiagnostic diagnostic = PathDiagnostic::None;

    auto run(View view, std::size_t pathCapacity = 16, std::size_t indexCapacity = 32) -> Result
    {
        return buildPaths(view, 7, work.data(), work.size(), edgeWork.data(), edgeWork.size(),
            queue.data(), queue.size(), paths.data(), pathCapacity, indices.data(), indexCapacity,
            pathCount, indexCount, diagnostic);
    }
};

struct RibbonFixture {
    Fixture paths{};
    std::array<LiberaRibbonPoint, 8> points{};
    std::array<RibbonPath, 16> ranges{};
    std::array<LiberaSpriteVertex, 256> vertices{};
    std::array<std::uint32_t, 512> indices{};
    RibbonCounts counts{};
    RibbonDiagnostic diagnostic = RibbonDiagnostic::None;
    PathDiagnostic pathDiagnostic = PathDiagnostic::None;
    std::array<LiberaRibbonPoint, 32> prepared{};
    RibbonProfileDiagnostic profileDiagnostic = RibbonProfileDiagnostic::None;

    auto work() -> RibbonWork
    {
        return {paths.work.data(), paths.work.size(), paths.edgeWork.data(), paths.edgeWork.size(),
            paths.queue.data(), paths.queue.size(), paths.paths.data(), paths.paths.size(),
            paths.indices.data(), paths.indices.size(), points.data(), points.size()};
    }

    auto output() -> RibbonOutput
    {
        return {ranges.data(), ranges.size(), vertices.data(), vertices.size(), indices.data(), indices.size()};
    }

    auto run(View view, const RibbonStyle* styles, std::size_t count,
        const LiberaRibbonOptions& options) -> Result
    {
        return buildRibbon(view, 7, styles, count, options, work(), output(),
            counts, diagnostic, pathDiagnostic);
    }

    auto run(View view, const RibbonStyle* styles, std::size_t count,
        const LiberaRibbonOptions& options, RibbonMode mode) -> Result
    {
        return buildRibbon(view, 7, styles, count, options, work(), output(),
            counts, diagnostic, pathDiagnostic, mode);
    }

    auto run(View view, const RibbonStyle* styles, std::size_t count,
        const LiberaRibbonOptions& options, RibbonMode mode, RibbonProfileWork profileWork) -> Result
    {
        return buildRibbon(view, 7, styles, count, options, work(), output(),
            counts, diagnostic, pathDiagnostic, mode, profileWork, profileDiagnostic);
    }
};

void branchesAndBreaks()
{
    auto nodes = std::array<Node, 7>{node(10, 0), node(20, 1), node(30, 2),
        node(40, 3), node(50, 4), node(60, 5), node(70, 6)};
    // Branch 0->1->(2,3)->4, separate 5->6. Input is deliberately shuffled.
    auto edges = std::array<Edge, 7>{edge(nodes.data(), 3, 4), edge(nodes.data(), 1, 3),
        edge(nodes.data(), 5, 6), edge(nodes.data(), 0, 1), edge(nodes.data(), 2, 4),
        edge(nodes.data(), 1, 2), edge(nodes.data(), 6, 0, 8)};
    edges[6].directed = false; // a different relation does not enter the path graph
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto f = Fixture{};
    LIBERAFX_CHECK(f.run(view) == Result::Ok && f.pathCount == 4 && f.indexCount == 10);
    auto expected = std::array<std::size_t, 10>{0, 1, 1, 2, 4, 1, 3, 4, 5, 6};
    for (auto i = std::size_t{}; i < expected.size(); ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == expected[i]);
    }
    // Both the already ordered and the fallback-sort paths must produce the
    // same splits, including a nonselected relation between selected edges.
    std::sort(edges.begin(), edges.end(), [](const auto& left, const auto& right) {
        return left.source != right.source ? left.source < right.source : left.target < right.target;
    });
    LIBERAFX_CHECK(f.run(view) == Result::Ok && f.pathCount == 4 && f.indexCount == 10);
    for (auto i = std::size_t{}; i < expected.size(); ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == expected[i]);
    }
    LIBERAFX_CHECK(f.paths[0].offset == 0 && f.paths[0].count == 2);
    LIBERAFX_CHECK(f.paths[1].offset == 2 && f.paths[1].count == 3);
    LIBERAFX_CHECK(f.paths[2].offset == 5 && f.paths[2].count == 3);
    LIBERAFX_CHECK(f.paths[3].offset == 8 && f.paths[3].count == 2);
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto points = std::array<LiberaRibbonPoint, 3>{};
    auto vertices = std::array<LiberaSpriteVertex, 6>{};
    auto triangles = std::array<std::uint32_t, 12>{};
    for (auto i = std::size_t{}; i < f.pathCount; ++i)
    {
        const auto& path = f.paths[i];
        for (auto j = std::size_t{}; j < path.count; ++j)
        {
            points[j] = {static_cast<float>(nodes[f.indices[path.offset + j]].position[0]),
                0, 0, 1, 1, 1, 1, 1};
        }
        auto counts = LiberaRibbonCounts{};
        LIBERAFX_CHECK(libera_ribbon_generate(points.data(), static_cast<std::uint32_t>(path.count),
            &options, vertices.data(), static_cast<std::uint32_t>(vertices.size()), triangles.data(),
            static_cast<std::uint32_t>(triangles.size()), &counts) == LIBERA_OK);
        LIBERAFX_CHECK(counts.vertices == path.count * 2 && vertices[0].u == 0 &&
            vertices[counts.vertices - 2].u == 1);
    }
    std::reverse(edges.begin(), edges.end());
    LIBERAFX_CHECK(f.run(view) == Result::Ok && f.pathCount == 4 && f.indexCount == 10);
    for (auto i = std::size_t{}; i < expected.size(); ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == expected[i]);
    }
    LIBERAFX_CHECK(f.run(view, 3, 32) == Result::InsufficientWork && f.pathCount == 0 && f.indexCount == 0);
    LIBERAFX_CHECK(f.run(view, 16, 9) == Result::InsufficientWork && f.pathCount == 0 && f.indexCount == 0);

    // Remove 1 and its incident edges: do not reconnect 0 to 2 or 3.
    auto live = std::array<Node, 6>{nodes[0], nodes[2], nodes[3], nodes[4], nodes[5], nodes[6]};
    auto rebound = std::array<Edge, 7>{};
    auto written = std::size_t{};
    for (const auto& old : edges)
    {
        if (old.source == 1 || old.target == 1) continue;
        auto kept = old;
        kept.source -= kept.source > 1 ? 1 : 0;
        kept.target -= kept.target > 1 ? 1 : 0;
        rebound[written++] = kept;
    }
    LIBERAFX_CHECK(f.run({live.data(), live.size(), rebound.data(), written}) == Result::Ok);
    LIBERAFX_CHECK(f.pathCount == 3 && f.indexCount == 6);
    auto after = std::array<std::size_t, 6>{1, 3, 2, 3, 4, 5};
    for (auto i = std::size_t{}; i < after.size(); ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == after[i]);
    }
}

void validationAndOrdering()
{
    auto nodes = std::array<Node, 4>{node(5, 0), node(10, 1), node(20, 2), node(30, 3)};
    auto edges = std::array<Edge, 3>{edge(nodes.data(), 2, 1), edge(nodes.data(), 1, 0),
        edge(nodes.data(), 3, 2)};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto f = Fixture{};
    LIBERAFX_CHECK(f.run(view) == Result::Ok && f.pathCount == 1 && f.indexCount == 4);
    LIBERAFX_CHECK(f.indices[0] == 3 && f.indices[1] == 2 && f.indices[2] == 1 && f.indices[3] == 0);
    edges[0].directed = false;
    LIBERAFX_CHECK(f.run(view) == Result::InvalidArgument && f.diagnostic == PathDiagnostic::UndirectedEdge);
    edges[0].directed = true;
    edges[2] = edges[0];
    LIBERAFX_CHECK(f.run(view) == Result::InvalidArgument && f.diagnostic == PathDiagnostic::DuplicateEdge);
    auto sortedDuplicates = std::array<Edge, 3>{edge(nodes.data(), 1, 0), edge(nodes.data(), 1, 0, 8),
        edge(nodes.data(), 1, 0)};
    LIBERAFX_CHECK(f.run({nodes.data(), nodes.size(), sortedDuplicates.data(), sortedDuplicates.size()}) ==
        Result::InvalidArgument && f.diagnostic == PathDiagnostic::DuplicateEdge);
    edges[2] = edge(nodes.data(), 0, 2);
    LIBERAFX_CHECK(f.run(view) == Result::InvalidArgument && f.diagnostic == PathDiagnostic::Cycle);
    edges[2] = edge(nodes.data(), 3, 2);
    edges[0].targetRef.generation++;
    LIBERAFX_CHECK(f.run(view) == Result::InvalidHandle && f.diagnostic == PathDiagnostic::None);
    edges[0].targetRef = nodes[1].ref;
    edges[0].target = 10;
    LIBERAFX_CHECK(f.run(view) == Result::InvalidHandle);
    edges[0].target = 1;
    nodes[0].position[0] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(f.run(view) == Result::NonFinite && f.pathCount == 0 && f.indexCount == 0);
    nodes[0].position[0] = 0;
    edges[0].weight = std::numeric_limits<double>::infinity();
    LIBERAFX_CHECK(f.run(view) == Result::NonFinite);
    edges[0].weight = 1;
    auto count = std::size_t{};
    auto indexCount = std::size_t{};
    auto diagnostic = PathDiagnostic{};
    LIBERAFX_CHECK(buildPaths(view, 7, f.work.data(), 3, f.edgeWork.data(), f.edgeWork.size(),
        f.queue.data(), f.queue.size(), f.paths.data(), f.paths.size(), f.indices.data(),
        f.indices.size(), count, indexCount, diagnostic) == Result::InsufficientWork);
    LIBERAFX_CHECK(buildPaths({}, 7, nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0,
        count, indexCount, diagnostic) == Result::Ok && count == 0 && indexCount == 0);
}

void ribbonGeometry()
{
    auto nodes = std::array<Node, 4>{node(1, 0), node(2, 1), node(3, 2), node(4, 3)};
    auto edges = std::array<Edge, 3>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2),
        edge(nodes.data(), 1, 3)};
    auto styles = std::array<RibbonStyle, 4>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
        styles[i].width = 2;
        styles[i].color[0] = static_cast<double>(i) / 4;
    }
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto f = RibbonFixture{};
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::Ok);
    LIBERAFX_CHECK(f.counts.paths == 3 && f.counts.vertices == 12 && f.counts.indices == 18);
    for (auto i = std::size_t{}; i < f.counts.paths; ++i)
    {
        LIBERAFX_CHECK(f.ranges[i].vertexOffset == i * 4 && f.ranges[i].vertexCount == 4);
        LIBERAFX_CHECK(f.ranges[i].indexOffset == i * 6 && f.ranges[i].indexCount == 6);
        LIBERAFX_CHECK(f.vertices[i * 4].u == 0 && f.vertices[i * 4 + 2].u == 1);
        for (auto j = std::size_t{}; j < 6; ++j)
        {
            LIBERAFX_CHECK(f.indices[i * 6 + j] >= i * 4 && f.indices[i * 6 + j] < i * 4 + 4);
        }
    }
    LIBERAFX_CHECK(f.vertices[2].r == 0.25f && f.vertices[4].r == 0.25f);
    options.uvMode = 1;
    options.repeatLength = 2;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::Ok);
    LIBERAFX_CHECK(f.vertices[2].u == 0.5f && f.vertices[6].u == 0.5f && f.vertices[10].u == 1);
    auto out = f.output();
    out.vertexCapacity = 11;
    LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, f.work(), out,
        f.counts, f.diagnostic, f.pathDiagnostic) == Result::InsufficientWork);
    LIBERAFX_CHECK(f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
    styles[1].ref.generation++;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::InvalidHandle &&
        f.diagnostic == RibbonDiagnostic::StyleIdentity);
    styles[1].ref = nodes[1].ref;
    styles[1].width = -1;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::InvalidArgument);
    styles[1].width = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::NonFinite);
    styles[1].width = (std::numeric_limits<double>::max)();
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::ArithmeticOverflow);
    styles[1].width = 2;
    nodes[1].position[0] = nodes[0].position[0];
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::CollapsedPosition);
    nodes[1].position[0] = 1;
    edges[0].directed = false;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Topology && f.pathDiagnostic == PathDiagnostic::UndirectedEdge);
    edges[0].directed = true;
    options.repeatLength = 0;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Ribbon);
}

void crossRibbonGeometry()
{
    auto nodes = std::array<Node, 4>{node(1, 0), node(2, 1), node(3, 2), node(4, 1)};
    nodes[2].position[1] = 1;
    nodes[3].position[1] = -1;
    auto edges = std::array<Edge, 3>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2),
        edge(nodes.data(), 1, 3)};
    auto styles = std::array<RibbonStyle, 4>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
        styles[i].width = i == 1 ? 0 : 2;
        for (auto c = 0u; c < 4; ++c)
        {
            styles[i].color[c] = (i * 4 + c) / 16.0;
        }
    }
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto f = RibbonFixture{};
    auto single = RibbonFixture{};
    LIBERAFX_CHECK(single.run(view, styles.data(), styles.size(), options) == Result::Ok);
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross) == Result::Ok);
    LIBERAFX_CHECK(f.counts.paths == 3 && f.counts.vertices == 24 && f.counts.indices == 36);
    for (auto p = std::size_t{}; p < f.counts.paths; ++p)
    {
        const auto& range = f.ranges[p];
        const auto& one = single.ranges[p];
        LIBERAFX_CHECK(range.vertexOffset == p * 8 && range.vertexCount == 8);
        LIBERAFX_CHECK(range.indexOffset == p * 12 && range.indexCount == 12);
        for (auto i = std::size_t{}; i < one.vertexCount; ++i)
        {
            const auto& a = f.vertices[range.vertexOffset + i];
            const auto& b = f.vertices[range.vertexOffset + one.vertexCount + i];
            const auto& original = single.vertices[one.vertexOffset + i];
            LIBERAFX_CHECK(a.x == original.x && a.y == original.y && a.z == original.z);
            LIBERAFX_CHECK(a.u == b.u && a.v == b.v && a.r == b.r && a.g == b.g &&
                a.b == b.b && a.a == b.a);
        }
        for (auto i = std::size_t{}; i < one.indexCount; ++i)
        {
            LIBERAFX_CHECK(f.indices[range.indexOffset + i] ==
                single.indices[one.indexOffset + i] - one.vertexOffset + range.vertexOffset);
            LIBERAFX_CHECK(f.indices[range.indexOffset + one.indexCount + i] ==
                f.indices[range.indexOffset + i] + one.vertexCount);
            LIBERAFX_CHECK(f.indices[range.indexOffset + one.indexCount + i] < range.vertexOffset + range.vertexCount);
        }
    }
    // At the zero-width junction all four vertices stay on the same center.
    for (auto i : {2u, 3u, 6u, 7u})
    {
        LIBERAFX_CHECK(f.vertices[i].x == 1 && f.vertices[i].y == 0 && f.vertices[i].z == 0);
    }

    // A curved three-point path exercises the averaged tangent at the middle.
    auto curveEdges = std::array<Edge, 2>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2)};
    styles[0].width = 1;
    styles[1].width = 4;
    styles[2].width = 2;
    view = {nodes.data(), nodes.size(), curveEdges.data(), curveEdges.size()};
    for (auto facing = 0u; facing < 2; ++facing)
    {
        options.facing = facing;
        options.cameraX = 0; options.cameraY = 2; options.cameraZ = 4;
        for (auto uvMode = 0u; uvMode < 2; ++uvMode)
        {
            options.uvMode = uvMode;
            options.repeatLength = 2;
            LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross) == Result::Ok);
            LIBERAFX_CHECK(f.counts.paths == 1 && f.counts.vertices == 12 && f.counts.indices == 24);
            for (auto i = 0u; i < 3; ++i)
            {
                const auto& a = f.vertices[2 * i];
                const auto& b = f.vertices[2 * i + 1];
                const auto& c = f.vertices[6 + 2 * i];
                const auto& d = f.vertices[6 + 2 * i + 1];
                auto x = static_cast<double>(b.x) - a.x;
                auto y = static_cast<double>(b.y) - a.y;
                auto z = static_cast<double>(b.z) - a.z;
                auto cx = static_cast<double>(d.x) - c.x;
                auto cy = static_cast<double>(d.y) - c.y;
                auto cz = static_cast<double>(d.z) - c.z;
                auto tx = i == 2 ? 1.0 : (i == 1 ? 2.0 : 1.0);
                auto ty = i == 0 ? 0.0 : 1.0;
                auto expectedWidthSquared = styles[i].width * styles[i].width;
                LIBERAFX_CHECK(std::abs(x * cx + y * cy + z * cz) < 1e-5);
                LIBERAFX_CHECK(std::abs(tx * cx + ty * cy) < 1e-5);
                LIBERAFX_CHECK(std::abs(x * x + y * y + z * z - expectedWidthSquared) < 1e-5);
                LIBERAFX_CHECK(std::abs(cx * cx + cy * cy + cz * cz - expectedWidthSquared) < 1e-5);
                LIBERAFX_CHECK(std::abs((a.x + b.x) * 0.5 - nodes[i].position[0]) < 1e-5);
                LIBERAFX_CHECK(std::abs((a.y + b.y) * 0.5 - nodes[i].position[1]) < 1e-5);
                LIBERAFX_CHECK(std::abs((c.x + d.x) * 0.5 - nodes[i].position[0]) < 1e-5);
                LIBERAFX_CHECK(std::abs((c.y + d.y) * 0.5 - nodes[i].position[1]) < 1e-5);
                LIBERAFX_CHECK(a.u == c.u && a.v == c.v && a.r == c.r && a.g == c.g &&
                    a.b == c.b && a.a == c.a);
            }
            auto expectedU = uvMode == 0 ? 1.0 : (1.0 + std::sqrt(2.0)) / 2.0;
            LIBERAFX_CHECK(std::abs(f.vertices[4].u - expectedU) < 1e-6);
        }
    }

    // Reference parallel to tangent, camera at point, and a 180-degree turn.
    nodes[2].position[0] = 0; nodes[2].position[1] = 0;
    options = {0, 0, 1, 0, 0, 0, 0, 0, 1};
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross) == Result::Ok);
    LIBERAFX_CHECK(std::abs(f.vertices[8].y - f.vertices[9].y) > 1.9f);
    options.facing = 1;
    options.cameraX = 0; options.cameraY = 0; options.cameraZ = 0;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross) == Result::Ok);
    LIBERAFX_CHECK(std::abs(f.vertices[6].y - f.vertices[7].y) > 0.9f);

    // The camera lies on the straight path but not at either endpoint.
    auto straightNodes = std::array<Node, 2>{node(10, 0), node(20, 1)};
    auto straightEdges = std::array<Edge, 1>{edge(straightNodes.data(), 0, 1)};
    auto straightStyles = std::array<RibbonStyle, 2>{};
    for (auto i = std::size_t{}; i < straightStyles.size(); ++i)
    {
        straightStyles[i].ref = straightNodes[i].ref;
        straightStyles[i].width = 2;
    }
    options.cameraX = 3;
    auto straight = View{straightNodes.data(), straightNodes.size(), straightEdges.data(), straightEdges.size()};
    LIBERAFX_CHECK(f.run(straight, straightStyles.data(), straightStyles.size(), options, RibbonMode::Cross) == Result::Ok);
    for (auto i = 0u; i < 2; ++i)
    {
        const auto& a = f.vertices[i * 2];
        const auto& b = f.vertices[i * 2 + 1];
        const auto& c = f.vertices[4 + i * 2];
        const auto& d = f.vertices[5 + i * 2];
        auto y = static_cast<double>(b.y) - a.y;
        auto z = static_cast<double>(b.z) - a.z;
        auto cy = static_cast<double>(d.y) - c.y;
        auto cz = static_cast<double>(d.z) - c.z;
        LIBERAFX_CHECK(a.x == b.x && c.x == d.x && a.x == straightNodes[i].position[0] &&
            c.x == straightNodes[i].position[0]);
        LIBERAFX_CHECK(std::abs(y * cy + z * cz) < 1e-6);
        LIBERAFX_CHECK(std::abs(y * y + z * z - 4) < 1e-6);
        LIBERAFX_CHECK(std::abs(cy * cy + cz * cz - 4) < 1e-6);
    }
}

// #301: a path that folds back 180 degrees reverses its tangent: neither plane of a cross ribbon may turn its side over
// from one point to the next (a bow-tie). With and without a width profile (its prepared points).
void crossRibbonFold()
{
    auto nodes = std::array<Node, 5>{node(1, 0), node(2, 2), node(3, 4), node(4, 3), node(5, 1)};
    auto edges = std::array<Edge, 4>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2), edge(nodes.data(), 2, 3),
        edge(nodes.data(), 3, 4)};
    auto styles = std::array<RibbonStyle, 5>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i) styles[i].ref = nodes[i].ref;
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto f = RibbonFixture{};
    auto key = RibbonProfileKey{};
    auto check = [&] {
        const auto planeVertices = f.counts.vertices / 2;
        LIBERAFX_CHECK(planeVertices >= nodes.size() * 2);
        for (auto plane = 0u; plane < 2; ++plane)
        {
            for (auto i = plane * planeVertices + 2; i < (plane + 1) * planeVertices; i += 2)
            {
                const auto& a = f.vertices[i - 2];
                const auto& b = f.vertices[i - 1];
                const auto& c = f.vertices[i];
                const auto& d = f.vertices[i + 1];
                LIBERAFX_CHECK((b.x - a.x) * (d.x - c.x) + (b.y - a.y) * (d.y - c.y) + (b.z - a.z) * (d.z - c.z) > 0.5f);
            }
        }
    };
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross) == Result::Ok);
    check();
    auto profileWork = RibbonProfileWork{{&key, 1}, {2, 1, 0}, f.prepared.data(), f.prepared.size()};
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross, profileWork) == Result::Ok);
    check();
}

void crossRibbonBoundaries()
{
    auto nodes = std::array<Node, 2>{node(1, 0), node(2, 1)};
    auto edges = std::array<Edge, 1>{edge(nodes.data(), 0, 1)};
    auto styles = std::array<RibbonStyle, 2>{};
    styles[0].ref = nodes[0].ref; styles[1].ref = nodes[1].ref;
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto f = RibbonFixture{};
    auto output = f.output();
    output.pathCapacity = 1; output.vertexCapacity = 8; output.indexCapacity = 12;
    auto call = [&](RibbonOutput out, RibbonMode mode) {
        f.counts = {99, 99, 99};
        return buildRibbon(view, 7, styles.data(), styles.size(), options, f.work(), out,
            f.counts, f.diagnostic, f.pathDiagnostic, mode);
    };
    LIBERAFX_CHECK(call(output, RibbonMode::Cross) == Result::Ok);
    auto limited = output; limited.vertexCapacity = 7;
    LIBERAFX_CHECK(call(limited, RibbonMode::Cross) == Result::InsufficientWork && f.counts.vertices == 0);
    limited = output; limited.indexCapacity = 11;
    LIBERAFX_CHECK(call(limited, RibbonMode::Cross) == Result::InsufficientWork && f.counts.indices == 0);
    limited = output; limited.pathCapacity = 0;
    LIBERAFX_CHECK(call(limited, RibbonMode::Cross) == Result::InsufficientWork && f.counts.paths == 0);
    LIBERAFX_CHECK(call(output, static_cast<RibbonMode>(255)) == Result::InvalidArgument && f.counts.paths == 0);
    LIBERAFX_CHECK(call(output, RibbonMode::Single) == Result::Ok && f.counts.vertices == 4 && f.counts.indices == 6);
    auto explicitSingle = f;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options) == Result::Ok);
    for (auto i = 0u; i < 4; ++i)
    {
        LIBERAFX_CHECK(f.vertices[i].x == explicitSingle.vertices[i].x &&
            f.vertices[i].y == explicitSingle.vertices[i].y &&
            f.vertices[i].z == explicitSingle.vertices[i].z &&
            f.vertices[i].u == explicitSingle.vertices[i].u);
    }
    for (auto i = 0u; i < 6; ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == explicitSingle.indices[i]);
    }
    auto work = f.work();
    work.pointCapacity = 1;
    LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, work, output,
        f.counts, f.diagnostic, f.pathDiagnostic, RibbonMode::Cross) == Result::InsufficientWork &&
        f.counts.paths == 0);
    nodes[1].position[0] = 0;
    LIBERAFX_CHECK(call(output, RibbonMode::Cross) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::CollapsedPosition && f.counts.vertices == 0);
    nodes[1].position[0] = 1;
    options.uvMode = 1; options.repeatLength = 0;
    LIBERAFX_CHECK(call(output, RibbonMode::Cross) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Ribbon);
    options.uvMode = 0; options.repeatLength = 1;

    // Only the rotated strip overflows: the original width direction is Z.
    nodes[0].position[0] = FLT_MAX; nodes[1].position[0] = FLT_MAX;
    nodes[1].position[1] = 1;
    styles[0].width = FLT_MAX; styles[1].width = FLT_MAX;
    options.upX = 1; options.upY = 0;
    LIBERAFX_CHECK(call(output, RibbonMode::Single) == Result::Ok);
    LIBERAFX_CHECK(call(output, RibbonMode::Cross) == Result::ArithmeticOverflow &&
        f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
}

void waveRibbonGeometry()
{
    auto nodes = std::array<Node, 2>{node(1, 0), node(2, 4)};
    auto edges = std::array<Edge, 1>{edge(nodes.data(), 0, 1)};
    auto styles = std::array<RibbonStyle, 2>{};
    for (auto index = std::size_t{}; index < styles.size(); ++index)
    {
        styles[index].ref = nodes[index].ref;
        styles[index].width = 2;
        styles[index].color[0] = .25;
    }
    auto key = RibbonProfileKey{};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto baseline = RibbonFixture{};
    auto animated = RibbonFixture{};
    auto sampling = RibbonProfileSampling{1, 1.0 / 16.0, 0};
    auto wave = RibbonWidthWave{1, 1, 1, 0};
    auto required = std::size_t{};
    for (auto mode : {RibbonMode::Single, RibbonMode::Cross})
    {
        auto baseWork = RibbonProfileWork{{&key, 1}, sampling, baseline.prepared.data(), baseline.prepared.size()};
        auto waveWork = RibbonProfileWork{{&key, 1}, sampling, animated.prepared.data(), animated.prepared.size()};
        LIBERAFX_CHECK(baseline.run(view, styles.data(), styles.size(), options, mode, baseWork) == Result::Ok);
        LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, animated.work(), animated.output(),
            animated.counts, animated.diagnostic, animated.pathDiagnostic, mode, waveWork, wave,
            animated.profileDiagnostic, required) == Result::Ok);
        LIBERAFX_CHECK(animated.counts.vertices == baseline.counts.vertices &&
            animated.counts.indices == baseline.counts.indices);
        for (auto index = std::size_t{}; index < animated.counts.indices; ++index)
        {
            LIBERAFX_CHECK(animated.indices[index] == baseline.indices[index]);
        }
        for (auto index = std::size_t{}; index < animated.counts.vertices; index += 2)
        {
            const auto& a = baseline.vertices[index];
            const auto& b = baseline.vertices[index + 1];
            const auto& c = animated.vertices[index];
            const auto& d = animated.vertices[index + 1];
            LIBERAFX_CHECK(std::abs((a.x + b.x) - (c.x + d.x)) < 1e-5 &&
                std::abs((a.y + b.y) - (c.y + d.y)) < 1e-5 &&
                std::abs((a.z + b.z) - (c.z + d.z)) < 1e-5);
            LIBERAFX_CHECK(a.u == c.u && a.v == c.v && a.r == c.r && a.a == c.a);
        }
        LIBERAFX_CHECK(animated.vertices[8].y != baseline.vertices[8].y ||
            animated.vertices[8].z != baseline.vertices[8].z);
    }
}

void profiledRibbonGeometry()
{
    auto nodes = std::array<Node, 6>{node(1, 0), node(2, 1), node(3, 2),
        node(4, 2), node(5, 3), node(6, 4)};
    nodes[2].position[1] = 1;
    nodes[3].position[1] = -1;
    auto edges = std::array<Edge, 6>{edge(nodes.data(), 3, 4), edge(nodes.data(), 0, 1),
        edge(nodes.data(), 4, 5), edge(nodes.data(), 1, 2),
        edge(nodes.data(), 2, 4), edge(nodes.data(), 1, 3)};
    auto styles = std::array<RibbonStyle, 6>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
        styles[i].width = 2 + i * 2;
        styles[i].color[0] = static_cast<double>(i) / 8;
        styles[i].color[3] = 1 - static_cast<double>(i) / 8;
    }
    auto keys = std::array<RibbonProfileKey, 2>{};
    keys[0].value = 1;
    keys[1].distance = 1; keys[1].value = 2;
    auto f = RibbonFixture{};
    auto work = f.work();
    work.pointCapacity = 3; // longest input path, not sum of path points
    auto profileWork = RibbonProfileWork{{keys.data(), keys.size()}, {2, 1, 0}, f.prepared.data(), 5};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (auto mode : {RibbonMode::Single, RibbonMode::Cross})
    {
        for (auto uvMode = 0u; uvMode < 2; ++uvMode)
        {
            options.uvMode = uvMode;
            options.repeatLength = 2;
            LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, work, f.output(),
                f.counts, f.diagnostic, f.pathDiagnostic, mode, profileWork, f.profileDiagnostic) == Result::Ok);
            auto multiplier = mode == RibbonMode::Cross ? 2u : 1u;
            LIBERAFX_CHECK(f.counts.paths == 4 && f.counts.vertices == 32 * multiplier &&
                f.counts.indices == 72 * multiplier && f.profileDiagnostic == RibbonProfileDiagnostic::None);
            auto pointCounts = std::array<std::uint32_t, 4>{3, 5, 5, 3};
            auto lengths = std::array<double, 4>{1, 2 * std::sqrt(2.0), 2 * std::sqrt(2.0), 1};
            auto vertexOffset = 0u;
            auto indexOffset = 0u;
            for (auto p = 0u; p < 4; ++p)
            {
                const auto& range = f.ranges[p];
                auto verticesPerStrip = pointCounts[p] * 2;
                auto indicesPerStrip = (pointCounts[p] - 1) * 6;
                LIBERAFX_CHECK(range.vertexOffset == vertexOffset && range.vertexCount == verticesPerStrip * multiplier);
                LIBERAFX_CHECK(range.indexOffset == indexOffset && range.indexCount == indicesPerStrip * multiplier);
                LIBERAFX_CHECK(f.vertices[vertexOffset].u == 0);
                auto expectedU = uvMode == 0 ? 1.0 : lengths[p] / 2;
                LIBERAFX_CHECK(std::abs(f.vertices[vertexOffset + verticesPerStrip - 2].u - expectedU) < 1e-5);
                for (auto i = 0u; i < range.indexCount; ++i)
                    LIBERAFX_CHECK(f.indices[indexOffset + i] >= vertexOffset &&
                        f.indices[indexOffset + i] < vertexOffset + range.vertexCount);
                if (mode == RibbonMode::Cross)
                {
                    for (auto i = 0u; i < verticesPerStrip; ++i)
                    {
                        const auto& a = f.vertices[vertexOffset + i];
                        const auto& b = f.vertices[vertexOffset + verticesPerStrip + i];
                        LIBERAFX_CHECK(a.u == b.u && a.v == b.v && a.r == b.r && a.g == b.g &&
                            a.b == b.b && a.a == b.a);
                    }
                    for (auto i = 0u; i < pointCounts[p]; ++i)
                    {
                        const auto& a = f.vertices[vertexOffset + i * 2];
                        const auto& b = f.vertices[vertexOffset + i * 2 + 1];
                        const auto& c = f.vertices[vertexOffset + verticesPerStrip + i * 2];
                        const auto& d = f.vertices[vertexOffset + verticesPerStrip + i * 2 + 1];
                        auto x = static_cast<double>(b.x) - a.x;
                        auto y = static_cast<double>(b.y) - a.y;
                        auto z = static_cast<double>(b.z) - a.z;
                        auto cx = static_cast<double>(d.x) - c.x;
                        auto cy = static_cast<double>(d.y) - c.y;
                        auto cz = static_cast<double>(d.z) - c.z;
                        LIBERAFX_CHECK(std::abs(x*x + y*y + z*z - cx*cx - cy*cy - cz*cz) < 1e-3);
                        LIBERAFX_CHECK(std::abs(x*cx + y*cy + z*cz) < 1e-3);
                    }
                    for (auto i = 0u; i < indicesPerStrip; ++i)
                        LIBERAFX_CHECK(f.indices[indexOffset + indicesPerStrip + i] ==
                            f.indices[indexOffset + i] + verticesPerStrip);
                }
                vertexOffset += range.vertexCount;
                indexOffset += range.indexCount;
            }
            // First path: midpoint base width 3 * profile 1.5 = 4.5.
            const auto& left = f.vertices[2];
            const auto& right = f.vertices[3];
            auto dx = static_cast<double>(right.x) - left.x;
            auto dy = static_cast<double>(right.y) - left.y;
            auto dz = static_cast<double>(right.z) - left.z;
            LIBERAFX_CHECK(std::abs(std::sqrt(dx*dx + dy*dy + dz*dz) - 4.5) < 1e-5);
            LIBERAFX_CHECK(left.x == .5f && right.x == .5f && left.r == .0625f && left.a == .9375f);
            // Junction is at t=1 on the incoming strip, but t=0 on each outgoing strip.
            LIBERAFX_CHECK(std::abs(f.vertices[5].z - f.vertices[4].z) == 8);
            auto branch = f.ranges[1].vertexOffset;
            auto bx = static_cast<double>(f.vertices[branch + 1].x) - f.vertices[branch].x;
            auto by = static_cast<double>(f.vertices[branch + 1].y) - f.vertices[branch].y;
            auto bz = static_cast<double>(f.vertices[branch + 1].z) - f.vertices[branch].z;
            LIBERAFX_CHECK(std::abs(std::sqrt(bx*bx + by*by + bz*bz) - 4) < 1e-5);
            // At merge, outgoing path resets profile and UV.
            auto merge = f.ranges[3].vertexOffset;
            LIBERAFX_CHECK(f.vertices[merge].u == 0 &&
                std::abs(f.vertices[merge + 1].z - f.vertices[merge].z) == 10);
        }
    }
}

void profiledRibbonFailures()
{
    auto nodes = std::array<Node, 4>{node(1, 0), node(2, 1), node(3, 2), node(4, 3)};
    auto edges = std::array<Edge, 2>{edge(nodes.data(), 0, 1), edge(nodes.data(), 2, 3)};
    auto styles = std::array<RibbonStyle, 4>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i) styles[i].ref = nodes[i].ref;
    auto keys = std::array<RibbonProfileKey, 2>{};
    keys[1].distance = 1; keys[1].value = 2;
    auto f = RibbonFixture{};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto work = f.work();
    auto output = f.output();
    auto profileWork = RibbonProfileWork{{keys.data(), keys.size()}, {2, 1, 0}, f.prepared.data(), 3};
    LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, work, output,
        f.counts, f.diagnostic, f.pathDiagnostic, RibbonMode::Cross, profileWork,
        f.profileDiagnostic) == Result::Ok);
    auto saved = f;
    auto expect = [&](Result expected) {
        LIBERAFX_CHECK(f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
        LIBERAFX_CHECK(std::memcmp(f.ranges.data(), saved.ranges.data(), sizeof(f.ranges)) == 0);
        LIBERAFX_CHECK(std::memcmp(f.vertices.data(), saved.vertices.data(), sizeof(f.vertices)) == 0);
        LIBERAFX_CHECK(std::memcmp(f.indices.data(), saved.indices.data(), sizeof(f.indices)) == 0);
        (void)expected;
    };
    auto call = [&](RibbonWork w, RibbonOutput out, RibbonProfileWork pw, RibbonMode mode = RibbonMode::Cross) {
        f.counts = {99, 99, 99};
        return buildRibbon(view, 7, styles.data(), styles.size(), options, w, out, f.counts,
            f.diagnostic, f.pathDiagnostic, mode, pw, f.profileDiagnostic);
    };
    auto smallWork = work; smallWork.pointCapacity = 1;
    LIBERAFX_CHECK(call(smallWork, output, profileWork) == Result::InsufficientWork); expect(Result::InsufficientWork);
    auto smallProfile = profileWork; smallProfile.preparedPointCapacity = 2;
    LIBERAFX_CHECK(call(work, output, smallProfile) == Result::InsufficientWork &&
        f.diagnostic == RibbonDiagnostic::Profile); expect(Result::InsufficientWork);
    LIBERAFX_CHECK(call(work, output, smallProfile, RibbonMode::Single) == Result::InsufficientWork &&
        f.diagnostic == RibbonDiagnostic::Profile); expect(Result::InsufficientWork);
    auto missingScratch = profileWork; missingScratch.preparedPoints = nullptr;
    LIBERAFX_CHECK(call(work, output, missingScratch) == Result::InvalidArgument); expect(Result::InvalidArgument);
    auto smallOutput = output; smallOutput.pathCapacity = 1;
    LIBERAFX_CHECK(call(work, smallOutput, profileWork) == Result::InsufficientWork); expect(Result::InsufficientWork);
    smallOutput = output; smallOutput.vertexCapacity = 23;
    LIBERAFX_CHECK(call(work, smallOutput, profileWork) == Result::InsufficientWork); expect(Result::InsufficientWork);
    smallOutput = output; smallOutput.indexCapacity = 47;
    LIBERAFX_CHECK(call(work, smallOutput, profileWork) == Result::InsufficientWork); expect(Result::InsufficientWork);
    smallOutput = output; smallOutput.vertexCapacity = 11;
    LIBERAFX_CHECK(call(work, smallOutput, profileWork, RibbonMode::Single) == Result::InsufficientWork);
    expect(Result::InsufficientWork);
    smallOutput = output; smallOutput.indexCapacity = 23;
    LIBERAFX_CHECK(call(work, smallOutput, profileWork, RibbonMode::Single) == Result::InsufficientWork);
    expect(Result::InsufficientWork);
    auto alias = profileWork; alias.preparedPoints = work.points;
    LIBERAFX_CHECK(call(work, output, alias) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Profile); expect(Result::InvalidArgument);
    keys[0].value = -1;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Profile && f.profileDiagnostic == RibbonProfileDiagnostic::Curve);
    expect(Result::InvalidArgument);
    keys[0].value = 1;
    auto excessive = profileWork; excessive.sampling.minimumSegmentsPerEdge = 4096;
    LIBERAFX_CHECK(call(work, output, excessive) == Result::InvalidArgument &&
        f.profileDiagnostic == RibbonProfileDiagnostic::TooManyPoints); expect(Result::InvalidArgument);
    auto invalidSampling = profileWork;
    invalidSampling.sampling.effectTime = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(call(work, output, invalidSampling, RibbonMode::Single) == Result::NonFinite &&
        f.diagnostic == RibbonDiagnostic::Profile); expect(Result::NonFinite);
    styles[0].ref.generation++;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidHandle &&
        f.diagnostic == RibbonDiagnostic::StyleIdentity); expect(Result::InvalidHandle);
    styles[0].ref = nodes[0].ref;
    // Error in the later path must not alter any earlier path's output.
    styles[3].width = FLT_MAX;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::ArithmeticOverflow &&
        f.diagnostic == RibbonDiagnostic::Profile && f.profileDiagnostic == RibbonProfileDiagnostic::Sample);
    expect(Result::ArithmeticOverflow);
    LIBERAFX_CHECK(call(work, output, profileWork, RibbonMode::Single) == Result::ArithmeticOverflow &&
        f.diagnostic == RibbonDiagnostic::Profile && f.profileDiagnostic == RibbonProfileDiagnostic::Sample);
    expect(Result::ArithmeticOverflow);
    styles[3].width = 1;
    // The rotated plane can overflow even when prepared widths and plane 1 fit.
    keys[1].value = 1;
    nodes[2].position[0] = FLT_MAX; nodes[3].position[0] = FLT_MAX;
    nodes[3].position[1] = 1;
    styles[2].width = styles[3].width = FLT_MAX;
    options.upX = 1; options.upY = 0;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::ArithmeticOverflow &&
        f.diagnostic == RibbonDiagnostic::Ribbon); expect(Result::ArithmeticOverflow);
    keys[1].value = 2;
    nodes[2].position[0] = 2; nodes[3].position[0] = 3; nodes[3].position[1] = 0;
    styles[2].width = styles[3].width = 1;
    options.upX = 0; options.upY = 1;
    nodes[3].position[0] = nodes[2].position[0];
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidArgument &&
        f.profileDiagnostic == RibbonProfileDiagnostic::CollapsedPosition); expect(Result::InvalidArgument);
    LIBERAFX_CHECK(call(work, output, profileWork, RibbonMode::Single) == Result::InvalidArgument &&
        f.profileDiagnostic == RibbonProfileDiagnostic::CollapsedPosition); expect(Result::InvalidArgument);
    nodes[3].position[0] = 3;
    nodes[2].position[0] = 16777216;
    nodes[3].position[0] = 16777218;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidArgument &&
        f.profileDiagnostic == RibbonProfileDiagnostic::CollapsedPosition); expect(Result::InvalidArgument);
    nodes[2].position[0] = 2;
    nodes[3].position[0] = 3;
    options.uvMode = 1; options.repeatLength = 0;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Ribbon); expect(Result::InvalidArgument);
    options.uvMode = 0; options.repeatLength = 1;
    edges[0].directed = false;
    LIBERAFX_CHECK(call(work, output, profileWork) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Topology && f.pathDiagnostic == PathDiagnostic::UndirectedEdge);
    expect(Result::InvalidArgument);
    edges[0].directed = true;
    LIBERAFX_CHECK(call(work, output, profileWork, static_cast<RibbonMode>(255)) == Result::InvalidArgument);
    expect(Result::InvalidArgument);

    // Invalid profiles are rejected even when there are no selected paths.
    keys[0].value = -1;
    LIBERAFX_CHECK(buildRibbon({}, 7, nullptr, 0, options, {}, {}, f.counts, f.diagnostic,
        f.pathDiagnostic, RibbonMode::Single, profileWork, f.profileDiagnostic) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::Profile && f.profileDiagnostic == RibbonProfileDiagnostic::Curve);
    keys[0].value = 1;
    LIBERAFX_CHECK(buildRibbon({}, 7, nullptr, 0, options, {}, {}, f.counts, f.diagnostic,
        f.pathDiagnostic, RibbonMode::Single, profileWork, f.profileDiagnostic) == Result::Ok &&
        f.counts.paths == 0);
}

void profiledRibbonIdentityAndZero()
{
    auto nodes = std::array<Node, 3>{node(1, 0), node(2, 1), node(3, 3)};
    auto edges = std::array<Edge, 2>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2)};
    auto styles = std::array<RibbonStyle, 3>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
        styles[i].width = static_cast<double>(i + 1);
        styles[i].color[2] = static_cast<double>(i) / 4;
    }
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{1, 1, 0, 1, 0, 0, 2, 4, 2};
    auto legacy = RibbonFixture{};
    auto f = RibbonFixture{};
    auto key = RibbonProfileKey{};
    auto profileWork = RibbonProfileWork{{&key, 1}, {1, 1, 0}, f.prepared.data(), f.prepared.size()};
    for (auto mode : {RibbonMode::Single, RibbonMode::Cross})
    {
        LIBERAFX_CHECK(legacy.run(view, styles.data(), styles.size(), options, mode) == Result::Ok);
        LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, mode, profileWork) == Result::Ok);
        LIBERAFX_CHECK(f.counts.paths == legacy.counts.paths && f.counts.vertices == legacy.counts.vertices &&
            f.counts.indices == legacy.counts.indices);
        for (auto i = std::size_t{}; i < f.counts.vertices; ++i)
        {
            const auto& a = legacy.vertices[i];
            const auto& b = f.vertices[i];
            LIBERAFX_CHECK(a.x == b.x && a.y == b.y && a.z == b.z &&
                a.u == b.u && a.v == b.v && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a);
        }
        for (auto i = std::size_t{}; i < f.counts.indices; ++i)
            LIBERAFX_CHECK(f.indices[i] == legacy.indices[i]);
    }
    key.value = 0;
    profileWork.sampling.minimumSegmentsPerEdge = 2;
    LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, RibbonMode::Cross, profileWork) == Result::Ok);
    LIBERAFX_CHECK(f.counts.vertices == 20 && f.counts.indices == 48);
    for (auto i = 0u; i < 5; ++i)
    {
        const auto& a = f.vertices[i * 2];
        const auto& b = f.vertices[i * 2 + 1];
        const auto& c = f.vertices[10 + i * 2];
        const auto& d = f.vertices[11 + i * 2];
        LIBERAFX_CHECK(a.x == b.x && a.y == b.y && a.z == b.z &&
            a.x == c.x && a.y == c.y && a.z == c.z &&
            c.x == d.x && c.y == d.y && c.z == d.z);
    }
}

void profiledRibbonNonuniformDistance()
{
    auto nodes = std::array<Node, 3>{node(1, 0), node(2, 1), node(3, 4)};
    auto edges = std::array<Edge, 2>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2)};
    auto styles = std::array<RibbonStyle, 3>{};
    auto widths = std::array<double, 3>{2, 4, 8};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
        styles[i].width = widths[i];
        styles[i].color[0] = static_cast<double>(i) / 2;
    }
    auto keys = std::array<RibbonProfileKey, 2>{};
    keys[1].distance = 1; keys[1].value = 2;
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 2};
    auto f = RibbonFixture{};
    auto profileWork = RibbonProfileWork{{keys.data(), keys.size()}, {1, .25, 0}, f.prepared.data(), 5};
    auto expectedWidth = std::array<double, 5>{2, 5, 8, 35.0 / 3.0, 16};
    auto expectedColor = std::array<double, 5>{0, .5, 2.0 / 3, 5.0 / 6, 1};
    for (auto mode : {RibbonMode::Single, RibbonMode::Cross})
    {
        // #89: 3-Slice with head / tail 1 of 4 (Length 1, Ratio 0.25), head U 0.5 and tail U 0.25.
        options.headLength = 1; options.tailLength = 1;
        options.headRatio = 0.25f; options.tailRatio = 0.25f;
        options.headU = 0.5f; options.tailU = 0.25f;
        const auto sliced = std::array<double, 5>{0, 0.5, 0.625, 0.75, 1};
        for (auto uvMode = 0u; uvMode < 4; ++uvMode)
        {
            options.uvMode = uvMode;
            LIBERAFX_CHECK(f.run(view, styles.data(), styles.size(), options, mode, profileWork) == Result::Ok);
            auto planes = mode == RibbonMode::Cross ? 2u : 1u;
            LIBERAFX_CHECK(f.counts.paths == 1 && f.counts.vertices == 10 * planes &&
                f.counts.indices == 24 * planes);
            for (auto i = 0u; i < 5; ++i)
            {
                const auto& left = f.vertices[i * 2];
                const auto& right = f.vertices[i * 2 + 1];
                LIBERAFX_CHECK(left.x == static_cast<float>(i) && right.x == left.x);
                LIBERAFX_CHECK(std::abs((right.z - left.z) - expectedWidth[i]) < 1e-5);
                LIBERAFX_CHECK(std::abs(left.r - expectedColor[i]) < 1e-5);
                auto expectedU = uvMode == 0 ? i / 4.0 : uvMode == 1 ? i / 2.0 : sliced[i];
                LIBERAFX_CHECK(std::abs(left.u - expectedU) < 1e-6);
                if (mode == RibbonMode::Cross)
                {
                    const auto& crossLeft = f.vertices[10 + i * 2];
                    const auto& crossRight = f.vertices[11 + i * 2];
                    LIBERAFX_CHECK(std::abs(std::abs(crossRight.y - crossLeft.y) - expectedWidth[i]) < 1e-5);
                    LIBERAFX_CHECK(crossLeft.u == left.u && crossLeft.r == left.r);
                }
            }
        }
    }
}

void profiledRibbonPointLimit()
{
    auto nodes = std::array<Node, 2>{node(1, 0), node(2, 8190)};
    auto edges = std::array<Edge, 1>{edge(nodes.data(), 0, 1)};
    auto styles = std::array<RibbonStyle, 2>{};
    styles[0].ref = nodes[0].ref; styles[1].ref = nodes[1].ref;
    auto f = RibbonFixture{};
    auto key = RibbonProfileKey{};
    auto prepared = std::vector<LiberaRibbonPoint>(4096);
    auto vertices = std::vector<LiberaSpriteVertex>(4096 * 4);
    auto indices = std::vector<std::uint32_t>(4095 * 12);
    auto range = RibbonPath{};
    auto output = RibbonOutput{&range, 1, vertices.data(), vertices.size(), indices.data(), indices.size()};
    auto profileWork = RibbonProfileWork{{&key, 1}, {4095, 1, 0}, prepared.data(), prepared.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto required = std::size_t{};
    for (auto mode : {RibbonMode::Single, RibbonMode::Cross})
    {
        required = 99;
        LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, f.work(), output,
            f.counts, f.diagnostic, f.pathDiagnostic, mode, profileWork,
            f.profileDiagnostic, required) == Result::Ok && required == 0);
        auto planes = mode == RibbonMode::Cross ? 2u : 1u;
        LIBERAFX_CHECK(f.counts.paths == 1 && f.counts.vertices == 4096 * 2 * planes &&
            f.counts.indices == 4095 * 6 * planes);
        LIBERAFX_CHECK(range.vertexCount == f.counts.vertices && range.indexCount == f.counts.indices);
        LIBERAFX_CHECK(vertices[0].x == 0 && vertices[8190].x == 8190);
        LIBERAFX_CHECK(indices[range.indexCount - 1] < range.vertexCount);
        auto savedRange = range;
        auto savedVertices = vertices;
        auto savedIndices = indices;
        auto excessive = profileWork;
        excessive.sampling.minimumSegmentsPerEdge = 4096; // 4097 prepared points
        required = 99;
        LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, f.work(), output,
            f.counts, f.diagnostic, f.pathDiagnostic, mode, excessive, f.profileDiagnostic,
            required) == Result::InvalidArgument && f.diagnostic == RibbonDiagnostic::Profile &&
            f.profileDiagnostic == RibbonProfileDiagnostic::TooManyPoints && required == 0);
        LIBERAFX_CHECK(f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
        LIBERAFX_CHECK(std::memcmp(&range, &savedRange, sizeof(range)) == 0);
        LIBERAFX_CHECK(std::memcmp(vertices.data(), savedVertices.data(), vertices.size() * sizeof(vertices[0])) == 0);
        LIBERAFX_CHECK(indices == savedIndices);

        auto limited = profileWork;
        limited.preparedPointCapacity = 4095;
        required = 99;
        LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, f.work(), output,
            f.counts, f.diagnostic, f.pathDiagnostic, mode, limited, f.profileDiagnostic,
            required) == Result::InsufficientWork && f.diagnostic == RibbonDiagnostic::Profile &&
            required == 4096 && f.counts.paths == 0);
        LIBERAFX_CHECK(std::memcmp(&range, &savedRange, sizeof(range)) == 0);
        LIBERAFX_CHECK(std::memcmp(vertices.data(), savedVertices.data(), vertices.size() * sizeof(vertices[0])) == 0);
        LIBERAFX_CHECK(indices == savedIndices);
    }
}

void profiledRibbonScratchSizing()
{
    auto nodes = std::array<Node, 5>{node(1, 0), node(2, 1), node(3, 2), node(4, 3), node(5, 4)};
    auto edges = std::array<Edge, 3>{edge(nodes.data(), 0, 1), edge(nodes.data(), 2, 3),
        edge(nodes.data(), 3, 4)};
    auto styles = std::array<RibbonStyle, 5>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i) styles[i].ref = nodes[i].ref;
    auto f = RibbonFixture{};
    auto key = RibbonProfileKey{};
    auto profileWork = RibbonProfileWork{{&key, 1}, {2, 1, 0}, nullptr, 0};
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto required = std::size_t{};
    auto call = [&](RibbonWork work, RibbonOutput output) {
        required = 99;
        return buildRibbon(view, 7, styles.data(), styles.size(), options, work, output,
            f.counts, f.diagnostic, f.pathDiagnostic, RibbonMode::Single, profileWork,
            f.profileDiagnostic, required);
    };
    LIBERAFX_CHECK(call(f.work(), f.output()) == Result::InsufficientWork && required == 3 &&
        f.diagnostic == RibbonDiagnostic::Profile && f.counts.paths == 0);
    profileWork.preparedPoints = f.prepared.data();
    profileWork.preparedPointCapacity = 3;
    LIBERAFX_CHECK(call(f.work(), f.output()) == Result::InsufficientWork && required == 5 &&
        f.diagnostic == RibbonDiagnostic::Profile);
    profileWork.preparedPointCapacity = 5;
    LIBERAFX_CHECK(call(f.work(), f.output()) == Result::Ok && required == 0 &&
        f.counts.paths == 2 && f.counts.vertices == 16 && f.counts.indices == 36);
    auto output = f.output(); output.vertexCapacity = 15;
    LIBERAFX_CHECK(call(f.work(), output) == Result::InsufficientWork && required == 0);
    auto work = f.work(); work.pointCapacity = 1;
    LIBERAFX_CHECK(call(work, f.output()) == Result::InsufficientWork && required == 0);
    key.value = -1;
    LIBERAFX_CHECK(call(f.work(), f.output()) == Result::InvalidArgument && required == 0);
    key.value = 1;
    required = 99;
    LIBERAFX_CHECK(buildRibbon({}, 7, nullptr, 0, options, {}, {}, f.counts, f.diagnostic,
        f.pathDiagnostic, RibbonMode::Single, profileWork, f.profileDiagnostic, required) ==
        Result::Ok && required == 0);
}

void ribbonCountOverflow()
{
    auto max = static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)());
    auto counts = RibbonCounts{1, max - 4, max - 6};
    LIBERAFX_CHECK(ribbon_detail::accumulateCounts(counts, 2, 3, RibbonMode::Cross));
    LIBERAFX_CHECK(counts.vertices == max && counts.indices == max);
    LIBERAFX_CHECK(!ribbon_detail::accumulateCounts(counts, 2, 3, RibbonMode::Single));
    LIBERAFX_CHECK(counts.vertices == max && counts.indices == max);
    counts = {1, 0, max - 5};
    LIBERAFX_CHECK(!ribbon_detail::accumulateCounts(counts, 2, 6, RibbonMode::Single));
    LIBERAFX_CHECK(counts.vertices == 0 && counts.indices == max - 5);
    counts = {};
    LIBERAFX_CHECK(!ribbon_detail::accumulateCounts(counts, (std::numeric_limits<std::uint32_t>::max)(),
        0, RibbonMode::Cross));
}

void ribbonSurvivorsDoNotReconnect()
{
    auto nodes = std::array<Node, 5>{node(1, 0), node(2, 1), node(3, 2),
        node(4, 3), node(5, 4)};
    auto domain = nodes[0].ref;
    domain.particle = 0;
    auto initial = SequentialState{};
    LIBERAFX_CHECK(resetSequential(domain, 7, initial) == Result::Ok);
    auto births = std::array<SequentialEvent, 5>{};
    for (auto i = std::size_t{}; i < births.size(); ++i)
    {
        births[i] = {SequentialEventKind::Spawn, nodes[i]};
    }
    auto firstNodes = std::array<Node, 8>{};
    auto firstEdges = std::array<Edge, 8>{};
    auto firstTails = std::array<SequentialTail, 8>{};
    auto first = SequentialState{};
    LIBERAFX_CHECK(updateSequential(initial, births.data(), births.size(), nodes.data(), nodes.size(),
        {firstNodes.data(), firstNodes.size(), firstEdges.data(), firstEdges.size(),
            firstTails.data(), firstTails.size()}, first) == Result::Ok);
    LIBERAFX_CHECK(first.view.edgeCount == 4);

    // Death removes both incident edges; the later spawn extends only the
    // still-live tail, never the gap. This is a real state transition.
    auto newNode = node(6, 5);
    auto events = std::array<SequentialEvent, 2>{
        SequentialEvent{SequentialEventKind::Death, nodes[2]},
        SequentialEvent{SequentialEventKind::Spawn, newNode}};
    auto live = std::array<Node, 5>{nodes[0], nodes[1], nodes[3], nodes[4], newNode};
    auto secondNodes = std::array<Node, 8>{};
    auto secondEdges = std::array<Edge, 8>{};
    auto secondTails = std::array<SequentialTail, 8>{};
    auto second = SequentialState{};
    LIBERAFX_CHECK(updateSequential(first, events.data(), events.size(), live.data(), live.size(),
        {secondNodes.data(), secondNodes.size(), secondEdges.data(), secondEdges.size(),
            secondTails.data(), secondTails.size()}, second) == Result::Ok);
    LIBERAFX_CHECK(second.view.edgeCount == 3 && first.view.edgeCount == 4);
    auto styles = std::array<RibbonStyle, 5>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = live[i].ref;
    }
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto fixture = RibbonFixture{};
    LIBERAFX_CHECK(fixture.run(second.view, styles.data(), styles.size(), options) == Result::Ok);
    LIBERAFX_CHECK(fixture.counts.paths == 2 && fixture.counts.vertices == 10 &&
        fixture.counts.indices == 18);
    LIBERAFX_CHECK(fixture.vertices[0].x == 0 && fixture.vertices[2].x == 1);
    LIBERAFX_CHECK(fixture.vertices[4].x == 3 && fixture.vertices[6].x == 4);
    LIBERAFX_CHECK(fixture.vertices[8].x == 5);
    for (auto i = std::size_t{}; i < fixture.counts.paths; ++i)
    {
        const auto& range = fixture.ranges[i];
        for (auto j = std::size_t{}; j < range.indexCount; ++j)
        {
            auto index = fixture.indices[range.indexOffset + j];
            LIBERAFX_CHECK(index >= range.vertexOffset && index < range.vertexOffset + range.vertexCount);
        }
    }
}

void ribbonBoundaryCases()
{
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto counts = RibbonCounts{99, 99, 99};
    auto diagnostic = RibbonDiagnostic::Ribbon;
    auto pathDiagnostic = PathDiagnostic::Cycle;
    LIBERAFX_CHECK(buildRibbon({}, 7, nullptr, 0, options, {}, {}, counts, diagnostic,
        pathDiagnostic) == Result::Ok);
    LIBERAFX_CHECK(counts.paths == 0 && counts.vertices == 0 && counts.indices == 0 &&
        diagnostic == RibbonDiagnostic::None && pathDiagnostic == PathDiagnostic::None);

    auto nodes = std::array<Node, 5>{node(1, 0), node(2, 1), node(3, 2),
        node(4, 3), node(5, 4)};
    auto edges = std::array<Edge, 3>{edge(nodes.data(), 3, 4),
        edge(nodes.data(), 1, 2), edge(nodes.data(), 0, 1)};
    auto styles = std::array<RibbonStyle, 5>{};
    for (auto i = std::size_t{}; i < styles.size(); ++i)
    {
        styles[i].ref = nodes[i].ref;
    }
    auto view = View{nodes.data(), nodes.size(), edges.data(), edges.size()};
    auto f = RibbonFixture{};
    auto work = f.work();
    work.pointCapacity = 3;
    auto output = f.output();
    output.pathCapacity = 2;
    output.vertexCapacity = 10;
    output.indexCapacity = 18;
    LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, work, output,
        f.counts, f.diagnostic, f.pathDiagnostic) == Result::Ok);
    LIBERAFX_CHECK(f.counts.paths == 2 && f.counts.vertices == 10 && f.counts.indices == 18);
    LIBERAFX_CHECK(f.ranges[0].vertexOffset == 0 && f.ranges[0].vertexCount == 6 &&
        f.ranges[0].indexOffset == 0 && f.ranges[0].indexCount == 12);
    LIBERAFX_CHECK(f.ranges[1].vertexOffset == 6 && f.ranges[1].vertexCount == 4 &&
        f.ranges[1].indexOffset == 12 && f.ranges[1].indexCount == 6);
    auto expected = std::array<std::uint32_t, 18>{
        0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5, 6, 7, 8, 8, 7, 9};
    for (auto i = std::size_t{}; i < expected.size(); ++i)
    {
        LIBERAFX_CHECK(f.indices[i] == expected[i]);
    }
    auto expectInsufficient = [&](RibbonWork limitedWork, RibbonOutput limitedOutput) {
        f.counts = {99, 99, 99};
        LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, limitedWork,
            limitedOutput, f.counts, f.diagnostic, f.pathDiagnostic) == Result::InsufficientWork);
        LIBERAFX_CHECK(f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
    };
    auto limitedWork = work;
    limitedWork.pointCapacity = 2;
    expectInsufficient(limitedWork, output);
    auto limitedOutput = output;
    limitedOutput.pathCapacity = 1;
    expectInsufficient(work, limitedOutput);
    limitedOutput = output;
    limitedOutput.vertexCapacity = 9;
    expectInsufficient(work, limitedOutput);
    limitedOutput = output;
    limitedOutput.indexCapacity = 17;
    expectInsufficient(work, limitedOutput);

    nodes[0].position[0] = 16777216.0;
    nodes[1].position[0] = 16777217.0;
    LIBERAFX_CHECK(nodes[0].position[0] != nodes[1].position[0] &&
        static_cast<float>(nodes[0].position[0]) == static_cast<float>(nodes[1].position[0]));
    f.counts = {99, 99, 99};
    LIBERAFX_CHECK(buildRibbon(view, 7, styles.data(), styles.size(), options, work, output,
        f.counts, f.diagnostic, f.pathDiagnostic) == Result::InvalidArgument &&
        f.diagnostic == RibbonDiagnostic::CollapsedPosition);
    LIBERAFX_CHECK(f.counts.paths == 0 && f.counts.vertices == 0 && f.counts.indices == 0);
}

void ribbonBoundary()
{
    // No implicit collapse in topology: consumer explicitly chooses the
    // existing plane's collapse and per-path UV behavior.
    auto nodes = std::array<Node, 3>{node(1, 0), node(2, 0), node(3, 2)};
    auto edges = std::array<Edge, 2>{edge(nodes.data(), 0, 1), edge(nodes.data(), 1, 2)};
    auto f = Fixture{};
    LIBERAFX_CHECK(f.run({nodes.data(), nodes.size(), edges.data(), edges.size()}) == Result::Ok);
    LIBERAFX_CHECK(f.pathCount == 1 && f.paths[0].count == 3);
    auto points = std::array<LiberaRibbonPoint, 3>{};
    for (auto i = std::size_t{}; i < points.size(); ++i)
    {
        points[i] = {static_cast<float>(nodes[f.indices[i]].position[0]), 0, 0, 1, 1, 1, 1, 1};
    }
    auto options = LiberaRibbonOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto vertices = std::array<LiberaSpriteVertex, 4>{};
    auto triangles = std::array<std::uint32_t, 6>{};
    auto counts = LiberaRibbonCounts{};
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 3, &options, vertices.data(), 4,
        triangles.data(), 6, &counts) == LIBERA_OK);
    LIBERAFX_CHECK(counts.vertices == 4 && counts.indices == 6 && vertices[0].u == 0 && vertices[2].u == 1);
    options.uvMode = 1;
    options.repeatLength = 4;
    LIBERAFX_CHECK(libera_ribbon_generate(points.data(), 3, &options, vertices.data(), 4,
        triangles.data(), 6, &counts) == LIBERA_OK && vertices[2].u == 0.5f);
    auto tooMany = std::vector<LiberaRibbonPoint>(LIBERA_RIBBON_MAX_POINTS + 1);
    LIBERAFX_CHECK(libera_ribbon_generate(tooMany.data(), static_cast<std::uint32_t>(tooMany.size()),
        &options, nullptr, 0, nullptr, 0, &counts) == LIBERA_INVALID_ARGUMENT);

    auto longNodes = std::vector<Node>(tooMany.size());
    auto longEdges = std::vector<Edge>(tooMany.size() - 1);
    auto work = std::vector<PathNodeWork>(tooMany.size());
    auto queue = std::vector<std::size_t>(tooMany.size());
    auto edgeWork = std::vector<std::size_t>(longEdges.size());
    auto output = std::vector<std::size_t>(tooMany.size());
    for (auto i = std::size_t{}; i < longNodes.size(); ++i)
    {
        longNodes[i] = node(i + 1, static_cast<double>(i));
    }
    for (auto i = std::size_t{}; i < longEdges.size(); ++i)
    {
        longEdges[i] = edge(longNodes.data(), i, i + 1);
    }
    auto path = Path{};
    auto pathCount = std::size_t{};
    auto indexCount = std::size_t{};
    auto diagnostic = PathDiagnostic{};
    LIBERAFX_CHECK(buildPaths({longNodes.data(), longNodes.size(), longEdges.data(), longEdges.size()}, 7,
        work.data(), work.size(), edgeWork.data(), edgeWork.size(), queue.data(), queue.size(),
        &path, 1, output.data(), output.size(), pathCount, indexCount, diagnostic) == Result::Ok);
    LIBERAFX_CHECK(pathCount == 1 && path.count == tooMany.size() && indexCount == tooMany.size());
    auto styles = std::vector<RibbonStyle>(longNodes.size());
    for (auto i = std::size_t{}; i < longNodes.size(); ++i)
    {
        styles[i].ref = longNodes[i].ref;
    }
    auto pointsWork = std::vector<LiberaRibbonPoint>(LIBERA_RIBBON_MAX_POINTS);
    auto ribbonPaths = std::vector<Path>(longEdges.size());
    auto ribbonIndices = std::vector<std::size_t>(longEdges.size() * 2);
    auto ribbonWork = RibbonWork{work.data(), work.size(), edgeWork.data(), edgeWork.size(),
        queue.data(), queue.size(), ribbonPaths.data(), ribbonPaths.size(), ribbonIndices.data(),
        ribbonIndices.size(), pointsWork.data(), pointsWork.size()};
    auto ribbonCounts = RibbonCounts{};
    auto ribbonDiagnostic = RibbonDiagnostic{};
    LIBERAFX_CHECK(buildRibbon({longNodes.data(), longNodes.size(), longEdges.data(), longEdges.size()}, 7,
        styles.data(), styles.size(), options, ribbonWork, {}, ribbonCounts, ribbonDiagnostic,
        diagnostic) == Result::InvalidArgument && ribbonDiagnostic == RibbonDiagnostic::TooManyPoints);
    LIBERAFX_CHECK(buildRibbon({longNodes.data(), longNodes.size(), longEdges.data(), longEdges.size()}, 7,
        styles.data(), styles.size(), options, ribbonWork, {}, ribbonCounts, ribbonDiagnostic,
        diagnostic, RibbonMode::Cross) == Result::InvalidArgument &&
        ribbonDiagnostic == RibbonDiagnostic::TooManyPoints && ribbonCounts.vertices == 0);
}
}

int main()
{
    branchesAndBreaks();
    validationAndOrdering();
    ribbonGeometry();
    crossRibbonGeometry();
    crossRibbonFold();
    crossRibbonBoundaries();
    waveRibbonGeometry();
    profiledRibbonGeometry();
    profiledRibbonFailures();
    profiledRibbonIdentityAndZero();
    profiledRibbonNonuniformDistance();
    profiledRibbonPointLimit();
    profiledRibbonScratchSizing();
    ribbonCountOverflow();
    ribbonSurvivorsDoNotReconnect();
    ribbonBoundaryCases();
    ribbonBoundary();
}
