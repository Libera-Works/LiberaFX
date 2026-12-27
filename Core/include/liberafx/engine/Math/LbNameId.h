#pragma once

// #593: a name as a number, so that nothing compares or copies text while an effect runs. The number is the 64-bit FNV-1a
// hash of the exact UTF-8 bytes: the same in every engine and in every run. Twin: Editor/Models/Graph/NameId.cs.
//
// Two different names can have one number. Where names meet the first time, their texts are compared once: the converter and
// the load of a program refuse two names of one program with the same number. The number is not stored in a file; the text
// stays for the log and the UI.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>

namespace liberafx
{
namespace name_id_detail
{
inline constexpr auto kLbOffset = std::uint64_t{14695981039346656037ull};
inline constexpr auto kLbPrime = std::uint64_t{1099511628211ull};
} // namespace name_id_detail

// The hash of bytes, and how it goes on with one more byte. Known answers: NameIdTests.cpp.
constexpr auto hashByte(std::uint64_t hash, std::uint8_t byte) noexcept -> std::uint64_t
{
    return (hash ^ byte) * name_id_detail::kLbPrime;
}
constexpr auto hashBytes(const std::uint8_t* bytes, std::size_t count,
                         std::uint64_t hash = name_id_detail::kLbOffset) noexcept -> std::uint64_t
{
    for (auto index = std::size_t{}; index < count; ++index) hash = hashByte(hash, bytes[index]);
    return hash;
}
constexpr auto hashText(std::string_view text, std::uint64_t hash = name_id_detail::kLbOffset) noexcept -> std::uint64_t
{
    for (const auto character : text) hash = hashByte(hash, static_cast<std::uint8_t>(character));
    return hash;
}

// 0: no name.
struct NameId final
{
    std::uint64_t value = 0;

    constexpr NameId() noexcept = default;
    constexpr explicit NameId(std::string_view name) noexcept : value(name.empty() ? 0 : hashText(name)) {}
    // Not explicit: a call that takes a name takes the number, and a text becomes one on its way in. null: no name.
    constexpr NameId(const char* name) noexcept : NameId(name ? std::string_view(name) : std::string_view()) {}
    static constexpr auto of(std::uint64_t value) noexcept -> NameId
    {
        auto id = NameId{};
        id.value = value;
        return id;
    }

    constexpr explicit operator bool() const noexcept { return value != 0; }
    friend constexpr auto operator==(NameId a, NameId b) noexcept -> bool { return a.value == b.value; }
    friend constexpr auto operator!=(NameId a, NameId b) noexcept -> bool { return a.value != b.value; }
    friend constexpr auto operator<(NameId a, NameId b) noexcept -> bool { return a.value < b.value; }
};
} // namespace liberafx

template <> struct std::hash<liberafx::NameId>
{
    auto operator()(liberafx::NameId id) const noexcept -> std::size_t { return static_cast<std::size_t>(id.value); }
};
