#pragma once

// The Output Properties that go with an Output Signal (docs/design/game-api.md §8): one copy ("snapshot") for each step and
// each sender with a Signal, read by name from the event. Only an effect with both kinds of port has a store.

#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace liberafx::signal_properties {

// What an event says instead of a snapshot's number: its sender has no Output Property, or the store was full.
inline constexpr std::uint32_t kLbNone = 0, kLbOver = std::numeric_limits<std::uint32_t>::max();
// Numbers of 8 bytes that wait to be read. Limits.json has both.
inline constexpr std::size_t kLbMaxEffectLanes = std::size_t{1} << 16, kLbMaxGlobalLanes = std::size_t{1} << 20;

// The numbers begin again long before they reach kLbOver, at a moment when no snapshot is kept. An event that the game has
// kept since then finds nothing, or what 2^31 snapshots later has its number.
inline constexpr std::uint32_t kLbRestartNumbers = std::uint32_t{1} << 31;
inline auto nextNumber(std::uint32_t next, bool nothingKept) noexcept -> std::uint32_t
{
    return nothingKept && next >= kLbRestartNumbers ? 1u : next;
}

// The Output Properties of one kind of sender: the effect, or the instances of one template.
struct Layout final {
    struct Field final {
        std::string name;
        std::uint32_t port = 0; // of the sender's program
        std::uint32_t lane = 0;
        std::uint8_t width = 0;
        EventPropertyPort is{};
    };
    std::vector<Field> fields;
    std::uint32_t lanes = 0;

    void add(const char* name, std::size_t port, std::uint8_t width, EventPropertyPort is = {})
    {
        fields.push_back({name, static_cast<std::uint32_t>(port), lanes, width, is});
        lanes += width;
    }
    auto read(const char* name, const double* values, double out[16], std::uint8_t& width,
              EventPropertyPort* is = nullptr) const noexcept -> Result
    {
        for (const auto& field : fields)
        {
            if (std::strcmp(field.name.c_str(), name) != 0) continue;
            std::copy_n(values + field.lane, field.width, out);
            width = field.width;
            if (is) *is = field.is;
            return Result::Ok;
        }
        return Result::NodeNotFound;
    }
};

// Who sent a Signal. layout 0: the effect; else the template's index + 1, and one of its instances. origin: the instance
// whose Signal made this one (ValueRoutes::Origin), 0 when nothing that one gives is an Output Property here.
struct Sender final {
    std::uint64_t instance = 0;
    std::uint32_t layout = 0;
    std::uint32_t origin = 0;
    auto operator==(const Sender& other) const noexcept -> bool
    {
        return instance == other.instance && layout == other.layout && origin == other.origin;
    }
    auto hash() const noexcept -> std::uint32_t
    {
        const auto mixed = (instance * 0x9E3779B97F4A7C15ull) ^ (((std::uint64_t{origin} << 32) | layout) * 0xC2B2AE3D27D4EB4Full);
        return static_cast<std::uint32_t>(mixed >> 32);
    }
};

// Finds a sender among those of the open step.
class SenderTable final {
public:
    // The number that was put for a sender with this hash and is the wanted one, or 0.
    template <typename Same> auto find(std::uint32_t hash, Same same) const noexcept -> std::uint32_t
    {
        if (!used_) return 0;
        for (auto at = std::size_t{hash};; ++at)
        {
            const auto& slot = slots_[at & (slots_.size() - 1)];
            if (!slot.number || (slot.hash == hash && same(slot.number))) return slot.number;
        }
    }
    void put(std::uint32_t hash, std::uint32_t number) // may throw, then nothing changed
    {
        if ((used_ + 1) * 2 > slots_.size())
        {
            auto larger = std::vector<Slot>(std::max<std::size_t>(slots_.size() * 2, 16));
            for (const auto& slot : slots_)
                if (slot.number) place(larger, slot);
            slots_ = std::move(larger);
        }
        place(slots_, {hash, number});
        ++used_;
    }
    void clear() noexcept
    {
        if (!used_) return;
        std::fill(slots_.begin(), slots_.end(), Slot{});
        used_ = 0;
    }
    auto bytes() const noexcept -> std::size_t { return slots_.capacity() * sizeof(Slot); }

private:
    struct Slot final {
        std::uint32_t hash = 0, number = 0; // 0: free
    };
    std::vector<Slot> slots_; // a power of two long, at most half full
    std::size_t used_ = 0;

