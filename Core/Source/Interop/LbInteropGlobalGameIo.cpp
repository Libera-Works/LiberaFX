// #290: the C interface of Global Game I/O. The stores have a lock of their own: the library lock is held for a whole
// advance, and a game thread that sets a value must not wait for it.
#include "LbInteropInternal.h"
#include "liberafx/GlobalGameIo.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbGlobalGameIo.h"

#include <algorithm>
#include <cstring>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

using namespace liberafx::interop_detail;
auto effectWorldFind(LiberaEffectWorldHandle world, liberafx::EffectWorld*& out) -> LiberaResult;
namespace interop_effect_world_detail { liberafx::CoordinateBasis basisOf(const LiberaCoordinateBasis& basis); }

namespace {
struct Stores final {
    std::shared_mutex mutex;
    std::unordered_map<LiberaGlobalIoHandle, std::shared_ptr<liberafx::GlobalGameIo>> items;
    // Far from the handles of everything else, so that one is never taken for the other.
    LiberaGlobalIoHandle next = 1ull << 62;
};
auto stores() -> Stores&
{
    static auto value = Stores{};
    return value;
}

auto find(LiberaGlobalIoHandle handle) -> std::shared_ptr<liberafx::GlobalGameIo>
{
    auto& all = stores();
    const auto lock = std::shared_lock<std::shared_mutex>(all.mutex);
    const auto found = all.items.find(handle);
    return found == all.items.end() ? nullptr : found->second;
}

template <class Function>
auto withStore(LiberaGlobalIoHandle handle, Function function) noexcept -> LiberaResult
{
    try
    {
        const auto store = find(handle);
        return store ? function(*store) : LIBERA_INVALID_HANDLE;
    }
    catch (const std::bad_alloc&)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
    catch (...)
    {
        return LIBERA_INTERNAL_ERROR;
    }
}

auto idOf(const std::uint8_t id[16]) noexcept -> liberafx::GlobalId
{
    auto out = liberafx::GlobalId{};
    std::memcpy(out.data(), id, out.size());
    return out;
}

void tell(const std::string& error, char* message, uint64_t capacity) noexcept
{
    if (!message || !capacity) return;
    const auto length = static_cast<std::size_t>(std::min<uint64_t>(error.size(), capacity - 1));
    std::memcpy(message, error.data(), length);
    message[length] = '\0';
}

auto validKind(std::uint32_t kind) noexcept -> bool
{
    return kind == LIBERA_SIGNAL_VALUE_NUMERIC || liberafx::hostSpatialKind(static_cast<liberafx::SpatialValueKind>(kind));
}
} // namespace

auto liberafx::interop_detail::findGlobalGameIo(LiberaGlobalIoHandle handle) -> std::shared_ptr<liberafx::GlobalGameIo> { return find(handle); }

