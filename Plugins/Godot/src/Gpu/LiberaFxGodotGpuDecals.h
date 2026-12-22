// #175 GPU Decal Renderer in Godot (docs/site/decal-renderer.md): after the Render Graph pass of each presented frame
// the whole Render Graph output buffer (dead slots hold zero rows) is downloaded asynchronously
// (RenderingDevice::buffer_get_data_async, at most three in flight, a busy ring skips a frame and never waits, as the
// #140 Point Set readback); on the main thread the newest rows become RenderingServer decals in the GPU root's world,
// one per row with a box (the CPU Decal Renderer's placement, decal_box::place). Decals follow
// the particles a few frames late. #258 (quality-lod.md §8.2.8): a decal Render Graph that reads LOD Fade marks the
// decal set's LOD key; while the cameras that draw it see different values, each further group of cameras gets a state
// of its own: present runs the Render Graph once more with its value and reads its rows back, and its decals sit on
// that group's camera layers only (group 0: the set's own state).
#pragma once

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/core/object_id.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace godot {
class Node3D;
}

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

// One GPU decal system's readback ring (render thread and download callbacks, under lock) and its decals (main thread).
struct GpuDecalState {
    static constexpr std::uint32_t Ring = 3;

    std::mutex lock;
    std::array<bool, Ring> pending{};
    std::vector<float> latest;
    bool fresh = false;
    std::uint64_t queued = 0, received = 0;
    // Main thread: the RenderingServer decals and their instances, how many show the newest rows, and where (global).
    std::vector<godot::RID> decals, instances;
    std::vector<godot::Transform3D> placed;
    std::vector<godot::Vector3> sizes; // what each decal has (decal_box::place)
    std::uint32_t active = 0;
    godot::Ref<godot::Texture2D> albedo, normal, emission;
    godot::Color tint{1, 1, 1, 1};
    float normalFade = 0;
    bool filled = false; // no Engine Material: the whole box in the decal colour
    // The set's LOD key (lod_views).
    std::uint64_t lodKey = 0;
};

// attachEmitter (main thread): the decal textures from the Engine Material (or white: the whole box in the colour, #282) and Max angle.
void attachGpuDecals(Emitter& emitter);
// Render thread, after the Render Graph pass: queue one download of the output rows unless the ring is full.
auto recordGpuDecalReadback(godot::RenderingDevice& device, Emitter& emitter) -> bool;
// Main thread, after advance: the newest rows as decals in root's world.
void placeGpuDecals(Emitter& emitter, godot::Node3D& root);
// Main thread: frees the decals.
void releaseGpuDecals(GpuDecalState* state);

} // namespace liberafx::godot_adapter::gpu_detail
