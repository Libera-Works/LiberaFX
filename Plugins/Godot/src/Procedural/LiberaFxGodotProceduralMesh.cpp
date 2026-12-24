#include "LiberaFxGodotProceduralMesh.h"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/array.hpp>
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
using namespace godot;
auto ProceduralMesh::direction(const float* value) const -> Vector3
{
    const double source[3] = {value[0], value[1], value[2]};
    double host[3] = {};
    if (convertCoordinates(basis_, SpatialValueKind::Direction, true, source, 3, host) != Result::Ok) return Vector3{};
    return Vector3(host[0], host[1], host[2]);
}
auto ProceduralMesh::position(const float* value) const -> Vector3
{
    const double source[3] = {value[0], value[1], value[2]};
    double host[3] = {};
    if (convertCoordinates(basis_, SpatialValueKind::Position, true, source, 3, host) != Result::Ok) return Vector3{};
    return Vector3(host[0], host[1], host[2]);
}
auto ProceduralMesh::initialize(const LiberaProceduralModelView& view, const CoordinateBasis& basis) -> bool
{
    basis_ = basis;
    const auto& axes = basis.axes;
    auto determinant = 1;
    for (auto i = 0; i < 3; ++i)
    {
        if (axes[i] < 0) determinant = -determinant;
        for (auto j = i + 1; j < 3; ++j)
            if (std::abs(axes[i]) > std::abs(axes[j])) determinant = -determinant;
    }
    flip_ = determinant > 0;
    tangentSign_ = static_cast<float>(determinant);
    vertexCount_ = view.vertexCount; indexCount_ = view.indexCount;
    if (mesh_.is_null()) mesh_.instantiate();
    if (vertexCount_ == 0) return true;
    pivot_ = position(view.pivot);
    auto vertices = PackedVector3Array{}, normals = PackedVector3Array{};
    auto tangents = PackedFloat32Array{};
    auto uv = PackedVector2Array{}, uv2 = PackedVector2Array{};
    auto colors = PackedColorArray{}; auto indices = PackedInt32Array{};
    vertices.resize(vertexCount_); normals.resize(vertexCount_); tangents.resize(vertexCount_ * 4);
    uv.resize(vertexCount_); uv2.resize(vertexCount_); colors.resize(vertexCount_); indices.resize(indexCount_);
    for (auto i = 0u; i < vertexCount_; ++i)
    {
        const auto& v = view.vertices[i];
        vertices.set(i, position(v.position) - pivot_);
        normals.set(i, direction(v.normal));
        const auto tangent = direction(v.tangent);
        for (auto c = 0u; c < 3; ++c)
        {
            tangents.set(i * 4 + c, tangent[c]);
        }
        tangents.set(i * 4 + 3, v.tangent[3] * tangentSign_);
        uv.set(i, Vector2(v.uv[0], v.uv[1])); uv2.set(i, Vector2(v.uv2[0], v.uv2[1]));
        colors.set(i, Color(v.color[0], v.color[1], v.color[2], v.color[3]));
    }
    for (auto i = 0u; i < indexCount_; i += 3)
    {
        indices.set(i, view.indices[i]);
        indices.set(i + 1, view.indices[flip_ ? i + 2 : i + 1]);
        indices.set(i + 2, view.indices[flip_ ? i + 1 : i + 2]);
    }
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
    return update(view);
}
auto ProceduralMesh::update(const LiberaProceduralModelView& view) -> bool
{
    if (vertexCount_ == 0) return initialize(view, CoordinateBasis(basis_));
    auto* server = RenderingServer::get_singleton();
    if (!server || mesh_.is_null() || view.vertexCount != vertexCount_ || view.indexCount != indexCount_)
    {
        return false;
    }
    const auto pivot = position(view.pivot);
    if (vertexRevision_ != view.vertexRevision || pivot_ != pivot)
    {
        pivot_ = pivot;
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
        for (auto i = 0u; i < vertexCount_; ++i)
        {
            const auto& v = view.vertices[i];
            const auto at = position(v.position) - pivot;
            const float lanes[3] = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)};
            std::memcpy(vertices + i * vertexStride_ + positionOffset_, lanes, 12);
            packOct(vertices + normalOffset_ + i * normalStride_, direction(v.normal).octahedron_encode());
            packOct(vertices + tangentOffset_ + i * normalStride_,
                direction(v.tangent).octahedron_tangent_encode(v.tangent[3] * tangentSign_));
            std::memcpy(attributes + i * attributeStride_ + uvOffset_, v.uv, 8);
            std::memcpy(attributes + i * attributeStride_ + uv2Offset_, v.uv2, 8);
            for (auto c = 0u; c < 4; ++c)
            {
                attributes[i * attributeStride_ + colorOffset_ + c] = static_cast<std::uint8_t>(std::clamp(v.color[c], 0.0f, 1.0f) * 255.0f);
            }
        }
        server->mesh_surface_update_vertex_region(mesh_->get_rid(), 0, 0, vertices_);
        server->mesh_surface_update_attribute_region(mesh_->get_rid(), 0, 0, attributes_);
        vertexRevision_ = view.vertexRevision;
    }
    if (indexRevision_ != view.indexRevision)
    {
        auto* indices = indices_.ptrw();
        for (auto i = 0u; i < indexCount_; i += 3)
        {
            for (auto c = 0u; c < 3; ++c)
            {
                const auto value = view.indices[i + (c == 0 || !flip_ ? c : 3 - c)];
                if (indexStride_ == 2)
                {
                    const auto compact = static_cast<std::uint16_t>(value);
                    std::memcpy(indices + (i + c) * 2, &compact, 2);
                }
                else
                {
                    std::memcpy(indices + (i + c) * 4, &value, 4);
                }
            }
        }
        server->mesh_surface_update_index_region(mesh_->get_rid(), 0, 0, indices_);
        indexRevision_ = view.indexRevision;
    }
    // The bounds corners turn with the axes (a negated axis swaps its minimum and maximum).
    auto box = AABB(position(view.boundsMin) - pivot, Vector3{});
    box.expand_to(position(view.boundsMax) - pivot);
    mesh_->set_custom_aabb(box);
    return true;
}
}
