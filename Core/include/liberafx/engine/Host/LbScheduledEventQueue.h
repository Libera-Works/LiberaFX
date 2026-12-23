#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

namespace liberafx {

struct ScheduledEvent final {
    double time = 0;
    std::uint64_t token = 0;
};

// Owner-thread queue. Equal timestamps remain FIFO.
class ScheduledEventQueue final {
public:
    ScheduledEventQueue() = default;
    ScheduledEventQueue(const ScheduledEventQueue&) = delete;
    ScheduledEventQueue& operator=(const ScheduledEventQueue&) = delete;

    // #376: the list grows, for the instance whose end asks for this has nobody to ask again.
    auto schedule(double time, std::uint64_t token) noexcept -> Result
    {
        if (!std::isfinite(time) || time < 0 || !token) return Result::InvalidArgument;
        try {
            const auto at = std::upper_bound(begin(), items_.end(), time,
                [](double value, const ScheduledEvent& item) { return value < item.time; });
            items_.insert(at, {time, token});
            return Result::Ok;
        } catch (const std::bad_alloc&) {
            return Result::InsufficientWork;
        }
    }

    auto peek(ScheduledEvent& out) const noexcept -> bool
    {
        if (!size()) return false;
        out = items_[first_];
        return true;
    }

    auto pop(ScheduledEvent& out) noexcept -> bool
    {
        if (!peek(out)) return false;
        if (++first_ == items_.size()) clear();
        else if (first_ * 2 > items_.size()) drop();
        return true;
    }

    // #376: what is due before `time` is due at `time`; the order stays.
    void postpone(double time) noexcept
    {
        for (auto item = begin(); item != items_.end() && item->time < time; ++item) item->time = time;
    }

    auto size() const noexcept -> std::size_t { return items_.size() - first_; }
    // Cancel all matching opaque continuations; preserve other equal-time FIFO.
    void cancel(std::uint64_t token) noexcept
    {
        items_.erase(std::remove_if(begin(), items_.end(), [&](const auto& item) { return item.token == token; }), items_.end());
    }
    void clear() noexcept
    {
        items_.clear();
        first_ = 0;
    }

private:
    auto begin() noexcept -> std::vector<ScheduledEvent>::iterator { return items_.begin() + static_cast<std::ptrdiff_t>(first_); }
    void drop() noexcept
    {
        items_.erase(items_.begin(), begin());
        first_ = 0;
    }
    std::vector<ScheduledEvent> items_; // the ones before first_ are done
    std::size_t first_ = 0;
};

}
