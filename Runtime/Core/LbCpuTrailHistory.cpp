#include "liberafx/internal/LbCpuTrailHistoryInternal.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

namespace liberafx::topology::internal {

CpuTrailHistory::CpuTrailHistory(NodeRef domain, std::size_t maxParticles,
    std::size_t maxPoints, double minDistance)
    : domain_(domain), maxParticles_(maxParticles), maxPoints_(maxPoints),
      minDistance_(minDistance), tracks_(maxParticles), pendingTracks_(maxParticles),
      nodes_(maxParticles * maxPoints), edges_(maxParticles * (maxPoints - 1)),
      styles_(maxParticles * maxPoints)
{
}

auto CpuTrailHistory::create(NodeRef domain, std::size_t maxParticles,
    std::size_t maxPoints, double minDistance, std::unique_ptr<CpuTrailHistory>& output) noexcept -> Result
{
    output.reset();
    // A Spawnable instance domain (instance != 0) is as valid as the root
    // scope: the history belongs to exactly one bound owner and domain.
    if (!domain.scope || !domain.generation || domain.particle ||
        maxParticles == 0 || maxParticles > 64 || maxPoints < 2 || maxPoints > 8)
    {
        return Result::InvalidArgument;
    }
    if (!std::isfinite(minDistance))
    {
        return Result::NonFinite;
    }
    if (minDistance < 0.0001 || minDistance > 10000)
    {
        return Result::InvalidArgument;
    }
    try
    {
        output.reset(new CpuTrailHistory(domain, maxParticles, maxPoints, minDistance));
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

auto CpuTrailHistory::stage(const Node* nodes, const RibbonStyle* inputStyles,
    std::size_t count, double effectTime, std::uint32_t relation) noexcept -> Result
{
    if (pending_)
    {
        return Result::Busy;
    }
    geometryValid_ = false;
    nodeCount_ = edgeCount_ = 0;
    if ((count && (!nodes || !inputStyles)) || !relation)
    {
        return Result::InvalidArgument;
    }
    if (!std::isfinite(effectTime))
    {
        return Result::NonFinite;
    }
    if (effectTime < 0 || (hasTime_ && effectTime < time_))
    {
        return Result::InvalidArgument;
    }
    if (count > maxParticles_)
    {
        return Result::InsufficientWork;
    }
    const auto nodeStatus = validateNodes(nodes, count);
    if (nodeStatus != Result::Ok)
    {
        return nodeStatus;
    }
    auto oldIndex = std::size_t{};
    auto nextLast = lastParticle_;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& node = nodes[index];
        const auto& style = inputStyles[index];
        auto expected = domain_;
        expected.particle = node.ref.particle;
        if (!expected.particle || compare(node.ref, expected) != 0 ||
            compare(style.ref, node.ref) != 0)
        {
            return Result::InvalidHandle;
        }
        auto sample = Sample{};
        for (auto axis = 0u; axis < 3; ++axis)
        {
            if (!std::isfinite(node.position[axis]))
            {
                return Result::NonFinite;
            }
            sample.position[axis] = node.position[axis];
        }
        if (!std::isfinite(style.width))
        {
            return Result::NonFinite;
        }
        if (style.width < 0)
        {
            return Result::InvalidArgument;
        }
        sample.width = style.width;
        for (auto lane = 0u; lane < 4; ++lane)
        {
            if (!std::isfinite(style.color[lane]))
            {
                return Result::NonFinite;
            }
            sample.color[lane] = style.color[lane];
        }
        while (oldIndex < trackCount_ && compare(tracks_[oldIndex].particle, node.ref) < 0)
        {
            ++oldIndex;
        }
        auto& next = pendingTracks_[index];
        if (oldIndex < trackCount_ && compare(tracks_[oldIndex].particle, node.ref) == 0)
        {
            const auto& previous = tracks_[oldIndex++];
            next.particle = previous.particle;
            next.count = previous.count;
            std::copy_n(previous.anchors.begin(), previous.count, next.anchors.begin());
        }
        else
        {
            if (node.ref.particle <= lastParticle_)
            {
                return Result::InvalidHandle;
            }
            next.particle = node.ref;
            next.anchors[0] = sample;
            next.count = 1;
            nextLast = (std::max)(nextLast, node.ref.particle);
        }
        next.head = sample;
        const auto& anchor = next.anchors[next.count - 1];
        const auto dx = sample.position[0] - anchor.position[0];
        const auto dy = sample.position[1] - anchor.position[1];
        const auto dz = sample.position[2] - anchor.position[2];
        const auto distance = std::hypot(dx, dy, dz);
        if (!std::isfinite(distance))
        {
            return Result::ArithmeticOverflow;
        }
        if (distance >= minDistance_)
        {
            if (next.count == maxPoints_)
            {
                std::move(next.anchors.begin() + 1, next.anchors.begin() + next.count,
                    next.anchors.begin());
                --next.count;
            }
            next.anchors[next.count++] = sample;
        }
        // After an anchor is appended, the live head coincides exactly with
        // it. Otherwise reuse the same distance for geometry construction.
        next.hasHead = distance < minDistance_ && distance > 1e-6;
    }

    // Generate separate paths per actual particle, never an inter-particle
    // edge. Synthetic IDs are local to this one staged render snapshot.
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto& track = pendingTracks_[index];
        const auto hasHead = track.hasHead;
        const auto first = hasHead && track.count == maxPoints_ ? std::size_t{1} : std::size_t{0};
        const auto emitted = track.count - first + (hasHead ? 1u : 0u);
        if (emitted < 2)
        {
            continue;
        }
        const auto pathStart = nodeCount_;
        const auto append = [&](const Sample& sample) {
            auto& outNode = nodes_[nodeCount_];
            outNode = {};
            outNode.ref = domain_;
            outNode.ref.particle = static_cast<std::uint64_t>(nodeCount_ + 1);
            for (auto axis = 0u; axis < 3; ++axis)
            {
                outNode.position[axis] = sample.position[axis];
            }
            auto& outStyle = styles_[nodeCount_];
            outStyle = {};
            outStyle.ref = outNode.ref;
            outStyle.width = sample.width;
            for (auto lane = 0u; lane < 4; ++lane)
            {
                outStyle.color[lane] = sample.color[lane];
            }
            ++nodeCount_;
            if (nodeCount_ > pathStart + 1)
            {
                const auto source = nodeCount_ - 2;
                const auto target = nodeCount_ - 1;
                edges_[edgeCount_++] = {source, target, relation, 1, true,
                    nodes_[source].ref, nodes_[target].ref};
            }
        };
        for (auto sampleIndex = first; sampleIndex < track.count; ++sampleIndex)
        {
            append(!hasHead && sampleIndex + 1 == track.count ? track.head : track.anchors[sampleIndex]);
        }
        if (hasHead)
        {
            append(track.head);
        }
    }
    pendingTrackCount_ = count;
    pendingLastParticle_ = nextLast;
    pendingTime_ = effectTime;
    pending_ = true;
    geometryValid_ = true;
    return Result::Ok;
}

auto CpuTrailHistory::commit() noexcept -> Result
{
    if (!pending_)
    {
        return Result::NotReady;
    }
    tracks_.swap(pendingTracks_);
    trackCount_ = pendingTrackCount_;
    lastParticle_ = pendingLastParticle_;
    time_ = pendingTime_;
    hasTime_ = true;
    pending_ = false;
    return Result::Ok;
}

auto CpuTrailHistory::rebind(NodeRef domain) noexcept -> Result
{
    if (pending_)
    {
        return Result::Busy;
    }
    if (!domain.scope || !domain.generation || domain.particle)
    {
        return Result::InvalidArgument;
    }
    reset();
    domain_ = domain;
    return Result::Ok;
}

void CpuTrailHistory::discard() noexcept
{
    pending_ = false;
    geometryValid_ = false;
    nodeCount_ = edgeCount_ = 0;
}

void CpuTrailHistory::reset() noexcept
{
    discard();
    trackCount_ = 0;
    lastParticle_ = 0;
    hasTime_ = false;
    time_ = 0;
}

auto CpuTrailHistory::view() const noexcept -> View
{
    return geometryValid_ ? View{nodes_.data(), nodeCount_, edges_.data(), edgeCount_} : View{};
}

auto CpuTrailHistory::styles() const noexcept -> const RibbonStyle*
{
    return geometryValid_ ? styles_.data() : nullptr;
}

}
