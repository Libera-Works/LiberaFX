// #175 GPU Decal Renderer in Godot. See LiberaFxGodotGpuDecals.h.
#include "LiberaFxGodotGpuDecals.h"
#include "LiberaFxGodotGpuDetail.h"
#include "../Render/LiberaFxGodotLodViews.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

// #258: at most this many further camera groups (lod_views groups up to four).
constexpr auto kLbMaxDecalGroups = 3u;

namespace gpu_decals_detail {

// One ring slot's download callback; owns only a weak state, so a late download after release is dropped.
class RowsCallable final : public CallableCustom {
public:
    RowsCallable(const std::shared_ptr<GpuDecalState>& state, std::uint32_t slot) : state_(state), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU decal readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        const auto state = state_.lock();
        if (!state) return;
        std::lock_guard<std::mutex> guard(state->lock);
        state->pending[slot_] = false;
        if (count < 1 || arguments[0]->get_type() != Variant::PACKED_BYTE_ARRAY) return;
        const auto bytes = PackedByteArray(*arguments[0]);
        state->latest.resize(static_cast<std::size_t>(bytes.size()) / 4u);
        if (!state->latest.empty()) std::memcpy(state->latest.data(), bytes.ptr(), state->latest.size() * 4u);
        state->fresh = true;
        ++state->received;
    }

private:
    std::weak_ptr<GpuDecalState> state_;
    std::uint32_t slot_;
};

// The built-in decal texture, as the CPU Decal Renderer's: a white disc whose alpha falls off smoothly to its rim.
auto softDisc() -> Ref<Texture2D>
{
    constexpr auto size = 64;
    auto image = Image::create_empty(size, size, false, Image::FORMAT_RGBA8);
    if (image.is_null()) return {};
    for (auto y = 0; y < size; ++y)
        for (auto x = 0; x < size; ++x)
        {
            const auto u = (x + 0.5) / size * 2 - 1, v = (y + 0.5) / size * 2 - 1;
            const auto r = std::min(1.0, std::sqrt(u * u + v * v));
            image->set_pixel(x, y, Color(1, 1, 1, static_cast<float>(1 - r * r * (3 - 2 * r))));
        }
    return ImageTexture::create_from_image(image);
}

} // namespace gpu_decals_detail

void attachGpuDecals(Emitter& emitter)
{
    auto& resources = emitter.particleResources();
    if (!resources.decals) resources.decals = std::make_shared<GpuDecalState>();
    auto& state = *resources.decals;
    if (auto* material = Object::cast_to<BaseMaterial3D>(emitter.spriteMaterial.engine.ptr()))
    {
        state.albedo = material->get_texture(BaseMaterial3D::TEXTURE_ALBEDO);
        state.normal = material->get_texture(BaseMaterial3D::TEXTURE_NORMAL);
        state.emission = material->get_texture(BaseMaterial3D::TEXTURE_EMISSION);
        state.tint = material->get_albedo();
    }
    if (state.albedo.is_null()) state.albedo = gpu_decals_detail::softDisc();
    // Max angle as Godot's normal fade (the CPU rule): beyond 90 degrees Godot projects on every surface.
    state.normalFade = emitter.decalMaxAngle < 90
        ? static_cast<float>(std::clamp(std::cos(emitter.decalMaxAngle * 3.14159265358979323846 / 180), 0.0, 0.999)) : 0.0f;
}

namespace gpu_decals_detail {

// One download of the Render Graph output rows into state's ring unless every slot is in flight.
auto readBack(RenderingDevice& device, Emitter& emitter, const std::shared_ptr<GpuDecalState>& shared) -> bool
{
    auto& resources = emitter.particleResources();
    if (!shared || !resources.renderOutputs.is_valid()) return true;
    auto slot = -1;
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        for (auto index = 0u; index < GpuDecalState::Ring && slot < 0; ++index)
            if (!shared->pending[index])
            {
                shared->pending[index] = true;
                slot = static_cast<int>(index);
            }
    }
    if (slot < 0) return true; // every download in flight: skip, never wait
    const auto bytes = static_cast<std::uint32_t>(emitter.capacity) * emitter.renderStride * 4u;
    if (device.buffer_get_data_async(resources.renderOutputs,
            Callable(memnew(gpu_decals_detail::RowsCallable(shared, static_cast<std::uint32_t>(slot)))), 0, bytes) != OK)
    {
        std::lock_guard<std::mutex> guard(shared->lock);
        shared->pending[slot] = false;
        return false;
    }
    std::lock_guard<std::mutex> guard(shared->lock);
    ++shared->queued;
    return true;
}

} // namespace gpu_decals_detail

