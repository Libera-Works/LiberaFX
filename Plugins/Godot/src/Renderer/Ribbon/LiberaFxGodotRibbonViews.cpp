#include "LiberaFxGodotRibbon.h"
#include "LiberaFxGodotLodFadeMaterial.h"
#include "LiberaFxGodotWorld.h"
#include "LiberaFxGodotCameraProjection.h"
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>
#include <cmath>

namespace liberafx::godot_adapter {

// #285 per-camera evaluation of CPU ribbons (docs/design/camera-views.md, "Per-view evaluation") and #254. Godot shows a
// draw per camera through its LOD view layers (lod_views). mask: the layers applyInstance set this frame (0: no camera
// draws the ribbon, so only its Trail history and topology run; kLbUnmanagedMask: not LOD's). Two kinds of groups get an
// instance of their own, on that group's layers:
//   - a ribbon that faces the camera, or whose Render Graph reads it, has one group per camera that draws it: the update
//     builds the first camera's strip, Geometry::buildView each further one from the same points;
//   - a ribbon whose material reads LOD Fade (quality-lod.md §8.2.9) has one per value its cameras see, while they differ:
//     the same mesh, with each group's value on its instance.
auto RibbonRenderer::beginViews(std::uint32_t mask) -> ribbon_adapter::StripGroups
{
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    buildsMesh_ = mask != 0;
    if (!buildsMesh_) return {};
    if (perCamera())
    {
        const auto groups = lod_views::splitsByCamera(key, sortKey_.viewLayer);
        // The first camera's layer only while the ribbon splits; after, the layers it has unsplit (with levels
        // applyInstance sets them every frame).
        if (groups > 1 || cameraSplit_)
        {
            const auto own = groups > 1 ? lod_views::variantMask(key, 0)
                : sortKey_.levels.table ? 0u : sortKey_.viewLayer != 0 ? sortKey_.viewLayer : 1u;
            if (own != 0) godot::RenderingServer::get_singleton()->instance_set_layer_mask(instance_.get(), own);
            cameraSplit_ = groups > 1;
        }
        return ribbon_adapter::stripGroups(ribbon_adapter::StripBuild::Build, static_cast<std::uint32_t>(std::max(groups, 1)), false, 1);
    }
    const auto fades = materialFades_ && mask != draw_order::kLbUnmanagedMask;
    return ribbon_adapter::stripGroups(ribbon_adapter::StripBuild::Build, 1, fades,
        fades ? static_cast<std::uint32_t>(std::max(lod_views::viewVariants(key), 1)) : 1u);
}

auto RibbonRenderer::ribbonCamera(const SpawnableHost& host, const godot::Transform3D& scopeTransform, godot::Camera3D* camera,
    ribbon_adapter::Camera& out, godot::String& error) const -> bool
{
    // #144 stage 5: with a scope placed relative to the anchor, its origin in the world is the sum of both, in double.
    const auto& placed = hasScopeRelative_ ? scopeRelative_ : scopeTransform;
    auto view = ribbon_adapter::HostCamera{};
    auto space = ribbon_adapter::HostSpace{};
    for (auto lane = 0; lane < 3; ++lane)
    {
        for (auto axis = 0; axis < 3; ++axis) space.axes[axis][lane] = placed.basis.get_column(axis)[lane];
        space.origin[lane] = double(placed.origin[lane]) + (hasScopeRelative_ ? double(sortAnchor_[lane]) : 0.0);
    }
    if (camera)
    {
        const auto transform = camera->get_global_transform();
        const auto back = transform.basis.get_column(2); // Godot cameras look down -z
        auto lens = std::array<double, 4>{};
        hostProjection(camera, lens);
        view.present = true;
        for (auto lane = 0; lane < 3; ++lane)
        {
            view.position[lane] = transform.origin[lane];
            view.forward[lane] = -back[lane];
        }
        std::copy(lens.begin(), lens.end(), view.projection);
    }
    const auto result = ribbon_adapter::cameraFromHost(view, space, host.coordinateBasis(), definition_.options.facing == 1, out);
    error = ribbon_adapter::cameraErrorText(result);
    return result == ribbon_adapter::CameraError::None;
}

void RibbonRenderer::hideViewVariants(std::size_t keep)
{
    while (viewVariants_.size() > keep) viewVariants_.pop_back(); // frees the instance and the mesh
}

// A strip as mesh arrays (these meshes are rebuilt every frame while the ribbon splits).
// firstRow: where the strip's value rows start in the ribbon's table (#341).
auto RibbonRenderer::stripArrays(const ribbon_adapter::Geometry::Mesh& data, std::uint32_t firstRow, godot::Array& arrays,
    godot::String& error) const -> bool
{
    const auto strip = finishedStrip(data);
    const auto count = static_cast<std::int64_t>(strip.counts.vertices);
    auto positions = godot::PackedVector3Array{};
    auto uvs = godot::PackedVector2Array{};
    auto segments = godot::PackedVector2Array{};
    auto colors = godot::PackedColorArray{};
    auto exact = godot::PackedFloat32Array{};
    auto normals = godot::PackedFloat32Array{};
    auto indices = godot::PackedInt32Array{};
    positions.resize(count);
    uvs.resize(count);
    colors.resize(count);
    exact.resize(count * 4);
    if (valued()) segments.resize(count);
    if (withNormals_) normals.resize(count * 3);
    indices.resize(strip.counts.indices);
    auto* position = positions.ptrw();
    auto* uv = uvs.ptrw();
    auto* segment = segments.ptrw();
    auto* color = colors.ptrw();
    auto* custom = exact.ptrw();
    auto* normal = normals.ptrw();
    auto box = ribbon_adapter::StripBox{};
    const auto written = ribbon_adapter::readStrip(strip, firstRow, box, [&](std::uint32_t index, const ribbon_adapter::StripVertex& from) {
        position[index] = godot::Vector3(from.position[0], from.position[1], from.position[2]) + sortShift_;
        uv[index] = godot::Vector2(from.uv[0], from.uv[1]);
        color[index] = godot::Color(from.color[0], from.color[1], from.color[2], from.color[3]);
        std::copy_n(from.color, 4, custom + std::size_t{index} * 4);
        if (valued()) segment[index] = godot::Vector2(from.segment[0], from.segment[1]);
        if (withNormals_) std::copy_n(from.normal, 3, normal + std::size_t{index} * 3);
    });
    if (written != ribbon_adapter::StripError::None)
    {
        error = ribbon_adapter::stripErrorText(written);
        return false;
    }
    auto* index = indices.ptrw();
    for (auto i = std::uint32_t{}; i < strip.counts.indices; ++i) index[i] = static_cast<std::int32_t>(strip.indices[godotCorner(i)]);
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    if (valued()) arrays[godot::Mesh::ARRAY_TEX_UV2] = segments;
    if (withNormals_) arrays[godot::Mesh::ARRAY_CUSTOM1] = normals;
    arrays[godot::Mesh::ARRAY_COLOR] = colors;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = exact;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    return true;
}

auto RibbonRenderer::updateViewVariants(godot::Node3D& scope, const SpawnableHost& host,
    const godot::Transform3D& scopeTransform, const ribbon_adapter::StripGroups& groups, godot::String& error) -> bool
{
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    const auto wanted = std::size_t{groups.count - 1};
    hideViewVariants(wanted);
    if (materialFades_)
    {
        const lod_views::ScopedVariant scoped(0);
        lod_fade_material::apply(instance_.get(), key);
    }
    if (wanted == 0) return true;
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        error = "Godot RenderingServer is unavailable.";
        return false;
    }
    const auto material = mesh_->surface_get_material(0);
    auto world = worldOf(scope);
    for (auto index = std::size_t{}; index < wanted; ++index)
    {
        if (viewVariants_.size() <= index)
        {
            auto variant = std::make_unique<ViewVariant>();
            if (groups.perView) variant->mesh.instantiate();
            variant->instance = OwnedRenderingRid(server->instance_create());
            if (!variant->instance.isValid()) {
                error = "Godot could not create a Ribbon instance for a further camera.";
                return false;
            }
            server->instance_set_base(variant->instance.get(), variant->mesh.is_valid() ? variant->mesh->get_rid() : mesh_->get_rid());
            viewVariants_.push_back(std::move(variant));
        }
        auto& variant = *viewVariants_[index];
        const auto group = static_cast<int>(index) + 1;
        const lod_views::ScopedVariant scoped(group);
        if (variant.mesh.is_valid())
        {
            auto* own = godot::Object::cast_to<godot::Camera3D>(godot::ObjectDB::get_instance(lod_views::variantCamera(key)));
            auto view = ribbon_adapter::Camera{};
            auto arrays = godot::Array{};
            variant.mesh->clear_surfaces();
            if (!own || !ribbonCamera(host, scopeTransform, own, view, error) ||
                geometry_.buildView(view, variant.data) != LIBERA_OK || variant.data.counts.indices == 0 ||
                !stripArrays(variant.data, valued() ? values_.add(variant.data.material) : 0u, arrays, error))
            {
                error = godot::String();
                variant.data.counts = {};
                server->instance_set_visible(variant.instance.get(), false);
                continue;
            }
            variant.mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {},
                godot::Dictionary{},
                ribbon_material::customFormat(withNormals_));
            variant.mesh->surface_set_material(0, material);
            variant.mesh->set_custom_aabb(mesh_->get_custom_aabb());
        }
        if (materialFades_) lod_fade_material::apply(variant.instance.get(), key);
        server->instance_set_scenario(variant.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
        server->instance_set_transform(variant.instance.get(), placed_);
        draw_order::jumped(variant.instance.get());
        draw_order::applyInstance(variant.instance.get(), sortKey_, sortUnitsPerMetre_); // its Draw Stack place
        server->instance_set_layer_mask(variant.instance.get(), lod_views::variantMask(key, group));
        server->instance_set_visible(variant.instance.get(), scope.is_visible_in_tree());
    }
    return true;
}

} // namespace liberafx::godot_adapter
