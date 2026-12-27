// #150 GPU Light Renderer in Godot. See LiberaFxGodotGpuLights.h.
#include "LiberaFxGodotGpuLights.h"
#include "LiberaFxGodotGpuDetail.h"
#include "../Renderer/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

void attachGpuLights(Emitter& emitter)
{
    auto& state = emitter.particleResources().lights;
    if (state) return;
    state = std::make_shared<GpuLightState>();
    state->key = lod_views::nextDrawKey();
    draw::LightCard::create(draw::LightSettings{emitter.lightType, emitter.lightMaximum}, state->card);
    if (emitter.lightType == draw::LightType::Fake) state->fake = fake_lights::create();
}

auto needsGpuLights(Emitter& emitter, bool boxSeen) -> bool
{
    const auto& state = emitter.particleResources().lights;
    // An engine light stays when no camera sees it: its rows would be late when one does.
    return state && state->card && (boxSeen || state->card->mode() == draw::LightMode::Engine);
}

auto recordGpuLights(RenderingDevice& device, Emitter& emitter) -> bool
{
    const auto& state = emitter.particleResources().lights;
    if (!state) return true;
    {
        const auto guard = std::lock_guard(state->lock);
        if (state->ticket == 0) return true;
    }
    return recordRowsReadback(device, emitter, state);
}

namespace {

// Effect world to the GPU root's world: the coordinate basis, then the instance origin (#144 stage 5).
auto rowsToWorld(const Emitter& emitter, const Node3D& root) -> Transform3D
{
    const auto& e = emitter.effectToHost;
    return root.get_global_transform() * Transform3D(Basis(Vector3(e[0], e[4], e[8]), Vector3(e[1], e[5], e[9]), Vector3(e[2], e[6], e[10])),
        Vector3(static_cast<real_t>(e[3] + emitter.originHost[0]), static_cast<real_t>(e[7] + emitter.originHost[1]),
            static_cast<real_t>(e[11] + emitter.originHost[2])));
}

auto readRows(const Emitter& emitter, const Node3D& root, const std::vector<float>& values) -> draw::LightRows
{
    auto rows = draw::LightRows{};
    rows.values = values.data();
    rows.stride = emitter.renderStride;
    rows.count = values.size() / rows.stride;
    for (auto slot = std::size_t{}; slot < rows.slots.size(); ++slot) rows.slots[slot] = emitter.modelSlots[slot];
    const auto toWorld = rowsToWorld(emitter, root);
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) rows.toWorld[static_cast<std::size_t>(row * 4 + column)] = toWorld.basis.rows[row][column];
        rows.toWorld[static_cast<std::size_t>(row * 4 + 3)] = toWorld.origin[row];
    }
    rows.unitsPerMetre = unitsPerMetreOf(emitter);
    rows.time = emitter.renderTime;
    return rows;
}

} // namespace

auto placeGpuLights(Emitter& emitter, Node3D& root, bool visible) -> Result
{
    auto& resources = emitter.particleResources();
    if (!resources.lights) return Result::Ok;
    auto& state = *resources.lights;
    if (!state.card) return Result::InsufficientWork;
    auto input = draw::LightCardInput{};
    input.visible = visible && emitter.buildRender && root.is_inside_tree() && root.is_visible_in_tree();
    input.noFake = fake_lights::unsupported();
    input.unitsPerMetre = unitsPerMetreOf(emitter);
    auto rows = draw::LightRows{};
    if (takeRows(state, state.taken, &input.ticket) && emitter.renderStride != 0 && root.is_inside_tree())
    {
        rows = readRows(emitter, root, state.taken);
        input.rows = &rows;
    }
    if (const auto result = state.card->update(input); result != Result::Ok) return result;
    if (const auto* notice = state.card->notice()) UtilityFunctions::print(notice);
    {
        const auto guard = std::lock_guard(state.lock);
        state.ticket = state.card->ticket();
    }
    const auto mode = state.card->mode();
    if (state.fake)
    {
        if (mode == draw::LightMode::Fake && resources.renderOutputs.is_valid())
        {
            auto shown = fake_lights::GpuRows{};
            shown.outputs = resources.renderOutputs;
            shown.capacity = static_cast<std::uint32_t>(emitter.capacity);
            shown.stride = emitter.renderStride;
            for (auto slot = std::size_t{}; slot < shown.slots.size(); ++slot) shown.slots[slot] = emitter.modelSlots[slot];
            shown.toWorld = rowsToWorld(emitter, root);
            fake_lights::show(*state.fake, root, state.key, emitter.sort.viewLayer, shown, state.box, input.unitsPerMetre);
        }
        else fake_lights::hide(*state.fake);
    }
    const auto engine = mode == draw::LightMode::Engine;
    if (engine) lod_views::warnDecalCameras(root, emitter.viewDependent, state.key, emitter.sort.viewLayer); // #285: one camera, as a decal
    state.engine.clear();
    const auto placed = engine ? state.engine.place(root, state.card->lights()) : Result::Ok;
    state.engine.show(engine);
    return placed;
}

void releaseGpuLights(std::shared_ptr<GpuLightState>& state)
{
    if (state && state->fake) fake_lights::hide(*state->fake);
    state.reset();
}

} // namespace liberafx::godot_adapter::gpu_detail
