#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

// #388: lists that are filled anew in every frame and keep their memory in between, so a frame like the last one takes none.
// They give it back: when one of them was at most a quarter full in kLbSpareFrames frames in a row, those that are so wide let
// their memory go and take what they need again (docs/design/limits-and-costs.md). Small lists stay.
namespace liberafx {
inline constexpr std::uint32_t kLbSpareFrames = 120;
inline constexpr std::size_t kLbKeptBytes = 4096;

class KeptLists final
{
public:
    // Before the lists are filled again: they hold what the last frame used, and are empty afterwards. True when the wide ones
    // gave their memory back: lists of the caller that are empty at this point (a second buffer) go with them.
    template <class... T>
    auto reuse(std::vector<T> &...lists) noexcept -> bool
    {
        const auto wide = (spare(lists) || ...);
        frames_ = wide ? frames_ + 1 : 0;
        const auto give = frames_ >= kLbSpareFrames;
        (empty(lists, give), ...);
        if (give) frames_ = 0;
        return give;
    }

private:
    template <class T>
    static auto spare(const std::vector<T> &list) noexcept -> bool
    {
        return list.capacity() * sizeof(T) > kLbKeptBytes && list.size() <= list.capacity() / 4;
    }
    template <class T>
    static void empty(std::vector<T> &list, bool give) noexcept
    {
        if (give && spare(list)) std::vector<T>{}.swap(list);
        else list.clear();
    }
    std::uint32_t frames_ = 0;
};
} // namespace liberafx
