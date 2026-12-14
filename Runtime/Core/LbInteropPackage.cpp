// Package metadata through the C ABI (#139; LbInteropPackage.h).
#if defined(LIBERA_INTEROP_BUILD)
#include "liberafx/LbInteropPackage.h"
#include "liberafx/LbSpawnablePackage.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

LiberaResult LIBERA_INTEROP_CALL libera_package_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaPackageInfo* info)
{
    if (!bytes || !info || info->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    liberafx::SpawnablePackage package;
    const auto result = liberafx::loadSpawnablePackage(bytes, static_cast<std::size_t>(byteCount), package);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);

    LiberaPackageInfo full{};
    full.structSize = std::min<std::uint32_t>(info->structSize, sizeof(LiberaPackageInfo));
    full.packageVersion = package.packageVersion;
    full.templateCount = static_cast<std::uint32_t>(package.templates.size());
    full.gameIoPortCount = static_cast<std::uint32_t>(package.gameIoPorts.size());
    full.flags = (package.autoDestroyWhenIdle ? LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE : 0u) |
        (package.hasDeferredSignals ? LIBERA_PACKAGE_HAS_DEFERRED_SIGNALS : 0u) |
        (package.onStartNodeId ? LIBERA_PACKAGE_HAS_ON_START : 0u) |
        (package.onDestroyNodeId ? LIBERA_PACKAGE_HAS_ON_DESTROY : 0u) |
        (package.dynamicEmissionKeepAlive ? LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE : 0u);
    // The loader caps the id at 64 bytes, so it always fits with its NUL.
    const auto length = std::min<std::size_t>(package.targetEngine.size(), sizeof(full.targetEngine) - 1);
    full.targetEngineLength = static_cast<std::uint32_t>(length);
    std::memcpy(full.targetEngine, package.targetEngine.data(), length);
    std::memcpy(full.assetId, package.assetId.data(), sizeof(full.assetId));
    full.dependencyCount = static_cast<std::uint32_t>(package.dependencies.size());
    std::memcpy(info, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_package_read_dependency(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageDependency* dependency)
{
    if (!bytes || !dependency || dependency->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX)
        return LIBERA_INVALID_ARGUMENT;
    liberafx::SpawnablePackage package;
    const auto result = liberafx::loadSpawnablePackage(bytes, static_cast<std::size_t>(byteCount), package);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    if (index >= package.dependencies.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& item = package.dependencies[index];
    LiberaPackageDependency full{};
    full.structSize = std::min<std::uint32_t>(dependency->structSize, sizeof(LiberaPackageDependency));
    full.kind = item.kind;
    full.strength = item.strength;
    full.category = item.category;
    std::memcpy(full.id, item.id.data(), sizeof(full.id));
    // The loader caps names at 512 bytes, so they always fit with their NUL.
    const auto length = std::min<std::size_t>(item.name.size(), sizeof(full.name) - 1);
    full.nameLength = static_cast<std::uint32_t>(length);
    std::memcpy(full.name, item.name.data(), length);
    std::memcpy(dependency, &full, full.structSize);
    return LIBERA_OK;
}
#endif
