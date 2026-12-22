#include "liberafx/engine/Topology/LbTopologyPaths.h"
#include "liberafx/engine/Topology/LbTopologyRibbon.h"
#include "../Renderer/Ribbon/LbRibbonFrame.h"
#include "../Renderer/Ribbon/LbRibbonCountsInternal.h"
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <limits>

namespace liberafx::topology {

Result buildPaths(View view, std::uint32_t relation,
    PathNodeWork* nodeWork, std::size_t nodeWorkCapacity,
    std::size_t* edgeWork, std::size_t edgeWorkCapacity,
    std::size_t* queue, std::size_t queueCapacity,
    Path* paths, std::size_t pathCapacity,
    std::size_t* indices, std::size_t indexCapacity,
    std::size_t& pathCount, std::size_t& indexCount,
    PathDiagnostic& diagnostic) noexcept
{
    pathCount = 0;
    indexCount = 0;
    diagnostic = PathDiagnostic::None;
    auto result = validate(view);
    if (result != Result::Ok)
    {
        return result;
    }
    if (nodeWorkCapacity < view.nodeCount || queueCapacity < view.nodeCount ||
        edgeWorkCapacity < view.edgeCount)
    {
        return Result::InsufficientWork;
    }
    if ((view.nodeCount && (!nodeWork || !queue)) || (view.edgeCount && !edgeWork) ||
        (pathCapacity && !paths) || (indexCapacity && !indices))
    {
        return Result::InvalidArgument;
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        nodeWork[i] = {};
    }
    auto selected = std::size_t{};
    auto sorted = true;
    for (auto i = std::size_t{}; i < view.edgeCount; ++i)
    {
        const auto& edge = view.edges[i];
        if (edge.relation != relation)
        {
            continue;
        }
        if (!edge.directed)
        {
            diagnostic = PathDiagnostic::UndirectedEdge;
            return Result::InvalidArgument;
        }
        if (selected)
        {
            const auto& previous = view.edges[edgeWork[selected - 1]];
            if (previous.source > edge.source ||
                (previous.source == edge.source && previous.target > edge.target))
            {
                sorted = false;
            }
        }
        edgeWork[selected++] = i;
    }
    if (!sorted)
    {
        std::sort(edgeWork, edgeWork + selected, [view](auto a, auto b) {
            const auto& left = view.edges[a];
            const auto& right = view.edges[b];
            return left.source != right.source ? left.source < right.source : left.target < right.target;
        });
    }
    for (auto i = std::size_t{}; i < selected; ++i)
    {
        const auto& edge = view.edges[edgeWork[i]];
        if (i != 0)
        {
            const auto& previous = view.edges[edgeWork[i - 1]];
            if (previous.source == edge.source && previous.target == edge.target)
            {
                diagnostic = PathDiagnostic::DuplicateEdge;
                return Result::InvalidArgument;
            }
        }
        auto& source = nodeWork[edge.source];
        if (source.outgoing == 0)
        {
            source.firstEdge = i;
        }
        ++source.outgoing;
        ++nodeWork[edge.target].incoming;
    }
    auto tail = std::size_t{};
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        nodeWork[i].remaining = nodeWork[i].incoming;
        if (nodeWork[i].incoming == 0)
        {
            queue[tail++] = i;
        }
    }
    auto head = std::size_t{};
    while (head < tail)
    {
        const auto& node = nodeWork[queue[head++]];
        for (auto i = std::size_t{}; i < node.outgoing; ++i)
        {
            auto target = view.edges[edgeWork[node.firstEdge + i]].target;
            if (--nodeWork[target].remaining == 0)
            {
                queue[tail++] = target;
            }
        }
    }
    if (tail != view.nodeCount)
    {
        diagnostic = PathDiagnostic::Cycle;
        return Result::InvalidArgument;
    }
    auto requiredPaths = std::size_t{};
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        const auto& node = nodeWork[i];
        if (node.incoming != 1 || node.outgoing != 1)
        {
            requiredPaths += node.outgoing;
        }
    }
    if (requiredPaths > (std::numeric_limits<std::size_t>::max)() - selected)
    {
        return Result::ArithmeticOverflow;
    }
    auto requiredIndices = selected + requiredPaths;
    if (pathCapacity < requiredPaths || indexCapacity < requiredIndices)
    {
        return Result::InsufficientWork;
    }
    if ((requiredPaths && !paths) || (requiredIndices && !indices))
    {
        return Result::InvalidArgument;
    }
    auto writtenPaths = std::size_t{};
    auto writtenIndices = std::size_t{};
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        const auto& start = nodeWork[i];
        if (start.incoming == 1 && start.outgoing == 1)
        {
            continue;
        }
        for (auto edgeIndex = std::size_t{}; edgeIndex < start.outgoing; ++edgeIndex)
        {
            auto offset = writtenIndices;
            indices[writtenIndices++] = i;
            auto target = view.edges[edgeWork[start.firstEdge + edgeIndex]].target;
            while (true)
            {
                indices[writtenIndices++] = target;
                const auto& current = nodeWork[target];
                if (current.incoming != 1 || current.outgoing != 1)
                {
                    break;
                }
                target = view.edges[edgeWork[current.firstEdge]].target;
            }
            paths[writtenPaths++] = {offset, writtenIndices - offset};
        }
    }
    pathCount = writtenPaths;
    indexCount = writtenIndices;
    return Result::Ok;
}

