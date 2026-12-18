// #141: asset overrides through the C ABI (liberafx/LbInteropAssetOverrides.h): stamping, register with the engine's
// asset check, the copy an engine makes before it creates a host, list, revoke; and the Live Game engine table's
// hasAsset member (a table that ends before it is still accepted).
#include "liberafx/LbFormatVersions.h"
#include "liberafx/LbInteropAssetOverrides.h"
#include "liberafx/LbInteropLiveGame.h"
#include "liberafx/LbInteropPackage.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

void put(std::uint8_t* destination, std::uint64_t value, int size)
{
    for (auto index = 0; index < size; ++index) destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

auto package(const char* engine) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(70, 0);
    std::memcpy(bytes.data(), "LFXP", 4);
    put(bytes.data() + 4, liberafx::formatVersions::kLbSpawnablePackageBinary, 2);
    put(bytes.data() + 6, 24, 2);
    put(bytes.data() + 16, liberafx::formatVersions::kLbSpawnablePackage, 4);
    const auto length = std::strlen(engine);
    put(bytes.data() + 24, length, 4);
    bytes.insert(bytes.begin() + 28, engine, engine + length);
    put(bytes.data() + 8, bytes.size(), 8);
    return bytes;
}

auto stamp(const std::vector<std::uint8_t>& bytes, const std::uint8_t* asset) -> std::vector<std::uint8_t>
{
    auto size = std::uint64_t{};
    require(libera_package_with_asset_id(bytes.data(), bytes.size(), asset, nullptr, 0, &size) == LIBERA_INSUFFICIENT_WORK);
    auto out = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    require(libera_package_with_asset_id(bytes.data(), bytes.size(), asset, out.data(), size, &size) == LIBERA_OK);
    return out;
}

int askedAssets = 0;
uint32_t LIBERA_INTEROP_CALL anyAsset(void*, uint32_t, const uint8_t*, uint64_t) { ++askedAssets; return 1; }

int32_t LIBERA_INTEROP_CALL create(void*, const uint8_t*, uint64_t, uint32_t, uint64_t* out, char*, uint64_t)
{
    *out = 1;
    return LIBERA_OK;
}
int32_t LIBERA_INTEROP_CALL finishPlayback(void*, uint64_t, double) { return LIBERA_OK; }
uint32_t LIBERA_INTEROP_CALL finished(void*, uint64_t) { return 0; }
uint32_t LIBERA_INTEROP_CALL renderCount(void*, uint64_t) { return 0; }
void LIBERA_INTEROP_CALL release(void*, uint64_t) {}

} // namespace

