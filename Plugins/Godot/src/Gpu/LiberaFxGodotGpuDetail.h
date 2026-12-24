// Shared by the Godot GPU Particle sources: includes, the shared-interpreter constants and the
// GPU resource helpers (LiberaFxGodotGpuResources.cpp).
#pragma once
#include "LiberaFxGodotGpuInternal.h"
#include "LiberaFxGodotGpu.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "LiberaFxGodotProcedural.h"
#include "LiberaProceduralMaterialShader.h"
#include "Shaders/LiberaParticleSprite.h"
#include "Shaders/LiberaGpuRecordedReceipt.h"
#include "Shaders/LiberaGpuParticle.h"
#include "Shaders/LiberaGpuRenderGraph.h"
#include "Shaders/LiberaGpuModelInstances.h"
#include "Shaders/LiberaGpuSpriteInstances.h"
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include "LiberaFxGodotCoordinates.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "LiberaFxGodotFluid2D.h"
#include "LiberaFxGodotRenderTaskQueue.h"
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "liberafx/engine/Gpu/LbGpuVerificationHost.h"
#include "liberafx/engine/Gpu/LbGpuVerificationTopology.h"
#include <godot_cpp/godot.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state.hpp>
#include <godot_cpp/classes/rd_pipeline_color_blend_state_attachment.hpp>
#include <godot_cpp/classes/rd_pipeline_depth_stencil_state.hpp>
#include <godot_cpp/classes/rd_pipeline_multisample_state.hpp>
#include <godot_cpp/classes/rd_pipeline_rasterization_state.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <atomic>
#endif
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rd_pipeline_specialization_constant.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
// Generated from the shader SDK module GpuRecordedReceipt. The generated headers only declare the texts (their
// .cpp holds them), so these names are references, not copies.
inline constexpr auto& kLbRecordedReceiptSource = liberafx::gpu::shaders::kLbRecordedReceipt;
#endif

using namespace godot;
using namespace gpu_detail;
using liberafx::gpu::Fluid2DSettings;

static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559);
// Generated from the shader SDK modules GpuParticle (Simulate) and GpuRenderGraph (Render): the
// same interpreter as every other engine. Bindings follow declaration order (gpu-particle:
// 0 Particles, 1 CustomData, 2 Registers, 3 Instructions, 4 VolumeFields, 5 WorldFieldData,
// 6 Events (#175), 7 Trace, 8 FieldMappings (rows 16-21 = the #128 Owner Discontinuity), 9 Instances (#274), 10..13
// FlowMap0..3, 14 SpawnState; 3-5, 8 and 9 are readonly; 128-byte
// push constants).
inline constexpr auto& kLbComputeSource = liberafx::gpu::shaders::kLbGpuParticleSimulate;
inline constexpr auto& kLbRenderGraphSource = liberafx::gpu::shaders::kLbGpuRenderGraph;
constexpr auto kLbFlowMapBinding = 10;
constexpr auto kLbPushConstantBytes = 128u;
// gpu-render-graph parameters (std140 UBO): Capacity, OutputStride, Time, SizeScale, Rows[8] at 16,
// QualityTier at 144 (#109, tier + 1, 0 = not provided), ParticleBase at 148, FinishTime and FinishProgress at 152 (#290), ViewProjection at 160 (#124, effect space),
// 176 bytes.
constexpr auto kLbRenderParameterBytes = 176u;
inline constexpr auto& kLbModelInstancesSource = liberafx::gpu::shaders::kLbGpuModelInstances;
// gpu-model-instances' std140 Parameters: Capacity, OutputStride, Slots, MoreSlots, Rows[6].
constexpr auto kLbModelParameterBytes = 144u;
// gpu-sprite-instances' std140 Parameters: Capacity, OutputStride, Slots, MoreSlots, SpriteInfo, Rows[6].
inline constexpr auto& kLbSpriteInstancesSource = liberafx::gpu::shaders::kLbGpuSpriteInstances;
constexpr auto kLbSpriteParameterBytes = 160u;
// Copies the GPU sprite channels 4-19 (four float4 per instance) into the RGBA32F texture the sprite
// material include reads, sprites::kLbInstancesPerRow instances per row (LiberaFxGodotSprites.h), and each
// instance's drawn slot (#168) into the R32F texture the procedural sprite material reads when sorted.
constexpr auto kLbSpriteChannelsSource = R"GLSL(
#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(set = 0, binding = 0, std430) readonly buffer CustomBlock { vec4 custom[]; };
layout(set = 0, binding = 1, rgba32f) uniform writeonly image2D channels;
layout(set = 0, binding = 2, std430) readonly buffer DrawnBlock { uint drawn[]; };
layout(set = 0, binding = 3, r32f) uniform writeonly image2D slots;
layout(push_constant, std430) uniform Parameters { uint count; uint pad0; uint pad1; uint pad2; } parameters;
void main()
{
    uint texel = gl_GlobalInvocationID.x;
    if (texel >= parameters.count * 4u) return;
    uint instance = texel / 4u;
    imageStore(channels, ivec2(int((instance % 1024u) * 4u + texel % 4u), int(instance / 1024u)), custom[texel]);
    // #168 the slot the instance draws, for the procedural sprite material.
    if (texel % 4u == 0u) imageStore(slots, ivec2(int(instance % 1024u), int(instance / 1024u)), vec4(float(drawn[instance])));
}
)GLSL";
constexpr auto kLbBillboardSource =
#include "Shaders/LgpkBillboard.gdshader.inc"
;
constexpr auto kLbParticleSpriteSource =
#include "Shaders/ParticleSprite.gdshader.inc"
    ;
