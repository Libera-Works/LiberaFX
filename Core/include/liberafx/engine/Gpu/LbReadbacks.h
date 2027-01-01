// Read-backs with a tag (docs/design/foundation-2.md section 2.2). Core asks for one with an entry of a work list (gpu_work::Readback); the engine
// copies the buffer when it runs the list and, some frames later, gives the bytes back with the tag. It keeps nothing else about them.
//
// Who owns what on which thread:
//   Readbacks (one for each effect world)   any thread; a lock around the table of tags only.
//   Readback (one for each source)          ask: the thread that makes the lists. give: any thread. consume: the thread of the host.
//                                           Its own lock; the two locks are never held together.
// Nothing waits, and a frame allocates nothing here: the table of tags and the bytes keep their memory. Handing a grid to the host still makes one
// block for each delivery (SpawnableHost::publishGpuSources).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbReadbackSlots = 3; // on their way at a time
using ReadbackStamp = std::array<double, 16>;        // what the asker wants to have back with the bytes: a matrix, a time

class Readback;

// The tags on their way, and whose they are. A tag is never 0. Its place is free again only when its bytes came or were lost, and its number
// then differs, so a tag that is given twice, or after its source is gone, finds nothing.
class Readbacks final
{
public:
    // False: nobody waits for this tag. bytes null, or fewer than asked for: the copy was lost.
    auto give(std::uint32_t tag, const void* bytes, std::size_t size) -> bool;

    // The world is gone, and with it the way to give: what is on its way is lost, and no source of this table gets a tag any more.
    inline void close();

    [[nodiscard]] auto pending() const -> std::size_t
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return entries_.size() - free_.size();
    }

private:
    friend class Readback;
    static constexpr auto kLbPlaceBits = std::uint32_t{20};
    static constexpr auto kLbPlaces = (std::uint32_t{1} << kLbPlaceBits) - 1; // place + 1 is in the tag
    struct Entry final
    {
        std::weak_ptr<Readback> target;
        std::uint32_t slot = 0, round = 0;
        bool taken = false;
    };

    // Frees the place, so that its tag finds nothing any more. Under the lock.
    auto release(Entry& entry, std::uint32_t place) noexcept -> std::shared_ptr<Readback>
    {
        auto target = entry.target.lock();
        entry.target.reset();
        entry.taken = false;
        entry.round = (entry.round + 1) & (0xffffffffu >> kLbPlaceBits);
        free_.push_back(place); // take has made the room
        return target;
    }

    // 0: no place is left, or the table is closed.
    auto take(std::weak_ptr<Readback> target, std::uint32_t slot) -> std::uint32_t
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        if (closed_) return 0;
        if (free_.empty())
        {
            if (entries_.size() >= kLbPlaces) return 0;
            free_.reserve(entries_.size() + 1); // so that give cannot fail
            entries_.emplace_back();
            free_.push_back(static_cast<std::uint32_t>(entries_.size() - 1));
        }
        const auto place = free_.back();
        free_.pop_back();
        auto& entry = entries_[place];
        entry.target = std::move(target);
        entry.slot = slot;
        entry.taken = true;
        return entry.round << kLbPlaceBits | (place + 1);
    }

    mutable std::mutex lock_;
    std::vector<Entry> entries_;
    std::vector<std::uint32_t> free_;
    bool closed_ = false;
};

// The read-backs of one buffer of a fixed size: at most three on their way, and a frame that finds none free is left out. Bytes that come later
// than those of a younger request are dropped. Always in a shared_ptr (create).
class Readback final : public std::enable_shared_from_this<Readback>
{
    struct Private final { explicit Private() = default; };

public:
    struct Counts final
    {
        std::uint32_t deliveries = 0, pending = 0;
    };

    Readback(Private, std::shared_ptr<Readbacks> tags, std::size_t bytes) : tags_(std::move(tags)), size_(bytes) {}

    static auto create(std::shared_ptr<Readbacks> tags, std::size_t bytes) -> std::shared_ptr<Readback>
    {
        return std::make_shared<Readback>(Private{}, std::move(tags), bytes);
    }

    [[nodiscard]] auto bytes() const noexcept -> std::size_t { return size_; }