int main()
{
    std::uint8_t asset[16], other[16];
    for (auto index = 0; index < 16; ++index) {
        asset[index] = static_cast<std::uint8_t>(0x41 + index);
        other[index] = static_cast<std::uint8_t>(0x61 + index);
    }
    const auto original = stamp(package(""), asset);
    const auto transferred = stamp(package("MyEngine"), asset);

    // The package info names the asset.
    auto info = LiberaPackageInfo{};
    info.structSize = sizeof(info);
    require(libera_package_read_info(original.data(), original.size(), &info) == LIBERA_OK &&
        std::memcmp(info.assetId, asset, 16) == 0);
    const auto plain = package("");
    require(libera_package_read_info(plain.data(), plain.size(), &info) == LIBERA_OK && info.assetId[0] == 0);
    auto count = std::uint32_t{};
    require(libera_package_engine_asset_count(plain.data(), plain.size(), &count) == LIBERA_OK && count == 0);

    // No override yet: the engine plays its own bytes.
    auto revision = std::uint64_t{}, size = std::uint64_t{};
    require(libera_asset_override_count(&count, &revision) == LIBERA_OK && count == 0);
    require(libera_asset_override_copy_for_package(original.data(), original.size(), nullptr, 0, &size) ==
        LIBERA_NODE_NOT_FOUND && size == 0);
    require(libera_asset_override_copy_for_package(plain.data(), 10, nullptr, 0, &size) == LIBERA_INVALID_BINARY);

    // Register: refused for another engine, with the reason; accepted for this one.
    std::uint8_t registered[16]{};
    char error[512];
    auto errorBytes = std::uint64_t{};
    const auto engine = std::string("OtherEngine");
    require(libera_asset_override_register(transferred.data(), transferred.size(),
        reinterpret_cast<const uint8_t*>(engine.data()), engine.size(), nullptr, 0, anyAsset, nullptr, registered,
        reinterpret_cast<uint8_t*>(error), sizeof(error), &errorBytes) == LIBERA_UNSUPPORTED_BINARY && errorBytes > 0 &&
        std::string(error, static_cast<std::size_t>(errorBytes)).find("MyEngine") != std::string::npos);
    const auto mine = std::string("MyEngine"), label = std::string("magic.fire");
    require(libera_asset_override_register(transferred.data(), transferred.size(),
        reinterpret_cast<const uint8_t*>(mine.data()), mine.size(), reinterpret_cast<const uint8_t*>(label.data()),
        label.size(), anyAsset, nullptr, registered, reinterpret_cast<uint8_t*>(error), sizeof(error), &errorBytes) ==
        LIBERA_OK && errorBytes == 0 && std::memcmp(registered, asset, 16) == 0 && askedAssets == 0);
    require(libera_asset_override_count(&count, &revision) == LIBERA_OK && count == 1 && revision >= 1);

    // The engine's copy before it creates a host: size query, short buffer, then the override bytes.
    require(libera_asset_override_copy_for_package(original.data(), original.size(), nullptr, 0, &size) ==
        LIBERA_INSUFFICIENT_WORK && size == transferred.size());
    auto copy = std::vector<std::uint8_t>(static_cast<std::size_t>(size));
    require(libera_asset_override_copy_for_package(original.data(), original.size(), copy.data(), size - 1, &size) ==
        LIBERA_INSUFFICIENT_WORK);
    require(libera_asset_override_copy_for_package(original.data(), original.size(), copy.data(), copy.size(), &size) ==
        LIBERA_OK && copy == transferred);
    require(libera_asset_override_copy(asset, copy.data(), copy.size(), &size) == LIBERA_OK && copy == transferred);
    require(libera_asset_override_copy(other, nullptr, 0, &size) == LIBERA_NODE_NOT_FOUND);

    // List.
    auto entry = LiberaAssetOverrideInfo{};
    entry.structSize = sizeof(entry);
    char text[64];
    auto textBytes = std::uint64_t{};
    require(libera_asset_override_info(0, &entry, reinterpret_cast<uint8_t*>(text), sizeof(text), &textBytes) ==
        LIBERA_OK && std::memcmp(entry.assetId, asset, 16) == 0 && entry.byteCount == transferred.size() &&
        std::string(text, static_cast<std::size_t>(textBytes)) == label);
    require(libera_asset_override_info(1, &entry, nullptr, 0, &textBytes) == LIBERA_NODE_NOT_FOUND);

    // Revoke.
    require(libera_asset_override_revoke(other) == LIBERA_NODE_NOT_FOUND);
    require(libera_asset_override_revoke(asset) == LIBERA_OK);
    require(libera_asset_override_copy_for_package(original.data(), original.size(), nullptr, 0, &size) ==
        LIBERA_NODE_NOT_FOUND);
    auto removed = std::uint32_t{9};
    require(libera_asset_override_revoke_all(&removed) == LIBERA_OK && removed == 0);

    // The Live Game engine table: hasAsset is optional, and a table ending before it is still accepted.
    auto table = LiberaLiveGameEngine{};
    table.structSize = static_cast<uint32_t>(offsetof(LiberaLiveGameEngine, hasAsset));
    table.create = create;
    table.finish = finishPlayback;
    table.finished = finished;
    table.renderCount = renderCount;
    table.release = release;
    LiberaLiveGameHandle game = nullptr;
    require(libera_live_game_create(nullptr, &table, &game) == LIBERA_OK && game);
    libera_live_game_destroy(game);
    table.structSize = sizeof(table);
    table.hasAsset = anyAsset;
    require(libera_live_game_create(nullptr, &table, &game) == LIBERA_OK && game);
    libera_live_game_destroy(game);
    table.structSize = static_cast<uint32_t>(offsetof(LiberaLiveGameEngine, ready));
    require(libera_live_game_create(nullptr, &table, &game) == LIBERA_INVALID_ARGUMENT);

    std::puts("interop asset overrides: stamp, register, copy, list, revoke, engine table");
    return 0;
}
