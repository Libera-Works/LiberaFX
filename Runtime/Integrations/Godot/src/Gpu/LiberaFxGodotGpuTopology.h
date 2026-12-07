// GPU particles as Topology sources in Godot (#82 W8-4), as Unreal's LiberaGpuTopology and Unity's
// LiberaGpuTopology: the program's Ribbon Draws of its particles (GpuProgramDelivery.topologyDraws).
// After each simulation step the generated GpuTopology kernels (Trail, Neighbors, Seed, Relax,
// Build, Args) build the
// strips' points and segments on the GPU, and GpuTopologyPublish copies them into an RGBA32F image
// that a spatial material (the shared GpuTopologyStrip math) draws. The CPU reads nothing back.
#pragma once

#include "liberafx/LbSpawnableHost.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

// One validated topology draw (copyable authored settings; the texture is borrowed, null = white).
struct GpuTopologyDraw {
    std::uint32_t rule = 0; // 0 chain, 1 trail, 2 radial, 3 spatial, 4 shortest path, 5 propagation, 6 sequential
    std::uint32_t trailPoints = 0;
    // Neighbour rules (3-5) and the Filter length (every rule).
    float radius = 0, maxDistance = 0, blendWeight = 0, filterLength = 0;
    std::uint32_t maxNeighbors = 0, metric = 0, falloff = 0, aggregate = 0, passes = 0;
    bool includeSelf = false;
    std::uint32_t subdivisions = 1;
    float maxAge = 0, maxSegment = 0, tailWidth = 0, tailAlpha = 0, minDistance = 0;
    float width = 1, repeatLength = 0, sizeScale = 1;
    std::array<float, 3> center{}, up{};
    std::array<float, 4> tint{};
    bool cameraFacing = true, crossRibbon = false, repeat = false, additive = false;
    godot::Ref<godot::Texture2D> texture;

    auto planes() const -> std::uint32_t { return crossRibbon ? 2u : 1u; }
    auto neighbours() const -> bool { return rule >= 3 && rule <= 5; }
    // Worst-case built points: a trail's history plus its head, two per radial line or path link,
    // two per neighbour pair (at most capacity x neighbours), one per chain point.
    auto pointCapacity(std::uint32_t capacity) const -> std::uint32_t
    {
        const auto points = capacity * (rule == 1 ? trailPoints + 1u : rule == 2 || rule == 4 ? 2u :
            rule == 3 || rule == 5 ? 2u * maxNeighbors : 1u);
        return points < 2u ? 2u : points;
    }
    // The shader's Rule constant: rule, metric, falloff, aggregate, include self, passes and this relax pass (GpuTopology.lsl).
    auto packedRule(std::uint32_t pass) const -> std::uint32_t
    {
        return rule | metric << 8 | falloff << 10 | aggregate << 12 | (includeSelf ? 1u : 0u) << 14 |
            (passes & 255u) << 16 | (pass & 255u) << 24;
    }
};

// The device objects of one built topology; released by releaseTopologies, never by the destructor.
struct GpuTopologyResources {
    godot::RID history, meta, points, segments, counters, output;
    std::array<godot::RID, 7> uniforms{}; // Trail, Neighbors, Seed, Relax, Build, Args, Publish
    std::uint32_t counterWords = 8;
    godot::Ref<godot::Texture2DRD> texture;
    godot::Ref<godot::ShaderMaterial> material;
    godot::Ref<godot::MultiMesh> multiMesh;
    std::uint64_t visualId = 0;
    std::uint32_t pointCapacity = 0, width = 1, texels = 0;
    bool reset = true;
};

// The shared compute pipelines: Trail, Neighbors, Seed, Relax, Build, Args (GpuTopology) and Publish (GpuTopologyPublish).
struct GpuTopologyPipelines {
    static constexpr auto count = 7u, publish = 6u;
    std::array<godot::RID, count> shaders{}, pipelines{};

    auto ready() const -> bool { return pipelines[publish].is_valid(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
    void release(godot::RenderingDevice& device);
};

// Allocates every draw's buffers, image and uniform sets against the emitter's particle buffer.
auto setupTopologies(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, const godot::RID& particles,
    std::uint32_t capacity, const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& out,
    godot::String& error) -> Result;

// Records Trail / Neighbors / Seed / Relax (by rule), Build, Args and Publish after the simulation wrote this step's particles.
auto recordTopologies(godot::RenderingDevice& device, const GpuTopologyPipelines& pipelines, std::uint32_t capacity,
    float time, const std::vector<GpuTopologyDraw>& draws, std::vector<GpuTopologyResources>& resources) -> bool;

// Adds one MultiMeshInstance3D per draw (main thread). topLevel matches the billboards' node.
void attachTopologies(godot::Node3D& root, bool topLevel, const std::vector<GpuTopologyDraw>& draws,
    std::vector<GpuTopologyResources>& resources);

// Simulation space to the effect node (the applied draw Matrix with the basis conversion).
void setTopologyTransform(std::vector<GpuTopologyResources>& resources, const godot::Transform3D& simToHost);

// Frees the visuals (main thread) and, on the render thread when device is set, the device objects.
void detachTopologies(std::vector<GpuTopologyResources>& resources);
void releaseTopologies(godot::RenderingDevice& device, std::vector<GpuTopologyResources>& resources);

} // namespace liberafx::godot_adapter::gpu_detail