    // Once a frame, wanted or not: the latency counts these calls. The tag for the list, or 0: not wanted, or all are on their way.
    auto ask(bool wanted, const ReadbackStamp& stamp = {}) -> std::uint32_t
    {
        auto slot = kLbReadbackSlots;
        {
            const auto guard = std::lock_guard<std::mutex>(lock_);
            ++frame_;
            if (!wanted) return 0;
            for (slot = 0; slot < kLbReadbackSlots && slots_[slot].pending;) ++slot;
            if (slot == kLbReadbackSlots) return 0;
            slots_[slot] = {stamp, frame_, true, false};
        }
        // Without a tag the slot is free again, also when take throws. No try: the modules of a game in Unreal compile without exceptions.
        struct Held final
        {
            Readback& self;
            std::uint32_t slot, tag = 0;
            ~Held() { if (tag == 0) self.release(slot); }
        } held{*this, static_cast<std::uint32_t>(slot)};
        held.tag = tags_->take(weak_from_this(), slot);
        return held.tag;
    }

    // The list with this tag was not made or will not run.
    void lose(std::uint32_t tag)
    {
        if (tag != 0) tags_->give(tag, nullptr, 0);
    }

    // The source begins anew: nothing of what it was before arrives any more.
    void forget()
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        for (auto& slot : slots_) slot.forgotten = slot.pending;
        fresh_ = false;
    }

    // The youngest bytes, once: take(const std::uint8_t* bytes, const ReadbackStamp&, latency in frames). It must not call this object.
    template <typename Take>
    auto consume(Take&& take) -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        if (!fresh_) return false;
        take(static_cast<const std::uint8_t*>(bytes_.data()), stamp_, latency_);
        fresh_ = false;
        return true;
    }

    // The bytes that came last, taken or not; null before the first. For tests: it copies.
    [[nodiscard]] auto newest() const -> std::vector<std::uint8_t>
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return bytes_;
    }

    // Whether one was lost since the last call: what stands still is then made again.
    auto takeLost() -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return std::exchange(lost_, false);
    }

    [[nodiscard]] auto counts() const -> Counts
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return {deliveries_, static_cast<std::uint32_t>(std::count_if(slots_.begin(), slots_.end(), [](const auto& slot) { return slot.pending; }))};
    }

private:
    friend class Readbacks;
    struct Slot final
    {
        ReadbackStamp stamp{};
        std::uint64_t frame = 0;
        bool pending = false;
        bool forgotten = false; // on its way, and of a source that has begun anew since
    };

    void release(std::uint32_t slot)
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        slots_[slot].pending = false;
    }

    void arrived(std::uint32_t slot, const void* bytes, std::size_t size)
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        auto& from = slots_[slot];
        from.pending = false;
        if (from.forgotten) return;
        if (!bytes || size < size_)
        {
            lost_ = true;
            return;
        }
        if (from.frame < newest_) return;
        const auto* first = static_cast<const std::uint8_t*>(bytes);
        bytes_.assign(first, first + size_);
        newest_ = from.frame;
        stamp_ = from.stamp;
        latency_ = static_cast<std::uint32_t>(frame_ - from.frame);
        fresh_ = true;
        ++deliveries_;
    }

    const std::shared_ptr<Readbacks> tags_;
    const std::size_t size_;
    mutable std::mutex lock_;
    std::array<Slot, kLbReadbackSlots> slots_{};
    std::vector<std::uint8_t> bytes_;
    ReadbackStamp stamp_{};
    std::uint64_t frame_ = 0, newest_ = 0;
    std::uint32_t latency_ = 0, deliveries_ = 0;
    bool fresh_ = false, lost_ = false;
};

inline auto Readbacks::give(std::uint32_t tag, const void* bytes, std::size_t size) -> bool
{
    auto target = std::shared_ptr<Readback>{};
    auto slot = std::uint32_t{};
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        const auto place = (tag & kLbPlaces) - 1; // of 0: past every entry
        if (place >= entries_.size()) return false;
        auto& entry = entries_[place];
        if (!entry.taken || entry.round != tag >> kLbPlaceBits) return false;
        slot = entry.slot;
        target = release(entry, place);
    }
    if (!target) return false;
    target->arrived(slot, bytes, size);
    return true;
}

inline void Readbacks::close()
{
    for (auto place = std::uint32_t{};; ++place)
    {
        auto target = std::shared_ptr<Readback>{};
        auto slot = std::uint32_t{};
        {
            const auto guard = std::lock_guard<std::mutex>(lock_);
            closed_ = true;
            if (place >= entries_.size()) return;
            auto& entry = entries_[place];
            if (!entry.taken) continue;
            slot = entry.slot;
            target = release(entry, place);
        }
        if (target) target->arrived(slot, nullptr, 0); // the two locks are never held together
    }
}

} // namespace liberafx::gpu
