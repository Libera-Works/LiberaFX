// #150 the lights of a Light Renderer card through the C ABI (liberafx/renderer/Light.h).
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"
#include "liberafx/engine/Renderer/LbLights.h"

#include <algorithm>
#include <memory>
#include <new>
#include <thread>
#include <vector>

struct LiberaLights final {
    std::thread::id owner = std::this_thread::get_id();
    std::unique_ptr<liberafx::draw::LightFrame> frame;
    std::vector<LiberaLight> list;
};

using namespace liberafx::interop_detail;

namespace {
auto update(LiberaLightsHandle lights, LiberaSpawnableHostHandle host, const LiberaAdapterScope* scope, const LiberaRendererView* view,
    bool all, const LiberaLight** outLights, uint32_t* count) -> LiberaResult
{
    if (!outLights || !count) return LIBERA_INVALID_ARGUMENT;
    *outLights = nullptr;
    *count = 0;
    if (!lights) return LIBERA_INVALID_HANDLE;
    if (lights->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    auto from = liberafx::SpawnableScope{};
    if (scope && (scope->reserved || !readSpawnableScope(scope->kind, scope->container, scope->instance, from))) return LIBERA_INVALID_ARGUMENT;
    if (view && (view->structSize < sizeof(LiberaRendererView) || view->reserved)) return LIBERA_INVALID_ARGUMENT;
    const auto seen = view ? liberafx::draw::RendererFrameView{view->camera, view->projection, view->owner} : liberafx::draw::RendererFrameView{};
    return guardedSpawnable(host, [&]() -> LiberaResult {
        if (const auto result = lights->frame->update(*findSpawnableHost(host), from, seen, all); result != liberafx::Result::Ok)
            return toLiberaResult(result);
        lights->list.clear();
        for (const auto& item : lights->frame->lights())
        {
            auto& light = lights->list.emplace_back();
            std::copy(item.position.begin(), item.position.end(), light.position);
            std::copy(item.color.begin(), item.color.end(), light.color);
            light.radius = item.radius;
            light.particle = item.particle;
            light.slot = item.slot;
        }
        *outLights = lights->list.data();
        *count = static_cast<std::uint32_t>(lights->list.size());
        return LIBERA_OK;
    });
}
} // namespace

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_lights_create(LiberaRenderDescriptionHandle description, uint32_t draw, LiberaLightsHandle* outLights)
{
    if (!outLights) return LIBERA_INVALID_ARGUMENT;
    *outLights = nullptr;
    if (!description) return LIBERA_INVALID_HANDLE;
    if (draw >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    auto made = std::unique_ptr<LiberaLights>(new (std::nothrow) LiberaLights);
    if (!made) return LIBERA_OUT_OF_MEMORY;
    const auto result = liberafx::draw::LightFrame::create(description->description.draws[draw], made->frame);
    if (result == liberafx::Result::Ok) *outLights = made.release();
    return toLiberaResult(result);
}

void LIBERA_INTEROP_CALL libera_lights_destroy(LiberaLightsHandle lights) { delete lights; }

LiberaResult LIBERA_INTEROP_CALL libera_lights_update(LiberaLightsHandle lights, LiberaSpawnableHostHandle host,
    const LiberaAdapterScope* scope, const LiberaRendererView* view, const LiberaLight** outLights, uint32_t* count)
{
    return update(lights, host, scope, view, false, outLights, count);
}

LiberaResult LIBERA_INTEROP_CALL libera_lights_update_all(LiberaLightsHandle lights, LiberaSpawnableHostHandle host,
    const LiberaAdapterScope* scope, const LiberaRendererView* view, const LiberaLight** outLights, uint32_t* count)
{
    return update(lights, host, scope, view, true, outLights, count);
}

LiberaResult LIBERA_INTEROP_CALL libera_lights_clear(LiberaLightsHandle lights)
{
    if (!lights) return LIBERA_INVALID_HANDLE;
    if (lights->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    lights->frame->clear();
    lights->list.clear();
    return LIBERA_OK;
}

double LIBERA_INTEROP_CALL libera_light_falloff(double distance, double radius, double minimum)
{
    return liberafx::draw::lightFalloff(distance, radius, minimum);
}

uint32_t LIBERA_INTEROP_CALL libera_fake_light_step(double resolution, uint32_t width, uint32_t height, uint32_t previous)
{
    return liberafx::draw::fakeLightStep(resolution, width, height, previous);
}

} // extern "C"
