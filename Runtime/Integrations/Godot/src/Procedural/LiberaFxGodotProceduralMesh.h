#pragma once
#include "liberafx/LbProceduralModel.h"
#include <array>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

namespace liberafx::godot_adapter {
class ProceduralMesh final
{
public:
    // #162: the vertices are effect-space numbers; they are turned into the host's axes (the instance placement adds
    // the units per metre), so the mesh's local axes are the host's like an engine mesh's.
    auto initialize(const LiberaProceduralModelView& view, const std::array<int, 3>& axes) -> bool;
    auto update(const LiberaProceduralModelView& view) -> bool;
    auto mesh() const -> godot::Ref<godot::ArrayMesh> { return mesh_; }
    auto pivot() const -> godot::Vector3 { return pivot_; }
private:
    godot::Ref<godot::ArrayMesh> mesh_;
    godot::PackedByteArray vertices_, attributes_, indices_;
    std::uint32_t vertexCount_ = 0, indexCount_ = 0, vertexStride_ = 0, normalStride_ = 0, attributeStride_ = 0, indexStride_ = 0;
    std::uint32_t positionOffset_ = 0, normalOffset_ = 0, tangentOffset_ = 0, uvOffset_ = 0, uv2Offset_ = 0, colorOffset_ = 0;
    std::uint64_t vertexRevision_ = 0, indexRevision_ = 0;
    godot::Vector3 pivot_;
    std::array<int, 3> axes_{1, 2, 3};
    // Godot is right-handed and the effect space left-handed: a basis that keeps the handedness mirrors the shape,
    // so the triangles are wound the other way and the tangent sign follows the basis determinant.
    bool flip_ = false;
    float tangentSign_ = 1;
    auto direction(const float* value) const -> godot::Vector3;
};
}