constexpr auto kLbPublishSource =
#include "Shaders/LgpkPublish.glsl.inc"
;
constexpr auto kLbParticleCustomSource =
#include "Shaders/LgpkParticleCustom.gdshader.inc"
;

auto makeParticleMaterialShader(bool selectedImage) -> Ref<Shader>;


auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>;

#if defined(LIBERAFX_GODOT_TEST_HOOKS)
// Runs only through the existing particle readback test hook. No fake RID is
// passed to Godot: cleanup counters stand in for the renderer's release action.
auto verifyEmitterOwnership() -> bool;
#endif

// Flow maps become immutable RGBA32F textures sampled bilinearly by the interpreter (the red and
// green channels; signed normalized like every engine). Unused slots stay invalid.
// The texels of a texture as RGBA32F (at most 4096 x 4096), which the caller owns.
auto uploadFlowMap(RenderingDevice& device, const Ref<Texture2D>& texture, RID& rid, std::uint64_t& bytesUsed, String& error) -> Result;
auto uploadFlowMaps(RenderingDevice& device, EmitterConfig& emitter, std::array<RID, kLbMaxFlowResources>& flowMaps,
    std::vector<RID>& owned, std::uint64_t& bytesUsed, String& error) -> Result;

// Private candidates freeze the actual uploaded flow map texels, not a borrowed RID.
auto freezeFlowMaps(RenderingDevice& device, const std::array<RID, kLbMaxFlowResources>& source,
    std::array<RID, kLbMaxFlowResources>& frozen, String& error) -> Result;

