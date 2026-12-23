// #171 CPU Decal Renderer (docs/site/decal-renderer.md) in Godot: one RenderingServer decal per particle, placed by
// the decal Render Graph (position, xAxis, yAxis, zAxis, size, color) in the draw space (effect world under the Draw
// Matrix, else the scope), then into the world through the draw placement like the metaball surface. A Godot decal
// projects along its local -Y over a box from -size/2 to size/2, which is the Libera box as it is (decal_box::place). Color is the decal's modulate (alpha fades it); Max angle becomes
// the decal's normal fade. Its textures come from the Engine Material (a BaseMaterial3D's albedo, normal and
// emission textures and its albedo color); without one it projects its whole box in the decal colour (#282).
#include "LiberaFxGodotDecalBox.h"
#include "LiberaFxGodotRenderDetail.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotCameraProjection.h"
#include "LiberaFxGodotCoordinates.h"
#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {

namespace cpu_decals_detail {

// Max angle (degrees) as Godot's normal fade: surfaces whose normal is further than maxAngle from the box's Y Axis
// get no decal. Godot cannot tell surfaces facing away (beyond 90 degrees), so 90 and more project on all.
auto normalFade(double maxAngle) -> float
{
    if (!(maxAngle < 90)) return 0;
    return static_cast<float>(std::clamp(std::cos(maxAngle * 3.14159265358979323846 / 180), 0.0, 0.999));
}

} // namespace cpu_decals_detail

auto PackageRenderRenderer::readCpuDecal(const draw::Draw& described, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, const std::vector<GeneratedGpuDrawTexture>* generated,
    CpuParticleDraw& draw) -> Result
{
    draw.decal = true;
    if (const auto read = readCpuCommon(described, draw); read != Result::Ok) return read;
    draw.decalMaxAngle = described.decal.maxAngle;
    if (!described.materials.empty())
    {
        auto source = sprites::materialSource(described);
        source.material = "builtin:engine-material";
        const auto result = prepareSpriteMaterial(source, textureBindings, materialBindings, draw.material);
        if (result != Result::Ok) return result;
    }
    // #428: a Godot decal runs no shader and copies its textures once into an 8-bit atlas, so a Fluid 2D's texture cannot
    // reach it: left out, and said once (docs/site/engine-differences.md).
    static auto warned = false; // main thread only
    if (!warned && generated && std::any_of(generated->begin(), generated->end(),
            [&](const auto& binding) { return binding.nodeId == draw.nodeId; }))
    {
        warned = true;
        godot::UtilityFunctions::push_warning("LIBERA FX: a Decal Renderer's Engine Material reads a Fluid 2D's texture. "
            "Godot's decals cannot show it; the decal draws without it.");
    }
    return Result::Ok;
}

auto PackageRenderRenderer::makeCpuDecalRenderable(const CpuParticleDraw& draw, CpuParticleRenderInstance& out) -> Result
{
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    if (!draw.renderGraph || RenderGraphEvaluator::create(draw.renderGraph, evaluator) != Result::Ok)
        return Result::InvalidBinary;
    out.renderEvaluator = std::move(evaluator);
    out.bounds = draw.bounds;
    if (auto* material = godot::Object::cast_to<godot::BaseMaterial3D>(draw.material.engine.ptr()))
    {
        out.decalAlbedo = material->get_texture(godot::BaseMaterial3D::TEXTURE_ALBEDO);
        out.decalNormal = material->get_texture(godot::BaseMaterial3D::TEXTURE_NORMAL);
        out.decalEmission = material->get_texture(godot::BaseMaterial3D::TEXTURE_EMISSION);
        out.decalTint = material->get_albedo();
    }
    if (out.decalAlbedo.is_null()) out.decalAlbedo = decal_box::filledTexture();
    return out.decalAlbedo.is_null() ? Result::InsufficientWork : Result::Ok;
}

