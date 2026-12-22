#pragma once
#include <algorithm>
#include <cstddef>
#include <new>
#include <utility>
#include <vector>

// #376: queues of the simulation double when they are full. Nothing can repeat half a step, so none may fail for want of
// room; what may run at once is limited elsewhere (docs/design/limits-and-costs.md).
namespace liberafx::growing_ring {
inline auto grownSize(std::size_t size, std::size_t count, std::size_t more) noexcept -> std::size_t
{
    return std::max({size * 2, count + more, std::size_t{4}});
}
// The `count` items from `head`, `stride` values each, in order at the start of room for `places` items.
template <class T>
auto unrolled(std::vector<T> &from, std::size_t head, std::size_t count, std::size_t places, std::size_t stride = 1) -> std::vector<T>
{
    auto out = std::vector<T>(places * stride);
    const auto size = from.size() / stride;
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto place = (head + index) % size * stride;
        for (auto value = std::size_t{}; value < stride; ++value) out[index * stride + value] = std::move(from[place + value]);
    }
    return out;
}
// Room for `more` items. False: no memory, and nothing changed.
template <class T>
auto makeRoom(std::vector<T> &ring, std::size_t &head, std::size_t count, std::size_t more = 1) noexcept -> bool
{
    if (more <= ring.size() - count) return true;
    try
    {
        auto grown = unrolled(ring, head, count, grownSize(ring.size(), count, more));
        ring.swap(grown);
        head = 0;
        return true;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
// The same for a ring whose items have a row of `stride` values each in a second list.
template <class T, class Row>
auto makeRoom(std::vector<T> &ring, std::vector<Row> &rows, std::size_t stride, std::size_t &head, std::size_t count) noexcept -> bool
{
    if (count < ring.size()) return true;
    try
    {
        auto grown = unrolled(rows, head, count, grownSize(ring.size(), count, 1), stride);
        if (!makeRoom(ring, head, count)) return false;
        rows.swap(grown);
        return true;
    }
    catch (const std::bad_alloc &)
    {
        return false;
    }
}
} // namespace liberafx::growing_ring
