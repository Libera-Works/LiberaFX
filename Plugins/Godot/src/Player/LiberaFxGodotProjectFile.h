// What a game needs of the project's project.lfxsettings (#589): one block for each kind of data. An exported game has it in a file beside the
// name of the project file (liberafx_export_plugin.gd) and reads no JSON; one that runs from the editor converts it, as nothing was exported.
#pragma once

#include "LiberaFxGodotGlobals.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

inline auto projectFile() -> godot::String // empty: the project names none
{
    return static_cast<godot::String>(godot::ProjectSettings::get_singleton()->get_setting(kLbProjectSettingsFileSetting, ""));
}

inline auto packed(const std::vector<std::uint8_t>& bytes) -> godot::PackedByteArray
{
    auto out = godot::PackedByteArray{};
    out.resize(static_cast<std::int64_t>(bytes.size()));
    for (auto index = std::size_t{}; index < bytes.size(); ++index) out.set(static_cast<std::int64_t>(index), bytes[index]);
    return out;
}

// convert: (const godot::String& json, godot::PackedByteArray& out, std::string& error) -> bool.
template <typename Convert>
auto readProjectBlock(const godot::String& path, const char* extension, const Convert& convert, godot::PackedByteArray& out, std::string& error) -> bool
{
    if (!godot::OS::get_singleton()->has_feature("editor"))
    {
        out = godot::FileAccess::get_file_as_bytes(path + godot::String(extension));
        if (out.is_empty()) error = "the exported game does not have them. Export it with the LIBERA FX plugin enabled";
        return !out.is_empty();
    }
    const auto text = godot::FileAccess::get_file_as_string(path);
    if (text.is_empty()) error = "the file is missing or empty";
    return !text.is_empty() && convert(text, out, error);
}

} // namespace liberafx::godot_adapter