auto PackageRenderRenderer::updateCpuDecals(SpawnableHost& host, const SpawnableScope& scope, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node) -> Result
{
    constexpr auto maximumDecals = std::size_t{65536};
    auto* server = godot::RenderingServer::get_singleton();
    if (!server || !renderable.renderEvaluator || !draw.renderGraph) return Result::InvalidBinary;
    // The draw transform, as the metaball surface's: the Draw Matrix under the coordinate basis, else the scope.
    auto effectDraw = godot::Transform3D{};
    if (!draw.drawRows.empty())
    {
        auto rows = std::array<std::array<double, 4>, 4>{};
        for (auto row = 0u; row < 4; ++row)
        {
            auto width = std::uint8_t{};
            const auto result = scope.kind == SpawnableScopeKind::Effect
                ? host.rootValue(draw.drawRows[row].data(), rows[row].data(), width)
                : host.childValue(scope.containerId, scope.instanceId, draw.drawRows[row].data(), rows[row].data(), width);
            if (result != Result::Ok || width != 4) return Result::InvalidValueType;
            for (const auto value : rows[row]) if (!std::isfinite(value)) return Result::NonFinite;
        }
        const auto basis = godot::Basis(godot::Vector3(rows[0][0], rows[1][0], rows[2][0]),
            godot::Vector3(rows[0][1], rows[1][1], rows[2][1]), godot::Vector3(rows[0][2], rows[1][2], rows[2][2]));
        effectDraw = godot::Transform3D(basis, godot::Vector3(rows[0][3], rows[1][3], rows[2][3]));
    }
    const auto placeDraw = draw_order::placeableDraw(effectDraw); // a singular Draw Matrix: by its position only
    auto drawTransform = godot::Transform3D{};
    auto placement = draw_order::Placement{};
    if (const auto placed = placeEffectDraw(host.coordinateBasis(), placeDraw, drawTransform, placement); placed != Result::Ok)
        return placed;
    renderable.placed = placement.instance;
    renderable.sortShift = placement.shift;
    renderable.hasPlaced = true;
    // #162: the Render Graph runs in effect world (the Draw Matrix in its context), as in Unreal and Unity, so a decal's
    // size is metres in the world whatever the owner's scale; each box is then taken back into the instance's draw space.
    const auto evalInverse = placeDraw.affine_inverse();
    auto count = std::size_t{};
    auto result = host.cpuParticleCount(scope, draw.systemNodeId.data(), count);
    if (result != Result::Ok) return result;
    if (count > maximumDecals) return Result::InsufficientWork;
    const auto& graph = *draw.renderGraph;
    const auto customStride = static_cast<std::size_t>(graph.customSlotCount());
    const auto stride = static_cast<std::size_t>(graph.stride());
    renderable.renderParticles.resize(count);
    renderable.renderCustom.assign(count * customStride, 0.0);
    renderable.renderOutputs.resize(count * stride);
    for (auto first = std::size_t{}; first < count; first += 256)
    {
        const auto chunk = std::min(std::size_t{256}, count - first);
        auto written = std::size_t{};
        result = host.cpuParticleReadRender(scope, draw.systemNodeId.data(), first, renderable.renderParticles.data() + first, chunk,
            written, customStride ? renderable.renderCustom.data() + first * customStride : nullptr, customStride);
        if (result != Result::Ok || written != chunk) return result == Result::Ok ? Result::InvalidBinary : result;
    }
    if (count > 0)
    {
        // The Render View: the current camera in the draw space, columns Right, Up, Forward and Position.
        auto view = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto projection = defaultHostProjection();
        auto* viewport = node.get_viewport();
        if (auto* camera = render_views::cameraFor(draw.sort.view, &node, viewport ? viewport->get_camera_3d() : nullptr))
        {
            const auto local = placeDraw * (godot::Transform3D(godot::Basis(), -placement.shift) *
                (placement.instance.affine_inverse() * camera->get_global_transform()));
            hostProjection(camera, projection);
            projection = scaledProjection(projection, local.basis.get_column(1).length());
            const godot::Vector3 columns[] = {local.basis.get_column(0).normalized(), local.basis.get_column(1).normalized(),
                -local.basis.get_column(2).normalized(), local.origin};
            for (auto column = 0; column < 4; ++column)
                for (auto row = 0; row < 3; ++row) view[row * 4 + column] = columns[column][row];
        }
        double context[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        for (auto row = 0; row < 3; ++row)
        {
            for (auto column = 0; column < 3; ++column) context[row * 4 + column] = effectDraw.basis.get_column(column)[row];
            context[row * 4 + 3] = effectDraw.origin[row];
        }
        result = renderable.renderEvaluator->setView(view.data(), projection.data());
        if (result == Result::Ok) result = renderable.renderEvaluator->setContext(context, 1);
        if (result == Result::Ok) result = renderable.renderEvaluator->setQuality(host.hostQuality());
        if (result == Result::Ok) result = setRenderGraphTime(*renderable.renderEvaluator, host, scope);
        if (result != Result::Ok) return result;
    }
    if (renderable.decalKey == 0) renderable.decalKey = lod_views::nextDrawKey(); // one LOD key for all its decals
    if (count > 0)
    {
        lod_views::warnDecalCameras(node, draw.viewDependent, renderable.decalKey, draw.sort.viewLayer); // #285
        result = renderable.renderEvaluator->evaluate(renderable.renderParticles.data(), count,
            customStride ? renderable.renderCustom.data() : nullptr, customStride, renderable.renderOutputs.data());
        if (result != Result::Ok) return result;
    }
    return placeCpuDecals(host, draw, renderable, node, placement, evalInverse, count, stride);
}

auto PackageRenderRenderer::placeCpuDecals(SpawnableHost& host, const CpuParticleDraw& draw,
    CpuParticleRenderInstance& renderable, godot::Node3D& node, const draw_order::Placement& placement,
    const godot::Transform3D& evalInverse, std::size_t count, std::size_t stride) -> Result
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return Result::NotReady;
    auto world = worldOf(node);
    const auto scenario = world.is_valid() ? world->get_scenario() : godot::RID{};
    const auto fade = cpu_decals_detail::normalFade(draw.decalMaxAngle);
    while (renderable.decals.size() < count)
    {
        auto decal = OwnedRenderingRid(server->decal_create());
        auto instance = OwnedRenderingRid(server->instance_create());
        if (!decal.isValid() || !instance.isValid()) return Result::InsufficientWork;
        server->decal_set_texture(decal.get(), godot::RenderingServer::DECAL_TEXTURE_ALBEDO, renderable.decalAlbedo->get_rid());
        if (renderable.decalNormal.is_valid())
            server->decal_set_texture(decal.get(), godot::RenderingServer::DECAL_TEXTURE_NORMAL, renderable.decalNormal->get_rid());
        if (renderable.decalEmission.is_valid())
            server->decal_set_texture(decal.get(), godot::RenderingServer::DECAL_TEXTURE_EMISSION, renderable.decalEmission->get_rid());
        server->decal_set_normal_fade(decal.get(), fade);
        server->decal_set_fade(decal.get(), 0, 0); // no fade towards the box's top and bottom
        server->instance_set_base(instance.get(), decal.get());
        server->instance_set_scenario(instance.get(), scenario);
        server->instance_set_visible(instance.get(), false);
        renderable.decals.push_back(std::move(decal));
        renderable.decalInstances.push_back(std::move(instance));
        renderable.decalSizes.emplace_back();
    }
    const auto& slots = draw.renderSlots;
    auto shown = std::size_t{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto* row = renderable.renderOutputs.data() + index * stride;
        const auto axis = [&](std::size_t slot, std::size_t lane) {
            return godot::Vector3(row[slots[slot]], row[slots[slot] + 1], row[slots[slot] + 2]) * row[slots[4] + lane];
        };
        // columns: the box's axes; effect world back in the draw space
        const auto basis = evalInverse.basis * godot::Basis(axis(1, 0), axis(2, 1), axis(3, 2));
        const auto center = evalInverse.xform(godot::Vector3(row[slots[0]], row[slots[0] + 1], row[slots[0] + 2])) + placement.shift;
        const auto color = godot::Color(row[slots[5]], row[slots[5] + 1], row[slots[5] + 2], row[slots[5] + 3]);
        const auto determinant = basis.determinant();
        if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12 || !center.is_finite()) continue;
        const auto& decal = renderable.decals[shown];
        const auto& instance = renderable.decalInstances[shown];
        decal_box::setColor(*server, decal.get(), color, renderable.decalTint);
        server->instance_set_scenario(instance.get(), scenario);
        decal_box::place(*server, decal.get(), instance.get(), renderable.decalSizes[shown],
            placement.instance * godot::Transform3D(basis, center));
        if (draw.sort.levels.table) // #146/#185 LOD view layers (Godot culls decals by the camera's cull mask)
        {
            const auto quality = host.hostQuality();
            draw_order::applyInstance(instance.get(), draw.sort, host.coordinateBasis().unitsPerMetre, &placement.instance.origin,
                lod_views::tierOf(quality.availability == HostQualityAvailability::Known, static_cast<int>(quality.tier)),
                renderable.decalKey);
        }
        ++shown;
    }
    renderable.activeCount = static_cast<std::uint32_t>(shown);
    return Result::Ok;
}

void PackageRenderRenderer::showCpuDecals(CpuParticleRenderInstance& renderable, godot::Node3D& scope, bool visible,
    bool exiting)
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return;
    const auto shown = visible && !exiting && scope.is_inside_tree() && scope.is_visible_in_tree();
    for (auto index = std::size_t{}; index < renderable.decalInstances.size(); ++index)
    {
        const auto& instance = renderable.decalInstances[index];
        if (exiting) server->instance_set_scenario(instance.get(), godot::RID{});
        server->instance_set_visible(instance.get(), shown && index < renderable.activeCount);
    }
}

} // namespace liberafx::godot_adapter