auto ribbonPlaneResult(LiberaResult result) noexcept -> Result
{
    switch (result)
    {
    case LIBERA_OK: return Result::Ok;
    case LIBERA_INSUFFICIENT_WORK: return Result::InsufficientWork;
    case LIBERA_ARITHMETIC_OVERFLOW: return Result::ArithmeticOverflow;
    default: return Result::InvalidArgument;
    }
}

auto ribbonFloat(double value) noexcept -> Result
{
    if (!std::isfinite(value))
    {
        return Result::NonFinite;
    }
    return std::abs(value) <= FLT_MAX ? Result::Ok : Result::ArithmeticOverflow;
}

// A zero-width first strip has no recoverable side vector in its output.
// Compute both directions from the same frame used by Ribbon instead.
auto ribbonCrossPass(const LiberaRibbonPoint* points, std::uint32_t pointCount,
    const LiberaRibbonOptions& options, LiberaSpriteVertex* vertices) noexcept -> bool
{
    using namespace liberafx::ribbon;
    // As LbRibbonDraw's generatePass starts the first plane (#301).
    auto previousSide = pointCount == 0 ? Vec3{} : leadingSide(pointCount, referenceAt(points, 0, options, nullptr),
        [&](uint32_t k) { return tangentAt(points, k ? k - 1 : k, k, k + 1 < pointCount ? k + 1 : k); });
    auto previousPlaneSide = Vec3{};
    for (auto i = 0u; i < pointCount; ++i)
    {
        auto f = frame(points, i ? i - 1 : i, i, i + 1 < pointCount ? i + 1 : i, options, nullptr, &previousSide);
        previousSide = f.side;
        auto side = cross(f.tangent, f.side);
        // As generatePass: the second plane keeps its sign where a fold back reverses the tangent (#301).
        if (frameDot(side, previousPlaneSide) < 0) side = {-side.x, -side.y, -side.z};
        previousPlaneSide = side;
        auto p = position(points[i]);
        auto half = static_cast<double>(points[i].width) * 0.5;
        auto left = Vec3{p.x - side.x * half, p.y - side.y * half, p.z - side.z * half};
        auto right = Vec3{p.x + side.x * half, p.y + side.y * half, p.z + side.z * half};
        if (ribbonFloat(left.x) != Result::Ok || ribbonFloat(left.y) != Result::Ok ||
            ribbonFloat(left.z) != Result::Ok || ribbonFloat(right.x) != Result::Ok ||
            ribbonFloat(right.y) != Result::Ok || ribbonFloat(right.z) != Result::Ok)
        {
            return false;
        }
        if (vertices)
        {
            auto first = i * 2;
            auto second = pointCount * 2 + first;
            vertices[second] = vertices[first];
            vertices[second + 1] = vertices[first + 1];
            vertices[second].x = static_cast<float>(left.x);
            vertices[second].y = static_cast<float>(left.y);
            vertices[second].z = static_cast<float>(left.z);
            vertices[second + 1].x = static_cast<float>(right.x);
            vertices[second + 1].y = static_cast<float>(right.y);
            vertices[second + 1].z = static_cast<float>(right.z);
        }
    }
    return true;
}

