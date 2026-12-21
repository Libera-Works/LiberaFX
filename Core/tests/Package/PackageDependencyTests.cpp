// #203: a package's dependency table (docs/design/dependency-graph.md §7) is read by the Core loader and through the C ABI
// (libera_package_read_info's dependencyCount, libera_package_read_dependency); malformed tables are refused; stamping an
// asset identity keeps the table and every other header flag (the identity stays the last 16 bytes).
#include "liberafx/LbFormatVersions.h"
#include "liberafx/LbInteropAssetOverrides.h"
#include "liberafx/LbInteropPackage.h"
#include "../TestCheck.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define require(...) LIBERAFX_CHECK(__VA_ARGS__)

namespace liberafx_package_dependency_tests {

void put(std::uint8_t* destination, std::uint64_t value, int size)
{
    for (auto index = 0; index < size; ++index) destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

void append(std::vector<std::uint8_t>& bytes, std::uint64_t value, int size)
{
    const auto at = bytes.size();
    bytes.resize(at + static_cast<std::size_t>(size));
    put(bytes.data() + at, value, size);
}

void entry(std::vector<std::uint8_t>& bytes, std::uint8_t kind, std::uint8_t strength, std::uint8_t category,
    std::uint8_t idByte, const std::string& name)
{
    bytes.insert(bytes.end(), {kind, strength, category, 0});
    for (auto index = 0; index < 16; ++index) bytes.push_back(idByte);
    append(bytes, name.size(), 4);
    bytes.insert(bytes.end(), name.begin(), name.end());
}

// The empty package of InteropPackageInfoTests (header, empty body, root keep-alive flag), plus header flags and
// the blocks they announce: a fixed-step block (flag 2) and then the dependency table (flag 16).
auto package(bool fixedStep, const std::vector<std::uint8_t>& table) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(70, 0);
    std::memcpy(bytes.data(), "LFXP", 4);
    put(bytes.data() + 4, liberafx::formatVersions::kLbSpawnablePackageBinary, 2);
    put(bytes.data() + 6, 24, 2);
    put(bytes.data() + 16, liberafx::formatVersions::kLbSpawnablePackage, 4);
    put(bytes.data() + 20, (fixedStep ? 2u : 0u) | (table.empty() ? 0u : 16u), 4);
    if (fixedStep)
    {
        append(bytes, 60, 2);
        bytes.push_back(4);
    }
    bytes.insert(bytes.end(), table.begin(), table.end());
    put(bytes.data() + 8, bytes.size(), 8);
    return bytes;
}

auto table() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>{};
    append(bytes, 3, 4);
    entry(bytes, LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT, LIBERA_DEPENDENCY_HARD, LIBERA_DEPENDENCY_CHANNEL_NONE, 0x11, "Spark");
    entry(bytes, LIBERA_PACKAGE_DEPENDENCY_READ, LIBERA_DEPENDENCY_SOFT, LIBERA_DEPENDENCY_CHANNEL_PARTICLES, 0, "Ki.Goku");
    entry(bytes, LIBERA_PACKAGE_DEPENDENCY_PUBLISH, LIBERA_DEPENDENCY_SOFT, LIBERA_DEPENDENCY_CHANNEL_FIELDS, 0, "Wind");
    return bytes;
}

auto dependencyCount(const std::vector<std::uint8_t>& bytes) -> std::uint32_t
{
    auto info = LiberaPackageInfo{};
    info.structSize = sizeof(info);
    require(libera_package_read_info(bytes.data(), bytes.size(), &info) == LIBERA_OK);
    return info.dependencyCount;
}

}

