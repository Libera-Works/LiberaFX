#pragma once

#include "LiberaFxGodotRender.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"


#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::render_detail {

auto sameId(const std::array<std::uint8_t, 16>& left,
    const std::uint8_t* right) -> bool;
auto toReal(double value, godot::real_t& out) -> bool;

// #647: what a material's uniform gets of a value. Never a Color: Godot takes one for sRGB where the uniform is a source_color, and the
// numbers of an effect are linear.
inline auto uniformValue(const std::array<double, 4>& lanes, std::uint32_t width) -> godot::Variant
{
    if (width == 1) return lanes[0];
    return godot::Vector4(lanes[0], lanes[1], lanes[2], lanes[3]);
}

// The instances of a CPU batch: a transform, then INSTANCE_CUSTOM = the color of the Render Graph. #647: Godot's Compatibility renderer multiplies COLOR by
// leftover bits where a MultiMesh has custom data and no colours, so each instance gets a white one there.
inline auto needsInstanceColor() -> bool { return rendererId() == "compatibility"; }

inline auto allocateInstances(godot::RenderingServer& server, const godot::RID& multiMesh, std::int32_t count) -> void
{
    server.multimesh_allocate_data(multiMesh, count, godot::RenderingServer::MULTIMESH_TRANSFORM_3D, needsInstanceColor(), true);
}

// #573: written into the MultiMesh's buffer directly where there is a render device. Through multimesh_set_buffer Godot would
// keep the instances of the frame before and compare by number, so a death or the sorting gave a model the velocity of two different
// particles; and it would draw from the other half of a doubled buffer, which the GPU's own writes never reach.
void setInstances(godot::RenderingServer& server, const godot::RID& multiMesh, const InstanceRows& rows);

} // namespace liberafx::godot_adapter::render_detail