auto buildRibbonImpl(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic,
    PathDiagnostic& pathDiagnostic, RibbonMode mode, const RibbonProfileWork* profileWork,
    RibbonProfileDiagnostic& profileDiagnostic, std::size_t* requiredPreparedPoints,
    const RibbonWidthWave* wave) noexcept -> Result
{
    counts = {};
    diagnostic = RibbonDiagnostic::None;
    pathDiagnostic = PathDiagnostic::None;
    profileDiagnostic = RibbonProfileDiagnostic::None;
    if (requiredPreparedPoints) *requiredPreparedPoints = 0;
    if (mode != RibbonMode::Single && mode != RibbonMode::Cross)
    {
        return Result::InvalidArgument;
    }
    auto pathCount = std::size_t{};
    auto pathIndexCount = std::size_t{};
    auto result = buildPaths(view, relation, work.nodes, work.nodeCapacity,
        work.edges, work.edgeCapacity, work.queue, work.queueCapacity,
        work.paths, work.pathCapacity, work.pathIndices, work.pathIndexCapacity,
        pathCount, pathIndexCount, pathDiagnostic);
    if (result != Result::Ok)
    {
        diagnostic = RibbonDiagnostic::Topology;
        return result;
    }
    if (styleCount != view.nodeCount || (styleCount && !styles) ||
        (work.pointCapacity && !work.points) || (output.pathCapacity && !output.paths) ||
        (output.vertexCapacity && !output.vertices) || (output.indexCapacity && !output.indices) ||
        (profileWork && profileWork->preparedPointCapacity && !profileWork->preparedPoints))
    {
        return Result::InvalidArgument;
    }
    auto planeCounts = LiberaRibbonCounts{};
    auto planeResult = libera_ribbon_generate(nullptr, 0, &options, nullptr, 0, nullptr, 0, &planeCounts);
    if (planeResult != LIBERA_OK)
    {
        diagnostic = RibbonDiagnostic::Ribbon;
        return ribbonPlaneResult(planeResult);
    }
    if (profileWork)
    {
        result = validateRibbonProfile(profileWork->profile, profileWork->sampling, profileDiagnostic);
        if (result != Result::Ok)
        {
            diagnostic = RibbonDiagnostic::Profile;
            return result;
        }
        if (wave && (result = validateRibbonWidthWave(*wave)) != Result::Ok)
        {
            diagnostic = RibbonDiagnostic::Profile;
            profileDiagnostic = RibbonProfileDiagnostic::Sample;
            return result;
        }
    }
    for (auto i = std::size_t{}; i < view.nodeCount; ++i)
    {
        if (compare(styles[i].ref, view.nodes[i].ref) != 0)
        {
            diagnostic = RibbonDiagnostic::StyleIdentity;
            return Result::InvalidHandle;
        }
        result = ribbonFloat(styles[i].width);
        if (result != Result::Ok)
        {
            return result;
        }
        if (styles[i].width < 0)
        {
            return Result::InvalidArgument;
        }
        for (auto lane = 0u; lane < 4; ++lane)
        {
            result = ribbonFloat(styles[i].color[lane]);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        for (auto lane = 0u; lane < 3; ++lane)
        {
            result = ribbonFloat(view.nodes[i].position[lane]);
            if (result != Result::Ok)
            {
                return result;
            }
        }
    }
    auto fillPoints = [&](const Path& path) {
        for (auto i = std::size_t{}; i < path.count; ++i)
        {
            auto nodeIndex = work.pathIndices[path.offset + i];
            const auto& node = view.nodes[nodeIndex];
            const auto& style = styles[nodeIndex];
            work.points[i] = {static_cast<float>(node.position[0]), static_cast<float>(node.position[1]),
                static_cast<float>(node.position[2]), static_cast<float>(style.width),
                static_cast<float>(style.color[0]), static_cast<float>(style.color[1]),
                static_cast<float>(style.color[2]), static_cast<float>(style.color[3])};
        }
    };
    auto preparePoints = [&](const Path& path, const LiberaRibbonPoint*& points,
        std::size_t& pointCount) -> Result {
        fillPoints(path);
        points = work.points;
        pointCount = path.count;
        if (profileWork)
        {
            auto preparedCount = std::size_t{};
            auto preparedResult = wave
                ? prepareRibbonProfile(work.points, path.count, profileWork->profile,
                    profileWork->sampling, *wave, profileWork->preparedPoints, profileWork->preparedPointCapacity,
                    preparedCount, profileDiagnostic)
                : prepareRibbonProfile(work.points, path.count, profileWork->profile,
                    profileWork->sampling, profileWork->preparedPoints, profileWork->preparedPointCapacity,
                    preparedCount, profileDiagnostic);
            if (preparedResult != Result::Ok)
            {
                diagnostic = RibbonDiagnostic::Profile;
                if (preparedResult == Result::InsufficientWork && requiredPreparedPoints)
                    *requiredPreparedPoints = preparedCount;
                return preparedResult;
            }
            points = profileWork->preparedPoints;
            pointCount = preparedCount;
            return Result::Ok;
        }
        for (auto i = std::size_t{1}; i < pointCount; ++i)
        {
            const auto& a = points[i - 1];
            const auto& b = points[i];
            auto x = static_cast<double>(a.x) - b.x;
            auto y = static_cast<double>(a.y) - b.y;
            auto z = static_cast<double>(a.z) - b.z;
            if (std::sqrt(x * x + y * y + z * z) <= 1e-6)
            {
                diagnostic = RibbonDiagnostic::CollapsedPosition;
                return Result::InvalidArgument;
            }
        }
        return Result::Ok;
    };
    auto needed = RibbonCounts{pathCount, 0, 0};
    for (auto p = std::size_t{}; p < pathCount; ++p)
    {
        const auto& path = work.paths[p];
        if (path.count > LIBERA_RIBBON_MAX_POINTS)
        {
            diagnostic = RibbonDiagnostic::TooManyPoints;
            return Result::InvalidArgument;
        }
        if (work.pointCapacity < path.count)
        {
            return Result::InsufficientWork;
        }
        const auto* points = static_cast<const LiberaRibbonPoint*>(nullptr);
        auto pointCount = std::size_t{};
        result = preparePoints(path, points, pointCount);
        if (result != Result::Ok) return result;
        planeResult = libera_ribbon_generate(points, static_cast<std::uint32_t>(pointCount),
            &options, nullptr, 0, nullptr, 0, &planeCounts);
        if (planeResult != LIBERA_INSUFFICIENT_WORK ||
            planeCounts.vertices != pointCount * 2 || planeCounts.indices != (pointCount - 1) * 6)
        {
            diagnostic = RibbonDiagnostic::Ribbon;
            return planeResult == LIBERA_INSUFFICIENT_WORK || planeResult == LIBERA_OK
                ? Result::InvalidArgument : ribbonPlaneResult(planeResult);
        }
        if (mode == RibbonMode::Cross && !ribbonCrossPass(points,
            static_cast<std::uint32_t>(pointCount), options, nullptr))
        {
            diagnostic = RibbonDiagnostic::Ribbon;
            return Result::ArithmeticOverflow;
        }
        if (!ribbon_detail::accumulateCounts(needed, planeCounts.vertices, planeCounts.indices, mode))
        {
            return Result::ArithmeticOverflow;
        }
    }
    if (output.pathCapacity < needed.paths || output.vertexCapacity < needed.vertices ||
        output.indexCapacity < needed.indices)
    {
        return Result::InsufficientWork;
    }
    auto vertexOffset = std::size_t{};
    auto indexOffset = std::size_t{};
    for (auto p = std::size_t{}; p < pathCount; ++p)
    {
        const auto& path = work.paths[p];
        const auto* points = static_cast<const LiberaRibbonPoint*>(nullptr);
        auto pointCount = std::size_t{};
        result = preparePoints(path, points, pointCount);
        if (result != Result::Ok) return result;
        auto vertexCount = static_cast<std::uint32_t>(pointCount * 2);
        auto indexCount = static_cast<std::uint32_t>((pointCount - 1) * 6);
        planeResult = libera_ribbon_generate(points, static_cast<std::uint32_t>(pointCount),
            &options, output.vertices + vertexOffset, vertexCount,
            output.indices + indexOffset, indexCount, &planeCounts);
        if (planeResult != LIBERA_OK || planeCounts.vertices != vertexCount || planeCounts.indices != indexCount)
        {
            diagnostic = RibbonDiagnostic::Ribbon;
            return planeResult == LIBERA_OK ? Result::InvalidArgument : ribbonPlaneResult(planeResult);
        }
        if (mode == RibbonMode::Cross)
        {
            if (!ribbonCrossPass(points, static_cast<std::uint32_t>(pointCount),
                options, output.vertices + vertexOffset))
            {
                diagnostic = RibbonDiagnostic::Ribbon;
                return Result::ArithmeticOverflow;
            }
            for (auto i = std::size_t{}; i < indexCount; ++i)
            {
                output.indices[indexOffset + indexCount + i] = output.indices[indexOffset + i] + vertexCount;
            }
            vertexCount *= 2;
            indexCount *= 2;
        }
        for (auto i = std::size_t{}; i < indexCount; ++i)
        {
            output.indices[indexOffset + i] += static_cast<std::uint32_t>(vertexOffset);
        }
        output.paths[p] = {static_cast<std::uint32_t>(vertexOffset), vertexCount,
            static_cast<std::uint32_t>(indexOffset), indexCount};
        vertexOffset += vertexCount;
        indexOffset += indexCount;
    }
    counts = needed;
    return Result::Ok;
}

Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic,
    PathDiagnostic& pathDiagnostic, RibbonMode mode) noexcept
{
    auto profileDiagnostic = RibbonProfileDiagnostic::None;
    return buildRibbonImpl(view, relation, styles, styleCount, options, work, output,
        counts, diagnostic, pathDiagnostic, mode, nullptr, profileDiagnostic, nullptr, nullptr);
}

Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork,
    RibbonProfileDiagnostic& profileDiagnostic) noexcept
{
    return buildRibbonImpl(view, relation, styles, styleCount, options, work, output,
        counts, diagnostic, pathDiagnostic, mode, &profileWork, profileDiagnostic, nullptr, nullptr);
}

Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork,
    RibbonProfileDiagnostic& profileDiagnostic, std::size_t& requiredPreparedPoints) noexcept
{
    return buildRibbonImpl(view, relation, styles, styleCount, options, work, output,
        counts, diagnostic, pathDiagnostic, mode, &profileWork, profileDiagnostic,
        &requiredPreparedPoints, nullptr);
}

Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork, RibbonWidthWave wave,
    RibbonProfileDiagnostic& profileDiagnostic, std::size_t& requiredPreparedPoints) noexcept
{
    return buildRibbonImpl(view, relation, styles, styleCount, options, work, output,
        counts, diagnostic, pathDiagnostic, mode, &profileWork, profileDiagnostic,
        &requiredPreparedPoints, &wave);
}

Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LiberaRibbonOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic,
    PathDiagnostic& pathDiagnostic) noexcept
{
    return buildRibbon(view, relation, styles, styleCount, options, work, output,
        counts, diagnostic, pathDiagnostic, RibbonMode::Single);
}

}