auto publishParticleTexture(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool;

auto samplerUniform(std::int32_t binding, const RID& sampler, const RID& texture) -> Ref<RDUniform>;

auto imageUniform(std::int32_t binding, const RID& texture) -> Ref<RDUniform>;

auto packetRegisters(const PackedByteArray& packet) -> std::uint32_t;

// The simulation kernel's uniform set: storage 0..7 and the flow-map samplers.
auto createKernelUniforms(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, const EmitterResources& resourceOwner,
    const RID& packet) -> RID;

// Uploads the staged World Field words, growing the buffer (and rebinding both kernels) when needed.
auto uploadWorldFields(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, EmitterResources& resourceOwner) -> bool;

// standIns: zeroed VolumeFields, WorldFieldData and Trace buffers for kernels that do not use them.
auto setupEmitter(RenderingDevice& device, const RID& shader, const RID& publishShader,
    const RID& publishPipeline, const RID& fieldSampler, const RID& emptyField, const RID& renderShader,
    const std::array<RID, 3>& standIns, Emitter& emitter, String& error,
    const EmitterResources* copySource = nullptr, bool captureExecution = false) -> Result;

// scopes: where producers may live, nearest first (empty = this emitter's own scope only).
auto resolveGeneratedEmitterTextures(Emitter& emitter, PackageFluid2DRenderer* fluids, PackageFluid3DRenderer* volumes,
    String& error, const std::vector<std::pair<NodeId, std::uint64_t>>& scopes = {}) -> Result;
// Main thread, each frame after publishParticles: the Field2D slots' plane mappings for this frame.
auto updateFieldMappings(Emitter& emitter, PackageFluid2DRenderer* fluids, PackageFluid3DRenderer* volumes, godot::Node3D* root,
    godot::Transform3D consumer, String& error) -> Result;

auto publishParticles(Emitter& emitter, SpawnableHost& host, String& error, Transform3D* drawTransform = nullptr) -> Result;

// #274: what the GPU particle simulation recorded since the last read (main / render thread): compute lists, simulation
// dispatches and uploads from the CPU (field rows and World Fields). Reading resets them (test hooks, timings).
struct GpuDispatchCounts
{
    std::uint64_t lists = 0, dispatches = 0, uploads = 0;
    std::uint64_t groups = 0; // #309: thread groups (64 particle slots) of the Spawn and Update dispatches
};
void countGpuDispatch(std::uint64_t lists, std::uint64_t dispatches, std::uint64_t uploads, std::uint64_t groups = 0) noexcept;
auto takeGpuDispatchCounts() noexcept -> GpuDispatchCounts;

// #309 (docs/design/gpu-live-particles.md), test hooks and timings: simulation dispatches over the particles they concern
// only (default) or over every slot.
void setGpuLiveOnly(bool enabled) noexcept;
auto gpuLiveOnly() noexcept -> bool;

// One simulation step's values of one system (#274): the spawn range, the spawn total before it and the local clock.
// prepareParticleStep advances the emitter's spawn state (remainder, burst, cursor, totals) as the step records; false:
// nothing to step this frame (no delta and no burst).
struct GpuParticleStep
{
    std::uint32_t spawnStart = 0, count = 0, spawnTotal = 0;
    float delta = 0, time = 0;
};
auto prepareParticleStep(Emitter& emitter, double elapsed, double delta, double spawnPerSecond, bool recordEmptyStep,
    GpuParticleStep& out) -> bool;

// Record both real interpreter stages against one acquired payload owner.
// CPU clocks still advance under the existing mode; this is not a transaction.
// constraints (#108): with ready pipelines and the emitter's solver resources, Begin is recorded before
// Update and Solve x passes + Finish after it; interpreterPipeline (the pipeline the caller bound) is
// rebound after them. Null: no solver passes (verification copies).
auto recordParticleSimulation(RenderingDevice& device, std::int64_t list, Emitter& emitter,
    EmitterResources& resourceOwner, PackedByteArray& uniforms, double elapsed, double delta,
    double spawnPerSecond, void (*beforeSimulation)(void*, std::uint32_t) = nullptr,
    void* prepareContext = nullptr, bool recordEmptyStep = false,
    const GpuConstraintPipelines* constraints = nullptr, const RID& interpreterPipeline = RID{},
    const GpuEventSpawnPipeline* eventSpawnPipeline = nullptr) -> bool;

// Evaluates the sprite's Render Graph for every live particle into the output rows, in its own
// compute list (the parameters are a uniform buffer updated just before). No-op without a graph.
auto recordRenderGraph(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool;
// #168 the draw order (LiberaFxGodotGpuSort.cpp): its buffers at emitter setup, and per frame after the Render Graph
// the Keys and Step passes when the renderer has a Sort Mode.
auto setupParticleSort(RenderingDevice& device, Emitter& emitter, String& error) -> Result;
void releaseParticleSort(RenderingDevice& device, gpu_detail::GpuParticleSortResources& sort);
auto recordParticleSort(RenderingDevice& device, const gpu_detail::GpuParticleSortPipelines& pipelines, Emitter& emitter) -> bool;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
// Verification: the production sort passes on a local RenderingDevice over one case of the shared fixture
// (gpu-particle-sort.json); order gets the slots in draw order. particles: kLbParticleStride bytes per slot.
auto testParticleSort(const PackedByteArray& particles, const PackedFloat32Array& outputs, const PackedFloat32Array& camera,
    std::uint32_t capacity, std::uint32_t stride, std::uint32_t positionOffset, std::uint32_t mode, PackedInt64Array& order,
    String& error, const PackedInt64Array* plan = nullptr) -> Result;
#endif
auto recordModelInstances(RenderingDevice& device, const RID& shader, const RID& pipeline, Emitter& emitter) -> bool;
// GPU sprites: quad instances into the MultiMesh buffer, then channels 4-19 into their data texture.
auto recordSpriteInstances(RenderingDevice& device, const RID& shader, const RID& pipeline, const RID& channelShader,
    const RID& channelPipeline, Emitter& emitter) -> bool;
// The sprite's quad MultiMesh and material, attached under root (Impl::attachEmitter).
auto makeSpriteMaterial(const Emitter& emitter) -> Ref<Material>;
// A procedural GPU sprite: the procedural pixel interpreter fed from the published particle state.
auto makeSpriteProceduralShader(procedural_adapter::Blend blend, bool lodFade = false) -> Ref<Shader>;
// Drops the cached GPU sprite shaders (extension unload).
void releaseSpriteShaders();
// Quad instances per particle slot: a composition's parts (0 hides the sprite), else 1.
inline auto spriteParts(const EmitterConfig& emitter) -> std::uint32_t
{
    return emitter.model || !emitter.hasSpriteAnimation ? 1u : static_cast<std::uint32_t>(emitter.spriteAnimation.partCount());
}

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