auto recordGpuDecalReadback(RenderingDevice& device, Emitter& emitter) -> bool
{
    return gpu_decals_detail::readBack(device, emitter, emitter.particleResources().decals);
}

void updateGpuDecalGroups(Emitter& emitter)
{
    const auto& shared = emitter.particleResources().decals;
    if (!shared) return;
    auto& state = *shared;
    if (state.lodKey == 0) state.lodKey = lod_views::nextDrawKey();
    const auto key = state.lodKey;
    const auto readsFade = emitter.readsLodFade && emitter.sort.levels.table;
    if (readsFade)
    {
        lod_views::markFades(key);
        lod_views::splitsByFade(key);
    }
    const auto groups = readsFade ? std::min(lod_views::fadeVariants(key), 1 + static_cast<int>(kLbMaxDecalGroups)) : 1;
    emitter.lodFadeGroups.assign(static_cast<std::size_t>(groups), std::array<float, 4>{1.0f, 1.0f, 0.0f, 0.0f});
    for (auto group = 0; readsFade && group < groups; ++group)
    {
        const lod_views::ScopedVariant scoped(group);
        double fade[4];
        lod_views::lodFade(key, fade);
        for (auto lane = 0; lane < 4; ++lane)
            emitter.lodFadeGroups[static_cast<std::size_t>(group)][static_cast<std::size_t>(lane)] = static_cast<float>(fade[lane]);
    }
    emitter.lodFade = emitter.lodFadeGroups.front();
    while (state.groups.size() > static_cast<std::size_t>(groups - 1))
    {
        releaseGpuDecals(state.groups.back().get());
        state.groups.pop_back();
    }
    while (state.groups.size() < static_cast<std::size_t>(groups - 1))
    {
        auto group = std::make_shared<GpuDecalState>();
        group->albedo = state.albedo;
        group->normal = state.normal;
        group->emission = state.emission;
        group->tint = state.tint;
        group->normalFade = state.normalFade;
        group->lodKey = key;
        state.groups.push_back(std::move(group));
    }
}

auto recordGpuDecalGroups(RenderingDevice& device, const RID& renderPipeline, Emitter& emitter) -> bool
{
    const auto& shared = emitter.particleResources().decals;
    if (!shared || shared->groups.empty()) return true;
    const auto own = emitter.lodFade;
    auto ok = true;
    for (auto index = std::size_t{}; ok && index < shared->groups.size() && index + 1 < emitter.lodFadeGroups.size(); ++index)
    {
        emitter.lodFade = emitter.lodFadeGroups[index + 1];
        ok = gpu_runtime_detail::recordRenderGraph(device, renderPipeline, emitter) && gpu_decals_detail::readBack(device, emitter, shared->groups[index]);
    }
    emitter.lodFade = own;
    return ok;
}

