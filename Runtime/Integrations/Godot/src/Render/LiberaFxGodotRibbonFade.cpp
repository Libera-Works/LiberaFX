#include "LiberaFxGodotRibbon.h"
#include "LiberaFxGodotWorld.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace liberafx::godot_adapter {

// #258 per-view LOD Fade for CPU ribbons (docs/design/quality-lod.md §8.2.8) and #254. Godot shows a limited ribbon
// to the cameras of its LOD view layers (lod_views). mask: the layers applyInstance set this frame (0: no camera
// draws the ribbon, so only its Trail history and topology run; kLbUnmanagedMask: not LOD's). While the cameras
// that draw it see different LOD Fades, the strip itself carries the first group's value and its layers, and each
// further group gets an instance of its own: the same points evaluated once more with that group's value
// (Geometry::buildVariant), on that group's layers. These instances live only while the cameras disagree (a
// transition window), so their mesh is rebuilt from arrays each frame.
auto RibbonRenderer::beginFade(std::uint32_t mask) -> int
{
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    const auto builds = mask != 0;
    geometry_.setBuildMesh(builds);
    buildsMesh_ = builds;
    if (!builds || !readsLodFade_) return 1;
    const auto fades = sortKey_.levels.table && sortKey_.framebuffer && mask != draw_order::kLbUnmanagedMask;
    const auto groups = fades ? lod_views::fadeVariants(key) : 1;
    double fade[4];
    {
        const lod_views::ScopedVariant scoped(groups > 1 ? 0 : -1);
        lod_views::lodFade(key, fade);
    }
    geometry_.setLodFade(fade);
    return groups;
}

void RibbonRenderer::hideFadeVariants(std::size_t keep)
{
    while (fadeVariants_.size() > keep) fadeVariants_.pop_back(); // frees the instance and the mesh
}

auto RibbonRenderer::updateFadeVariants(godot::Node3D& scope, int groups, godot::String& error) -> bool
{
    const auto wanted = static_cast<std::size_t>(groups > 1 ? groups - 1 : 0);
    hideFadeVariants(wanted);
    if (wanted == 0) return true;
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) {
        error = "Godot RenderingServer is unavailable.";
        return false;
    }
    const auto key = static_cast<std::uint64_t>(instance_.get().get_id());
    const auto material = mesh_->surface_get_material(0);
    auto world = worldOf(scope);
    for (auto index = std::size_t{}; index < wanted; ++index)
    {
        if (fadeVariants_.size() <= index)
        {
            auto variant = std::make_unique<FadeVariant>();
            variant->mesh.instantiate();
            variant->instance = OwnedRenderingRid(server->instance_create());
            if (!variant->instance.isValid()) {
                error = "Godot could not create a Ribbon LOD Fade instance.";
                return false;
            }
            server->instance_set_base(variant->instance.get(), variant->mesh->get_rid());
            fadeVariants_.push_back(std::move(variant));
        }
        auto& variant = *fadeVariants_[index];
        const auto group = static_cast<int>(index) + 1;
        double fade[4];
        {
            const lod_views::ScopedVariant scoped(group);
            lod_views::lodFade(key, fade);
        }
        variant.mesh->clear_surfaces();
        if (geometry_.buildVariant(fade, variant.data) != LIBERA_OK || variant.data.counts.indices == 0)
        {
            variant.data.counts = {};
            server->instance_set_visible(variant.instance.get(), false);
            continue;
        }
        const auto vertexCount = static_cast<std::int64_t>(variant.data.counts.vertices);
        auto positions = godot::PackedVector3Array{};
        auto uvs = godot::PackedVector2Array{};
        auto colors = godot::PackedColorArray{};
        auto custom = godot::PackedFloat32Array{};
        auto indices = godot::PackedInt32Array{};
        positions.resize(vertexCount);
        uvs.resize(vertexCount);
        colors.resize(vertexCount);
        custom.resize(vertexCount * 4);
        indices.resize(variant.data.counts.indices);
        for (auto vertex = std::int64_t{}; vertex < vertexCount; ++vertex)
        {
            const auto& v = variant.data.vertices[static_cast<std::size_t>(vertex)];
            positions.set(vertex, godot::Vector3(v.x, v.y, v.z) + sortShift_);
            uvs.set(vertex, godot::Vector2(v.u, v.v));
            colors.set(vertex, godot::Color(v.r, v.g, v.b, v.a));
            custom.set(vertex * 4, v.r);
            custom.set(vertex * 4 + 1, v.g);
            custom.set(vertex * 4 + 2, v.b);
            custom.set(vertex * 4 + 3, v.a);
        }
        for (auto i = std::uint32_t{}; i < variant.data.counts.indices; ++i)
            indices.set(i, static_cast<std::int32_t>(variant.data.indices[i]));
        auto arrays = godot::Array{};
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = positions;
        arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
        arrays[godot::Mesh::ARRAY_COLOR] = colors;
        arrays[godot::Mesh::ARRAY_CUSTOM0] = custom;
        arrays[godot::Mesh::ARRAY_INDEX] = indices;
        variant.mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {}, godot::Dictionary{},
            static_cast<std::int64_t>(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT) << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT);
        variant.mesh->surface_set_material(0, material);
        variant.mesh->set_custom_aabb(mesh_->get_custom_aabb());
        server->instance_set_scenario(variant.instance.get(), world.is_valid() ? world->get_scenario() : godot::RID{});
        server->instance_set_transform(variant.instance.get(), placed_);
        draw_order::applyInstance(variant.instance.get(), sortKey_, sortUnitsPerMetre_); // its Draw Stack place
        server->instance_set_layer_mask(variant.instance.get(), lod_views::variantMask(key, group));
        server->instance_set_visible(variant.instance.get(), scope.is_visible_in_tree());
    }
    return true;
}

} // namespace liberafx::godot_adapter
