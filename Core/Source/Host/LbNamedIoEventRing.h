#pragma once

#include "LbGrowingRing.h"
#include "LbSignalProperties.h"
#include "liberafx/engine/Host/LbNamedIo.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

namespace liberafx::named_io_detail {

// The events a game has not read yet, first in, first out; the owner makes room (#376). Every prepared effect with outputs has
// one, so an event is kept in 160 bytes: a Signal's sender (#352) and position (#290) are in the lanes that its value does not use, and only
// a ring whose Signals bring a Matrix has a place of its own for each. What only some rings need is in one allocation.
class NamedIoEventRing final {
public:
    void resize(std::size_t capacity, bool matrixSignals)
    {
        auto events = std::vector<Entry>(capacity);
        auto extra = std::unique_ptr<Extra>{};
        if (matrixSignals)
        {
            extra = std::make_unique<Extra>();
            extra->positions.resize(capacity);
        }
        extra_ = std::move(extra);
        events_ = std::move(events);
        clear();
    }
    // The effect's Output Properties that go with its Signals: both rings of an effect share the store, or have none.
    void share(std::shared_ptr<signal_properties::Store> store)
    {
        if (!extra_) extra_ = std::make_unique<Extra>();
        extra_->properties = std::move(store);
    }
    auto properties() const noexcept -> signal_properties::Store* { return extra_ ? extra_->properties.get() : nullptr; }
    // The first snapshot that an event here waits with, or kLbNone.
    auto firstProperties() const noexcept -> std::uint32_t
    {
        for (auto index = std::uint32_t{}; index < count_; ++index)
        {
            const auto number = events_[place(index)].properties;
            if (number != signal_properties::kLbNone && number != signal_properties::kLbOver) return number;
        }
        return signal_properties::kLbNone;
    }
    // Whether it can hold any (#153: an effect that sends nothing keeps no ring).
    auto exists() const noexcept -> bool { return !events_.empty(); }
    auto empty() const noexcept -> bool { return count_ == 0; }
    auto count() const noexcept -> std::size_t { return count_; }
    auto room() const noexcept -> std::size_t { return events_.size() - count_; }
    void clear() noexcept { head_ = count_ = 0; }
    // #376: room for `more` events, in a larger list when there is none. False: no memory, and nothing changed.
    auto makeRoom(std::size_t more) noexcept -> bool
    {
        if (more <= room()) return true;
        try
        {
            const auto places = growing_ring::grownSize(events_.size(), count_, more);
            auto events = growing_ring::unrolled(events_, head_, count_, places);
            if (extra_ && !extra_->positions.empty())
            {
                auto positions = growing_ring::unrolled(extra_->positions, head_, count_, places);
                extra_->positions.swap(positions);
            }
            events_.swap(events);
            head_ = 0;
            return true;
        }
        catch (const std::bad_alloc&)
        {
            return false;
        }
    }

    // Not when full.
    void push(const NamedIoEvent& event) noexcept { store(place(count_++), event); }
    // Not when empty.
    void front(NamedIoEvent& out) const noexcept { load(head_, out); }
    void pop() noexcept
    {
        head_ = static_cast<std::uint32_t>((head_ + std::size_t{1}) % events_.size());
        --count_;
    }
    // Keeps, in their order, the events for which keep(event) is true.
    template <typename Keep> void retain(Keep keep) noexcept
    {
        auto retained = std::uint32_t{};
        for (auto index = std::uint32_t{}; index < count_; ++index)
        {
            auto event = NamedIoEvent{};
            load(place(index), event);
            if (keep(event)) store(place(retained++), event);
        }
        count_ = retained;
    }
    auto bytes() const noexcept -> std::size_t
    {
        return events_.capacity() * sizeof(Entry) +
            (extra_ ? sizeof(Extra) + extra_->positions.capacity() * sizeof(extra_->positions[0]) : 0);
    }

private:
    static constexpr std::size_t kLbSpare = 12; // the first of the four lanes: the instance that sent it, and the position
    using Place = std::array<double, 4>;

    struct Entry final {
        NamedIoIdentity identity{};
        std::uint32_t properties = signal_properties::kLbNone;
        std::uint16_t portIndex = 0; // a program has at most 256
        NamedIoKind kind{};
        std::uint8_t width : 7;
        std::uint8_t isColor : 1;
        double values[16]{};
        Entry() noexcept : width(0), isColor(0) {}
    };
    static_assert(sizeof(Entry) == 160);
    struct Extra final {
        std::vector<Place> positions; // empty: every Signal's value leaves the last four lanes free
        std::shared_ptr<signal_properties::Store> properties;
    };

    std::vector<Entry> events_;
    std::unique_ptr<Extra> extra_;
    std::uint32_t head_ = 0, count_ = 0;

    auto place(std::uint32_t index) const noexcept -> std::size_t { return (std::size_t{head_} + index) % events_.size(); }
    void store(std::size_t at, const NamedIoEvent& event) noexcept
    {
        auto& entry = events_[at];
        entry.identity = event.identity;
        entry.properties = event.properties;
        entry.portIndex = static_cast<std::uint16_t>(event.portIndex);
        entry.kind = event.kind;
        entry.width = static_cast<std::uint8_t>(event.width & 127u);
        entry.isColor = event.isColor ? 1 : 0;
        std::copy_n(event.values, 16, entry.values);
        if (event.kind != NamedIoKind::OutputSignal) return;
        // The number counts instances of one Play: a double has it exactly.
        const auto from = Place{static_cast<double>(event.instance), event.position[0], event.position[1], event.position[2]};
        if (event.width <= kLbSpare) std::copy_n(from.data(), from.size(), entry.values + kLbSpare);
        else if (extra_ && at < extra_->positions.size()) extra_->positions[at] = from;
    }
    void load(std::size_t at, NamedIoEvent& out) const noexcept
    {
        const auto& entry = events_[at];
        out.identity = entry.identity;
        out.properties = entry.properties;
        out.portIndex = entry.portIndex;
        out.kind = entry.kind;
        out.width = entry.width;
        out.isColor = entry.isColor != 0;
        std::copy_n(entry.values, 16, out.values);
        std::fill_n(out.position, 3, 0.0);
        out.instance = 0;
        if (entry.kind != NamedIoKind::OutputSignal) return;
        auto from = Place{};
        if (entry.width <= kLbSpare)
        {
            std::copy_n(entry.values + kLbSpare, from.size(), from.data());
            std::fill_n(out.values + kLbSpare, from.size(), 0.0);
        }
        else if (extra_ && at < extra_->positions.size()) from = extra_->positions[at];
        out.instance = static_cast<std::uint64_t>(from[0]);
        std::copy_n(from.data() + 1, 3, out.position);
    }
};

}
