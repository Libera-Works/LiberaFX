// The way of a fluid's coarse grid to its readers on the CPU, for the engines (docs/design/field-kinds.md section 7.1). Once a frame, after
// the steps, the engine reduces the fluid into the grid and asks for a copy of it, which arrives two or three frames later. At most
// three are on their way; a frame that finds none free is left out, and nothing ever waits. The placement of the frame travels with
// its grid. The engine only copies the buffer and says when the bytes are there; its calls may come from any thread.
#pragma once

#include "liberafx/engine/Fields/LbFluidField.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace liberafx::gpu {

inline constexpr std::uint32_t kLbFluidReadbackSlots = 3;

class FluidReadback final
{
public:
    struct Counts final
    {
        std::uint32_t deliveries = 0; // the grids that arrived
        std::uint32_t pending = 0;    // on their way
        float fastest = 0;            // speed of the newest grid's fastest cell
    };

    explicit FluidReadback(std::uint32_t cells) : words_(static_cast<std::size_t>(cells) * 4) {}

    // Once a frame after the steps. readers: kLbFluidReadBy... of the last advance. The slot to fill with a copy of this frame's grid,
    // or -1: nothing on the CPU reads it, or all are on their way. domainToEffect: row-major.
    auto begin(std::uint32_t readers, const std::array<double, 16> &domainToEffect) -> int
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        ++frame_;
        if ((readers & kLbFluidReadByCpu) == 0) return -1;
        for (auto index = std::size_t{0}; index < slots_.size(); ++index)
        {
            if (slots_[index].pending) continue;
            slots_[index] = {domainToEffect, frame_, true, false};
            return static_cast<int>(index);
        }
        return -1;
    }

    // The copy could not be asked for.
    void abandon(int slot)
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        if (known(slot)) slots_[static_cast<std::size_t>(slot)].pending = false;
    }

    // The copy of a slot is there: four floats a cell, the velocity and the density. Null or too few: it was lost.
    void arrived(int slot, const float *values, std::size_t count)
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        if (!known(slot)) return;
        auto &from = slots_[static_cast<std::size_t>(slot)];
        if (!std::exchange(from.pending, false) || from.forgotten) return;
        if (!values || count < words_)
        {
            lost_ = true;
            return;
        }
        cells_.assign(values, values + words_);
        domainToEffect_ = from.domainToEffect;
        latency_ = static_cast<int>(frame_ - from.frame);
        fresh_ = true;
        ++deliveries_;
        fastest_ = 0;
        for (auto index = std::size_t{0}; index < words_; index += 4)
            fastest_ = std::max(fastest_, std::sqrt(cells_[index] * cells_[index] + cells_[index + 1] * cells_[index + 1] +
                cells_[index + 2] * cells_[index + 2]));
    }

    // The fluid begins anew: nothing of what it was before arrives any more.
    void forget()
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        for (auto &slot : slots_) slot.forgotten = slot.pending;
        fresh_ = false;
    }

    // The newest grid with its placement, once: take(values, count) copies it to where the caller keeps it, and calls nothing here.
    // latency: the frames that it took.
    template <typename Take>
    auto consume(Take &&take, std::array<double, 16> &domainToEffect, int &latency) -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        if (!fresh_) return false;
        take(static_cast<const float *>(cells_.data()), cells_.size());
        fresh_ = false;
        domainToEffect = domainToEffect_;
        latency = latency_;
        return true;
    }

    // Whether one was lost since the last call: a Flow Map, which stands still, is then made again.
    auto takeLost() -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return std::exchange(lost_, false);
    }

    [[nodiscard]] auto isPending(int slot) const -> bool
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return known(slot) && slots_[static_cast<std::size_t>(slot)].pending;
    }

    [[nodiscard]] auto counts() const -> Counts
    {
        const auto guard = std::lock_guard<std::mutex>(lock_);
        return {deliveries_, static_cast<std::uint32_t>(std::count_if(slots_.begin(), slots_.end(), [](const auto &slot) { return slot.pending; })),
            fastest_};
    }

private:
    struct Slot final
    {
        std::array<double, 16> domainToEffect{};
        std::uint32_t frame = 0;
        bool pending = false;
        bool forgotten = false; // on its way, and of a fluid that has begun anew since
    };

    static auto known(int slot) noexcept -> bool { return slot >= 0 && slot < static_cast<int>(kLbFluidReadbackSlots); }

    mutable std::mutex lock_;
    std::array<Slot, kLbFluidReadbackSlots> slots_{};
    std::size_t words_;
    std::vector<float> cells_;
    std::array<double, 16> domainToEffect_{};
    std::uint32_t frame_ = 0, deliveries_ = 0;
    int latency_ = 0;
    float fastest_ = 0;
    bool fresh_ = false, lost_ = false;
};

} // namespace liberafx::gpu