int main()
{
    using namespace liberafx_package_dependency_tests;
    require(dependencyCount(package(false, {})) == 0);

    const auto plain = package(true, table());
    require(dependencyCount(plain) == 3);
    auto item = LiberaPackageDependency{};
    item.structSize = sizeof(item);
    require(libera_package_read_dependency(plain.data(), plain.size(), 0, &item) == LIBERA_OK);
    require(item.kind == LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT && item.strength == LIBERA_DEPENDENCY_HARD);
    require(item.id[0] == 0x11 && item.id[15] == 0x11 && item.nameLength == 5 && std::strcmp(item.name, "Spark") == 0);
    require(libera_package_read_dependency(plain.data(), plain.size(), 1, &item) == LIBERA_OK);
    require(item.kind == LIBERA_PACKAGE_DEPENDENCY_READ && item.category == LIBERA_DEPENDENCY_CHANNEL_PARTICLES);
    require(item.id[0] == 0 && std::strcmp(item.name, "Ki.Goku") == 0);
    require(libera_package_read_dependency(plain.data(), plain.size(), 2, &item) == LIBERA_OK);
    require(item.kind == LIBERA_PACKAGE_DEPENDENCY_PUBLISH && item.category == LIBERA_DEPENDENCY_CHANNEL_FIELDS);
    require(libera_package_read_dependency(plain.data(), plain.size(), 3, &item) == LIBERA_INVALID_ARGUMENT);
    require(libera_package_read_dependency(plain.data(), plain.size(), 0, nullptr) == LIBERA_INVALID_ARGUMENT);

    // An older host's shorter struct gets only the fields that fit.
    auto shortItem = LiberaPackageDependency{};
    std::memset(&shortItem, 0xCD, sizeof(shortItem));
    shortItem.structSize = offsetof(LiberaPackageDependency, nameLength);
    require(libera_package_read_dependency(plain.data(), plain.size(), 1, &shortItem) == LIBERA_OK);
    require(shortItem.kind == LIBERA_PACKAGE_DEPENDENCY_READ && shortItem.nameLength == 0xCDCDCDCDu);

    // Malformed tables: empty, an unknown kind, a reserved byte, a name over 512 bytes, a truncated entry.
    auto empty = std::vector<std::uint8_t>{};
    append(empty, 0, 4);
    require(libera_package_read_dependency(package(false, empty).data(), package(false, empty).size(), 0, &item) == LIBERA_INVALID_BINARY);
    auto unknown = table();
    unknown[4] = 9;
    const auto badKind = package(false, unknown);
    require(libera_package_read_dependency(badKind.data(), badKind.size(), 0, &item) == LIBERA_INVALID_BINARY);
    auto reserved = table();
    reserved[7] = 1;
    const auto badReserved = package(false, reserved);
    require(libera_package_read_dependency(badReserved.data(), badReserved.size(), 0, &item) == LIBERA_INVALID_BINARY);
    auto longName = std::vector<std::uint8_t>{};
    append(longName, 1, 4);
    entry(longName, LIBERA_PACKAGE_DEPENDENCY_READ, LIBERA_DEPENDENCY_SOFT, LIBERA_DEPENDENCY_CHANNEL_FIELDS, 0, std::string(513, 'a'));
    const auto badName = package(false, longName);
    require(libera_package_read_dependency(badName.data(), badName.size(), 0, &item) == LIBERA_INVALID_BINARY);
    auto truncated = table();
    truncated.resize(truncated.size() - 2);
    const auto badLength = package(false, truncated);
    require(libera_package_read_dependency(badLength.data(), badLength.size(), 0, &item) == LIBERA_INVALID_BINARY);

    // Stamping an identity keeps the fixed-step block, the table and their flags; removing it does too.
    std::uint8_t asset[16];
    for (auto index = 0; index < 16; ++index) asset[index] = static_cast<std::uint8_t>(0xA0 + index);
    auto size = std::uint64_t{};
    require(libera_package_with_asset_id(plain.data(), plain.size(), asset, nullptr, 0, &size) == LIBERA_INSUFFICIENT_WORK);
    auto stamped = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    require(libera_package_with_asset_id(plain.data(), plain.size(), asset, stamped.data(), size, &size) == LIBERA_OK);
    require(stamped.size() == plain.size() + 16 && dependencyCount(stamped) == 3);
    auto info = LiberaPackageInfo{};
    info.structSize = sizeof(info);
    require(libera_package_read_info(stamped.data(), stamped.size(), &info) == LIBERA_OK);
    require(std::memcmp(info.assetId, asset, 16) == 0);
    std::uint8_t none[16] = {};
    require(libera_package_with_asset_id(stamped.data(), stamped.size(), none, nullptr, 0, &size) == LIBERA_INSUFFICIENT_WORK);
    auto removed = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    require(libera_package_with_asset_id(stamped.data(), stamped.size(), none, removed.data(), size, &size) == LIBERA_OK);
    require(removed == plain);
    std::puts("package dependency tests passed");
    return 0;
}
