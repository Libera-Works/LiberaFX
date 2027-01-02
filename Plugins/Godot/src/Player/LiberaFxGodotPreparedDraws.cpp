#include "LiberaFxGodotPreparedDraws.h"
#include "LiberaFxGodotRenderTargetSlots.h"

#include <godot_cpp/classes/atlas_texture.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <atomic>
#include <cstring>

namespace liberafx::godot_adapter {

namespace {
std::atomic<std::uint64_t> draws_read{0}, draws_alive{0};

auto idOf(const godot::Object* object) -> std::uint64_t { return object ? static_cast<std::uint64_t>(object->get_instance_id()) : 0; }

// A material and its shader: the names and types of its parameters are checked when the draws are read.
void add(std::vector<std::uint64_t>& facts, const godot::Ref<godot::Material>& material)
{
    facts.push_back(idOf(material.ptr()));
    const auto* shaded = godot::Object::cast_to<godot::ShaderMaterial>(material.ptr());
    facts.push_back(shaded ? idOf(shaded->get_shader().ptr()) : 0);
}
} // namespace

DrawInputs::DrawInputs(std::uint32_t featureLevel, const godot::String& view, const MeshBindings& meshes, const TextureBindings& textures,
    const MaterialBindings& materials)
    : featureLevel_(featureLevel), view_(view), slots_(render_targets::slotRevision()), interpreter_(project_shader::current()),
      meshes_(meshes), textures_(textures), materials_(materials)
{
    facts_ = facts();
}

auto DrawInputs::same(std::uint32_t featureLevel, const godot::String& view, const MeshBindings& meshes, const TextureBindings& textures,
    const MaterialBindings& materials) const -> bool
{
    return featureLevel == featureLevel_ && view == view_ && slots_ == render_targets::slotRevision() && interpreter_ == project_shader::current() &&
        meshes == meshes_ && textures == textures_ && materials == materials_ && facts() == facts_;
}

auto DrawInputs::facts() const -> std::vector<std::uint64_t>
{
    auto facts = std::vector<std::uint64_t>{};
    for (const auto& [identity, mesh] : meshes_)
    {
        const auto surfaces = mesh.is_valid() ? mesh->get_surface_count() : 0;
        facts.push_back(static_cast<std::uint64_t>(surfaces));
        for (auto surface = 0; surface < surfaces; ++surface) add(facts, mesh->surface_get_material(surface));
    }
    for (const auto& [identity, material] : materials_) add(facts, material);
    for (const auto& [identity, texture] : textures_)
    {
        // A Flow Map that is a part of an atlas is copied out of it.
        const auto* part = godot::Object::cast_to<godot::AtlasTexture>(texture.ptr());
        if (!part) continue;
        facts.push_back(idOf(part->get_atlas().ptr()));
        const auto region = part->get_region();
        for (const auto value : {region.position.x, region.position.y, region.size.x, region.size.y})
        {
            const auto number = static_cast<double>(value);
            facts.emplace_back();
            std::memcpy(&facts.back(), &number, sizeof number);
        }
    }
    return facts;
}

PreparedDraws::PreparedDraws()
{
    ++draws_read;
    ++draws_alive;
}

PreparedDraws::~PreparedDraws() { --draws_alive; }

auto PreparedDraws::read() noexcept -> std::uint64_t { return draws_read.load(); }
auto PreparedDraws::alive() noexcept -> std::uint64_t { return draws_alive.load(); }

} // namespace liberafx::godot_adapter
