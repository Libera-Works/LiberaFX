// #150 the Light Renderer (docs/site/light-renderer.md) in Godot: Core decides which particles are lights and how strong
// (draw::LightFrame); here each of its slots is one OmniLight3D of the RenderingServer, without a node, in all three
// renderers. Fake lights go to the picture pass (LiberaFxGodotFakeLights.h) where the renderer has one, else they are engine lights.
//
// Units: Godot's omni light with attenuation 2 gives (1 - (d / range)^4)^2 / d^2, and energy 1 lights a white matte surface at
// distance 1 to white: Core's own falloff and brightness. d is in Godot units, so the energy grows with their square.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotLodViews.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx::godot_adapter {

auto PackageRenderRenderer::readCpuLight(const draw::Draw& described, CpuParticleDraw& draw) -> Result
{
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    draw.light = std::make_shared<const draw::Draw>(described);
    return Result::Ok;
}

auto PackageRenderRenderer::makeCpuLightRenderable(const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result
{
    out.bounds = draw.bounds;
    out.lightKey = lod_views::nextDrawKey();
    if (draw.light->light.type == draw::LightType::Fake) out.fakeLights = fake_lights::create();
    return draw::LightFrame::create(*draw.light, out.lights);
}

auto PackageRenderRenderer::updateCpuLights(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    using RS = godot::RenderingServer;
    auto* server = RS::get_singleton();
    if (!server || !renderable.lights) return Result::NotReady;
    const auto unit = host.coordinateBasis().unitsPerMetre;
    const auto quality = host.hostQuality();
    // One light serves every camera: it is on while a camera's band draws it (docs/design/light-renderer.md section 4).
    if (host.displayHidden() || (draw.sort.levels.table && draw.sort.levels.entry >= 0 && renderable.hasPlaced &&
            !draw_order::drawnAnywhere(draw.sort, renderable.lightKey, unit, renderable.placed.origin,
                lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)))))
    {
        buildCpuDraw(scope, draw, renderable, true); // marks it off (quality/LOD)
        renderable.lights->clear();
        showCpuLights(renderable, node, false, false);
        return Result::Ok;
    }
    auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto projection = defaultHostProjection();
    auto seen = draw::RendererFrameView{};
    auto* viewport = node.get_viewport();
    if (auto* camera = render_views::cameraFor(draw.sort.view, &node, viewport ? viewport->get_camera_3d() : nullptr); camera && draw.viewDependent != 0)
    {
        lod_views::warnDecalCameras(node, draw.viewDependent, renderable.lightKey, draw.sort.viewLayer); // #285: one camera, as a decal
        const auto global = camera->get_global_transform();
        const godot::Vector3 columns[] = {global.basis.get_column(0).normalized(), global.basis.get_column(1).normalized(),
            -global.basis.get_column(2).normalized(), global.origin};
        for (auto column = 0; column < 4; ++column)
            for (auto row = 0; row < 3; ++row) view[static_cast<std::size_t>(row * 4 + column)] = columns[column][row];
        hostProjection(camera, projection);
        seen.cameraToWorld = view.data();
        seen.projection = projection.data();
    }
    const auto fake = renderable.fakeLights && fake_lights::supported();
    if (const auto result = renderable.lights->update(host, scope, seen, fake); result != Result::Ok) return result;
    const auto place = renderable.lights->place();
    renderable.placed = godot::Transform3D(godot::Basis(), godot::Vector3(place[0], place[1], place[2]));
    renderable.hasPlaced = true;

    const auto& lights = renderable.lights->lights();
    if (renderable.fakeLights)
    {
        if (fake)
        {
            fake_lights::show(*renderable.fakeLights, node, renderable.lightKey, draw.sort.viewLayer, lights, unit);
            renderable.lightShown.assign(renderable.engineLights.size(), false); // of a time with MSAA
            renderable.activeCount = static_cast<std::uint32_t>(lights.size());
            return Result::Ok;
        }
        fake_lights::hide(*renderable.fakeLights);
    }
    const auto needed = lights.empty() ? std::size_t{} : static_cast<std::size_t>(lights.back().slot) + 1; // ascending by slot
    while (renderable.engineLights.size() < needed)
    {
        auto light = OwnedRenderingRid(server->omni_light_create());
        auto instance = OwnedRenderingRid(server->instance_create());
        if (!light.isValid() || !instance.isValid()) return Result::InsufficientWork;
        server->light_set_param(light.get(), RS::LIGHT_PARAM_ATTENUATION, 2);
        server->light_set_param(light.get(), RS::LIGHT_PARAM_VOLUMETRIC_FOG_ENERGY, 0);
        server->light_set_shadow(light.get(), false);
        server->light_set_bake_mode(light.get(), RS::LIGHT_BAKE_DISABLED); // it is never part of the scene's indirect light
        server->instance_set_base(instance.get(), light.get());
        server->instance_set_visible(instance.get(), false);
        renderable.engineLights.push_back(std::move(light));
        renderable.engineLightInstances.push_back(std::move(instance));
    }
    auto world = worldOf(node);
    const auto scenario = world.is_valid() ? world->get_scenario() : godot::RID{};
    renderable.lightShown.assign(renderable.engineLights.size(), false);
    for (const auto& item : lights)
    {
        const auto& light = renderable.engineLights[item.slot];
        const auto& instance = renderable.engineLightInstances[item.slot];
        const auto top = std::max({item.color[0], item.color[1], item.color[2]});
        if (!(top > 0)) continue;
        // The server takes an sRGB colour of 0 to 1; the rest of the strength is the energy.
        server->light_set_color(light.get(), godot::Color(item.color[0] / top, item.color[1] / top, item.color[2] / top).linear_to_srgb());
        server->light_set_param(light.get(), RS::LIGHT_PARAM_ENERGY, static_cast<float>(top * unit * unit));
        server->light_set_param(light.get(), RS::LIGHT_PARAM_RANGE, item.radius);
        server->instance_set_scenario(instance.get(), scenario);
        server->instance_set_transform(instance.get(), godot::Transform3D(godot::Basis(),
            godot::Vector3(item.position[0], item.position[1], item.position[2])));
        renderable.lightShown[item.slot] = true;
    }
    renderable.activeCount = static_cast<std::uint32_t>(lights.size());
    return Result::Ok;
}

void PackageRenderRenderer::showCpuLights(CpuParticleRenderInstance& renderable, godot::Node3D& scope, bool visible, bool exiting)
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return;
    if (!visible) renderable.activeCount = 0;
    const auto shown = visible && !exiting && scope.is_inside_tree() && scope.is_visible_in_tree();
    if (renderable.fakeLights && !shown) fake_lights::hide(*renderable.fakeLights);
    for (auto slot = std::size_t{}; slot < renderable.engineLightInstances.size(); ++slot)
    {
        const auto& instance = renderable.engineLightInstances[slot];
        if (exiting) server->instance_set_scenario(instance.get(), godot::RID{});
        server->instance_set_visible(instance.get(), shown && slot < renderable.lightShown.size() && renderable.lightShown[slot]);
    }
}

} // namespace liberafx::godot_adapter
