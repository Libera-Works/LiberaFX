#include "LbInteropInternal.h"
#include "liberafx/LbCoordinateBasis.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_time_scale(LiberaSpawnableHostHandle host, double ratio) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setTimeScale(ratio)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_seed(LiberaSpawnableHostHandle host, uint32_t seed) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setSeed(seed)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_seed(LiberaSpawnableHostHandle host, uint32_t* seed) {
    if (!seed) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *seed = native->instanceSeed();
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_time_snapshot(LiberaSpawnableHostHandle host, LiberaEffectTimeSnapshot* snapshot) {
    if (!snapshot) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        const auto value = native->timeSnapshot();
        *snapshot = {value.realTime, value.effectTime, value.realDelta, value.effectDelta, value.timeScale};
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_uses_scene_depth(LiberaSpawnableHostHandle host, uint32_t* uses) {
    if (!uses) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *uses = native->usesSceneDepth() ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_coordinate_convert(const LiberaCoordinateBasis* basis,
    uint32_t kind, uint32_t toHost, const double* source, uint32_t width, double* destination) {
    if (!basis || kind > 6 || toHost > 1) return LIBERA_INVALID_ARGUMENT;
    const auto convention = liberafx::CoordinateBasis{{basis->axisX, basis->axisY, basis->axisZ}, basis->unitsPerMetre};
    return toLiberaResult(liberafx::convertCoordinates(convention,
        static_cast<liberafx::SpatialValueKind>(kind), toHost != 0, source, width, destination));
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_coordinate_basis(
    LiberaSpawnableHostHandle host, const LiberaCoordinateBasis* basis) {
    if (!basis) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setCoordinateBasis(
            {{basis->axisX, basis->axisY, basis->axisZ}, basis->unitsPerMetre}));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width) {
    if (!name || kind > 6) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setGameSpatialProperty(name,
            static_cast<liberafx::SpatialValueKind>(kind), values, width)) : LIBERA_INVALID_HANDLE;
    });
}
