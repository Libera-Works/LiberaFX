#include "LiberaFxGodotLodFadeMaterial.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>

#include <unordered_map>

namespace liberafx::godot_adapter::lod_fade_material {
namespace {
constexpr auto kLbRescanFrames = std::uint64_t{120};
struct Known final {
    std::uint64_t frame = 0;
    bool reads = false;
};
std::unordered_map<std::uint64_t, Known> known;

auto scan(const godot::Ref<godot::Shader>& shader) -> bool
{
    const auto code = shader->get_code();
    return code.contains("instance uniform vec4 libera_lod_fade") || code.contains("params/lodfade.gdshaderinc");
}
} // namespace

auto reads(const godot::Ref<godot::Material>& material) -> bool
{
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    auto current = material;
    for (auto pass = 0; current.is_valid() && pass < 8; ++pass, current = current->get_next_pass())
    {
        const auto* shaderMaterial = godot::Object::cast_to<godot::ShaderMaterial>(current.ptr());
        const auto shader = shaderMaterial ? shaderMaterial->get_shader() : godot::Ref<godot::Shader>{};
        if (shader.is_null()) continue;
        const auto [entry, added] = known.try_emplace(shader->get_instance_id());
        if (added || frame - entry->second.frame >= kLbRescanFrames) entry->second = {frame, scan(shader)};
        if (entry->second.reads) return true;
    }
    return false;
}

auto reads(const godot::Ref<godot::Mesh>& mesh) -> bool
{
    if (mesh.is_null()) return false;
    for (auto surface = 0; surface < mesh->get_surface_count(); ++surface)
        if (reads(mesh->surface_get_material(surface))) return true;
    return false;
}

void apply(const godot::RID& instance, std::uint64_t key)
{
    double fade[4];
    lod_views::lodFade(key, fade);
    apply(instance, fade);
}

void apply(const godot::RID& instance, const double fade[4])
{
    if (!instance.is_valid()) return;
    static const auto& name = *new godot::StringName("libera_lod_fade"); // never destroyed
    godot::RenderingServer::get_singleton()->instance_geometry_set_shader_parameter(instance, name,
        godot::Vector4(static_cast<real_t>(1.0 - fade[0]), static_cast<real_t>(1.0 - fade[1]), static_cast<real_t>(fade[2]), 0));
}

void releaseShaders() { known.clear(); }
} // namespace liberafx::godot_adapter::lod_fade_material
