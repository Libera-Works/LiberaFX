// #150 the lights of a Light Renderer card through the C ABI (liberafx/renderer/Light.h).
#include "LbInteropInternal.h"
#include "LbInteropDrawDescriptionInternal.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"
#include "liberafx/engine/Renderer/LbLights.h"
#include "liberafx/engine/Renderer/LbWorldLights.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <thread>
#include <vector>

struct LiberaLightCard final {
    std::thread::id owner = std::this_thread::get_id();
    std::unique_ptr<liberafx::draw::LightCard> card;
    std::vector<LiberaLight> list;
    bool gpu = false;
};

struct LiberaBoxLightsState final {
    liberafx::draw::BoxLightSelection selection;
};

using namespace liberafx::interop_detail;
using liberafx::draw::LightCard;

namespace {
void give(LiberaLightCard& card, LiberaLightCardOutput& output)
{
    card.list.clear();
    for (const auto& item : card.card->lights())
    {
        auto& light = card.list.emplace_back();
        std::copy(item.position.begin(), item.position.end(), light.position);
        std::copy(item.color.begin(), item.color.end(), light.color);
        std::copy(item.tint.begin(), item.tint.end(), light.tint);
        light.strength = item.strength;
        light.radius = item.radius;
        light.particle = item.particle;
        light.slot = item.slot;
    }
    output.mode = static_cast<std::uint32_t>(card.card->mode());
    output.lights = card.list.data();
    output.count = static_cast<std::uint32_t>(card.list.size());
    output.ticket = card.card->ticket();
    output.notice = card.card->notice();
}

auto readRows(const LiberaLightRows& rows, liberafx::draw::LightRows& out) -> bool
{
    if (rows.structSize < sizeof(LiberaLightRows) || rows.reserved || (rows.count && !rows.values)) return false;
    out = {rows.values, rows.count, rows.stride};
    static constexpr std::uint32_t widths[] = {3, 4, 1, 1};
    for (auto slot = std::size_t{}; slot < 4; ++slot)
    {
        if (rows.stride < widths[slot] || rows.slots[slot] > rows.stride - widths[slot]) return false;
        out.slots[slot] = rows.slots[slot];
    }
    std::copy(std::begin(rows.toWorld), std::end(rows.toWorld), out.toWorld.begin());
    out.unitsPerMetre = rows.unitsPerMetre;
    out.time = rows.time;
    return true;
}

template <typename Make>
auto make(LiberaLightCardHandle* outCard, bool gpu, Make&& create) -> LiberaResult
{
    auto made = std::unique_ptr<LiberaLightCard>(new (std::nothrow) LiberaLightCard);
    if (!made) return LIBERA_OUT_OF_MEMORY;
    made->gpu = gpu;
    const auto result = create(made->card);
    if (result == liberafx::Result::Ok) *outCard = made.release();
    return toLiberaResult(result);
}
} // namespace

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_light_card_create(LiberaRenderDescriptionHandle description, uint32_t draw, LiberaLightCardHandle* outCard)
{
    if (!outCard) return LIBERA_INVALID_ARGUMENT;
    *outCard = nullptr;
    if (!description) return LIBERA_INVALID_HANDLE;
    if (draw >= description->description.draws.size()) return LIBERA_INVALID_ARGUMENT;
    return make(outCard, false, [&](auto& card) { return LightCard::create(description->description.draws[draw], card); });
}

LiberaResult LIBERA_INTEROP_CALL libera_light_card_create_gpu(uint32_t lightType, uint32_t maximum, LiberaLightCardHandle* outCard)
{
    if (!outCard) return LIBERA_INVALID_ARGUMENT;
    *outCard = nullptr;
    if (lightType > 1) return LIBERA_INVALID_ARGUMENT;
    const auto settings = liberafx::draw::LightSettings{static_cast<liberafx::draw::LightType>(lightType), maximum};
    return make(outCard, true, [&](auto& card) { return LightCard::create(settings, card); });
}

