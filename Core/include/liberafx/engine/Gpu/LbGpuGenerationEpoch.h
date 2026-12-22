#pragma once

#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>

namespace liberafx::gpu {

// Private adapter receipt scope/nonce allocator. Zero is permanent exhaustion.
// No GPU publication or stable particle ID is allocated on the CPU here.
inline auto allocateRecordedNonce() noexcept -> std::uint64_t
{
    static auto sequence = std::atomic<std::uint64_t>{0};
    auto previous = sequence.load(std::memory_order_relaxed);
    while (previous < std::uint64_t(std::numeric_limits<std::int64_t>::max()))
    {
        if (sequence.compare_exchange_weak(previous, previous + 1, std::memory_order_relaxed))
        {
            return previous + 1;
        }
    }
    return 0;
}

// CPU admission/revocation only. Neither this counter nor a shared_ptr is a
// GPU completion proof. Zero is terminal; never wrap back into an old ticket.
class GenerationEpoch final {
public:
    auto value() const noexcept -> std::uint64_t
    {
        return value_.load(std::memory_order_acquire);
    }

    void invalidate() noexcept
    {
        auto previous = value();
        while (previous != 0)
        {
            const auto next = previous == std::uint64_t(std::numeric_limits<std::int64_t>::max())
                ? std::uint64_t{0} : previous + 1;
            if (value_.compare_exchange_weak(previous, next, std::memory_order_acq_rel))
            {
                return;
            }
        }
    }

    void close() noexcept
    {
        value_.store(0, std::memory_order_release);
    }

private:
    std::atomic<std::uint64_t> value_{1};
};

struct GenerationTicket final {
    std::shared_ptr<const GenerationEpoch> origin;
    std::uint64_t revision = 0;

    auto isCurrent() const noexcept -> bool
    {
        return origin && revision != 0 && origin->value() == revision;
    }
};

inline auto captureGeneration(const std::shared_ptr<GenerationEpoch>& epoch) noexcept -> GenerationTicket
{
    return {epoch, epoch ? epoch->value() : 0};
}

// Whether the epoch is still open (Stop and reset close it; invalidate only moves it on). Use it, not
// captureGeneration(epoch).isCurrent(), to ask "not revoked" now: the latter also fails when another thread invalidates
// between its read and its compare, which dropped GPU steps under load (#296).
inline auto generationOpen(const std::shared_ptr<GenerationEpoch>& epoch) noexcept -> bool
{
    return epoch && epoch->value() != 0;
}

} // namespace liberafx::gpu
