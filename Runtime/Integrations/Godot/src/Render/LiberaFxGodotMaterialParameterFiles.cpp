// #300 the include files of material parameters as the player reads them (docs/design/shared-materials.md, sections 4 and
// 5): which materials use them, and whether they have a package's parameters at the package's channels.
#include "LiberaFxGodotMaterialParameters.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

namespace liberafx::godot_adapter::material_parameters {
namespace {

constexpr auto kLbRescanFrames = std::uint64_t{120};
constexpr auto kLbOwner = std::string_view{"libera"};

struct KnownShader final {
    std::uint64_t frame = 0;
    bool reads = false;
};

auto knownShaders() -> std::unordered_map<std::uint64_t, KnownShader>&
{
    static auto known = std::unordered_map<std::uint64_t, KnownShader>{};
    return known;
}

// The shader's text, then the files it includes, as deep as Godot's own limit.
auto includesParameters(const godot::String& code, int depth) -> bool
{
    if (code.contains("instance uniform ivec4 libera_parameter_place")) return true;
    if (depth > 25 || !code.contains("#include")) return false;
    const auto lines = code.split("\n");
    for (const auto& line : lines)
    {
        const auto text = line.strip_edges();
        if (!text.begins_with("#include")) continue;
        const auto path = text.get_slice("\"", 1);
        if (path.ends_with("shaders/params/parameters.gdshaderinc")) return true;
        if (!path.begins_with("res://") || !godot::ResourceLoader::get_singleton()->exists(path)) continue;
        const auto file = godot::Ref<godot::Resource>(godot::ResourceLoader::get_singleton()->load(path));
        if (file.is_valid() && includesParameters(godot::String(file->get("code")), depth + 1)) return true;
    }
    return false;
}

auto editorBinary() -> bool { return godot::OS::get_singleton()->has_feature("editor"); }

struct ParameterFile final {
    std::uint64_t frame = ~std::uint64_t{}; // when it was read
    bool present = false;
    std::map<std::string, std::uint32_t> channels; // by the name after LIBERA_CHANNEL_<owner>_
};

auto path(const std::string& owner) -> godot::String
{
    return owner == kLbOwner ? godot::String("res://addons/liberafx/shaders/params/parameters.gdshaderinc")
        : godot::String("res://liberafx/params/") + godot::String::utf8(owner.c_str()) + ".gdshaderinc";
}

// The names a generated file gives (MaterialParameterFiles.cs). Under the editor's binary the file may be written again at
// any time, so it is read once a frame that plays something; a game's does not change.
auto readFile(const std::string& owner) -> const ParameterFile&
{
    static auto files = std::map<std::string, ParameterFile>{};
    auto& file = files[owner];
    const auto from = path(owner);
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    if (file.frame == frame || (file.frame != ~std::uint64_t{} && !editorBinary())) return file;
    file = {};
    file.frame = frame;
    file.present = godot::FileAccess::file_exists(from);
    if (!file.present) return file;
    const auto prefix = godot::String("#define LIBERA_CHANNEL_") + godot::String::utf8(owner.c_str()) + "_";
    const auto lines = godot::FileAccess::get_file_as_string(from).split("\n");
    for (const auto& line : lines)
    {
        if (!line.begins_with(prefix)) continue;
        const auto words = line.substr(prefix.length()).strip_edges().split(" ", false);
        if (words.size() == 2 && words[1].is_valid_int())
            file.channels[words[0].utf8().get_data()] = static_cast<std::uint32_t>(words[1].to_int());
    }
    return file;
}

auto utf8(const std::string& text) -> godot::String { return godot::String::utf8(text.c_str()); }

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
        const auto [entry, added] = knownShaders().try_emplace(shader->get_instance_id());
        if (added || frame - entry->second.frame >= kLbRescanFrames) entry->second = {frame, includesParameters(shader->get_code(), 0)};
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

auto readsDrawTextures(const godot::Ref<godot::ShaderMaterial>& material) -> bool
{
    const auto shader = material.is_valid() ? material->get_shader() : godot::Ref<godot::Shader>{};
    if (shader.is_null()) return false;
    const auto uniforms = shader->get_shader_uniform_list();
    for (auto index = 0; index < uniforms.size(); ++index)
    {
        const auto name = godot::String(godot::Dictionary(uniforms[index]).get("name", godot::String{}));
        for (const auto* own : {"libera_sprite_data", "libera_slots", "libera_sorted", "particle_state", "particle_material_values"})
            if (name == own) return true;
    }
    return false;
}

auto check(const draw::MaterialParameters& parameters, godot::String& error) -> Result
{
    constexpr auto kSeparator = std::string_view{".params/"};
    for (auto index = std::size_t{}; index < parameters.blocks.size(); ++index)
    {
        // The defaults of parameters the draw does not pass change nothing when the project has retired them.
        if (parameters.names[index].empty() || parameters.blocks[index].offset < 0) continue;
        const auto& name = parameters.names[index];
        const auto split = name.find(kSeparator);
        if (split == std::string::npos)
        {
            error = "The material parameter " + utf8(name) + " has no owner (owner.params/Name)";
            return Result::InvalidBinary;
        }
        const auto owner = name.substr(0, split);
        const auto& file = readFile(owner);
        if (!file.present)
        {
            if (!editorBinary()) continue;
            error = "The effect passes the material parameter " + utf8(name) + ", but the project has no " + path(owner) +
                ": write it with LiberaFxConverter parameters --plugin godot";
            return Result::InvalidArgument;
        }
        const auto channel = parameters.firstChannel + static_cast<std::uint32_t>(index) * 4;
        const auto found = file.channels.find(name.substr(split + kSeparator.size()));
        if (found == file.channels.end())
            error = "The effect passes the material parameter " + utf8(name) + ", which " + path(owner) + " does not have";
        else if (found->second != channel)
            error = "The effect passes the material parameter " + utf8(name) + " in channel " + godot::String::num_uint64(channel) +
                ", but " + path(owner) + " has it in channel " + godot::String::num_uint64(found->second);
        else continue;
        error += ": write the file again with LiberaFxConverter parameters --plugin godot, or export the effect again";
        return Result::InvalidArgument;
    }
    return Result::Ok;
}

auto withoutOwn(draw::MaterialParameters parameters) -> draw::MaterialParameters
{
    for (auto& name : parameters.names)
        if (name.rfind("libera.params/", 0) == 0) name.clear();
    return parameters;
}

void noteUnread(const draw::MaterialParameters& parameters, bool reads, const std::string& material,
    const std::vector<draw::MaterialSlot>& materials, godot::PackedStringArray& notes)
{
    auto names = godot::PackedStringArray{};
    for (auto index = std::size_t{}; index < parameters.blocks.size(); ++index)
        if (!parameters.names[index].empty() && parameters.blocks[index].offset >= 0) names.append(utf8(parameters.names[index]));
    if (reads || names.is_empty()) return;
    const auto add = [&](const std::string& name) {
        const auto line = utf8(name) + ": material parameters " + godot::String(", ").join(names) +
            " are not shown: the material is not a shader that uses LIBERA_PARAMETER or the Libera Parameter node";
        if (!notes.has(line)) notes.append(line);
    };
    if (materials.empty()) add(material);
    for (const auto& item : materials) add(item.path);
}

} // namespace liberafx::godot_adapter::material_parameters
