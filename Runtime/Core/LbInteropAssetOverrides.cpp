// #141 asset overrides through the C ABI (liberafx/LbInteropAssetOverrides.h).
#include "liberafx/LbInteropAssetOverrides.h"
#include "liberafx/LbInteropLiveGame.h"
#include "liberafx/LbInteropPackage.h"
#include "liberafx/host/LbAssetOverrides.h"
#include "LbInteropInternal.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>

using liberafx::interop_detail::toLiberaResult;
using namespace liberafx::host;

static_assert(sizeof(LiberaAssetOverrideInfo) == 40 && offsetof(LiberaAssetOverrideInfo, byteCount) == 24);
static_assert(offsetof(LiberaPackageInfo, assetId) == 92 && sizeof(LiberaPackageInfo) == 108);
static_assert(offsetof(LiberaLiveGameEngine, hasAsset) == 8 + 9 * sizeof(void*));
static_assert(LIBERA_ENGINE_ASSET_MODEL == static_cast<int>(EngineAssetKind::Model) &&
    LIBERA_ENGINE_ASSET_TEXTURE == static_cast<int>(EngineAssetKind::Texture) &&
    LIBERA_ENGINE_ASSET_MATERIAL == static_cast<int>(EngineAssetKind::Material));

namespace interop_asset_overrides_detail {

template <class Function>
auto guarded(Function function) noexcept -> LiberaResult
{
    try {
        return function();
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

auto copyBytes(const std::uint8_t* data, std::size_t size, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount) -> LiberaResult
{
    *outByteCount = size;
    if (size == 0) return LIBERA_OK;
    if (!destination || capacity < size) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, data, size);
    return LIBERA_OK;
}

auto copyOverride(const std::shared_ptr<const AssetOverride>& found, uint8_t* destination, uint64_t capacity,
    uint64_t* outByteCount) -> LiberaResult
{
    if (!found) {
        *outByteCount = 0;
        return LIBERA_NODE_NOT_FOUND;
    }
    return copyBytes(found->bytes.data(), found->bytes.size(), destination, capacity, outByteCount);
}

auto asset(const uint8_t* bytes) -> AssetId
{
    auto result = AssetId{};
    std::memcpy(result.data(), bytes, result.size());
    return result;
}

auto view(const uint8_t* text, uint64_t length) -> std::string_view
{
    return {reinterpret_cast<const char*>(text), static_cast<std::size_t>(length)};
}

// The snapshot libera_asset_override_info reads: index 0 takes a new one.
std::mutex listedGate;
std::vector<AssetOverrideInfo> listed;

auto engineAssets(const uint8_t* package, uint64_t byteCount, std::vector<EngineAssetReference>& out) -> LiberaResult
{
    if (!package || byteCount == 0 || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return toLiberaResult(packageEngineAssets(package, static_cast<std::size_t>(byteCount), out));
}

} // namespace interop_asset_overrides_detail
using namespace interop_asset_overrides_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_count(uint32_t* outCount, uint64_t* outRevision)
{
    if (!outCount || !outRevision) return LIBERA_INVALID_ARGUMENT;
    auto& registry = processAssetOverrides();
    *outCount = static_cast<uint32_t>(registry.size());
    *outRevision = registry.revision();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_copy_for_package(const uint8_t* package,
    uint64_t packageByteCount, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!package || !outByteCount || packageByteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto id = AssetId{};
        if (packageAssetId(package, static_cast<std::size_t>(packageByteCount), id) != liberafx::Result::Ok) {
            *outByteCount = 0;
            return LIBERA_INVALID_BINARY;
        }
        return copyOverride(processAssetOverrides().find(id), destination, capacity, outByteCount);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_copy(const uint8_t* assetId, uint8_t* destination,
    uint64_t capacity, uint64_t* outByteCount)
{
    if (!assetId || !outByteCount) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        return copyOverride(processAssetOverrides().find(asset(assetId)), destination, capacity, outByteCount);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_register(const uint8_t* package, uint64_t byteCount,
    const uint8_t* engine, uint64_t engineLength, const uint8_t* label, uint64_t labelLength,
    uint32_t(LIBERA_INTEROP_CALL* hasAsset)(void* user, uint32_t kind, const uint8_t* path, uint64_t pathLength),
    void* user, uint8_t* outAssetId, uint8_t* error, uint64_t errorCapacity, uint64_t* outErrorBytes)
{
    if (!package || byteCount > SIZE_MAX || (engineLength && !engine) || (labelLength && !label) || !outErrorBytes)
        return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto check = AssetOverrideRegistry::AssetCheck{};
        if (hasAsset)
            check = [hasAsset, user](EngineAssetKind kind, std::string_view path) {
                return hasAsset(user, static_cast<uint32_t>(kind), reinterpret_cast<const uint8_t*>(path.data()),
                           path.size()) != 0;
            };
        auto id = AssetId{};
        auto message = std::string{};
        const auto result = processAssetOverrides().add(package, static_cast<std::size_t>(byteCount),
            engine ? view(engine, engineLength) : std::string_view{}, label ? view(label, labelLength) : std::string_view{},
            check, id, message);
        if (outAssetId) std::memcpy(outAssetId, id.data(), id.size());
        *outErrorBytes = message.size();
        if (error && errorCapacity >= message.size() && !message.empty())
            std::memcpy(error, message.data(), message.size());
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke(const uint8_t* assetId)
{
    if (!assetId) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult { return toLiberaResult(processAssetOverrides().revoke(asset(assetId))); });
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_revoke_all(uint32_t* outRemoved)
{
    return guarded([&]() -> LiberaResult {
        const auto removed = processAssetOverrides().revokeAll();
        if (outRemoved) *outRemoved = static_cast<uint32_t>(removed);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_asset_override_info(uint32_t index, LiberaAssetOverrideInfo* out,
    uint8_t* label, uint64_t labelCapacity, uint64_t* outLabelBytes)
{
    if (!out || out->structSize < sizeof(LiberaAssetOverrideInfo)) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto lock = std::lock_guard<std::mutex>(listedGate);
        if (index == 0) listed = processAssetOverrides().list();
        if (index >= listed.size()) return LIBERA_NODE_NOT_FOUND;
        const auto& item = listed[index];
        out->reserved = 0;
        std::memcpy(out->assetId, item.asset.data(), item.asset.size());
        out->byteCount = item.byteCount;
        out->revision = item.revision;
        if (!outLabelBytes) return LIBERA_OK;
        return copyBytes(reinterpret_cast<const std::uint8_t*>(item.label.data()), item.label.size(), label,
            labelCapacity, outLabelBytes);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_package_with_asset_id(const uint8_t* package, uint64_t byteCount,
    const uint8_t* assetId, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!package || !assetId || !outByteCount || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto stamped = std::vector<std::uint8_t>{};
        const auto result = withAssetId(package, static_cast<std::size_t>(byteCount), asset(assetId), stamped);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        return copyBytes(stamped.data(), stamped.size(), destination, capacity, outByteCount);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset_count(const uint8_t* package, uint64_t byteCount,
    uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto references = std::vector<EngineAssetReference>{};
        const auto result = engineAssets(package, byteCount, references);
        if (result == LIBERA_OK) *outCount = static_cast<uint32_t>(references.size());
        return result;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_package_engine_asset(const uint8_t* package, uint64_t byteCount,
    uint32_t index, uint32_t* outKind, uint8_t* path, uint64_t capacity, uint64_t* outByteCount)
{
    if (!outKind || !outByteCount) return LIBERA_INVALID_ARGUMENT;
    return guarded([&]() -> LiberaResult {
        auto references = std::vector<EngineAssetReference>{};
        const auto result = engineAssets(package, byteCount, references);
        if (result != LIBERA_OK) return result;
        if (index >= references.size()) return LIBERA_INVALID_ARGUMENT;
        *outKind = static_cast<uint32_t>(references[index].kind);
        const auto& text = references[index].path;
        return copyBytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), path, capacity, outByteCount);
    });
}

} // extern "C"
