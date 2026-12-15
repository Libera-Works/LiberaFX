#include "LbPackageLibraries.h"

#include "liberafx/gpu/LbGpuPayload.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace liberafx::package_libraries {

namespace detail {

constexpr std::string_view kLbLibraryReference = "{\"$library\":\"";

auto hexDigit(std::uint8_t value) -> char
{
    return static_cast<char>(value < 10 ? '0' + value : 'a' + (value - 10));
}

auto keyHex(const std::array<std::uint8_t, 16>& key) -> std::string
{
    auto text = std::string(32, '0');
    for (auto index = std::size_t{}; index < key.size(); ++index)
    {
        text[index * 2] = hexDigit(static_cast<std::uint8_t>(key[index] >> 4));
        text[index * 2 + 1] = hexDigit(static_cast<std::uint8_t>(key[index] & 15u));
    }
    return text;
}

} // namespace detail

auto validEntries(const std::vector<Entry>& entries) -> bool
{
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        auto hashed = std::vector<std::uint8_t>{};
        hashed.reserve(entry.payload.size() + 1);
        hashed.push_back(entry.kind);
        hashed.insert(hashed.end(), entry.payload.begin(), entry.payload.end());
        const auto digest = gpu_payload::sha256Hex(hashed.data(), hashed.size());
        if (digest.compare(0, 32, detail::keyHex(entry.key)) != 0) return false;
        for (auto other = std::size_t{}; other < index; ++other)
            if (entries[other].key == entry.key) return false;
    }
    return true;
}

auto expandBlob(const std::vector<Entry>& entries, std::vector<std::uint8_t>& json, std::vector<bool>& used) -> bool
{
    const auto text = std::string_view(reinterpret_cast<const char*>(json.data()), json.size());
    if (text.find(detail::kLbLibraryReference) == std::string_view::npos) return true;
    auto keys = std::vector<std::string>{};
    keys.reserve(entries.size());
    for (const auto& entry : entries) keys.push_back(detail::keyHex(entry.key));
    auto result = std::vector<std::uint8_t>{};
    result.reserve(json.size());
    auto copied = std::size_t{};
    auto at = text.find(detail::kLbLibraryReference);
    while (at != std::string_view::npos)
    {
        const auto hexStart = at + detail::kLbLibraryReference.size();
        if (hexStart + 34 > text.size() || text[hexStart + 32] != '"' || text[hexStart + 33] != '}') return false;
        const auto hex = text.substr(hexStart, 32);
        const auto found = std::find(keys.begin(), keys.end(), hex);
        if (found == keys.end()) return false;
        const auto index = static_cast<std::size_t>(found - keys.begin());
        if (entries[index].kind != kLbPackageLibrarySpriteAnimation) return false;
        used[index] = true;
        result.insert(result.end(), json.begin() + static_cast<std::ptrdiff_t>(copied), json.begin() + static_cast<std::ptrdiff_t>(at));
        result.insert(result.end(), entries[index].payload.begin(), entries[index].payload.end());
        copied = hexStart + 34;
        at = text.find(detail::kLbLibraryReference, copied);
    }
    result.insert(result.end(), json.begin() + static_cast<std::ptrdiff_t>(copied), json.end());
    json = std::move(result);
    return true;
}

auto expand(const std::vector<Entry>& entries, SpawnablePackage& package) -> bool
{
    auto used = std::vector<bool>(entries.size(), false);
    if (!expandBlob(entries, package.rootRenderConfiguration, used) ||
        !expandBlob(entries, package.rootGpuProgramsJson, used))
        return false;
    for (auto& item : package.templates)
        if (!expandBlob(entries, item.renderConfiguration, used) || !expandBlob(entries, item.gpuProgramsJson, used))
            return false;
    return std::all_of(used.begin(), used.end(), [](bool value) { return value; });
}

} // namespace liberafx::package_libraries
