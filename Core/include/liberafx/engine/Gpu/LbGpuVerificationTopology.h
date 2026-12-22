#pragma once
#include "liberafx/engine/Topology/LbTopologySequential.h"
#include "liberafx/engine/Topology/LbTopologyRibbon.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace liberafx::gpu {

// Private CPU consumer of ACTUAL fence-completed GPU readback, not a GPU
// completion witness. One group, birth-ID order, remove/break on death.
// No authored topology settings or engine draw support is implied.
class VerificationTopologyFrame final {
public:
    using Frame = std::shared_ptr<const VerificationTopologyFrame>;
    VerificationTopologyFrame(const VerificationTopologyFrame&) = delete;
    auto operator=(const VerificationTopologyFrame&) -> VerificationTopologyFrame& = delete;
    struct RibbonCopy {
        std::vector<LiberaSpriteVertex> vertices;
        std::vector<std::uint32_t> indices;
    };
    auto nodeCount() const noexcept -> std::size_t { return state_.view.nodeCount; }
    auto edgeCount() const noexcept -> std::size_t { return state_.view.edgeCount; }
    auto receipt() const noexcept -> const std::array<std::uint32_t, 9>& { return receipt_; }

    // Both spans contain capacity complete particles (LbGpuLayout.generated.h). IDs are two uint
    // halves per slot, planned is the actual GPU birth-plan buffer. Old frame
    // storage is immutable and never reused by a candidate.
    static auto prepare(const Frame& previous, const std::uint8_t* source, const std::uint8_t* particles,
        const std::uint32_t* ids, const std::uint32_t* planned, std::size_t capacity,
        std::uint32_t start, std::uint32_t count, std::uint32_t sourceSelector,
        const std::array<std::uint32_t, 9>& receipt, Frame& output) -> Result
    {
        if (!source || !particles || !ids || !planned || capacity == 0 || capacity > 4096 ||
            start >= capacity || count > capacity || receipt[0] != 1 ||
            join(receipt[1], receipt[2]) == 0 || join(receipt[1], receipt[2]) > INT64_MAX ||
            join(receipt[7], receipt[8]) == 0 || join(receipt[7], receipt[8]) > INT64_MAX ||
            (receipt[4] & 0x80000000u) != 0 ||
            receipt[6] != (sourceSelector == 0 ? 2u : sourceSelector) ||
            (receipt[6] >> 1u) == 0 || (receipt[6] >> 1u) == 0x7fffffffu)
        {
            return Result::NotReady;
        }
        if ((sourceSelector == 0) != !previous)
        {
            return Result::NotReady;
        }
        if (previous && (previous->capacity_ != capacity ||
                previous->scope_ != join(receipt[1], receipt[2]) ||
                selected(previous->receipt_[6]) != sourceSelector ||
                join(previous->receipt_[7], previous->receipt_[8]) == join(receipt[7], receipt[8]) ||
                std::memcmp(previous->particles_.data(), source, capacity * kLbGpuParticleStrideBytes) != 0))
        {
            return Result::NotReady; // Exact immutable source bytes, not just live count.
        }
        try
        {
            auto next = std::shared_ptr<VerificationTopologyFrame>(new VerificationTopologyFrame);
            next->capacity_ = capacity;
            next->scope_ = join(receipt[1], receipt[2]);
            next->receipt_ = receipt;
            next->particles_.assign(particles, particles + capacity * kLbGpuParticleStrideBytes);
            next->ids_.resize(capacity);
            next->nodes_.resize(capacity);
            next->edges_.resize(capacity);
            next->tails_.resize(1);
            next->styles_.reserve(capacity);
            auto events = std::vector<topology::SequentialEvent>{};
            auto finalNodes = std::vector<topology::Node>{};
            events.reserve(capacity * 2);
            finalNodes.reserve(capacity);
            auto last = previous ? previous->state_.lastParticle : std::uint64_t{};
            auto births = std::uint32_t{};
            for (auto index = std::size_t{}; index < capacity; ++index)
            {
                const auto before = word(source + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset);
                const auto alive = word(particles + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset);
                if (before > 1 || alive > 1 || (!previous && before != 0) || planned[index] > 1)
                {
                    return Result::NotReady;
                }
                next->ids_[index] = join(ids[index * 2], ids[index * 2 + 1]);
            }
            // GPU plan defines logical birth order even across wrapped slots.
            for (auto offset = 0u; offset < count; ++offset)
            {
                const auto index = (start + offset) % capacity;
                if (word(source + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset) != 0)
                {
                    continue;
                }
                if (last == INT64_MAX || planned[index] != 1 || next->ids_[index] != ++last)
                {
                    return Result::NotReady;
                }
                auto node = next->node(index);
                events.push_back({topology::SequentialEventKind::Spawn, node});
                ++births;
            }
            for (auto index = std::size_t{}; index < capacity; ++index)
            {
                const auto before = word(source + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset);
                const auto alive = word(particles + index * kLbGpuParticleStrideBytes + kLbGpuParticleAliveOffset);
                const auto birth = before == 0 && (index + capacity - start) % capacity < count;
                const auto inherited = previous ? previous->ids_[index] : 0;
                if (planned[index] != std::uint32_t(birth) || (!birth && next->ids_[index] != inherited) ||
                    next->ids_[index] > last || (alive != 0 && next->ids_[index] == 0))
                {
                    return Result::NotReady;
                }
                if ((before != 0 || birth) && alive == 0)
                {
                    // Stillborn IDs are consumed too; no lost transient births.
                    events.push_back({topology::SequentialEventKind::Death, next->node(index)});
                }
                if (alive != 0)
                {
                    finalNodes.push_back(next->node(index));
                }
            }
            if (births != receipt[5] || last != join(receipt[3], receipt[4]))
            {
                return Result::NotReady;
            }
            std::sort(finalNodes.begin(), finalNodes.end(), [](const auto& a, const auto& b)
            {
                return topology::compare(a.ref, b.ref) < 0;
            });
            auto empty = topology::SequentialState{};
            auto domain = next->ref(0);
            auto result = topology::resetSequential(domain, 1, empty);
            if (result != Result::Ok)
            {
                return result;
            }
            result = topology::updateSequential(previous ? previous->state_ : empty,
                events.data(), events.size(), finalNodes.data(), finalNodes.size(),
                {next->nodes_.data(), capacity, next->edges_.data(), capacity, next->tails_.data(), 1}, next->state_);
            if (result != Result::Ok)
            {
                return result;
            }
            // Styles retain the exact GPU color/width, never defaults for errors.
            for (const auto& node : finalNodes)
            {
                const auto slot = std::find(next->ids_.begin(), next->ids_.end(), node.ref.particle);
                if (slot == next->ids_.end())
                {
                    return Result::NotReady;
                }
                const auto bytes = particles + std::size_t(slot - next->ids_.begin()) * kLbGpuParticleStrideBytes;
                auto style = topology::RibbonStyle{};
                style.ref = node.ref;
                style.width = scalar(bytes + kLbGpuParticleSizeOffset);
                for (auto channel = 0u; channel < 4; ++channel)
                {
                    style.color[channel] = scalar(bytes + kLbGpuParticleColorOffset + channel * 4);
                }
                next->styles_.push_back(style);
            }
            output = std::move(next);
            return Result::Ok;
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }

    // Synchronous CPU geometry copy ONLY, no render submission/ACK/GPU fence.
    // Caller must hold the same current selected Host/scope admission.
    auto copyRibbon(RibbonCopy& output) const -> Result
    {
        try
        {
            const auto capacity = capacity_;
            auto nodeWork = std::vector<topology::PathNodeWork>(capacity);
            auto edgeWork = std::vector<std::size_t>(capacity);
            auto queue = std::vector<std::size_t>(capacity);
            auto paths = std::vector<topology::Path>(capacity);
            auto indices = std::vector<std::size_t>(capacity * 2);
            auto points = std::vector<LiberaRibbonPoint>(capacity);
            auto ranges = std::vector<topology::RibbonPath>(capacity);
            auto candidate = RibbonCopy{};
            candidate.vertices.resize(capacity * 2);
            candidate.indices.resize(capacity * 6);
            auto options = LiberaRibbonOptions{};
            options.upY = 1; options.repeatLength = 1;
            auto counts = topology::RibbonCounts{};
            auto diagnostic = topology::RibbonDiagnostic{};
            auto pathDiagnostic = topology::PathDiagnostic{};
            const auto result = topology::buildRibbon(state_.view, 1, styles_.data(), styles_.size(), options,
                {nodeWork.data(), capacity, edgeWork.data(), capacity, queue.data(), capacity,
                    paths.data(), capacity, indices.data(), capacity * 2, points.data(), capacity},
                {ranges.data(), capacity, candidate.vertices.data(), capacity * 2,
                    candidate.indices.data(), capacity * 6}, counts, diagnostic, pathDiagnostic);
            if (result != Result::Ok)
            {
                return result; // Collapsed/nonfinite/unsupported geometry stays visible.
            }
            candidate.vertices.resize(counts.vertices);
            candidate.indices.resize(counts.indices);
            output = std::move(candidate);
            return Result::Ok;
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }

private:
    VerificationTopologyFrame() = default;
    std::size_t capacity_ = 0;
    std::uint64_t scope_ = 0;
    std::array<std::uint32_t, 9> receipt_{};
    std::vector<std::uint8_t> particles_;
    std::vector<std::uint64_t> ids_;
    std::vector<topology::Node> nodes_;
    std::vector<topology::Edge> edges_;
    std::vector<topology::SequentialTail> tails_;
    std::vector<topology::RibbonStyle> styles_;
    topology::SequentialState state_{};
    static auto join(std::uint32_t low, std::uint32_t high) noexcept -> std::uint64_t
    {
        return std::uint64_t(low) | (std::uint64_t(high) << 32);
    }
    static auto selected(std::uint32_t source) noexcept -> std::uint32_t
    {
        return (((source >> 1u) + 1u) << 1u) | ((source & 1u) ^ 1u);
    }
    static auto word(const std::uint8_t* bytes) noexcept -> std::uint32_t
    {
        return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
            (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
    }
    static auto scalar(const std::uint8_t* bytes) noexcept -> double
    {
        const auto bits = word(bytes);
        auto value = float{};
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
    auto ref(std::uint64_t id) const noexcept -> topology::NodeRef
    {
        auto value = topology::NodeRef{};
        value.scope = scope_; value.generation = 1; value.particle = id;
        return value;
    }
    auto node(std::size_t index) const noexcept -> topology::Node
    {
        auto value = topology::Node{};
        value.ref = ref(ids_[index]);
        value.order = std::int64_t(ids_[index]);
        for (auto channel = 0u; channel < 3; ++channel)
        {
            value.position[channel] = scalar(particles_.data() + index * kLbGpuParticleStrideBytes +
                kLbGpuParticlePositionOffset + channel * 4);
        }
        return value;
    }
};
} // namespace liberafx::gpu
