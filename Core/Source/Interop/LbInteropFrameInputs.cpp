// #139 per-frame rules through the C ABI (liberafx/GameIo.h).
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "liberafx/engine/Renderer/LbDrawnBox.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "LbInteropInternal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <vector>

struct LiberaFrameInputs final {
    liberafx::host::FrameInputs inputs;
};

using namespace liberafx::interop_detail;

namespace interop_frame_inputs_detail {
auto viewName(const uint8_t* view, uint64_t length, std::string_view& out) -> bool
{
    if (length > 256 || (length && !view)) return false;
    out = length ? std::string_view(reinterpret_cast<const char*>(view), static_cast<std::size_t>(length))
                 : std::string_view(liberafx::host::kLbGameView);
    return true;
}
} // namespace interop_frame_inputs_detail
using namespace interop_frame_inputs_detail;

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_create(LiberaFrameInputsHandle* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = new (std::nothrow) LiberaFrameInputs{};
    return *out ? LIBERA_OK : LIBERA_OUT_OF_MEMORY;
}

void LIBERA_INTEROP_CALL libera_frame_inputs_destroy(LiberaFrameInputsHandle inputs)
{
    delete inputs;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_settings(
    LiberaFrameInputsHandle inputs, const LiberaFrameInputSettings* settings)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!settings || settings->structSize < sizeof(LiberaFrameInputSettings) || settings->reserved ||
        !(settings->cameraCutDistance >= 0) || !(settings->teleportDistance >= 0))
        return LIBERA_INVALID_ARGUMENT;
    auto& value = inputs->inputs.settings;
    value.detectReattach = settings->detectReattach != 0;
    value.cameraCutDiscontinuity = settings->cameraCutDiscontinuity != 0;
    value.cameraCutDistance = settings->cameraCutDistance;
    value.teleportDistance = settings->teleportDistance;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_reset(LiberaFrameInputsHandle inputs)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    inputs->inputs.reset();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_begin_frame(LiberaFrameInputsHandle inputs)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    inputs->inputs.beginFrame();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_camera(
    LiberaFrameInputsHandle inputs, const uint8_t* view, uint64_t viewLength, const LiberaCameraSample* sample)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    auto name = std::string_view{};
    if (!viewName(view, viewLength, name)) return LIBERA_INVALID_ARGUMENT;
    return libera_frame_inputs_set_camera_by_id(inputs, liberafx::sharedName(name).value, sample);
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_camera_by_id(
    LiberaFrameInputsHandle inputs, uint64_t view, const LiberaCameraSample* sample)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!sample || sample->structSize < sizeof(LiberaCameraSample)) return LIBERA_INVALID_ARGUMENT;
    auto value = liberafx::host::CameraSample{};
    value.valid = sample->valid != 0;
    value.engineCut = sample->engineCut != 0;
    value.camera = sample->camera;
    std::copy(sample->transform, sample->transform + 16, value.transform.begin());
    std::copy(sample->projection, sample->projection + 4, value.projection.begin());
    inputs->inputs.setCamera(liberafx::NameId::of(view), value);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_owner(
    LiberaFrameInputsHandle inputs, const double transform[16], uint64_t parentIdentity)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!transform) return LIBERA_INVALID_ARGUMENT;
    auto value = liberafx::host::HostTransform{};
    std::copy(transform, transform + 16, value.begin());
    inputs->inputs.setOwner(value, parentIdentity);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_set_light(LiberaFrameInputsHandle inputs, const LiberaSceneLight* light)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!light) return LIBERA_INVALID_ARGUMENT;
    auto value = liberafx::SceneLight{};
    static_assert(sizeof(value) == sizeof(*light));
    std::memcpy(&value, light, sizeof(value));
    inputs->inputs.setLight(value);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_discontinuity(LiberaFrameInputsHandle inputs, int32_t kind)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    inputs->inputs.reportDiscontinuity(kind);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_report_jump(
    LiberaFrameInputsHandle inputs, const double previous[16], const double next[16], int32_t kind)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!previous || !next) return LIBERA_INVALID_ARGUMENT;
    auto from = liberafx::host::HostTransform{}, to = liberafx::host::HostTransform{};
    std::copy(previous, previous + 16, from.begin());
    std::copy(next, next + 16, to.begin());
    inputs->inputs.reportDiscontinuity(from, to, kind);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_publish(LiberaFrameInputsHandle inputs, LiberaSpawnableHostHandle host)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        return native ? toLiberaResult(inputs->inputs.publish(*native)) : LIBERA_INVALID_HANDLE;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_advance(LiberaFrameInputsHandle inputs,
    LiberaSpawnableHostHandle host, double time, double frameDelta, LiberaDrainEvents drain, void* user)
{
    // Each step takes the lock on its own: drain calls back into this API.
    const auto published = libera_frame_inputs_publish(inputs, host);
    if (published != LIBERA_OK) return published;
    auto result = libera_spawnable_host_advance(host, time, frameDelta);
    for (auto attempt = 0; drain && result == LIBERA_QUEUE_REJECTED && attempt < LIBERA_QUEUE_REJECTED_RETRIES;
         ++attempt) {
        if (!drain(user)) return result;
        result = libera_spawnable_host_advance(host, time, frameDelta);
    }
    if (drain && result == LIBERA_OK) drain(user);
    return result;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_camera_views(
    LiberaSpawnableHostHandle host, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    if (!outByteCount) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto views = std::vector<std::string>{};
        const auto result = liberafx::host::FrameInputs::cameraViews(*native, views);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        auto text = std::string{};
        for (const auto& view : views) text += (text.empty() ? "" : "\n") + view;
        *outByteCount = text.size();
        if (text.empty()) return LIBERA_OK;
        if (!destination || capacity < text.size()) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(destination, text.data(), text.size());
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_needs_game_camera(LiberaSpawnableHostHandle host, uint32_t* needed)
{
    if (!needed) return LIBERA_INVALID_ARGUMENT;
    *needed = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *needed = liberafx::host::FrameInputs::needsGameCamera(*native) ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_needs_light(LiberaSpawnableHostHandle host, uint32_t* needed)
{
    if (!needed) return LIBERA_INVALID_ARGUMENT;
    *needed = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        *needed = liberafx::host::FrameInputs::needsLight(*native) ? 1u : 0u;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_state(LiberaFrameInputsHandle inputs, const uint8_t* view,
    uint64_t viewLength, uint32_t* cut, uint32_t* discontinuity, int32_t* discontinuityKind)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    auto name = std::string_view{};
    if (!viewName(view, viewLength, name)) return LIBERA_INVALID_ARGUMENT;
    if (cut) *cut = inputs->inputs.cut(liberafx::NameId{name}) ? 1u : 0u;
    if (discontinuity) *discontinuity = inputs->inputs.discontinuityPublished() ? 1u : 0u;
    if (discontinuityKind) *discontinuityKind = inputs->inputs.discontinuityKind();
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_frame_inputs_put_elsewhere(LiberaFrameInputsHandle inputs, uint32_t* putElsewhere)
{
    if (!inputs) return LIBERA_INVALID_HANDLE;
    if (!putElsewhere) return LIBERA_INVALID_ARGUMENT;
    *putElsewhere = inputs->inputs.putElsewhere() ? 1u : 0u;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_emission_window(LiberaSpawnableHostHandle host,
    uint32_t scopeKind, const uint8_t containerId[16], uint64_t instanceId, double stepStart, double scopeStart,
    double now, uint32_t* open, double* seconds)
{
    if (!open || !seconds) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto* native = findSpawnableHost(host);
        if (!native) return LIBERA_INVALID_HANDLE;
        auto scope = liberafx::SpawnableScope{};
        if (!readSpawnableScope(scopeKind, containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
        auto window = liberafx::host::EmissionWindow{};
        const auto result = liberafx::host::scopeEmissionWindow(*native, scope, stepStart, scopeStart, now, window);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        *open = window.open ? 1u : 0u;
        *seconds = window.seconds;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_draw_bounds_resolve(uint32_t mode, double padding, const double center[3],
    const double extent[3], const double axes[16], const double owner[16], const double* cameras, uint32_t cameraCount,
    const double instance[16], const double measured[6], double out[6])
{
    using namespace liberafx;
    if (mode > 2 || !std::isfinite(padding) || padding < 0 || !axes || !instance || !out || (mode == 0 && !measured) ||
        (mode != 0 && (!center || !extent)) || (mode == 1 && !owner) || (mode == 2 && (!cameras || cameraCount == 0)))
        return LIBERA_INVALID_ARGUMENT;
    auto bounds = draw::Bounds{};
    bounds.mode = static_cast<draw::BoundsMode>(mode);
    bounds.padding = padding;
    if (center) std::copy(center, center + 3, bounds.center.begin());
    if (extent) std::copy(extent, extent + 3, bounds.extent.begin());
    const auto matrix = [](const double* from)
    {
        auto to = host::HostTransform{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (from) std::copy(from, from + 16, to.begin());
        return to;
    };
    auto box = host::Box{}, result = host::Box{};
    if (measured)
    {
        std::copy(measured, measured + 3, box.min.begin());
        std::copy(measured + 3, measured + 6, box.max.begin());
    }
    static_assert(sizeof(std::array<double, 3>) == 3 * sizeof(double));
    const auto places = host::Places{reinterpret_cast<const std::array<double, 3>*>(cameras),
        mode == 2 ? std::size_t{cameraCount} : 0};
    if (!host::resolveBounds(bounds, matrix(axes), matrix(owner), places, matrix(instance), box, result)) return LIBERA_INVALID_ARGUMENT;
    std::copy(result.min.begin(), result.min.end(), out);
    std::copy(result.max.begin(), result.max.end(), out + 3);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_drawn_box_add(LiberaDrawnBoxSeen* seen, const uint32_t words[6], const double camera[3])
{
    if (!seen || !words || !camera) return LIBERA_INVALID_ARGUMENT;
    for (auto axis = 0; axis < 3; ++axis)
        if (!std::isfinite(camera[axis])) return LIBERA_INVALID_ARGUMENT;
    auto drawn = liberafx::host::Box{};
    if (!liberafx::host::decodeDrawnBox(words, drawn)) return LIBERA_OK;
    auto all = liberafx::host::DrawnBoxSeen{};
    all.any = seen->any != 0;
    std::copy(seen->min, seen->min + 3, all.box.min.begin());
    std::copy(seen->max, seen->max + 3, all.box.max.begin());
    std::copy(seen->nearMin, seen->nearMin + 3, all.nearCamera.min.begin());
    std::copy(seen->nearMax, seen->nearMax + 3, all.nearCamera.max.begin());
    all.add(drawn, {camera[0], camera[1], camera[2]});
    seen->any = 1;
    std::copy(all.box.min.begin(), all.box.min.end(), seen->min);
    std::copy(all.box.max.begin(), all.box.max.end(), seen->max);
    std::copy(all.nearCamera.min.begin(), all.nearCamera.min.end(), seen->nearMin);
    std::copy(all.nearCamera.max.begin(), all.nearCamera.max.end(), seen->nearMax);
    return LIBERA_OK;
}
