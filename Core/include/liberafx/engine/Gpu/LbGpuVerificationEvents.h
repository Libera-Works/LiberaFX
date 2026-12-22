#pragma once
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Gpu/LbGpuGenerationEpoch.h"
#include <utility>
#include <vector>

namespace liberafx::gpu {
struct VerificationHostStamp final {
    std::uint64_t generation = 0, revision = 0, inputRevision = 0, scopeRevision = 0;
};
struct VerificationEventCursor final {
    VerificationHostStamp frame;
    std::uint64_t sequence = 0;
};

// Private owned-data protocol used by the real root-only prepared Host.
// NOT a general event dispatcher or authority to publish unpublished events.
// The adapter passes its CURRENT selected batch on its serialized owner thread.
// No callback runs here. An ambiguous in-flight claim requires scope cancellation,
// never automatic retry; scope cancellation also invalidates duplicate ACKs.
class VerificationEventBatch final {
public:
    VerificationEventBatch() = default;
    VerificationEventBatch(VerificationHostStamp stamp, GenerationTicket scope)
        : stamp_(stamp), scope_(std::move(scope))
    {
        if (stamp.generation == 0 || stamp.generation > INT64_MAX ||
            stamp.revision == 0 || stamp.revision > INT64_MAX ||
            stamp.inputRevision == 0 || stamp.inputRevision > INT64_MAX ||
            stamp.scopeRevision != scope_.revision || !scope_.isCurrent())
        {
            return; // Invalid/terminal batch cannot acquire storage or append.
        }
        events_.reserve(256); // Before VM evaluation/publication, never in claim/ACK.
    }
    VerificationEventBatch(const VerificationEventBatch&) = delete;
    auto operator=(const VerificationEventBatch&) -> VerificationEventBatch& = delete;
    VerificationEventBatch(VerificationEventBatch&& other) noexcept
    {
        *this = std::move(other);
    }
    auto operator=(VerificationEventBatch&& other) noexcept -> VerificationEventBatch&
    {
        if (this != &other)
        {
            stamp_ = std::exchange(other.stamp_, VerificationHostStamp{});
            scope_ = std::move(other.scope_);
            events_ = std::move(other.events_);
            acknowledged_ = std::exchange(other.acknowledged_, 0);
            claimed_ = std::exchange(other.claimed_, false);
            sealed_ = std::exchange(other.sealed_, false);
        }
        return *this;
    }

    auto append(const SpawnableHostEvent& event) -> Result
    {
        if (sealed_ || !scope_.isCurrent() || events_.capacity() < 256)
        {
            return Result::NotReady;
        }
        if (events_.size() == 256)
        {
            return Result::InsufficientWork;
        }
        events_.push_back(event); // Deep-owned POD; reserved, no callbacks or VM pointers.
        return Result::Ok;
    }
    auto data() const noexcept -> const std::vector<SpawnableHostEvent>& { return events_; }
    void seal() noexcept { sealed_ = true; }
    auto pending() const noexcept -> std::size_t { return events_.size() - acknowledged_; }
    auto inFlight() const noexcept -> bool { return claimed_; }
    auto claim(VerificationEventCursor& cursor, SpawnableHostEvent& event) const noexcept -> Result
    {
        if (!sealed_ || !scope_.isCurrent() || pending() == 0)
        {
            return Result::NotReady;
        }
        if (claimed_)
        {
            return Result::Busy;
        }
        cursor = {stamp_, acknowledged_ + 1};
        event = events_[acknowledged_];
        claimed_ = true;
        return Result::Ok;
    }
    auto acknowledge(const VerificationEventCursor& cursor) const noexcept -> Result
    {
        if (!scope_.isCurrent() || cursor.frame.generation != stamp_.generation ||
            cursor.frame.revision != stamp_.revision || cursor.frame.inputRevision != stamp_.inputRevision ||
            cursor.frame.scopeRevision != stamp_.scopeRevision || cursor.sequence == 0)
        {
            return Result::NotReady;
        }
        if (cursor.sequence <= acknowledged_)
        {
            return Result::Ok;
        }
        if (!claimed_ || cursor.sequence != acknowledged_ + 1)
        {
            return Result::NotReady;
        }
        ++acknowledged_;
        claimed_ = false;
        return Result::Ok;
    }
private:
    VerificationHostStamp stamp_;
    GenerationTicket scope_;
    std::vector<SpawnableHostEvent> events_;
    mutable std::size_t acknowledged_ = 0;
    mutable bool claimed_ = false;
    bool sealed_ = false;
};
} // namespace liberafx::gpu