    static void place(std::vector<Slot>& slots, const Slot& slot) noexcept
    {
        auto at = std::size_t{slot.hash};
        while (slots[at & (slots.size() - 1)].number) ++at;
        slots[at & (slots.size() - 1)] = slot;
    }
};

// The snapshots of one effect. Numbers count up, so an old event finds nothing (kLbRestartNumbers).
class Store final {
public:
    struct Snapshot final {
        Sender sender{};
        std::uint32_t offset = 0; // of its lanes
        std::uint32_t step = 0;   // the number of the first snapshot of its step
    };

    explicit Store(std::uint32_t firstNumber = 1) noexcept : first_(firstNumber), step_(firstNumber) {}

    std::vector<std::shared_ptr<const Layout>> layouts; // the effect's, then each template's; null: sends none
    std::uint32_t origin = 0; // of what the effect's own graph sends now
    std::uint64_t drops = 0;  // Signals without properties because the store was full
    bool joins = false;       // what is sent now belongs to the step that comes, not to one of its own

    // The snapshot of this step for a sender. fresh: it is new, and its values are to be written.
    auto open(const Sender& sender, bool& fresh) noexcept -> std::uint32_t
    {
        fresh = false;
        if (sender.layout >= layouts.size() || !layouts[sender.layout]) return kLbNone;
        const auto hash = sender.hash();
        const auto found = table_.find(hash, [&](std::uint32_t number) { return snapshots_[number - first_].sender == sender; });
        if (found) return found;
        const auto offset = lanes_.size();
        const auto wanted = layouts[sender.layout]->lanes;
        if (offset + wanted > kLbMaxEffectLanes || next() == kLbOver) return over();
        try
        {
            if (snapshots_.size() == snapshots_.capacity()) snapshots_.reserve(std::max<std::size_t>(4, snapshots_.size() * 2));
            lanes_.resize(offset + wanted);
            table_.put(hash, next());
        }
        catch (...)
        {
            lanes_.resize(offset);
            return over();
        }
        snapshots_.push_back({sender, static_cast<std::uint32_t>(offset), step_});
        fresh = true;
        return next() - 1;
    }
    auto isOpen() const noexcept -> bool { return step_ != next(); }
    auto stepBegin() const noexcept -> std::uint32_t { return step_; }
    auto first() const noexcept -> std::uint32_t { return first_; }
    auto next() const noexcept -> std::uint32_t { return first_ + static_cast<std::uint32_t>(snapshots_.size()); }
    void closeStep() noexcept
    {
        step_ = next();
        table_.clear();
    }

    auto find(std::uint32_t number) const noexcept -> const Snapshot*
    {
        return number >= first_ && number < next() ? &snapshots_[number - first_] : nullptr;
    }
    auto lanes(const Snapshot& snapshot) noexcept -> double* { return lanes_.data() + snapshot.offset; }
    auto lanes(const Snapshot& snapshot) const noexcept -> const double* { return lanes_.data() + snapshot.offset; }

    // Forgets what is older than the step of `oldest`, the first snapshot that an event still waits with (kLbNone: all but
    // the open step).
    void keepFrom(std::uint32_t oldest) noexcept
    {
        const auto* snapshot = find(oldest);
        const auto count = (snapshot ? snapshot->step : step_) - first_;
        if (!count) return;
        const auto offset = count < snapshots_.size() ? std::size_t{snapshots_[count].offset} : lanes_.size();
        snapshots_.erase(snapshots_.begin(), snapshots_.begin() + count);
        lanes_.erase(lanes_.begin(), lanes_.begin() + static_cast<std::ptrdiff_t>(offset));
        for (auto& left : snapshots_) left.offset -= static_cast<std::uint32_t>(offset);
        first_ += count;
        if (snapshots_.empty()) first_ = step_ = nextNumber(first_, true); // what was not kept has no open step either
    }
    void clear() noexcept
    {
        closeStep();
        keepFrom(kLbNone);
        origin = 0;
        joins = false;
    }
    auto bytes() const noexcept -> std::size_t
    {
        return sizeof(*this) + snapshots_.capacity() * sizeof(Snapshot) + lanes_.capacity() * sizeof(double) + table_.bytes();
    }

private:
    std::vector<Snapshot> snapshots_;
    std::vector<double> lanes_;
    SenderTable table_;
    std::uint32_t first_, step_;

    auto over() noexcept -> std::uint32_t
    {
        ++drops;
        return kLbOver;
    }
};

} // namespace liberafx::signal_properties
