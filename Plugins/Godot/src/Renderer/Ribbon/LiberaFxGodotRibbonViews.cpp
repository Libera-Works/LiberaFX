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
auto RibbonRenderer::beginViews(std::uint32_t mask) -> int
{
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    buildsMesh_ = mask != 0;
    geometry_.setBuildMesh(buildsMesh_);
    if (!buildsMesh_) return 1;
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
        return groups;
    }
    return materialFades_ && mask != draw_order::kLbUnmanagedMask ? lod_views::viewVariants(key) : 1;
}

auto RibbonRenderer::ribbonCamera(const SpawnableHost& host, const godot::Transform3D& scopeTransform, godot::Camera3D* camera,
    ribbon_adapter::Camera& out, godot::String& error) const -> bool
{
    auto hostLens = defaultHostProjection();
    const auto facing = definition_.options.facing == 1;
    const auto determinant = scopeTransform.basis.determinant();
    const auto invertible = std::isfinite(determinant) && std::abs(determinant) >= 1e-12;
    if (facing && !invertible)
    {
        error = "Ribbon camera transform is singular.";
        return false;
    }
    if (camera && invertible)
    {
        // #144 stage 5: the scope's frame relative to the anchor; the camera is taken relative to the anchor too.
        const auto inverse = hasScopeRelative_ ? scopeRelative_.affine_inverse() : scopeTransform.affine_inverse();
        auto cameraTransform = camera->get_global_transform();
        if (hasScopeRelative_) cameraTransform.origin -= sortAnchor_;
        const auto localCamera = inverse.xform(cameraTransform.origin);
        // Godot cameras look down -z: the camera's +z points toward the viewer.
        const auto back = inverse.basis.xform(cameraTransform.basis.get_column(2)).normalized();
        for (auto lane = 0; lane < 3; ++lane)
        {
            out.position[lane] = static_cast<float>(localCamera[lane]);
            if (back.length_squared() > 0.5f) out.back[lane] = static_cast<float>(back[lane]);
        }
    }
    if (camera) hostProjection(camera, hostLens);
    if (liberafx::renderProjectionFromHost(host.coordinateBasis(), hostLens.data(), out.projection) != Result::Ok)
    {
        error = "Ribbon camera projection is invalid.";
        return false;
    }
    return true;
}

void RibbonRenderer::hideViewVariants(std::size_t keep)
{
    while (viewVariants_.size() > keep) viewVariants_.pop_back(); // frees the instance and the mesh
}

// A strip as mesh arrays (these meshes are rebuilt every frame while the ribbon splits).
// firstRow: where the strip's value rows start in the ribbon's table (#341).
static auto stripArrays(const ribbon_adapter::Geometry::Mesh& data, const godot::Vector3& shift, std::uint32_t firstRow) -> godot::Array
{
    const auto vertexCount = static_cast<std::int64_t>(data.counts.vertices);
    auto positions = godot::PackedVector3Array{};
    auto uvs = godot::PackedVector2Array{};
    auto colors = godot::PackedColorArray{};
    auto custom = godot::PackedFloat32Array{};
    auto indices = godot::PackedInt32Array{};
    positions.resize(vertexCount);
    uvs.resize(vertexCount);
    colors.resize(vertexCount);
    custom.resize(vertexCount * 4);
    indices.resize(data.counts.indices);
    auto* position = positions.ptrw();
    auto* uv = uvs.ptrw();
    auto* color = colors.ptrw();
    auto* exact = custom.ptrw();
    for (auto vertex = std::int64_t{}; vertex < vertexCount; ++vertex)
    {
        const auto& v = data.vertices[static_cast<std::size_t>(vertex)];
        position[vertex] = godot::Vector3(v.x, v.y, v.z) + shift;
        uv[vertex] = godot::Vector2(v.u, v.v);
        color[vertex] = godot::Color(v.r, v.g, v.b, v.a);
        exact[vertex * 4] = v.r;
        exact[vertex * 4 + 1] = v.g;
        exact[vertex * 4 + 2] = v.b;
        exact[vertex * 4 + 3] = v.a;
    }
    auto* index = indices.ptrw();
    for (auto i = std::uint32_t{}; i < data.counts.indices; ++i) index[i] = static_cast<std::int32_t>(data.indices[godotCorner(i)]);
    auto arrays = godot::Array{};
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    if (!data.normals.empty())
    {
        auto normals = godot::PackedFloat32Array{};
        normals.resize(vertexCount * 3);
        std::copy_n(data.normals.data(), vertexCount * 3, normals.ptrw());
        arrays[godot::Mesh::ARRAY_CUSTOM1] = normals;
    }
    if (data.material.rows.size() >= data.counts.vertices * std::size_t{2} && !data.material.rows.empty())
    {
        auto segments = godot::PackedVector2Array{};
        segments.resize(vertexCount);
        auto* segment = segments.ptrw();
        for (auto vertex = std::int64_t{}; vertex < vertexCount; ++vertex)
        {
            const auto* row = data.material.rows.data() + vertex * 2;
            segment[vertex] = godot::Vector2(row[0] + static_cast<float>(firstRow), row[1]);
        }
        arrays[godot::Mesh::ARRAY_TEX_UV2] = segments;
    }
    arrays[godot::Mesh::ARRAY_COLOR] = colors;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = custom;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    return arrays;
}

auto RibbonRenderer::updateViewVariants(godot::Node3D& scope, const SpawnableHost& host,
    const godot::Transform3D& scopeTransform, int groups, godot::String& error) -> bool
{
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    const auto wanted = static_cast<std::size_t>(groups > 1 ? groups - 1 : 0);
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
            if (perCamera()) variant->mesh.instantiate();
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
            variant.mesh->clear_surfaces();
            if (!own || !ribbonCamera(host, scopeTransform, own, view, error) ||
                geometry_.buildView(view, variant.data) != LIBERA_OK || variant.data.counts.indices == 0)
            {
                error = godot::String();
                variant.data.counts = {};
                server->instance_set_visible(variant.instance.get(), false);
                continue;
            }
            variant.mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, stripArrays(variant.data, sortShift_, valued() ? values_.add(variant.data.material) : 0u), {},
                godot::Dictionary{},
                ribbon_material::customFormat(!variant.data.normals.empty()));
            variant.mesh->surface_set_material(0, material);
            variant.mesh->set_custom_aabb(mesh_->get_custom_aabb());
        }
        if (materialFades_) lod_fade_material::apply(variant.instance.get(), key);
        server->instance_set_scenario(variant.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
        server->instance_set_transform(variant.instance.get(), placed_);
        draw_order::applyInstance(variant.instance.get(), sortKey_, sortUnitsPerMetre_); // its Draw Stack place
        server->instance_set_layer_mask(variant.instance.get(), lod_views::variantMask(key, group));
        server->instance_set_visible(variant.instance.get(), scope.is_visible_in_tree());
    }
    return true;
}

} // namespace liberafx::godot_adapter
