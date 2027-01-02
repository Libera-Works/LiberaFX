#pragma once
#include <atomic>
#include <cstddef>
#include <limits>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace liberafx
{
// Texts for the log of the engine. Any thread adds, and one takes them out.
class MessageQueue final
{
public:
    void add(std::string text)
    {
        const auto lock = std::lock_guard(mutex_);
        waiting_.push_back(std::move(text));
        any_.store(true, std::memory_order_release);
    }
    // The next text; false when there is none. It stays when it is longer than `most`.
    auto next(std::string& text, std::size_t most = std::numeric_limits<std::size_t>::max()) -> bool
    {
        if (!any_.load(std::memory_order_acquire)) return false;
        const auto lock = std::lock_guard(mutex_);
        if (waiting_.empty()) return false;
        text = waiting_.front();
        if (text.size() <= most) waiting_.erase(waiting_.begin());
        any_.store(!waiting_.empty(), std::memory_order_release);
        return true;
    }

    auto any() const noexcept -> bool { return any_.load(std::memory_order_acquire); }

private:
    std::mutex mutex_;
    std::vector<std::string> waiting_;
    std::atomic<bool> any_{false};
};
} // namespace liberafx
