// #150 GPU Light Renderer in Godot (docs/site/light-renderer.md). A fake light never leaves the GPU: the picture pass makes lights of
// the Render Graph output rows (LiberaFxGodotFakeLightPass.cpp). Engine lights are objects of the scene: the rows are read back
// (LiberaFxGodotGpuRows.h), Core chooses among them, and the lights follow the particles a few frames late.
#pragma once

#include "LiberaFxGodotGpuRows.h"
#include "../Renderer/Light/LiberaFxGodotEngineLights.h"
#include "../Renderer/Light/LiberaFxGodotFakeLights.h"

#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <cstdint>
#include <memory>

namespace godot { class Node3D; }

namespace liberafx::godot_adapter::gpu_detail {

struct GpuLightState : GpuRowsReadback {
    // Main thread.
    std::shared_ptr<fake_lights::Set> fake;
    std::unique_ptr<draw::LightCard> card;
    std::vector<float> taken; // the rows that the card reads; kept, and swapped with those that arrive
    EngineLights engine;
    std::uint64_t key = 0; // lod_views
    godot::AABB box;       // its package box, in the world's axes; holds what the lights reach
};

// attachEmitter, main thread.
void attachGpuLights(Emitter& emitter);
// Main thread, before the frame is recorded: whether a camera or an engine light needs the rows.
auto needsGpuLights(Emitter& emitter, bool boxSeen) -> bool;
// Render thread, after the Render Graph pass.
auto recordGpuLights(godot::RenderingDevice& device, Emitter& emitter) -> bool;
// Main thread, after advance or when root was hidden or shown.
auto placeGpuLights(Emitter& emitter, godot::Node3D& root, bool visible) -> Result;
// Main thread, before the rows' buffer is freed.
void releaseGpuLights(std::shared_ptr<GpuLightState>& state);

} // namespace liberafx::godot_adapter::gpu_detail