LiberaResult LIBERA_INTEROP_CALL libera_global_io_create(LiberaGlobalIoHandle* outGlobals)
{
    if (!outGlobals) return LIBERA_INVALID_ARGUMENT;
    *outGlobals = 0;
    auto store = std::shared_ptr<liberafx::GlobalGameIo>{};
    if (const auto result = liberafx::GlobalGameIo::create(store); result != liberafx::Result::Ok) return toLiberaResult(result);
    try
    {
        auto& all = stores();
        const auto lock = std::lock_guard<std::shared_mutex>(all.mutex);
        all.items.emplace(all.next, std::move(store));
        *outGlobals = all.next++;
        return LIBERA_OK;
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_release(LiberaGlobalIoHandle globals)
{
    auto last = std::shared_ptr<liberafx::GlobalGameIo>{}; // freed after the lock
    auto& all = stores();
    const auto lock = std::lock_guard<std::shared_mutex>(all.mutex);
    const auto found = all.items.find(globals);
    if (found == all.items.end()) return LIBERA_INVALID_HANDLE;
    last = std::move(found->second);
    all.items.erase(found);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_convert_list(const uint8_t* json, uint64_t byteCount, uint8_t* block,
    uint64_t capacity, uint64_t* outSize, char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if (!outSize) return LIBERA_INVALID_ARGUMENT;
    *outSize = 0;
    if (!json || byteCount > SIZE_MAX || (capacity && !block)) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto bytes = std::vector<std::uint8_t>{};
        auto error = std::string{};
        if (!liberafx::convertGlobalList({reinterpret_cast<const char*>(json), static_cast<std::size_t>(byteCount)}, bytes, error))
        {
            tell(error, message, messageCapacity);
            return LIBERA_INVALID_ARGUMENT;
        }
        *outSize = bytes.size();
        if (bytes.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(block, bytes.data(), bytes.size());
        return LIBERA_OK;
    }
    catch (...) { return LIBERA_OUT_OF_MEMORY; }
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_load_list(LiberaGlobalIoHandle globals, const uint8_t* block, uint64_t byteCount,
    char* message, uint64_t messageCapacity)
{
    if (message && messageCapacity) message[0] = '\0';
    if ((!block && byteCount) || byteCount > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        auto error = std::string{};
        const auto result = store.loadList(block, static_cast<std::size_t>(byteCount), &error);
        tell(error, message, messageCapacity);
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_set_coordinate_basis(LiberaGlobalIoHandle globals,
                                                                       const LiberaCoordinateBasis* basis)
{
    if (!basis) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        return toLiberaResult(store.setCoordinateBasis(interop_effect_world_detail::basisOf(*basis)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_find(LiberaGlobalIoHandle globals, const char* name, uint32_t kind,
                                                       uint8_t outId[16])
{
    if (!name || !outId || kind > LIBERA_GLOBAL_OUTPUT_SIGNAL) return LIBERA_INVALID_ARGUMENT;
    std::memset(outId, 0, 16);
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        auto id = liberafx::GlobalId{};
        const auto result = store.find(name, static_cast<liberafx::GlobalKind>(kind), id);
        std::memcpy(outId, id.data(), id.size());
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_describe(LiberaGlobalIoHandle globals, const uint8_t id[16],
    uint32_t* outKind, uint32_t* outType, uint32_t* outListed, char* name, uint64_t capacity, uint64_t* outLength)
{
    if (!id || !outKind || !outType || !outListed || !outLength || (!name && capacity)) return LIBERA_INVALID_ARGUMENT;
    *outLength = 0;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) -> LiberaResult {
        auto entry = liberafx::GlobalEntry{};
        if (const auto result = store.describe(idOf(id), entry); result != liberafx::Result::Ok) return toLiberaResult(result);
        *outKind = static_cast<std::uint32_t>(entry.kind);
        *outType = entry.type;
        *outListed = entry.listed ? 1u : 0u;
        *outLength = entry.name.size();
        if (entry.name.size() >= capacity) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(name, entry.name.c_str(), entry.name.size() + 1);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_set_property(LiberaGlobalIoHandle globals, const uint8_t id[16],
                                                               uint32_t spatialKind, const double* values, uint32_t width)
{
    if (!id || !values || !validKind(spatialKind)) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        return toLiberaResult(spatialKind == LIBERA_SIGNAL_VALUE_NUMERIC
            ? store.setProperty(idOf(id), values, width)
            : store.setSpatialProperty(idOf(id), static_cast<liberafx::SpatialValueKind>(spatialKind), values, width));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_get_property(LiberaGlobalIoHandle globals, const uint8_t id[16],
                                                               uint32_t spatialKind, double values[16], uint32_t* outWidth)
{
    if (!id || !values || !outWidth || !validKind(spatialKind)) return LIBERA_INVALID_ARGUMENT;
    *outWidth = 0;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        auto width = std::uint8_t{};
        const auto result = spatialKind == LIBERA_SIGNAL_VALUE_NUMERIC
            ? store.property(idOf(id), values, width)
            : store.spatialProperty(idOf(id), static_cast<liberafx::SpatialValueKind>(spatialKind), values, width);
        *outWidth = width;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_clear_property(LiberaGlobalIoHandle globals, const uint8_t id[16])
{
    if (!id) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) { return toLiberaResult(store.clearProperty(idOf(id))); });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_fire_signal(LiberaGlobalIoHandle globals, const uint8_t id[16],
                                                              uint32_t spatialKind, const double* values, uint32_t width)
{
    if (!id || (width && !values) || !validKind(spatialKind)) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        return toLiberaResult(spatialKind == LIBERA_SIGNAL_VALUE_NUMERIC
            ? store.fireSignal(idOf(id), values, width)
            : store.fireSpatialSignal(idOf(id), static_cast<liberafx::SpatialValueKind>(spatialKind), values, width));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_next_signal(LiberaGlobalIoHandle globals, LiberaGlobalSignal* outSignal,
                                                              uint32_t* hasSignal)
{
    if (!outSignal || !hasSignal || outSignal->structSize != sizeof(LiberaGlobalSignal)) return LIBERA_INVALID_ARGUMENT;
    *outSignal = {};
    outSignal->structSize = sizeof(LiberaGlobalSignal);
    *hasSignal = 0;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) -> LiberaResult {
        auto event = liberafx::GlobalSignalEvent{};
        if (!store.nextSignal(event)) return LIBERA_OK;
        *outSignal = liberafx::interop_detail::toLiberaEvent(event);
        *hasSignal = 1;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_signal_property(LiberaGlobalIoHandle globals,
    const LiberaGlobalSignal* signal, const char* name, double values[16], uint32_t* outWidth)
{
    if (!signal || signal->structSize != sizeof(LiberaGlobalSignal) || !name || !values || !outWidth) return LIBERA_INVALID_ARGUMENT;
    *outWidth = 0;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) {
        auto sent = liberafx::GlobalSignalEvent{};
        sent.properties = signal->properties;
        auto width = std::uint8_t{};
        const auto result = store.signalProperty(sent, name, values, width);
        *outWidth = width;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_global_io_statistics(LiberaGlobalIoHandle globals, LiberaGlobalIoStatistics* out)
{
    if (!out || out->structSize != sizeof(LiberaGlobalIoStatistics)) return LIBERA_INVALID_ARGUMENT;
    return withStore(globals, [&](liberafx::GlobalGameIo& store) -> LiberaResult {
        const auto now = store.statistics();
        out->entries = static_cast<std::uint32_t>(now.entries);
        out->waitingSignals = now.waitingSignals;
        out->mostWaitingSignals = now.mostWaitingSignals;
        out->typeMismatches = now.typeMismatches;
        out->droppedProperties = now.droppedProperties;
        out->droppedSignals = now.droppedSignals;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_set_global_io(LiberaEffectWorldHandle world, LiberaGlobalIoHandle globals)
{
    return guarded([&]() -> LiberaResult {
        auto store = find(globals);
        if (globals && !store) return LIBERA_INVALID_HANDLE;
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        return toLiberaResult(native->setGlobalGameIo(std::move(store)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_effect_world_skip_global_signals(LiberaEffectWorldHandle world)
{
    return guarded([&]() -> LiberaResult {
        auto* native = static_cast<liberafx::EffectWorld*>(nullptr);
        if (const auto found = effectWorldFind(world, native); found != LIBERA_OK) return found;
        native->skipGlobalSignals();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_global_io(LiberaSpawnableHostHandle host,
                                                                     LiberaGlobalIoHandle globals)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto store = find(globals);
        if (globals && !store) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(findSpawnableHost(host)->setGlobalGameIo(std::move(store)));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_hand_over_global_signals(LiberaSpawnableHostHandle host)
{
    return guardedSpawnable(host, [&]() -> LiberaResult { return toLiberaResult(findSpawnableHost(host)->handOverGlobalSignals()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_skip_global_signals(LiberaSpawnableHostHandle host)
{
    return guardedSpawnable(host, [&]() -> LiberaResult {
        findSpawnableHost(host)->skipGlobalSignals();
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_uses_global_io(LiberaSpawnableHostHandle host, uint32_t* outUses)
{
    if (!outUses) return LIBERA_INVALID_ARGUMENT;
    *outUses = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        *outUses = findSpawnableHost(host)->usesGlobalGameIo() ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_global_io_mismatches(LiberaSpawnableHostHandle host, uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    *outCount = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        *outCount = findSpawnableHost(host)->globalTypeMismatches();
        return LIBERA_OK;
    });
}
