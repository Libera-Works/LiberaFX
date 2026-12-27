#pragma once
#include "liberafx/engine/Procedural/LbModelBuffers.h"
#include "liberafx/LiberaFX.h"
#include <optional>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

namespace liberafx::godot_adapter {
class ProceduralMesh final
{
public:
    // #162: the vertices are effect-space metres; they are turned into the host's axes and units, so the mesh is in
    // host units and axes like an engine mesh (the CPU and GPU model draws take both back to effect space).
    // An empty view (the Point Set of the model has no points yet) gives a mesh without surfaces; the first update with
    // vertices makes its surface.
    auto initialize(const LiberaProceduralModelView& view, const CoordinateBasis& basis) -> bool;
    auto update(const LiberaProceduralModelView& view) -> bool;
    auto mesh() const -> godot::Ref<godot::ArrayMesh> { return mesh_; }
    // The box of a mesh that is made here, around the vertices that it has now. Its get_aabb is of no use: Godot takes that from the
    // vertices that a surface is created with, and update writes others.
    static auto boxOf(const godot::Ref<godot::Mesh>& mesh) -> godot::AABB;
private:
    godot::Ref<godot::ArrayMesh> mesh_;
    godot::PackedByteArray vertices_, attributes_, indices_;
    std::uint32_t vertexCount_ = 0, indexCount_ = 0, vertexStride_ = 0, normalStride_ = 0, attributeStride_ = 0, indexStride_ = 0;
    std::uint32_t positionOffset_ = 0, normalOffset_ = 0, tangentOffset_ = 0, uvOffset_ = 0, uv2Offset_ = 0, colorOffset_ = 0;
    // Godot is right-handed and the effect space left-handed: a basis that keeps the handedness mirrors the shape,
    // so its front is the other side of a triangle than in the effect space. The vertices are moved by the pivot (#380).
    static constexpr auto frontAlongNormal = false;
    std::optional<procedural_adapter::ModelWriter> writer_;
    auto reserve(const LiberaProceduralModelView& view) -> bool;
};
}
