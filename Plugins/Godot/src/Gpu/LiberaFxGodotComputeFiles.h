// #311: the driver's binaries of LIBERA FX's compute shaders, kept in user:// from one start of the game to the next.
// On Direct3D 12 Godot translates SPIR-V for the driver each time a shader is made, which is most of the first GPU play;
// Godot's own shader cache keeps only its built-in shaders. sharedCompute (LiberaFxGodotShaderCache.h) is the only user.
// Everything here may fail without a word: the caller then compiles, as without the files.
#pragma once

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <cstdint>
#include <string>

namespace liberafx::godot_adapter::compute_files {

// Project setting, on by default.
inline constexpr auto kLbSetting = "libera_fx/runtime/keep_compute_shaders";
void registerSetting();

// What a binary depends on: our format number, Godot's build, the rendering driver, the device, its driver, the source.
// Empty when the setting is off.
auto keyOf(godot::RenderingDevice& device, const char* source) -> std::string;
// The binary of the key. False: there is none, or the file is not exactly what was written (it is deleted then).
auto read(const std::string& key, godot::PackedByteArray& binary) -> bool;
// Writes beside the target and renames, so nobody ever sees half a file. The first write of a process also deletes the files
// that no start of the game has used for 30 days: those of other keys (an older plugin, Godot or graphics driver).
void write(const std::string& key, const godot::PackedByteArray& binary);
// The device did not take the binary: the file goes.
void refuse(const std::string& key);

// Test hooks: since the process started.
struct Counts final { std::uint64_t read = 0, written = 0, damaged = 0, refused = 0, removed = 0; };
auto counts() -> Counts;

} // namespace liberafx::godot_adapter::compute_files