void LIBERA_INTEROP_CALL libera_light_card_destroy(LiberaLightCardHandle card) { delete card; }

LiberaResult LIBERA_INTEROP_CALL libera_light_card_update(LiberaLightCardHandle card, LiberaSpawnableHostHandle host,
    const LiberaAdapterScope* scope, const LiberaLightCardInput* input, LiberaLightCardOutput* output)
{
    if (!output || output->structSize < sizeof(LiberaLightCardOutput)) return LIBERA_INVALID_ARGUMENT;
    *output = {sizeof(LiberaLightCardOutput)};
    if (!card) return LIBERA_INVALID_HANDLE;
    if (card->owner != std::this_thread::get_id()) return LIBERA_BUSY;
    if (!input || input->structSize < sizeof(LiberaLightCardInput) || input->visible > 1 || !(input->unitsPerMetre > 0)) return LIBERA_INVALID_ARGUMENT;
    auto from = liberafx::draw::LightCardInput{input->visible != 0, input->noFake, input->unitsPerMetre};
    from.world = input->world;
    from.play = input->play;
    if (card->gpu)
    {
        auto rows = liberafx::draw::LightRows{};
        if (host || scope || input->view || (input->rows && !readRows(*input->rows, rows))) return LIBERA_INVALID_ARGUMENT;
        from.rows = input->rows ? &rows : nullptr;
        from.ticket = input->ticket;
        const auto result = card->card->update(from);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        try
        {
            give(*card, *output);
            return LIBERA_OK;
        }
        catch (...)
        {
            return LIBERA_OUT_OF_MEMORY;
        }
    }
    auto place = liberafx::SpawnableScope{};
    if (scope && (scope->reserved || !readSpawnableScope(scope->kind, scope->container, scope->instance, place))) return LIBERA_INVALID_ARGUMENT;
    const auto* view = input->view;
    if (input->rows || (view && (view->structSize < sizeof(LiberaRendererView) || view->reserved))) return LIBERA_INVALID_ARGUMENT;
    if (view) from.view = {view->camera, view->projection, view->owner};
    return guardedSpawnable(host, [&]() -> LiberaResult {
        if (const auto result = card->card->update(*findSpawnableHost(host), place, from); result != liberafx::Result::Ok)
            return toLiberaResult(result);
        give(*card, *output);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_box_lights_create(LiberaBoxLightsHandle* outLights)
{
    if (!outLights) return LIBERA_INVALID_ARGUMENT;
    *outLights = nullptr;
    try
    {
        *outLights = new LiberaBoxLightsState;
        return LIBERA_OK;
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

void LIBERA_INTEROP_CALL libera_box_lights_destroy(LiberaBoxLightsHandle lights) { delete lights; }

LiberaResult LIBERA_INTEROP_CALL libera_box_lights_update(LiberaBoxLightsHandle lights, uint64_t world, uint64_t without, const double boxToWorld[16],
    const float size[3], double time, LiberaBoxLights* outLights)
{
    static_assert(sizeof(LiberaBoxLights) == sizeof(liberafx::draw::BoxLights) && offsetof(LiberaBoxLights, colors) == offsetof(liberafx::draw::BoxLights, colors));
    if (!outLights) return LIBERA_INVALID_ARGUMENT;
    *outLights = {};
    if (!lights) return LIBERA_INVALID_HANDLE;
    if (!boxToWorld || !size) return LIBERA_INVALID_ARGUMENT;
    try
    {
        const auto& found = lights->selection.update(world, without, boxToWorld, {size[0], size[1], size[2]}, time);
        std::memcpy(outLights, &found, sizeof(found));
        return LIBERA_OK;
    }
    catch (...)
    {
        return LIBERA_OUT_OF_MEMORY;
    }
}

double LIBERA_INTEROP_CALL libera_light_falloff(double distance, double radius, double minimum)
{
    return liberafx::draw::lightFalloff(distance, radius, minimum);
}

uint32_t LIBERA_INTEROP_CALL libera_fake_light_rows(const LiberaLight* lights, uint32_t count, const double toCamera[12],
    double unitsPerMetre, float* rows, uint32_t used, uint32_t capacity)
{
    if (!lights || !toCamera || !rows) return used;
    auto place = std::array<double, 12>{};
    std::copy(toCamera, toCamera + 12, place.begin());
    const auto most = std::min(capacity, liberafx::draw::kLbMaxCameraLights);
    for (auto index = 0u; index < count && used < most; ++index)
    {
        auto light = liberafx::draw::Light{};
        std::copy(std::begin(lights[index].position), std::end(lights[index].position), light.position.begin());
        std::copy(std::begin(lights[index].color), std::end(lights[index].color), light.color.begin());
        light.radius = lights[index].radius;
        auto row = std::array<float, liberafx::draw::kLbFakeLightRowFloats>{};
        if (!liberafx::draw::fakeLightRow(light, place, unitsPerMetre, row)) continue;
        std::copy(row.begin(), row.end(), rows + std::size_t{used++} * row.size());
    }
    return used;
}

uint32_t LIBERA_INTEROP_CALL libera_fake_light_room(uint32_t cpuLights, uint64_t gpuParticles, const char** notice)
{
    auto limit = false;
    const auto room = liberafx::draw::fakeLightRoom(cpuLights, gpuParticles, limit);
    const auto* line = notice ? liberafx::draw::fakeLightNotice(limit) : nullptr;
    if (notice) *notice = line;
    return room;
}

LiberaResult LIBERA_INTEROP_CALL libera_fake_light_constants(const LiberaFakeLightView* view, float constants[20])
{
    if (!view || view->structSize < sizeof(LiberaFakeLightView) || !constants || !view->width || !view->height || view->reserved)
        return LIBERA_INVALID_ARGUMENT;
    auto from = liberafx::draw::FakeLightView{view->width, view->height, view->step, view->orthographic != 0, {view->scale[0], view->scale[1]},
        {view->shift[0], view->shift[1]}, view->flipped != 0, {view->depth[0], view->depth[1]}, {view->first[0], view->first[1]},
        view->engineNormals != 0, view->pictureLight, view->clipUp};
    const auto made = liberafx::draw::fakeLightConstants(from);
    std::memcpy(constants, &made, sizeof(made));
    return LIBERA_OK;
}

static liberafx::draw::FakeLightCameras& fakeLightCameras()
{
    static auto cameras = liberafx::draw::FakeLightCameras{};
    return cameras;
}

LiberaResult LIBERA_INTEROP_CALL libera_fake_light_next(uint64_t camera, uint64_t frame, double resolution, uint32_t seen, const double projection[16],
    LiberaFakeLightView* view, float constants[20], uint32_t* outDraw)
{
    if (!outDraw) return LIBERA_INVALID_ARGUMENT;
    *outDraw = 0;
    if (camera == 0 || seen > 1 || (seen && (!view || view->structSize < sizeof(LiberaFakeLightView) || !constants || !projection || !view->width ||
        !view->height || view->reserved))) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto next = liberafx::draw::FakeLightView{};
        if (seen)
        {
            next.width = view->width;
            next.height = view->height;
        }
        if (!fakeLightCameras().next(camera, frame, resolution, seen != 0, next)) return LIBERA_OK;
        auto matrix = std::array<double, 16>{};
        std::copy_n(projection, 16, matrix.begin());
        liberafx::draw::setProjection(next, matrix);
        view->step = next.step;
        view->orthographic = next.orthographic ? 1u : 0u;
        std::copy(next.scale.begin(), next.scale.end(), view->scale);
        std::copy(next.shift.begin(), next.shift.end(), view->shift);
        std::copy(next.depth.begin(), next.depth.end(), view->depth);
        *outDraw = 1;
        return libera_fake_light_constants(view, constants);
    }
    catch (const std::bad_alloc&) { return LIBERA_OUT_OF_MEMORY; }
}

double LIBERA_INTEROP_CALL libera_fake_light_used(uint64_t camera) { return fakeLightCameras().used(camera); }

} // extern "C"