namespace gpu_decals_detail {

// The layers of one decal: group 0 the LOD view layers (#146/#185; Godot culls decals by the camera's cull mask, so
// they are updated every frame because the cameras move), a further group its cameras' layers (#258).
void applyLayers(const RID& instance, Emitter& emitter, const GpuDecalState& state, int group)
{
    if (group > 0)
    {
        if (auto* server = RenderingServer::get_singleton())
            server->instance_set_layer_mask(instance, lod_views::variantMask(state.lodKey, group));
    }
    else if (emitter.sort.levels.table)
        draw_order::applyInstance(instance, emitter.sort, emitter.lodUnitsPerMetre, &emitter.sortAnchor, emitter.lodTier, state.lodKey);
}

void placeRows(Emitter& emitter, Node3D& root, GpuDecalState& state, int group)
{
    for (auto index = std::uint32_t{}; index < state.active && index < state.instances.size(); ++index)
        applyLayers(state.instances[index], emitter, state, group);
    auto rows = std::vector<float>{};
    {
        std::lock_guard<std::mutex> guard(state.lock);
        if (!state.fresh) return;
        state.fresh = false;
        rows.swap(state.latest);
    }
    const auto stride = static_cast<std::size_t>(emitter.renderStride);
    const auto& slots = emitter.modelSlots; // position, xAxis, yAxis, zAxis, size, color (the model renderer's order)
    // Effect world to the GPU root's space: the coordinate basis, then the instance origin (#144 stage 5).
    const auto& e = emitter.effectToHost;
    const auto toHost = Transform3D(Basis(Vector3(e[0], e[4], e[8]), Vector3(e[1], e[5], e[9]), Vector3(e[2], e[6], e[10])),
        Vector3(static_cast<real_t>(e[3] + emitter.originHost[0]), static_cast<real_t>(e[7] + emitter.originHost[1]),
            static_cast<real_t>(e[11] + emitter.originHost[2])));
    auto* server = RenderingServer::get_singleton();
    if (!server) return;
    const auto world = root.get_world_3d();
    const auto scenario = world.is_valid() ? world->get_scenario() : RID{};
    const auto rootTransform = root.get_global_transform();
    auto shown = std::uint32_t{};
    for (auto row = std::size_t{}; stride > 0 && row + stride <= rows.size(); row += stride)
    {
        const auto* values = rows.data() + row;
        const auto read = [&](std::size_t slot) { return Vector3(values[slots[slot]], values[slots[slot] + 1], values[slots[slot] + 2]); };
        const auto size = read(4);
        const auto basis = toHost.basis * Basis(read(1) * size.x, read(2) * size.y, read(3) * size.z); // columns: the box axes
        const auto center = toHost.xform(read(0));
        const auto determinant = basis.determinant();
        if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12 || !center.is_finite()) continue; // a dead slot's zero row
        if (shown >= state.decals.size())
        {
            const auto decal = server->decal_create();
            const auto instance = server->instance_create();
            if (!decal.is_valid() || !instance.is_valid()) break;
            server->decal_set_size(decal, Vector3(1, 1, 1));
            server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_ALBEDO, state.albedo->get_rid());
            if (state.normal.is_valid()) server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_NORMAL, state.normal->get_rid());
            if (state.emission.is_valid())
                server->decal_set_texture(decal, RenderingServer::DECAL_TEXTURE_EMISSION, state.emission->get_rid());
            server->decal_set_normal_fade(decal, state.normalFade);
            server->instance_set_base(instance, decal);
            state.decals.push_back(decal);
            state.instances.push_back(instance);
            state.placed.emplace_back();
        }
        const auto placed = rootTransform * Transform3D(basis, center);
        server->decal_set_modulate(state.decals[shown],
            Color(values[slots[5]], values[slots[5] + 1], values[slots[5] + 2], values[slots[5] + 3]) * state.tint);
        server->instance_set_scenario(state.instances[shown], scenario);
        server->instance_set_transform(state.instances[shown], placed);
        applyLayers(state.instances[shown], emitter, state, group);
        server->instance_set_visible(state.instances[shown], root.is_visible_in_tree());
        state.placed[shown] = placed;
        ++shown;
    }
    for (auto index = shown; index < state.instances.size(); ++index) server->instance_set_visible(state.instances[index], false);
    state.active = shown;
}

} // namespace gpu_decals_detail

void placeGpuDecals(Emitter& emitter, Node3D& root)
{
    const auto& shared = emitter.particleResources().decals;
    if (!shared) return;
    gpu_decals_detail::placeRows(emitter, root, *shared, 0);
    for (auto index = std::size_t{}; index < shared->groups.size(); ++index)
        gpu_decals_detail::placeRows(emitter, root, *shared->groups[index], static_cast<int>(index) + 1);
}

void releaseGpuDecals(GpuDecalState* state)
{
    if (!state) return;
    if (auto* server = RenderingServer::get_singleton())
    {
        for (const auto& instance : state->instances) server->free_rid(instance);
        for (const auto& decal : state->decals) server->free_rid(decal);
    }
    state->instances.clear();
    state->decals.clear();
    state->placed.clear();
    state->active = 0;
    for (const auto& group : state->groups) releaseGpuDecals(group.get());
    state->groups.clear();
}

} // namespace liberafx::godot_adapter::gpu_detail
