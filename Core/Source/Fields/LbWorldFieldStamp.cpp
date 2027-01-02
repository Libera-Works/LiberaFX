// The number of a Field that says whether it changed (docs/design/fluid-fill.md).
#include "LbWorldFieldStamp.h"

#include "LbWorldField.h"
#include "liberafx/engine/Fields/LbWorldFieldPack.h"

#include <bitset>

namespace liberafx::world_field {
namespace world_field_stamp_detail {

constexpr auto kLbMostFields = std::size_t{256}; // a Field index of a package is 0..255

// Reads the words; what lies outside them makes the whole stamp invalid.
struct Reader final
{
    const std::uint32_t* words;
    std::size_t count;
    std::uint64_t stamp = 14695981039346656037ull;
    std::bitset<kLbMostFields> seen{};

    void add(std::uint32_t word) noexcept { stamp = stampWith(stamp, word); }

    auto block(std::uint64_t at, std::uint64_t size) noexcept -> bool
    {
        if (at > count || size > count - at) return false;
        for (auto index = std::uint64_t{}; index < size; ++index) add(words[at + index]);
        return true;
    }

    // The product of three counts in a row. False: more than the words there are.
    auto cells(std::uint64_t at, std::uint64_t& out) const noexcept -> bool
    {
        if (at + 3 > count) return false;
        out = 1;
        for (auto axis = 0; axis < 3; ++axis)
        {
            out *= words[at + axis];
            if (out > count) return false;
        }
        return true;
    }

    // False: the Field may be another one in every frame.
    auto field(std::uint64_t index) noexcept -> bool
    {
        const auto base = kLbPackHeaderWords + kLbPackFieldWords * index;
        if (index >= kLbMostFields || index >= (words[1] & world_field_pack::kLbFieldCountMask) || base + kLbPackFieldWords > count) return false;
        add(static_cast<std::uint32_t>(index));
        if (seen[index]) return true;
        seen.set(index);
        const auto* row = words + base;
        const auto kind = static_cast<Kind>(row[0]);
        const auto values = [&](std::uint32_t offsets) // all words of the row but the clock and the places of its data
        {
            for (auto word = std::uint32_t{}; word < kLbPackFieldWords; ++word)
                if (word != 17 && ((offsets >> word) & 1u) == 0) add(row[word]);
        };
        constexpr auto data = 1u << 5, linger = 1u << 20;
        switch (kind)
        {
        case Kind::None: return true;
        case Kind::PublishAttractor:
        case Kind::CollectFields:
        {
            values(data | linger);
            if (!block(row[5], std::uint64_t{row[4]} * kLbPackAttractorWords)) return false;
            auto size = std::uint64_t{};
            return row[20] == 0 || (cells(std::uint64_t{row[20]} + 4, size) && block(row[20], 8 + size * 4));
        }
        case Kind::CollectExternal:
            values(data);
            return block(row[5], std::uint64_t{row[4]} * kLbPackShapeWords);
        case Kind::Procedural:
            values(0);
            if ((row[14] & 0x7fffffffu) != 0) add(row[17]); // the pattern moves with the clock
            return true;
        case Kind::Sdf:
        {
            values(data);
            if (!block(row[5], 12 + std::uint64_t{row[4]} * 16)) return false;
            // The distances of a grid stand elsewhere, and their key says which they are.
            for (auto shape = std::uint32_t{}; shape < row[4]; ++shape)
                if (words[row[5] + 12 + std::size_t{shape} * 16 + 3] != 0)
                {
                    add(world_field_pack::stillWords(words, count).key);
                    break;
                }
            return true;
        }
        case Kind::Composite:
        {
            values(data);
            if (row[7] != 0) return false; // Carry follows a flow
            if (!block(row[5], std::uint64_t{row[4]} * 4) || !field(row[6])) return false;
            for (auto step = std::uint32_t{}; step < row[4]; ++step)
            {
                const auto* at = words + row[5] + std::size_t{step} * 4;
                if (!field(at[1]) || (at[2] != kLbNoField && !field(at[2]))) return false;
            }
            return true;
        }
        default: return false;
        }
    }
};

} // namespace world_field_stamp_detail

auto stampOf(const std::uint32_t* words, std::size_t count, std::int64_t field) noexcept -> std::uint64_t
{
    if (!words || count < kLbPackHeaderWords || words[0] != kLbPackMagic || field < 0) return 0;
    auto reader = world_field_stamp_detail::Reader{words, count};
    // The effect in the world, and the offset of its Fields.
    for (auto word = std::size_t{2}; word < 26; ++word) reader.add(words[word]);
    for (auto word = std::size_t{28}; word < 31; ++word) reader.add(words[word]);
    return reader.field(static_cast<std::uint64_t>(field)) ? reader.stamp : 0;
}

} // namespace liberafx::world_field
