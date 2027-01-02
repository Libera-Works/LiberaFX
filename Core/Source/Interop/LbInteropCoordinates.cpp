#include "LbInteropInternal.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_time_scale(LiberaSpawnableHostHandle host, double ratio) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setTimeScale(ratio)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_signal_values_per_frame(LiberaSpawnableHostHandle host,
    uint32_t limit) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setValuedSignalFiringsPerFrame(limit)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_signal_values_per_frame(LiberaSpawnableHostHandle host,
    uint32_t* limit) {
    if (!limit) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *limit = native->valuedSignalFiringsPerFrame();
        return LIBERA_OK;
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
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_truly_random_seed(LiberaSpawnableHostHandle host, uint32_t seed) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setTrulyRandomSeed(seed)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_shared_seed(LiberaSpawnableHostHandle host, uint32_t seed) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setSharedSeed(seed)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_system_seed(
    LiberaSpawnableHostHandle host, const uint8_t systemId[16], uint32_t instanceSeed, uint32_t* seed) {
    if (!systemId || !seed) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *seed = native->systemSeed(systemId, instanceSeed);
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
    if (!basis || kind > 8 || toHost > 1) return LIBERA_INVALID_ARGUMENT;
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
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property_by_id(
    LiberaSpawnableHostHandle host, uint64_t nameId, uint32_t kind, const double* values, uint32_t width) {
    if (kind > 8) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->setGameSpatialProperty(liberafx::NameId::of(nameId),
            static_cast<liberafx::SpatialValueKind>(kind), values, width)) : LIBERA_INVALID_HANDLE;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_game_spatial_property(
    LiberaSpawnableHostHandle host, const char* name, uint32_t kind, const double* values, uint32_t width) {
    return name ? libera_spawnable_host_set_game_spatial_property_by_id(host, liberafx::NameId(name).value, kind, values, width)
              : LIBERA_INVALID_ARGUMENT;
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_info(LiberaSpawnableHostHandle host, LiberaFixedStepInfo* info) {
    if (!info) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        const auto value = native->fixedStepInfo();
        *info = {value.stepSeconds, value.alpha, value.droppedSeconds, value.stepsLastAdvance, value.maxSteps};
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_render_interpolation(LiberaSpawnableHostHandle host,
    int32_t on) {
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        return toLiberaResult(native->setRenderInterpolation(on != 0));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_interpolation(LiberaSpawnableHostHandle host,
    int32_t* on) {
    if (!on) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *on = native->renderInterpolation() ? 1 : 0;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_render_blend(LiberaSpawnableHostHandle host, double* blend) {
    if (!blend) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *blend = native->renderBlend();
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_step(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], uint64_t instance, uint32_t step, LiberaGpuStep* outStep) {
    if (!outStep) return LIBERA_INVALID_ARGUMENT;
    *outStep = {};
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto scope = liberafx::SpawnableScope{};
        if (containerId) {
            scope.kind = liberafx::SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, containerId, 16);
            scope.instanceId = instance;
        }
        auto ran = liberafx::GpuStep{};
        const auto result = native->gpuStep(scope, step, ran);
        if (result == liberafx::Result::Ok)
            *outStep = {ran.time, ran.delta, ran.emissionSeconds, ran.runs, ran.emissionOpen, ran.fluids, 0};
        return toLiberaResult(result);
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fixed_step_value(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], uint64_t instance, const uint8_t nodeId[16], uint32_t step, LiberaValue* outValue) {
    if (!nodeId || !outValue) return LIBERA_INVALID_ARGUMENT;
    *outValue = {};
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto scope = liberafx::SpawnableScope{};
        if (containerId) {
            scope.kind = liberafx::SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, containerId, 16);
            scope.instanceId = instance;
        }
        double values[4] = {};
        auto width = std::uint8_t{};
        const auto result = native->fixedStepValue(scope, nodeId, step, values, width);
        if (result == liberafx::Result::Ok) *outValue = {values[0], values[1], values[2], values[3], width, 0};
        return toLiberaResult(result);
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_birth_spread(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], uint64_t instance, const uint8_t systemId[16], uint32_t step, float outRows[32], int32_t* outSpread) {
    if (!systemId || !outRows || !outSpread) return LIBERA_INVALID_ARGUMENT;
    *outSpread = 0;
    std::memset(outRows, 0, sizeof(float) * 32);
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto scope = liberafx::SpawnableScope{};
        if (containerId) {
            scope.kind = liberafx::SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, containerId, 16);
            scope.instanceId = instance;
        }
        *outSpread = native->gpuBirthSpread(scope, systemId, step, outRows) ? 1 : 0;
        return LIBERA_OK;
    });
}

// #262 (docs/design/instance-matrix.md): a Spawnable instance's Instance Matrix (effect coordinates, O added) and its
// position in host coordinates.
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_matrix(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], LiberaGeneratorInstance instance, double effectOut[16]) {
    if (!containerId || !effectOut) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->instanceMatrix(containerId, instance, effectOut)) : LIBERA_INVALID_HANDLE;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_instance_position(LiberaSpawnableHostHandle host,
    const uint8_t containerId[16], LiberaGeneratorInstance instance, double hostOut[3]) {
    if (!containerId || !hostOut) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        const auto native = findSpawnableHost(host);
        return native ? toLiberaResult(native->instancePosition(containerId, instance, hostOut)) : LIBERA_INVALID_HANDLE;
    });
}
