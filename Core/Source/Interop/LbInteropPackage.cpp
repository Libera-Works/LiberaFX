// Package metadata through the C ABI (#139; Package.h).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "../Package/LbPackageLibraries.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <vector>

// A question about a package finds what was read for it, while an asset or a play holds its plan.
using Plan = std::shared_ptr<const liberafx::host::EffectPlan>;
static auto planOf(const uint8_t* bytes, uint64_t byteCount, Plan& out) noexcept -> liberafx::Result
{
    return liberafx::host::processEffectPlans().get(bytes, static_cast<std::size_t>(byteCount), out);
}

LiberaResult LIBERA_INTEROP_CALL libera_package_seed_source(
    const uint8_t* bytes, uint64_t byteCount, uint32_t* source, uint8_t* takesShared, uint8_t* takesTrulyRandom)
{
    if (!bytes || !source || !takesShared || !takesTrulyRandom || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto found = liberafx::PackageSeedSource{};
    if (!liberafx::readPackageSeedSource(bytes, static_cast<std::size_t>(byteCount), found)) return LIBERA_INVALID_BINARY;
    *source = static_cast<uint32_t>(found.source);
    *takesShared = found.takesShared ? 1 : 0;
    *takesTrulyRandom = found.takesTrulyRandom ? 1 : 0;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_package_may_be_imported(
    const uint8_t* bytes, uint64_t byteCount, const char* engine, char* text, uint32_t capacity, uint32_t* outBytes)
{
    if (!bytes || !engine || !outBytes || (!text && capacity != 0) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    *outBytes = 0;
    if (capacity != 0) text[0] = '\0';
    try
    {
        auto error = std::string{};
        const auto result = liberafx::host::packageMayBeImported(bytes, static_cast<std::size_t>(byteCount), engine, error);
        *outBytes = static_cast<uint32_t>(error.size());
        if (capacity != 0) text[error.copy(text, capacity - 1)] = '\0';
        return static_cast<LiberaResult>(result);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

uint64_t LIBERA_INTEROP_CALL libera_package_readings(void) { return liberafx::packageReadings(); }

const char* LIBERA_INTEROP_CALL libera_package_no_longest_lifetime(void) { return liberafx::kLbNoLongestLifetime; }

LiberaResult LIBERA_INTEROP_CALL libera_package_read_info(
    const uint8_t* bytes, uint64_t byteCount, LiberaPackageInfo* info)
{
    if (!bytes || !info || info->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto plan = Plan{};
    const auto result = planOf(bytes, byteCount, plan);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    const auto& package = plan->package();

    LiberaPackageInfo full{};
    full.structSize = std::min<std::uint32_t>(info->structSize, sizeof(LiberaPackageInfo));
    full.packageVersion = package.packageVersion;
    full.templateCount = static_cast<std::uint32_t>(package.templates.size());
    full.gameIoPortCount = static_cast<std::uint32_t>(package.gameIoPorts.size());
    full.flags = (package.autoDestroyWhenIdle ? LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE : 0u) |
        (package.hasDeferredSignals ? LIBERA_PACKAGE_HAS_DEFERRED_SIGNALS : 0u) |
        (package.onStartNodeId ? LIBERA_PACKAGE_HAS_ON_START : 0u) |
        (package.onDestroyNodeId ? LIBERA_PACKAGE_HAS_ON_DESTROY : 0u) |
        (package.dynamicEmissionKeepAlive ? LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE : 0u) |
        (package.rootGpuLifetimeKnown ? LIBERA_PACKAGE_ROOT_GPU_LIFETIME_KNOWN : 0u);
    // The loader caps the id at 64 bytes, so it always fits with its NUL.
    const auto length = std::min<std::size_t>(package.targetEngine.size(), sizeof(full.targetEngine) - 1);
    full.targetEngineLength = static_cast<std::uint32_t>(length);
    std::memcpy(full.targetEngine, package.targetEngine.data(), length);
    std::memcpy(full.assetId, package.assetId.data(), sizeof(full.assetId));
    full.dependencyCount = static_cast<std::uint32_t>(package.dependencies.size());
    full.softLibraryCount = static_cast<std::uint32_t>(package.softLibraries.size());
    full.missingLibraryCount = liberafx::package_libraries::missing(package);
    std::memcpy(info, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_package_read_dependency(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageDependency* dependency)
{
    if (!bytes || !dependency || dependency->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX)
        return LIBERA_INVALID_ARGUMENT;
    auto plan = Plan{};
    const auto result = planOf(bytes, byteCount, plan);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    const auto& package = plan->package();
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

LiberaResult LIBERA_INTEROP_CALL libera_package_read_game_io_port(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaPackageGameIoPort* port)
{
    if (!bytes || !port || port->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto plan = Plan{};
    const auto result = planOf(bytes, byteCount, plan);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    const auto& ports = plan->gameIoPorts();
    if (index >= ports.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& item = ports[index];
    LiberaPackageGameIoPort full{};
    full.structSize = std::min<std::uint32_t>(port->structSize, sizeof(LiberaPackageGameIoPort));
    full.kind = item.kind;
    full.width = item.width;
    full.flags = static_cast<std::uint8_t>((item.isColor ? LIBERA_GAME_IO_PORT_COLOR : 0u) |
        (item.isBool ? LIBERA_GAME_IO_PORT_BOOL : 0u) | (item.isWorld ? LIBERA_GAME_IO_PORT_WORLD : 0u) |
        (item.signalValue ? LIBERA_GAME_IO_PORT_SIGNAL_VALUE : 0u) | (item.settable ? LIBERA_GAME_IO_PORT_SETTABLE : 0u));
    std::copy(item.initial.begin(), item.initial.end(), full.initial);
    // A port's name has at most 128 bytes, so it always fits with its NUL.
    const auto length = std::min<std::size_t>(item.name.size(), sizeof(full.name) - 1);
    full.nameLength = static_cast<std::uint32_t>(length);
    std::memcpy(full.name, item.name.data(), length);
    std::memcpy(port, &full, full.structSize);
    return LIBERA_OK;
}

static_assert(LIBERA_PACKAGE_NEEDS_GPU_PARTICLES == liberafx::kLbNeedsGpuParticles && LIBERA_PACKAGE_NEEDS_FLUIDS == liberafx::kLbNeedsFluids &&
    LIBERA_PACKAGE_NEEDS_MOVING_TEXTURES == liberafx::kLbNeedsMovingTextures && LIBERA_PACKAGE_NEEDS_DEPTH_FADE == liberafx::kLbNeedsDepthFade &&
    LIBERA_PACKAGE_NEEDS_DECALS == liberafx::kLbNeedsDecals && LIBERA_PACKAGE_NEEDS_POST_PROCESS == liberafx::kLbNeedsPostProcess &&
    LIBERA_PACKAGE_NEEDS_RENDER_TARGETS == liberafx::kLbNeedsRenderTargets &&
    LIBERA_PACKAGE_NEEDS_SCENE_DEPTH == liberafx::kLbNeedsSceneDepth, "the two lists are one");
LiberaResult LIBERA_INTEROP_CALL libera_package_read_needs(
    const uint8_t* bytes, uint64_t byteCount, const char* renderer, uint32_t* needs)
{
    if (!bytes || !needs || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto plan = Plan{};
    const auto result = planOf(bytes, byteCount, plan);
    return static_cast<LiberaResult>(result != liberafx::Result::Ok ? result : liberafx::readPackageNeeds(plan->package(), renderer ? renderer : "", *needs));
}

LiberaResult LIBERA_INTEROP_CALL libera_library_read_info(const uint8_t* bytes, uint64_t byteCount, LiberaLibraryInfo* info)
{
    if (!bytes || !info || info->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto container = liberafx::package_libraries::Container{};
    if (!liberafx::package_libraries::readContainer(bytes, static_cast<std::size_t>(byteCount), container))
        return LIBERA_INVALID_BINARY;
    LiberaLibraryInfo full{};
    full.structSize = std::min<std::uint32_t>(info->structSize, sizeof(LiberaLibraryInfo));
    full.kind = container.kind;
    std::memcpy(full.id, container.id.data(), sizeof(full.id));
    std::memcpy(full.key, container.key.data(), sizeof(full.key));
    full.pointKind = container.pointKind;
    full.revision = container.revision;
    full.nameLength = static_cast<std::uint32_t>(container.name.size());
    std::memcpy(full.name, container.name.data(), container.name.size());
    full.outputLength = static_cast<std::uint32_t>(container.output.size());
    std::memcpy(full.output, container.output.data(), container.output.size());
    std::memcpy(info, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_package_read_library_slot(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaLibrarySlot* slot)
{
    if (!bytes || !slot || slot->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto plan = Plan{};
    const auto result = planOf(bytes, byteCount, plan);
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    const auto& package = plan->package();
    if (index >= package.softLibraries.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& item = package.softLibraries[index];
    LiberaLibrarySlot full{};
    full.structSize = std::min<std::uint32_t>(slot->structSize, sizeof(LiberaLibrarySlot));
    full.pointKind = item.pointKind;
    std::memcpy(full.id, item.id.data(), sizeof(full.id));
    std::memcpy(full.key, item.key.data(), sizeof(full.key));
    full.nameLength = static_cast<std::uint32_t>(item.name.size());
    std::memcpy(full.name, item.name.data(), item.name.size());
    full.outputLength = static_cast<std::uint32_t>(item.output.size());
    std::memcpy(full.output, item.output.data(), item.output.size());
    std::memcpy(slot, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_package_bind_library(const uint8_t* bytes, uint64_t byteCount, uint32_t index,
    const uint8_t* library, uint64_t libraryByteCount, uint8_t* out, uint64_t outCapacity, uint32_t* fit,
    LiberaLibraryColumn* column)
{
    if (fit) *fit = LIBERA_LIBRARY_NOT_A_LIBRARY;
    if (column && column->structSize < sizeof(uint32_t)) return LIBERA_INVALID_ARGUMENT;
    if (!bytes || (!library && libraryByteCount != 0) || !out || byteCount > SIZE_MAX || libraryByteCount > SIZE_MAX || outCapacity < byteCount)
        return LIBERA_INVALID_ARGUMENT;
    auto bound = std::vector<std::uint8_t>{};
    auto why = liberafx::package_libraries::Fit::NotALibrary;
    auto wanted = liberafx::LibraryColumn{};
    const auto result = liberafx::package_libraries::bind(bytes, static_cast<std::size_t>(byteCount), index, library,
        static_cast<std::size_t>(libraryByteCount), bound, why, &wanted);
    if (fit) *fit = static_cast<uint32_t>(why);
    if (column && why == liberafx::package_libraries::Fit::Attribute) {
        LiberaLibraryColumn full{};
        full.structSize = std::min<std::uint32_t>(column->structSize, sizeof(LiberaLibraryColumn));
        full.width = wanted.width;
        full.nameLength = static_cast<std::uint32_t>(wanted.name.size());
        std::memcpy(full.name, wanted.name.data(), wanted.name.size());
        std::memcpy(column, &full, full.structSize);
    }
    if (result != liberafx::Result::Ok) return static_cast<LiberaResult>(result);
    std::memcpy(out, bound.data(), bound.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_bundle_read_info(const uint8_t* bytes, uint64_t byteCount, uint32_t* entryCount)
{
    if (!bytes || !entryCount || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto entries = std::vector<liberafx::package_libraries::BundleEntry>{};
    if (!liberafx::package_libraries::readBundle(bytes, static_cast<std::size_t>(byteCount), entries)) return LIBERA_INVALID_BINARY;
    *entryCount = static_cast<uint32_t>(entries.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_bundle_read_entry(
    const uint8_t* bytes, uint64_t byteCount, uint32_t index, LiberaBundleEntry* entry)
{
    if (!bytes || !entry || entry->structSize < sizeof(uint32_t) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto entries = std::vector<liberafx::package_libraries::BundleEntry>{};
    if (!liberafx::package_libraries::readBundle(bytes, static_cast<std::size_t>(byteCount), entries)) return LIBERA_INVALID_BINARY;
    if (index >= entries.size()) return LIBERA_INVALID_ARGUMENT;
    const auto& item = entries[index];
    LiberaBundleEntry full{};
    full.structSize = std::min<std::uint32_t>(entry->structSize, sizeof(LiberaBundleEntry));
    full.kind = item.kind;
    full.slot = item.slot;
    full.nameLength = static_cast<std::uint32_t>(item.name.size());
    std::memcpy(full.name, item.name.data(), item.name.size());
    full.offset = item.offset;
    full.byteCount = item.size;
    std::memcpy(entry, &full, full.structSize);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_library_register(const uint8_t* bytes, uint64_t byteCount, uint8_t* key)
{
    if (!bytes || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    auto registered = std::array<std::uint8_t, 16>{};
    if (!liberafx::package_libraries::registerContainer(bytes, static_cast<std::size_t>(byteCount), registered))
        return LIBERA_INVALID_BINARY;
    if (key) std::memcpy(key, registered.data(), registered.size());
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_library_unregister(const uint8_t* key)
{
    if (!key) return LIBERA_INVALID_ARGUMENT;
    auto value = std::array<std::uint8_t, 16>{};
    std::memcpy(value.data(), key, value.size());
    return liberafx::package_libraries::unregisterKey(value) ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}
