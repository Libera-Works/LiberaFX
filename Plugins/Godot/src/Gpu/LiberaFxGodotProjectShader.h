// #326, a trial (docs/design/shared-contracts.md 8.7): the project's own GPU particle interpreter, the shipped one and the shader
// functions of the project's node packs. LiberaFxConverter writes it as one file, so that its text and its operator table cannot
// be of different versions; the project setting names the file. One for each process: every effect of the project uses it.
#pragma once

#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <godot_cpp/variant/string.hpp>

#include <memory>
#include <string>
#include <vector>

namespace liberafx::godot_adapter::project_shader {

inline constexpr auto kLbInterpreterSetting = "libera_fx/shaders/project_interpreter";

struct Interpreter final {
    std::string simulate; // GLSL of the Simulate kernel
    std::vector<std::string> files; // the project's shader files, for the compiler's messages: "ERROR: 2:14" is line 14 of files[1]
};

// The setting's interpreter; null: the shipped one. Reads the file when the setting has changed and gives its operators to Core, so
// that packages read afterwards may use them. A file that cannot be used is reported once and the shipped interpreter stays.
auto current() -> std::shared_ptr<const Interpreter>;
// Its text does not compile: from now on the shipped interpreter runs, and packages with the project's operators are refused by
// pack name. Returns the compiler's message with file and line, which it also reports.
auto failed(const Interpreter& interpreter, const godot::String& message) -> godot::String;
// Logs, once for each pack in a run, that an effect runs functions that changed since it was exported. It plays all the same.
void note(const gpu_payload::NodePackUse& pack, const godot::String& effect);

} // namespace liberafx::godot_adapter::project_shader
