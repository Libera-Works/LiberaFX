#include "LiberaFxGodotProceduralMesh.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/array.hpp>
#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
using namespace godot;
auto ProceduralMesh::initialize(const LiberaProceduralModelView& view, const CoordinateBasis& basis) -> bool
{
    writer_.emplace(basis, frontAlongNormal);
    if (mesh_.is_null()) mesh_.instantiate();
    return view.vertexCount == 0 || (reserve(view) && update(view));
}
auto ProceduralMesh::boxOf(const Ref<Mesh>& mesh) -> AABB
{
    const auto made = Ref<ArrayMesh>(mesh);
    return made.is_valid() ? made->get_custom_aabb() : AABB{};
}
// The surface with its format and size, and where each part of a vertex is in Godot's buffers. update writes the model.
auto ProceduralMesh::reserve(const LiberaProceduralModelView& view) -> bool
{
    vertexCount_ = view.vertexCount; indexCount_ = view.indexCount;
    auto vertices = PackedVector3Array{}, normals = PackedVector3Array{};
    auto tangents = PackedFloat32Array{};
    auto uv = PackedVector2Array{}, uv2 = PackedVector2Array{};
    auto colors = PackedColorArray{}; auto indices = PackedInt32Array{};
    vertices.resize(vertexCount_); normals.resize(vertexCount_); tangents.resize(vertexCount_ * 4);
    uv.resize(vertexCount_); uv2.resize(vertexCount_); colors.resize(vertexCount_); indices.resize(indexCount_);
    vertices.fill(Vector3{}); normals.fill(Vector3(0, 0, 1)); uv.fill(Vector2{}); uv2.fill(Vector2{}); colors.fill(Color{}); indices.fill(0);
    auto* tangent = tangents.ptrw();
    for (auto i = 0u; i < vertexCount_ * 4; ++i) tangent[i] = i % 4 == 0 || i % 4 == 3 ? 1.0f : 0.0f;
    auto arrays = Array{}; arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = vertices; arrays[Mesh::ARRAY_NORMAL] = normals; arrays[Mesh::ARRAY_TANGENT] = tangents;
    arrays[Mesh::ARRAY_TEX_UV] = uv; arrays[Mesh::ARRAY_TEX_UV2] = uv2; arrays[Mesh::ARRAY_COLOR] = colors; arrays[Mesh::ARRAY_INDEX] = indices;
    mesh_->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays, {}, Dictionary{}, Mesh::ARRAY_FLAG_USE_DYNAMIC_UPDATE);
    auto* server = RenderingServer::get_singleton();
    if (!server || mesh_->get_surface_count() != 1)
    {
        return false;
    }
    const auto format = BitField<RenderingServer::ArrayFormat>(static_cast<std::int64_t>(mesh_->surface_get_format(0)));
    vertexStride_ = server->mesh_surface_get_format_vertex_stride(format, vertexCount_);
    normalStride_ = server->mesh_surface_get_format_normal_tangent_stride(format, vertexCount_);
    attributeStride_ = server->mesh_surface_get_format_attribute_stride(format, vertexCount_);
    indexStride_ = server->mesh_surface_get_format_index_stride(format, vertexCount_);
    positionOffset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_VERTEX);
    normalOffset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_NORMAL);
    tangentOffset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_TANGENT);
    uvOffset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_TEX_UV);
    uv2Offset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_TEX_UV2);
    colorOffset_ = server->mesh_surface_get_format_offset(format, vertexCount_, Mesh::ARRAY_COLOR);
    const auto bytes = static_cast<std::uint64_t>(vertexStride_ + normalStride_) * vertexCount_;
    if (vertexStride_ != 12 || normalStride_ != 8 || (indexStride_ != 2 && indexStride_ != 4) ||
        positionOffset_ + 12 > vertexStride_ || normalOffset_ + (vertexCount_ - 1) * normalStride_ + 4 > bytes ||
        tangentOffset_ + (vertexCount_ - 1) * normalStride_ + 4 > bytes ||
        uvOffset_ + 8 > attributeStride_ || uv2Offset_ + 8 > attributeStride_ || colorOffset_ + 4 > attributeStride_)
    {
        return false;
    }
    vertices_.resize(bytes); attributes_.resize(static_cast<std::uint64_t>(attributeStride_) * vertexCount_);
    indices_.resize(static_cast<std::uint64_t>(indexStride_) * indexCount_);
    return true;
}
auto ProceduralMesh::update(const LiberaProceduralModelView& view) -> bool
{
    if (!writer_) return false;
    if (vertexCount_ == 0 && (view.vertexCount == 0 || !reserve(view))) return view.vertexCount == 0;
    auto* server = RenderingServer::get_singleton();
    if (!server || mesh_.is_null() || view.vertexCount != vertexCount_ || view.indexCount != indexCount_)
    {
        return false;
    }
    const auto change = writer_->changed(view);
    if (change.vertices)
    {
        auto* vertices = vertices_.ptrw(); auto* attributes = attributes_.ptrw();
        const auto packOct = [](std::uint8_t* output, const Vector2& oct)
        {
            auto x = static_cast<std::uint16_t>(std::clamp(static_cast<float>(oct.x), 0.0f, 1.0f) * 65535.0f);
            const auto y = static_cast<std::uint16_t>(std::clamp(static_cast<float>(oct.y), 0.0f, 1.0f) * 65535.0f);
            // Never write (0, 65535): as a tangent, Godot's shader reads this value as "the mesh is compressed" and takes
            // the normal from other data. (65535, 65535) is the same direction. The pole of a ball had it.
            if (x == 0 && y == 65535) x = 65535;
            std::memcpy(output, &x, 2); std::memcpy(output + 2, &y, 2);
        };
        writer_->writeVertices(view, [&](std::uint32_t i, const LiberaProceduralModelVertex& v)
        {
            std::memcpy(vertices + i * vertexStride_ + positionOffset_, v.position, 12);
            packOct(vertices + normalOffset_ + i * normalStride_, Vector3(v.normal[0], v.normal[1], v.normal[2]).octahedron_encode());
            packOct(vertices + tangentOffset_ + i * normalStride_,
                Vector3(v.tangent[0], v.tangent[1], v.tangent[2]).octahedron_tangent_encode(v.tangent[3]));
            std::memcpy(attributes + i * attributeStride_ + uvOffset_, v.uv, 8);
            std::memcpy(attributes + i * attributeStride_ + uv2Offset_, v.uv2, 8);
            for (auto c = 0u; c < 4; ++c)
            {
                attributes[i * attributeStride_ + colorOffset_ + c] = static_cast<std::uint8_t>(std::clamp(v.color[c], 0.0f, 1.0f) * 255.0f);
            }
        });
        server->mesh_surface_update_vertex_region(mesh_->get_rid(), 0, 0, vertices_);
        server->mesh_surface_update_attribute_region(mesh_->get_rid(), 0, 0, attributes_);
    }
    if (change.triangles)
    {
        auto* indices = indices_.ptrw();
        writer_->writeTriangles(view, [&](std::uint32_t i, std::uint32_t corner)
        {
            if (indexStride_ == 2)
            {
                const auto compact = static_cast<std::uint16_t>(corner);
                std::memcpy(indices + i * 2, &compact, 2);
            }
            else
            {
                std::memcpy(indices + i * 4, &corner, 4);
            }
        });
        server->mesh_surface_update_index_region(mesh_->get_rid(), 0, 0, indices_);
    }
    const auto box = writer_->box(view);
    const auto low = Vector3(box.low[0], box.low[1], box.low[2]);
    mesh_->set_custom_aabb(AABB(low, Vector3(box.high[0], box.high[1], box.high[2]) - low));
    return true;
}
}
