// #268: every compute shader LIBERA FX compiles in Godot goes through one cache. The same source text (on the same
// RenderingDevice) is compiled to SPIR-V once per process: the second player of a package, and every later one,
// reuses the bytecode instead of running the GLSL compiler again (it was ~36% of creating 1000 players).
#pragma once

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>

namespace liberafx::godot_adapter {

// Compiles `source` (every stage it holds) with `device`, or returns the SPIR-V compiled earlier for the same text.
// A failed compile is cached too: its stage errors read the same as the first time.
auto cachedSpirv(godot::RenderingDevice& device, const godot::Ref<godot::RDShaderSource>& source)
    -> godot::Ref<godot::RDShaderSPIRV>;

// #304: the compute shader and pipeline of one source, made once per RenderingDevice and shared by every player, package
// and pass that asks for the same text (making them again for each player cost most of a player's start). The cache owns
// both: a caller keeps the RIDs while it needs them, binds uniform sets against the shader, and never frees either. They
// stay when the last player goes, so the next one starts fast; releaseSharedCompute frees them. The sources are LIBERA
// FX's own kernels (packages are data the kernels read), so the cache cannot grow with the number of packages.
// The device's thread (the render thread for the global device). False: error names the program and says why (error is untouched on success).
auto sharedCompute(godot::RenderingDevice& device, const char* source, const godot::String& name, godot::RID& shader,
    godot::RID& pipeline, godot::String& error) -> bool;
// Extension uninitialize (main thread), after every player and while the RenderingServer still exists. The SPIR-V goes too.
void releaseSharedCompute();
// The owner of a local RenderingDevice, on its thread, before it deletes the device: frees that device's programs and
// drops its SPIR-V, so a later device at the same address never gets them and nothing piles up with every device (#385).
void releaseSharedCompute(godot::RenderingDevice& device);

// Test hooks: compute programs (a shader and its pipeline) made and requests that reused one, since the process started.
auto sharedComputeCreated() -> std::uint64_t;
auto sharedComputeReused() -> std::uint64_t;
// Test hooks: how many sources were compiled and how many requests reused one, since the process started.
auto shaderCacheCompiles() -> std::uint64_t;
auto shaderCacheHits() -> std::uint64_t;
auto shaderCacheEntries() -> std::uint64_t; // sources kept now

} // namespace liberafx::godot_adapter
