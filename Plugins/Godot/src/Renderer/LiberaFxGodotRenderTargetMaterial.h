// #131: a sprite's Procedural Material binding for a render target draw, read back from the ShaderMaterial the
// procedural renderer binds (ProceduralPackageRenderer::bindMaterial: pixel_program, pixel_count, pixel_output,
// pixel_time (negative for a CPU sprite, whose renderer gives the time: #300), pixel_emission, pixel_surface, _Texture_0 and so on). Main thread.
#pragma once

#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>

namespace liberafx::godot_adapter::render_targets {

inline void readMaterialBinding(const godot::Ref<godot::ShaderMaterial>& material, MaterialBinding& out)
{
    out = MaterialBinding{};
    if (material.is_null()) return;
    const godot::Ref<godot::Texture2D> program = material->get_shader_parameter("pixel_program");
    if (program.is_null()) return;
    out.program = program->get_rid();
    out.count = static_cast<std::uint32_t>(static_cast<std::int64_t>(material->get_shader_parameter("pixel_count")));
    out.result = static_cast<std::int32_t>(static_cast<std::int64_t>(material->get_shader_parameter("pixel_output")));
    out.time = static_cast<float>(static_cast<double>(material->get_shader_parameter("pixel_time")));
    const auto emission = material->get_shader_parameter("pixel_emission");
    out.emission = emission.get_type() == godot::Variant::NIL ? 1.0f : static_cast<float>(static_cast<double>(emission));
    const auto surface = material->get_shader_parameter("pixel_surface");
    if (surface.get_type() != godot::Variant::NIL) out.surface = static_cast<float>(static_cast<double>(surface));
    const auto pictures = material->get_shader_parameter("libera_picture_slots");
    if (pictures.get_type() != godot::Variant::NIL) out.pictures = static_cast<std::uint32_t>(static_cast<std::int64_t>(pictures));
    for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
    {
        const godot::Ref<godot::Texture2D> texture = material->get_shader_parameter(godot::String("_Texture_") + godot::String::num_int64(slot));
        if (texture.is_valid()) out.textures[static_cast<std::size_t>(slot)] = texture->get_rid();
    }
}

} // namespace liberafx::godot_adapter::render_targets
