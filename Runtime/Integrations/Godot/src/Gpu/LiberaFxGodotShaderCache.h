// #268: every compute shader LIBERA FX compiles in Godot goes through one cache. The same source text (on the same
// RenderingDevice) is compiled to SPIR-V once per process: the second player of a package, and every later one,
// reuses the bytecode instead of running the GLSL compiler again (it was ~36% of creating 1000 players).
#pragma once

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rendering_device.hpp>

#include <cstdint>

namespace liberafx::godot_adapter {

// Compiles `source` (every stage it holds) with `device`, or returns the SPIR-V compiled earlier for the same text.
// A failed compile is cached too: its stage errors read the same as the first time.
auto cachedSpirv(godot::RenderingDevice& device, const godot::Ref<godot::RDShaderSource>& source)
    -> godot::Ref<godot::RDShaderSPIRV>;

// Test hooks: how many sources were compiled and how many requests reused one, since the process started.
auto shaderCacheCompiles() -> std::uint64_t;
auto shaderCacheHits() -> std::uint64_t;

} // namespace liberafx::godot_adapter
