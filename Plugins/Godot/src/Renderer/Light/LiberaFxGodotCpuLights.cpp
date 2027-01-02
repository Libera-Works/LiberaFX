// #150 the Light Renderer (docs/site/light-renderer.md) in Godot: Core decides which particles are lights and how strong
// (draw::LightCard); here each of its slots is one engine light (LiberaFxGodotEngineLights.h), in all three renderers. Fake lights
// go to the picture pass (LiberaFxGodotFakeLights.h) where the renderer has one, else they are engine lights.
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotLodViews.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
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
    return draw::LightCard::create(*draw.light, out.lights);
}

auto PackageRenderRenderer::updateCpuLights(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    if (!renderable.lights) return Result::NotReady;
    const auto unit = host.coordinateBasis().unitsPerMetre;
    const auto quality = host.hostQuality();
    // One light serves every camera: it is on while a camera's band draws it (docs/design/light-renderer.md section 4).
    if (host.displayHidden() || (draw.sort.levels.table && draw.sort.levels.entry >= 0 && renderable.hasPlaced &&
            !draw_order::drawnAnywhere(draw.sort, renderable.lightKey, unit, renderable.placed.origin,
                lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)))))
    {
        buildCpuDraw(scope, draw, renderable, true); // marks it off (quality/LOD)
        renderable.lights->hide();
        showCpuLights(renderable, node, false, false);
        renderable.picture = 0;
        return Result::Ok;
    }
    if (renderable.rests(stillPicture_)) return Result::Ok; // #515
    renderable.picture = stillPicture_;
    auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto projection = defaultHostProjection();
    auto seen = draw::RendererFrameView{};
    if (auto* camera = render_views::cameraFor(draw.sort.view, &node, render_views::effectCamera(&node)); camera && draw.viewDependent != 0)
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
    auto input = draw::LightCardInput{};
    input.noFake = fake_lights::unsupported();
    input.unitsPerMetre = unit;
    input.view = seen;
    input.world = lightWorldOf(node);
    input.play = root_ ? lightPlayOf(*root_) : 0;
    if (const auto result = renderable.lights->update(host, scope, input); result != Result::Ok) return result;
    if (const auto* notice = renderable.lights->notice()) godot::UtilityFunctions::push_warning(notice);
    const auto place = renderable.lights->place();
    renderable.placed = godot::Transform3D(godot::Basis(), godot::Vector3(place[0], place[1], place[2]));
    renderable.hasPlaced = true;

    const auto& lights = renderable.lights->lights();
    const auto fake = renderable.lights->mode() == draw::LightMode::Fake;
    if (fake) fake_lights::show(*renderable.fakeLights, node, renderable.lightKey, draw.sort.viewLayer, lights, unit);
    else if (renderable.fakeLights) fake_lights::hide(*renderable.fakeLights);
    if (fake) renderable.engineLights.clear(); // of a time with MSAA
    else if (const auto placed = renderable.engineLights.place(node, lights); placed != Result::Ok) return placed;
    renderable.activeCount = static_cast<std::uint32_t>(lights.size());
    return Result::Ok;
}

void PackageRenderRenderer::showCpuLights(CpuParticleRenderInstance& renderable, godot::Node3D& scope, bool visible, bool exiting)
{
    if (!visible) renderable.activeCount = 0;
    const auto shown = visible && !exiting && scope.is_inside_tree() && scope.is_visible_in_tree();
    if (renderable.fakeLights && !shown) fake_lights::hide(*renderable.fakeLights);
    if (renderable.lights && !shown) renderable.lights->hide(); // the smoke of the world does not keep them
    if (exiting) renderable.engineLights.leaveWorld();
    renderable.engineLights.show(shown);
}

} // namespace liberafx::godot_adapter
