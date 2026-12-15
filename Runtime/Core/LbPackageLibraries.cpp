#include "LbPackageLibraries.h"

#include "liberafx/gpu/LbGpuPayload.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <mutex>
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

auto hexValue(char digit) -> std::uint8_t
{
    return static_cast<std::uint8_t>(digit <= '9' ? digit - '0' : digit - 'a' + 10);
}

// The registry: hard payloads weakly (their packages hold them), soft libraries with a registration count.
struct Registry final {
    std::mutex mutex;
    std::map<std::array<std::uint8_t, 16>, std::weak_ptr<const std::vector<std::uint8_t>>> hard;
    std::map<std::array<std::uint8_t, 16>, std::pair<Payload, std::uint32_t>> soft;
};

auto registry() -> Registry&
{
    static Registry instance;
    return instance;
}

constexpr std::uint32_t kLbLibraryContainerVersion = 1u;
constexpr std::uint32_t kLbLibraryMaxNameBytes = 1024u;

} // namespace detail

auto key(std::uint8_t kind, const std::uint8_t* payload, std::size_t size) -> std::array<std::uint8_t, 16>
{
    auto hashed = std::vector<std::uint8_t>{};
    hashed.reserve(size + 1);
    hashed.push_back(kind);
    if (size != 0) hashed.insert(hashed.end(), payload, payload + size);
    const auto digest = gpu_payload::sha256Hex(hashed.data(), hashed.size());
    auto result = std::array<std::uint8_t, 16>{};
    for (auto index = std::size_t{}; index < result.size(); ++index)
        result[index] = static_cast<std::uint8_t>((detail::hexValue(digest[index * 2]) << 4) | detail::hexValue(digest[index * 2 + 1]));
    return result;
}

auto validEntries(const std::vector<Entry>& entries) -> bool
{
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (entry.soft != entry.payload.empty() || (entry.soft && entry.kind != kLbPackageLibraryPointSet)) return false;
        if (!entry.soft && key(entry.kind, entry.payload.data(), entry.payload.size()) != entry.key) return false;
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
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (entry.kind == kLbPackageLibrarySpriteAnimation)
        {
            if (!used[index]) return false;
        }
        else if (entry.soft) package.softLibraries.push_back(entry.key);
        else package.pointSetLibraries.push_back(hold(entry.key, entry.payload));
    }
    return true;
}

auto find(const std::array<std::uint8_t, 16>& key) -> Payload
{
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    if (const auto found = registry.soft.find(key); found != registry.soft.end()) return found->second.first;
    if (const auto found = registry.hard.find(key); found != registry.hard.end()) return found->second.lock();
    return nullptr;
}

auto hold(const std::array<std::uint8_t, 16>& key, std::vector<std::uint8_t> payload) -> Payload
{
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    auto& slot = registry.hard[key];
    if (auto known = slot.lock()) return known;
    // Drop the keys of packages that are gone before adding one.
    for (auto item = registry.hard.begin(); item != registry.hard.end();)
        item = item->second.expired() && item->first != key ? registry.hard.erase(item) : std::next(item);
    auto held = std::make_shared<const std::vector<std::uint8_t>>(std::move(payload));
    registry.hard[key] = held;
    return held;
}

auto readContainer(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool
{
    if (!bytes) return false;
    auto at = std::size_t{};
    auto readU32 = [&](std::uint32_t& value) {
        if (size - at < 4) return false;
        value = static_cast<std::uint32_t>(bytes[at]) | (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes[at + 2]) << 16) | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
        at += 4;
        return true;
    };
    auto version = std::uint32_t{};
    if (size < 4 || std::memcmp(bytes, "LFXL", 4) != 0) return false;
    at = 4;
    if (!readU32(version) || version != detail::kLbLibraryContainerVersion || size - at < 16) return false;
    std::copy_n(bytes + at, 16, out.id.begin());
    at += 16;
    auto nameLength = std::uint32_t{};
    if (!readU32(nameLength) || nameLength == 0 || nameLength > detail::kLbLibraryMaxNameBytes || size - at < nameLength) return false;
    out.name.assign(reinterpret_cast<const char*>(bytes + at), nameLength);
    at += nameLength;
    if (size - at < 12 || bytes[at] != kLbPackageLibraryPointSet || bytes[at + 1] != 0 || bytes[at + 2] != 0 || bytes[at + 3] != 0)
        return false;
    out.kind = bytes[at];
    at += 4;
    out.revision = 0;
    for (auto index = 0u; index < 8u; ++index) out.revision |= static_cast<std::uint64_t>(bytes[at + index]) << (8u * index);
    at += 8;
    auto length = std::uint32_t{};
    if (!readU32(length) || length == 0 || length > kLbPackageMaxLibraryPayloadBytes || size - at != length) return false;
    out.payload.assign(bytes + at, bytes + size);
    out.key = key(out.kind, out.payload.data(), out.payload.size());
    return true;
}

auto registerContainer(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool
{
    auto container = Container{};
    if (!readContainer(bytes, size, container)) return false;
    key = container.key;
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    auto& slot = registry.soft[key];
    if (!slot.first) slot.first = std::make_shared<const std::vector<std::uint8_t>>(std::move(container.payload));
    ++slot.second;
    return true;
}

auto unregisterKey(const std::array<std::uint8_t, 16>& key) -> bool
{
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    const auto found = registry.soft.find(key);
    if (found == registry.soft.end()) return false;
    if (--found->second.second == 0) registry.soft.erase(found);
    return true;
}

auto missing(const SpawnablePackage& package) -> std::uint32_t
{
    auto count = std::uint32_t{};
    for (const auto& item : package.softLibraries)
        if (!find(item)) ++count;
    return count;
}

} // namespace liberafx::package_libraries

#include "liberafx/LbLibraries.h"

namespace liberafx {

auto readLibraryFile(const std::uint8_t* bytes, std::size_t size, LibraryFileInfo& info) -> bool
{
    auto container = package_libraries::Container{};
    if (!package_libraries::readContainer(bytes, size, container)) return false;
    info.id = container.id;
    info.key = container.key;
    info.name = std::move(container.name);
    info.revision = container.revision;
    return true;
}

auto registerLibraryFile(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool
{
    return package_libraries::registerContainer(bytes, size, key);
}

auto unregisterLibrary(const std::array<std::uint8_t, 16>& key) -> bool
{
    return package_libraries::unregisterKey(key);
}

auto missingLibraries(const SpawnablePackage& package) -> std::uint32_t
{
    return package_libraries::missing(package);
}

} // namespace liberafx
