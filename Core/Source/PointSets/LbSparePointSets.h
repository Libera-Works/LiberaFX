#pragma once
#include "liberafx/engine/Host/LbKeptLists.h"
#include "liberafx/engine/PointSets/LbPointSet.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace liberafx::point_set {
// #388: the sets that a source is filled into in every frame: the one that readers have now and the one before it. When no reader
// holds the older one any more, the next frame is written into its memory. A set that was at most a quarter full in
// kLbSpareFrames frames in a row gives its memory back (docs/design/limits-and-costs.md).
class SparePointSets final
{
public:
    // An empty set that nobody else holds. Throws std::bad_alloc.
    auto take() -> std::shared_ptr<PointSet>
    {
        auto *place = &places_[0];
        for (auto &item : places_)
        {
            auto &set = item.set;
            if (!set || set.use_count() != 1)
            {
                if (!set) place = &item;
                continue;
            }
            std::atomic_thread_fence(std::memory_order_acquire); // the last reader may have been another thread
            const auto kept = set->keptPoints();
            const auto wide = kept * kLbPointBytes > kLbKeptBytes && set->count(Domain::Point) <= kept / 4;
            item.uses = wide ? item.uses + 1 : 0;
            if (item.uses < kLbSpareFrames / 2) // each of the two is filled in every second frame
            {
                set->reuse();
                return set;
            }
            place = &item;
            break;
        }
        auto made = std::make_shared<PointSet>();
        *place = {made, 0};
        return made;
    }

private:
    static constexpr std::size_t kLbPointBytes = 72; // the built-in columns
    struct Place final
    {
        std::shared_ptr<PointSet> set;
        std::uint32_t uses = 0; // in a row, in which it was wide
    };
    std::array<Place, 2> places_;
};
} // namespace liberafx::point_set
