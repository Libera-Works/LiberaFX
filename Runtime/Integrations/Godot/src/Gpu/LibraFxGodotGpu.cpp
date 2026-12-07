#include "LibraFxGodotGpuInternal.h"
#include "LibraFxGodotGpu.h"
#include "LibraFxParticleSprite.h"
#include "LibraFxGodotProcedural.h"
#include "LibraProceduralMaterialShader.h"
#include "Shaders/LibraParticleSprite.h"
#include "Shaders/LibraGpuRecordedReceipt.h"
#include "Shaders/LibraGpuParticle.h"
#include "Shaders/LibraGpuRenderGraph.h"
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include "LibraFxGodotCoordinates.h"
#include "liberafx/LbRenderGraph.h"
#include "LibraFxGodotFluid2D.h"
#include "LibraFxGodotRenderTaskQueue.h"
#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "liberafx/gpu/LbGpuVerificationHost.h"
#include "liberafx/gpu/LbGpuVerificationTopology.h"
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
// Generated from the shader SDK module GpuRecordedReceipt.
constexpr auto recordedReceiptSource = liberafx::gpu::shaders::recordedReceipt;
#endif

using namespace godot;
using namespace gpu_detail;
using liberafx::gpu::Fluid2DSettings;

static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559);
// Generated from the shader SDK modules GpuParticle (Simulate) and GpuRenderGraph (Render): the
// same interpreter as every other engine. Bindings follow declaration order (gpu-particle:
// 0 Particles, 1 CustomData, 2 Registers, 3 Instructions, 4 VolumeFields, 5 WorldFieldData,
// 6 Trace, 7 FieldMappings, 8..71 FlowMap0..63; 128-byte push constants).
constexpr auto computeSource = liberafx::gpu::shaders::gpuParticle;
constexpr auto renderGraphSource = liberafx::gpu::shaders::gpuRenderGraph;
constexpr auto flowMapBinding = 8;
constexpr auto pushConstantBytes = 128u;
// gpu-render-graph parameters (std140 UBO): Capacity, OutputStride, Time, SizeScale, Rows[8].
constexpr auto renderParameterBytes = 144u;
constexpr auto billboardSource =
#include "Shaders/LgpkBillboard.gdshader.inc"
;
constexpr auto particleSpriteSource =
#include "Shaders/ParticleSprite.gdshader.inc"
    ;
constexpr auto publishSource =
#include "Shaders/LgpkPublish.glsl.inc"
;
constexpr auto particleCustomSource =
#include "Shaders/LgpkParticleCustom.gdshader.inc"
;

auto makeParticleMaterialShader(bool additive, bool selectedImage) -> Ref<Shader>
{
    auto shader = Ref<Shader>{};
    shader.instantiate();
    shader->set_code(String("shader_type spatial;\n"
        "render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, skip_vertex_transform, ") +
        (additive ? "blend_add;\n" : "blend_mix;\n") +
        (selectedImage ? "#define LIBRA_GPU_SELECTED_IMAGE 1\n" : "") +
        particleCustomSource + procedural_shader::material + particleSpriteSource +
        liberafx::gpu::shaders::particleSprite + billboardSource);
    return shader;
}


auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER);
    uniform->set_binding(binding);
    uniform->add_id(resource);
    return uniform;
}

#if defined(LIBERAFX_GODOT_TEST_HOOKS)
// Runs only through the existing particle readback test hook. No fake RID is
// passed to Godot: cleanup counters stand in for the renderer's release action.
static auto verifyEmitterOwnership() -> bool
{
    auto config = EmitterConfig{};
    config.capacity = 4;
    config.seed = 123;
    if (config.kernels[0].packet.resize(4) != OK)
    {
        return false;
    }
    config.kernels[0].packet.ptrw()[0] = 17;
    auto releases = std::array<std::uint32_t, 8>{};
    auto ok = true;
    const auto make = [&](std::uint64_t token)
    {
        auto emitter = Emitter(config);
        emitter.visualId = token;
        emitter.cleanup = [&](EmitterResources& resources)
        {
            if (resources.visualId == 0 || resources.visualId >= releases.size())
            {
                ok = false;
                return;
            }
            ++releases[resources.visualId];
            resources.visualId = 0;
        };
        return emitter;
    };
    {
        auto first = make(1);
        ok = ok && !first.particles.is_valid() && !first.customStorage.is_valid() &&
            !first.kernelResources[0].storage.is_valid() && !first.outputTexture.is_valid();
        first.kernels[0].packet.ptrw()[0] = 99;
        ok = ok && config.kernels[0].packet[0] == 17;
        first.cursor = 3;
        first.frame = 9;
        first.selectedPresentation = true;
        const auto firstTicket = gpu::captureGeneration(first.epoch);
        const auto firstScope = gpu::captureGeneration(first.scopeEpoch);
        auto sibling = Emitter(config);
        const auto& consumer = std::as_const(first).particleResources();
        ok = ok && sibling.visualId == 0 && !sibling.cleanup &&
            !sibling.particles.is_valid() && !sibling.publishUniforms.is_valid() &&
            sibling.cursor == 0 && sibling.frame == 0 && sibling.kernels[0].packet[0] == 17 &&
            &consumer == &first.particleResources() && &consumer != &sibling.particleResources() &&
            sibling.epoch != first.epoch && sibling.scopeEpoch != first.scopeEpoch && !sibling.selectedPresentation;
        auto moved = Emitter(std::move(first));
        ok = ok && !first.cleanup && first.visualId == 0 && !first.selectedPresentation &&
            moved.visualId == 1 && moved.selectedPresentation && firstTicket.isCurrent();
        auto replacement = make(2);
        replacement = std::move(moved);
        ok = ok && releases[2] == 1 && !moved.cleanup && moved.visualId == 0 &&
            replacement.visualId == 1 && replacement.capacity == 4 && replacement.seed == 123 &&
            replacement.cursor == 3 && replacement.frame == 9 && replacement.selectedPresentation;
        replacement.releaseOwned();
        replacement.releaseOwned();
        ok = ok && releases[1] == 1 && !firstTicket.isCurrent() && firstScope.isCurrent();
    }
    // Same local-owner exit pattern used when child setup returns an error.
    const auto partialSetup = [&]()
    {
        auto children = std::vector<Emitter>{};
        children.push_back(make(3));
        children.reserve(8); // Relocation must not run the moved-from cleanup.
        children.push_back(make(7));
        return Result::NotReady;
    };
    ok = ok && partialSetup() == Result::NotReady;
    {
        auto children = std::vector<Emitter>{};
        children.push_back(make(4));
        children.push_back(make(5));
        children.push_back(make(6));
        children.erase(children.begin());
        ok = ok && releases[4] == 1 && releases[5] == 0 && releases[6] == 0;
        const auto retired = std::remove_if(children.begin(), children.end(), [](auto& emitter)
        {
            if (emitter.visualId == 5)
            {
                emitter.releaseOwned();
                return true;
            }
            return false;
        });
        children.erase(retired, children.end());
        ok = ok && releases[5] == 1 && releases[6] == 0 && children.size() == 1 &&
            children[0].visualId == 6;
    }
    return ok && std::all_of(releases.begin() + 1, releases.end(), [](auto count)
    {
        return count == 1;
    });
}
#endif

// Flow maps become immutable RGBA32F textures sampled bilinearly by the interpreter (the red and
// green channels; signed normalized like every engine). Unused slots stay invalid.
auto uploadFlowMaps(RenderingDevice& device, EmitterConfig& emitter, std::array<RID, maxFlowResources>& flowMaps,
    std::vector<RID>& owned, std::uint64_t& bytesUsed, String& error) -> Result
{
    flowMaps = {};
    for (auto slot = 0u; slot < maxFlowResources; ++slot) {
        auto& texture = emitter.flowTextures[slot];
        if (texture.is_null()) {
            continue;
        }
        const auto width = texture->get_width();
        const auto height = texture->get_height();
        if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
            return fail(error, "Invalid Godot GPU FlowMap dimensions");
        }
        const auto bytes = static_cast<std::uint64_t>(width) * height * 16;
        if (bytes + bytesUsed > maxFlowBytes) {
            return fail(error, "Godot GPU FlowMap storage budget exceeded", Result::InsufficientWork);
        }
        auto image = texture->get_image();
        if (image.is_null() || image->is_empty() || image->get_width() != width || image->get_height() != height) {
            return fail(error, "Godot GPU FlowMap requires a readable Texture2D image", Result::InvalidArgument);
        }
        auto copy = image->duplicate();
        auto* linear = Object::cast_to<Image>(copy.ptr());
        if (!linear || (linear->is_compressed() && linear->decompress() != OK)) {
            return fail(error, "Could not decompress Godot GPU FlowMap", Result::UnsupportedBinary);
        }
        linear->clear_mipmaps();
        linear->convert(Image::FORMAT_RGBAF);
        auto samples = linear->get_data();
        if (static_cast<std::uint64_t>(samples.size()) != bytes) {
            return fail(error, "Could not stage Godot GPU FlowMap texels", Result::InsufficientWork);
        }
        for (auto pixel = std::uint64_t{}; pixel < bytes / 16; ++pixel) {
            const auto* input = samples.ptr() + pixel * 16;
            if (!std::isfinite(floatWord(input)) || !std::isfinite(floatWord(input + 4))) {
                return fail(error, "Godot GPU FlowMap contains nonfinite RG data", Result::NonFinite);
            }
        }
        auto format = Ref<RDTextureFormat>{};
        format.instantiate();
        format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
        format->set_width(width); format->set_height(height); format->set_depth(1);
        format->set_array_layers(1); format->set_mipmaps(1);
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        auto data = TypedArray<PackedByteArray>{};
        data.append(samples);
        const auto rid = device.texture_create(format, view, data);
        if (!rid.is_valid()) {
            return fail(error, "Could not upload Godot GPU FlowMap texture", Result::NotReady);
        }
        bytesUsed += bytes;
        owned.push_back(rid);
        flowMaps[slot] = rid;
        texture.unref();
    }
    return Result::Ok;
}

// Private candidates freeze the actual uploaded flow map texels, not a borrowed RID.
auto freezeFlowMaps(RenderingDevice& device, const std::array<RID, maxFlowResources>& source,
    std::array<RID, maxFlowResources>& frozen, String& error) -> Result
{
    for (auto slot = 0u; slot < maxFlowResources; ++slot) {
        if (!source[slot].is_valid()) {
            continue;
        }
        const auto data = device.texture_get_data(source[slot], 0);
        const auto format = device.texture_get_format(source[slot]);
        if (data.is_empty() || format.is_null()) {
            return fail(error, "Frozen FlowMap input is unavailable", Result::NotReady);
        }
        auto view = Ref<RDTextureView>{};
        view.instantiate();
        auto images = TypedArray<PackedByteArray>{};
        images.append(data);
        frozen[slot] = device.texture_create(format, view, images);
        if (!frozen[slot].is_valid()) {
            return fail(error, "Could not freeze the actual FlowMap input texture", Result::NotReady);
        }
    }
    return Result::Ok;
}

auto publishParticleTexture(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool
{
    const auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.writeSealed || !gpu::captureGeneration(resourceOwner.epoch).isCurrent() ||
        !gpu::captureGeneration(resourceOwner.scopeEpoch).isCurrent())
    {
        return false;
    }
    auto parameters = PackedByteArray{};
    if (parameters.resize(32) != OK)
    {
        return false;
    }
    parameters.fill(0);
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.publishUniforms, 0);
    putWord(parameters.ptrw(), emitter.capacity);
    putWord(parameters.ptrw() + 4, emitter.customFloatStride);
    putWord(parameters.ptrw() + 8, emitter.presentationColumns);
    putWord(parameters.ptrw() + 12, emitter.presentationStride);
    // The Render Graph output rows: floats per particle and RGBA32F texels per particle (0 = none).
    putWord(parameters.ptrw() + 16, resourceOwner.renderStorage.is_valid() ? emitter.renderStride : 0u);
    putWord(parameters.ptrw() + 20, (emitter.renderStride + 3u) / 4u);
    device.compute_list_set_push_constant(list, parameters, 32);
    device.compute_list_dispatch(list, (emitter.capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    return true;
}

auto samplerUniform(std::int32_t binding, const RID& sampler, const RID& texture) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE);
    uniform->set_binding(binding);
    uniform->add_id(sampler);
    uniform->add_id(texture);
    return uniform;
}

auto imageUniform(std::int32_t binding, const RID& texture) -> Ref<RDUniform>
{
    auto uniform = Ref<RDUniform>{};
    uniform.instantiate();
    uniform->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
    uniform->set_binding(binding);
    uniform->add_id(texture);
    return uniform;
}

auto packetRegisters(const PackedByteArray& packet) -> std::uint32_t
{
    return packet.size() >= blockBytes ? word(packet.ptr() + 16) : 0u;
}

// The simulation kernel's uniform set: storage 0..7 and the flow-map samplers.
static auto createKernelUniforms(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, const EmitterResources& resourceOwner,
    const RID& packet) -> RID
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, resourceOwner.particles));
    bindings.append(storageUniform(1, resourceOwner.customStorage));
    bindings.append(storageUniform(2, resourceOwner.registers));
    bindings.append(storageUniform(3, packet));
    bindings.append(storageUniform(4, standIns[0]));
    bindings.append(storageUniform(5, resourceOwner.worldFields.is_valid() ? resourceOwner.worldFields : standIns[1]));
    bindings.append(storageUniform(6, resourceOwner.boundTrace ? resourceOwner.executionTrace : standIns[2]));
    bindings.append(storageUniform(7, resourceOwner.fieldMappingStorage));
    for (auto slot = 0u; slot < maxFlowResources; ++slot)
    {
        bindings.append(samplerUniform(flowMapBinding + static_cast<std::int32_t>(slot), fieldSampler,
            resourceOwner.flowMaps[slot].is_valid() ? resourceOwner.flowMaps[slot] : emptyField));
    }
    return device.uniform_set_create(bindings, shader, 0);
}

// Uploads the staged World Field words, growing the buffer (and rebinding both kernels) when needed.
static auto uploadWorldFields(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, EmitterResources& resourceOwner) -> bool
{
    if (resourceOwner.worldFieldWords == 0) return true;
    if (resourceOwner.worldFieldWords > resourceOwner.worldFieldCapacity)
    {
        for (auto& kernel : resourceOwner.kernelResources)
        {
            if (kernel.uniforms.is_valid() && device.uniform_set_is_valid(kernel.uniforms)) device.free_rid(kernel.uniforms);
            kernel.uniforms = RID{};
        }
        if (resourceOwner.worldFields.is_valid()) device.free_rid(resourceOwner.worldFields);
        resourceOwner.worldFieldCapacity = std::max({resourceOwner.worldFieldWords, resourceOwner.worldFieldCapacity * 2, 1024u});
        resourceOwner.worldFields = device.storage_buffer_create(resourceOwner.worldFieldCapacity * 4u);
        if (!resourceOwner.worldFields.is_valid()) { resourceOwner.worldFieldCapacity = 0; return false; }
        for (auto& kernel : resourceOwner.kernelResources)
        {
            if (!kernel.storage.is_valid()) continue;
            kernel.uniforms = createKernelUniforms(device, shader, fieldSampler, emptyField, standIns, resourceOwner, kernel.storage);
            if (!kernel.uniforms.is_valid()) return false;
        }
    }
    return device.buffer_update(resourceOwner.worldFields, 0, resourceOwner.worldFieldWords * 4u, resourceOwner.worldFieldBytes) == OK;
}

// standIns: zeroed VolumeFields, WorldFieldData and Trace buffers for kernels that do not use them.
auto setupEmitter(RenderingDevice& device, const RID& shader, const RID& publishShader,
    const RID& publishPipeline, const RID& fieldSampler, const RID& emptyField, const RID& renderShader,
    const std::array<RID, 3>& standIns, Emitter& emitter, String& error,
    const EmitterResources* copySource = nullptr, bool captureExecution = false) -> Result
{
    auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.writeSealed)
    {
        return fail(error, "Cannot reinitialize a sealed GPU generation", Result::NotReady);
    }
    auto initial = PackedByteArray{};
    const auto bytes = emitter.capacity * particleStride;
    if (initial.resize(bytes) != OK) {
        return fail(error, "Could not allocate Godot GPU particle staging storage", Result::InsufficientWork);
    }
    initial.fill(0);
    resourceOwner.particles = device.storage_buffer_create(bytes, initial);
    if (!resourceOwner.particles.is_valid()) {
        return fail(error, "Could not allocate Godot particle storage buffer", Result::NotReady);
    }
    const auto customBytes = std::max(std::uint64_t{4}, std::uint64_t{emitter.capacity} * emitter.customFloatStride * sizeof(float));
    if (initial.resize(customBytes) != OK)
    {
        return fail(error, "Could not stage custom particle storage", Result::InsufficientWork);
    }
    initial.fill(0);
    resourceOwner.customStorage = device.storage_buffer_create(static_cast<std::uint32_t>(customBytes), initial);
    if (!resourceOwner.customStorage.is_valid())
    {
        return fail(error, "Could not allocate Godot custom particle storage", Result::InsufficientWork);
    }
    // One SSA register file shared by the Spawn and Update packets (the larger one decides).
    resourceOwner.registerCount = 1;
    if (copySource)
    {
        resourceOwner.registerCount = copySource->registerCount;
    }
    else
    {
        for (const auto& kernel : emitter.kernels)
        {
            resourceOwner.registerCount = std::max(resourceOwner.registerCount, packetRegisters(kernel.packet));
        }
    }
    const auto registerBytes = std::uint64_t{emitter.capacity} * resourceOwner.registerCount * 16;
    if (registerBytes > 512ull * 1024 * 1024)
    {
        return fail(error, "GPU particle register budget exceeded", Result::InsufficientWork);
    }
    resourceOwner.registers = device.storage_buffer_create(static_cast<std::uint32_t>(registerBytes));
    if (!resourceOwner.registers.is_valid())
    {
        return fail(error, "Could not allocate GPU particle registers", Result::InsufficientWork);
    }
    if (resourceOwner.fieldMappingData.resize(4096) != OK)
    {
        return fail(error, "Could not stage field mappings", Result::InsufficientWork);
    }
    resourceOwner.fieldMappingData.fill(0);
    resourceOwner.fieldMappingStorage = device.storage_buffer_create(4096, resourceOwner.fieldMappingData);
    if (!resourceOwner.fieldMappingStorage.is_valid())
    {
        return fail(error, "Could not allocate field mappings", Result::NotReady);
    }
    if (captureExecution)
    {
        auto trace = PackedByteArray{};
        const auto traceBytes = (emitter.capacity + 1u) * 8u;
        if (trace.resize(traceBytes) != OK)
        {
            return fail(error, "Could not stage execution evidence", Result::InsufficientWork);
        }
        trace.fill(0);
        resourceOwner.executionTrace = device.storage_buffer_create(traceBytes, trace);
        if (!resourceOwner.executionTrace.is_valid())
        {
            return fail(error, "Could not allocate execution evidence", Result::NotReady);
        }
    }
    for (auto index = std::size_t{}; index < emitter.kernels.size(); ++index) {
        auto& kernel = emitter.kernels[index];
        auto& resources = resourceOwner.kernelResources[index];
        resources.packetBytes = copySource ? copySource->kernelResources[index].packetBytes
            : static_cast<std::uint32_t>(kernel.packet.size());
        if (resources.packetBytes == 0)
        {
            return fail(error, "LGPK packet storage size is unavailable", Result::NotReady);
        }
        resources.storage = device.storage_buffer_create(resources.packetBytes,
            copySource ? PackedByteArray{} : kernel.packet);
        if (!resources.storage.is_valid()) {
            return fail(error, "Could not upload LGPK packet " + kernel.id, Result::NotReady);
        }
        if (copySource && device.buffer_copy(copySource->kernelResources[index].storage,
            resources.storage, 0, 0, resources.packetBytes) != OK)
        {
            return fail(error, "Could not copy LGPK packet " + kernel.id, Result::NotReady);
        }
        resourceOwner.boundTrace = captureExecution;
        resources.uniforms = createKernelUniforms(device, shader, fieldSampler, emptyField, standIns, resourceOwner, resources.storage);
        if (!resources.uniforms.is_valid()) {
            return fail(error, "Could not bind LGPK packet " + kernel.id, Result::NotReady);
        }
        kernel.packet.clear();
    }
    // Render Graph: packet, registers, output rows and parameters. Fixtures without a sprite
    // Render Graph keep a one-float output row that publication ignores.
    const auto renderRegisterCount = packetRegisters(emitter.renderPacket);
    const auto renderBytes = std::uint64_t{emitter.capacity} * std::max(1u, emitter.renderStride) * 4;
    if (renderRegisterCount != 0)
    {
        const auto renderRegisterBytes = std::uint64_t{emitter.capacity} * renderRegisterCount * 16;
        if (renderRegisterBytes > 512ull * 1024 * 1024)
        {
            return fail(error, "GPU Render Graph register budget exceeded", Result::InsufficientWork);
        }
        resourceOwner.renderStorage = device.storage_buffer_create(static_cast<std::uint32_t>(emitter.renderPacket.size()),
            emitter.renderPacket);
        resourceOwner.renderRegisters = device.storage_buffer_create(static_cast<std::uint32_t>(renderRegisterBytes));
        resourceOwner.renderParameters = device.uniform_buffer_create(renderParameterBytes);
        if (!resourceOwner.renderStorage.is_valid() || !resourceOwner.renderRegisters.is_valid() ||
            !resourceOwner.renderParameters.is_valid())
        {
            return fail(error, "Could not allocate GPU Render Graph storage", Result::InsufficientWork);
        }
    }
    resourceOwner.renderOutputs = device.storage_buffer_create(static_cast<std::uint32_t>(renderBytes));
    if (!resourceOwner.renderOutputs.is_valid())
    {
        return fail(error, "Could not allocate GPU Render Graph outputs", Result::InsufficientWork);
    }
    if (renderRegisterCount != 0)
    {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, resourceOwner.particles));
        bindings.append(storageUniform(1, resourceOwner.renderStorage));
        bindings.append(storageUniform(2, resourceOwner.renderRegisters));
        bindings.append(storageUniform(3, resourceOwner.renderOutputs));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(4);
        parameters->add_id(resourceOwner.renderParameters);
        bindings.append(parameters);
        resourceOwner.renderUniforms = device.uniform_set_create(bindings, renderShader, 0);
        if (!resourceOwner.renderUniforms.is_valid())
        {
            return fail(error, "Could not bind the GPU Render Graph", Result::NotReady);
        }
    }
    resourceOwner.selectedPresentation = captureExecution && emitter.privateSelectionFixture;
    const auto usage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        (copySource ? RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT : 0) |
        (resourceOwner.selectedPresentation ? RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT : 0);
    if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage))
    {
        return fail(error, "GPU particle presentation requires RGBA32Float storage and sampling", Result::UnsupportedBinary);
    }
    auto format = Ref<RDTextureFormat>{};
    emitter.presentationColumns = liberafx::gpu::gpuPresentationColumns(emitter.capacity, emitter.customFloatStride,
        device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));
    emitter.presentationStride = liberafx::gpu::gpuPresentationStride(emitter.customFloatStride);
    if (!emitter.presentationColumns) return fail(error, "GPU particle data exceeds this device's texture limits", Result::InsufficientWork);
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_width(emitter.presentationStride * emitter.presentationColumns);
    const auto height = (emitter.capacity + emitter.presentationColumns - 1u) / emitter.presentationColumns +
        (resourceOwner.selectedPresentation ? 1u : 0u);
    if (resourceOwner.selectedPresentation &&
        height > std::uint64_t(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
    {
        return fail(error, "Selected particle header exceeds the device texture height", Result::InsufficientWork);
    }
    format->set_height(height);
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_usage_bits(usage);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    resourceOwner.output = device.texture_create(format, view);
    if (!resourceOwner.output.is_valid())
    {
        return fail(error, "Could not allocate GPU particle presentation texture", Result::InsufficientWork);
    }
    if (resourceOwner.selectedPresentation &&
        device.texture_clear(resourceOwner.output, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
    {
        return fail(error, "Could not clear selected presentation and padding", Result::NotReady);
    }
    // Render Graph rows for the billboard material: ceil(stride / 4) texels per particle in the
    // same column layout as the particle state (no selected header row).
    const auto renderTexels = std::max(1u, (emitter.renderStride + 3u) / 4u);
    const auto renderWidth = std::uint64_t{renderTexels} * emitter.presentationColumns;
    if (renderWidth > std::uint64_t(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
    {
        return fail(error, "GPU Render Graph rows exceed this device's texture limits", Result::InsufficientWork);
    }
    auto renderFormat = Ref<RDTextureFormat>{};
    renderFormat.instantiate();
    renderFormat->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    renderFormat->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    renderFormat->set_width(static_cast<std::uint32_t>(renderWidth));
    renderFormat->set_height((emitter.capacity + emitter.presentationColumns - 1u) / emitter.presentationColumns);
    renderFormat->set_depth(1);
    renderFormat->set_array_layers(1);
    renderFormat->set_mipmaps(1);
    renderFormat->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
    auto renderView = Ref<RDTextureView>{};
    renderView.instantiate();
    resourceOwner.renderOutput = device.texture_create(renderFormat, renderView);
    if (!resourceOwner.renderOutput.is_valid() ||
        device.texture_clear(resourceOwner.renderOutput, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
    {
        return fail(error, "Could not allocate the GPU Render Graph presentation texture", Result::InsufficientWork);
    }
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, resourceOwner.particles));
    bindings.append(imageUniform(1, resourceOwner.output));
    bindings.append(storageUniform(2, resourceOwner.customStorage));
    bindings.append(storageUniform(5, resourceOwner.renderOutputs));
    bindings.append(imageUniform(6, resourceOwner.renderOutput));
    resourceOwner.publishUniforms = device.uniform_set_create(bindings, publishShader, 0);
    if (!resourceOwner.publishUniforms.is_valid())
    {
        return fail(error, "Could not bind GPU particle presentation texture", Result::NotReady);
    }
    if (copySource)
    {
        // RenderingDevice tracks transfer/compute dependencies. These calls
        // record work; OK does not mean GPU completion or a topology receipt.
        if (device.buffer_copy(copySource->particles, resourceOwner.particles, 0, 0, bytes) != OK ||
            device.buffer_copy(copySource->customStorage, resourceOwner.customStorage, 0, 0,
                static_cast<std::uint32_t>(customBytes)) != OK ||
            device.buffer_copy(copySource->fieldMappingStorage, resourceOwner.fieldMappingStorage, 0, 0, 4096) != OK)
        {
            return fail(error, "Could not copy inactive particle payload", Result::NotReady);
        }
        resourceOwner.fieldMappingData = copySource->fieldMappingData;
        // The logical presentation is regenerated by the existing publish
        // shader after simulation, not shared with the visible Texture2DRD.
    }
    else if (!publishParticleTexture(device, publishPipeline, emitter))
    {
        return fail(error, "Could not initialize GPU particle presentation", Result::NotReady);
    }
    return Result::Ok;
}

auto resolveGeneratedEmitterTextures(Emitter& emitter, PackageFluid2DRenderer* fluids, String& error) -> Result
{
    if (emitter.generatedTexture)
    {
        emitter.texture = fluids ? fluids->outputTexture(emitter.textureProducer, emitter.containerId,
            emitter.instanceId, emitter.textureOutput != "DyeOutput" && emitter.textureOutput != "ColorOutput",
            emitter.textureOutput == "ColorOutput") : Ref<Texture2D>{};
        if (emitter.texture.is_null()) return fail(error, "Generated billboard producer is unavailable in this scope", Result::NotReady);
    }
    return Result::Ok;
}

auto publishParticles(Emitter& emitter, SpawnableHost& host, String& error, Transform3D* drawTransform = nullptr) -> Result
{
    auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.writeSealed)
    {
        return fail(error, "Unpublished GPU generations cannot update live presentation", Result::NotReady);
    }
    auto matrix = std::array<float, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    if (emitter.hasMatrix) {
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            auto id = emitter.matrixRows[row].data();
            auto result = emitter.instanceId == 0 ? host.rootValue(id, values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, id, values.data(), width);
            if (result != Result::Ok || width != 4) {
                return fail(error, "Could not read GPU draw Matrix from its execution scope", Result::InvalidValueType);
            }
            for (auto column = 0u; column < 4; ++column) {
                auto value = values[column];
                if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
                    return fail(error, "GPU draw Matrix exceeds the render coordinate range", Result::NonFinite);
                }
                if (row < 3) {
                    matrix[row * 4 + column] = static_cast<float>(value);
                } else if (std::abs(value - (column == 3 ? 1.0 : 0.0)) > 1e-5) {
                    return fail(error, "GPU draw Matrix must be affine", Result::InvalidArgument);
                }
            }
        }
    }
    const auto basis = Basis(Vector3(matrix[0], matrix[4], matrix[8]),
        Vector3(matrix[1], matrix[5], matrix[9]), Vector3(matrix[2], matrix[6], matrix[10]));
    auto applied = Transform3D{};
    const auto converted = effectToHost(host.coordinateBasis(), Transform3D(basis, Vector3(matrix[3], matrix[7], matrix[11])), applied);
    if (converted != Result::Ok) return fail(error, "GPU coordinate conversion failed", converted);
    if (drawTransform) *drawTransform = applied;
    // Render Graph draw rows: the authored effect-space Matrix (identity without one).
    for (auto index = 0u; index < 12; ++index) emitter.renderRows[16 + index] = matrix[index];
    emitter.renderRows[28] = 0; emitter.renderRows[29] = 0; emitter.renderRows[30] = 0; emitter.renderRows[31] = 1;
    auto effectBasis = Transform3D{};
    const auto basisConverted = effectToHost(host.coordinateBasis(), Transform3D{}, effectBasis);
    if (basisConverted != Result::Ok) return fail(error, "GPU coordinate conversion failed", basisConverted);
    resourceOwner.material->set_shader_parameter("effect_to_host", effectBasis);
    resourceOwner.material->set_shader_parameter("draw_matrix", applied);
    resourceOwner.material->set_shader_parameter("draw_is_world", emitter.hasMatrix);
    resourceOwner.multiMesh->set_visible_instance_count(
        emitter.hasSpriteAnimation && emitter.spriteAnimation.partCount() == 0 ? 0 : emitter.capacity);
    return Result::Ok;
}

// Record both real interpreter stages against one acquired payload owner.
// CPU clocks still advance under the existing mode; this is not a transaction.
static auto recordParticleSimulation(RenderingDevice& device, std::int64_t list, Emitter& emitter,
    EmitterResources& resourceOwner, PackedByteArray& uniforms, double elapsed, double delta,
    double spawnPerSecond, void (*beforeSimulation)(void*, std::uint32_t) = nullptr,
    void* prepareContext = nullptr, bool recordEmptyStep = false) -> bool
{
    if (resourceOwner.writeSealed)
    {
        return false;
    }
    const auto localTime = std::max(0.0, elapsed - emitter.startTime);
    const auto localDelta = std::min(delta, localTime);
    if (localDelta == 0 && emitter.pendingBurst == 0 && !recordEmptyStep)
    {
        return true;
    }
    const auto amount = emitter.remainder + (emitter.dynamicSpawnRate ? emitter.sampledSpawnRate :
        emitter.spawnRate >= 0 ? emitter.spawnRate : spawnPerSecond) * std::min(localDelta, emitter.emissionSeconds);
    const auto bounded = emitter.dynamicSpawnRate ? amount : std::min(amount, double(emitter.capacity));
    const auto whole = std::floor(bounded);
    auto count = static_cast<std::uint32_t>(std::min(whole, double(emitter.capacity)));
    emitter.remainder = bounded - whole;
    if (emitter.pendingBurst > 0)
    {
        const auto room = emitter.capacity > count ? emitter.capacity - count : 0u;
        count += std::min(room, emitter.pendingBurst);
        emitter.pendingBurst = 0;
    }
    // gpu-particle push constants (std430, 128 bytes): Capacity, SpawnStart, SpawnCount, DeltaTime,
    // Time, EmitterSeed, FrameIndex, WorldFieldWordCount, TracePass, TraceCount, EmitterPosition at
    // 48, EmitterRows at 64. The spawn range wraps around the ring in one dispatch.
    auto* parameters = uniforms.ptrw();
    std::fill_n(parameters, pushConstantBytes, std::uint8_t{0});
    putWord(parameters, emitter.capacity);
    putWord(parameters + 4, emitter.cursor);
    putWord(parameters + 8, count);
    putFloat(parameters + 12, static_cast<float>(localDelta));
    putFloat(parameters + 16, static_cast<float>(localTime));
    putWord(parameters + 20, emitter.seed);
    putWord(parameters + 24, emitter.frame++);
    putWord(parameters + 28, resourceOwner.worldFieldWords);
    // Simulation is emitter-local (EmitterPosition stays zero); the authored Matrix applies only to presentation.
    emitter.cursor = (emitter.cursor + count) % emitter.capacity;
    if (beforeSimulation)
    {
        beforeSimulation(prepareContext, count);
    }
    for (auto i = 0u; i < 16; ++i)
    {
        putFloat(parameters + 64 + i * 4, emitter.emitterTransform[i]);
    }
    const auto traced = resourceOwner.executionTrace.is_valid();
    if (traced)
    {
        putWord(parameters + 36, emitter.capacity + 1u);
    }
    const auto beginPass = [&]()
    {
        if (traced)
        {
            putWord(parameters + 32, ++resourceOwner.executionPasses);
        }
        device.compute_list_set_push_constant(list, uniforms, pushConstantBytes);
    };
    const auto groups = (emitter.capacity + 63) / 64;
    if (count != 0)
    {
        device.compute_list_bind_uniform_set(list, resourceOwner.kernelResources[0].uniforms, 0);
        beginPass();
        device.compute_list_dispatch(list, groups, 1, 1);
        device.compute_list_add_barrier(list);
    }
    device.compute_list_bind_uniform_set(list, resourceOwner.kernelResources[1].uniforms, 0);
    beginPass();
    device.compute_list_dispatch(list, groups, 1, 1);
    device.compute_list_add_barrier(list);
    return true;
}

// Evaluates the sprite's Render Graph for every live particle into the output rows, in its own
// compute list (the parameters are a uniform buffer updated just before). No-op without a graph.
static auto recordRenderGraph(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool
{
    const auto& resourceOwner = emitter.particleResources();
    if (!resourceOwner.renderUniforms.is_valid())
    {
        return true;
    }
    auto parameters = PackedByteArray{};
    if (parameters.resize(renderParameterBytes) != OK)
    {
        return false;
    }
    parameters.fill(0);
    auto* data = parameters.ptrw();
    putWord(data, emitter.capacity);
    putWord(data + 4, emitter.renderStride);
    putFloat(data + 8, emitter.renderTime);
    putFloat(data + 12, emitter.sizeScale);
    for (auto index = 0u; index < emitter.renderRows.size(); ++index)
    {
        putFloat(data + 16 + index * 4, emitter.renderRows[index]);
    }
    if (device.buffer_update(resourceOwner.renderParameters, 0, renderParameterBytes, parameters) != OK)
    {
        return false;
    }
    const auto list = device.compute_list_begin();
    if (list < 0)
    {
        return false;
    }
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.renderUniforms, 0);
    device.compute_list_dispatch(list, (emitter.capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    return true;
}

} // namespace gpu_runtime_detail

using namespace godot;
using namespace gpu_detail;
using namespace gpu_runtime_detail;

struct PackageGpuRenderer::Impl : std::enable_shared_from_this<PackageGpuRenderer::Impl> {
    Ref<detail::GpuRenderTaskQueue> queue;
    godot::RenderingDevice* device = nullptr;
    godot::RID shader;
    godot::RID pipeline;
    godot::RID traceShader;
    godot::RID tracePipeline;
    godot::RID receiptShader, receiptPipeline;
    godot::RID publishShader;
    godot::RID publishPipeline;
    godot::RID selectedPublishShader, selectedPublishPipeline;
    godot::RID renderShader, renderPipeline;
    std::array<godot::RID, 3> standIns{}; // Zeroed VolumeFields, WorldFieldData and Trace buffers.
    godot::RID fieldSampler;
    godot::RID emptyField;
    godot::PackedByteArray parameters;
    godot::PackedByteArray receiptPush;
    std::uint64_t strictRetirementsCompleted = 0;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    std::atomic<std::uint64_t> spatialConsumersCreated{0}, spatialConsumersCompleted{0}, spatialRetirementsUnproved{0};
#endif
    std::vector<Emitter> emitters;
    std::vector<EmitterTemplate> templates;
    std::vector<GeneratedGpuDrawTexture> drawBindings;
    std::unique_ptr<PackageFluid2DRenderer> fluids;
    std::vector<RID> flowTextures; // Impl-owned immutable flow map textures.
    std::uint32_t activeCapacity = 0;
    std::uint64_t rootId = 0;
    bool stopping = false;

    struct RecordedConsumerLease final {
        std::shared_ptr<const Emitter> owner;
        gpu::GenerationTicket ticket;

        auto isCurrent() const -> bool
        {
            return owner && ticket.isCurrent() && owner->sourceTicket.origin == owner->scopeEpoch &&
                owner->sourceTicket.isCurrent();
        }
    };

    // Main-thread acquisition and final release only. The render task borrows
    // this const lease while runOnRenderThread drains CPU command recording.
    // No asynchronous draw/slot-reuse completion is inferred from its expiry.
    auto acquireRecordedConsumer(const std::shared_ptr<Emitter>& generation) const -> RecordedConsumerLease
    {
        if (!Thread::is_main_thread() || stopping || !generation || !generation->writeSealed ||
            !generation->epoch || generation->sourceTicket.origin != generation->scopeEpoch ||
            !generation->sourceTicket.isCurrent())
        {
            return {};
        }
        const auto ticket = gpu::captureGeneration(generation->epoch);
        return ticket.isCurrent() ? RecordedConsumerLease{generation, ticket} : RecordedConsumerLease{};
    }

    Impl()
    {
        queue.instantiate();
    }

    auto runOnRenderThread(std::function<Result()> task, String& error) -> Result
    {
        auto result = Result::NotReady;
        if (!queue->enqueue([&result, &task]() { result = task(); }))
        {
            return fail(error, "Godot RenderingServer is unavailable", Result::NotReady);
        }
        if (auto* server = RenderingServer::get_singleton())
        {
            server->force_sync();
        }
        return result;
    }

    auto makeEmitter(EmitterConfig config) -> Emitter
    {
        auto emitter = Emitter(std::move(config));
        emitter.cleanup = [this](EmitterResources& resources)
        {
            releaseResources(resources);
        };
        return emitter;
    }

#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "LibraFxGodotGpuSelected.inc"

    // Render-thread only, lazy: normal playback never compiles this variant.
    auto ensureTracePipeline(String& error) -> Result
    {
        if (tracePipeline.is_valid())
        {
            return Result::Ok;
        }
        if (!traceShader.is_valid())
        {
            auto source = Ref<RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
                String(computeSource) /* the same interpreter: a nonzero TraceCount switches the trace on */);
            const auto spirv = device->shader_compile_spirv_from_source(source);
            if (spirv.is_null())
            {
                return fail(error, "Could not compile LGPK execution evidence", Result::NotReady);
            }
            const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!message.is_empty())
            {
                return fail(error, "LGPK execution evidence: " + message, Result::NotReady);
            }
            traceShader = device->shader_create_from_spirv(spirv, "LibraFX LGPK execution evidence");
            if (!traceShader.is_valid())
            {
                return fail(error, "Could not create LGPK execution-evidence shader", Result::NotReady);
            }
        }
        tracePipeline = device->compute_pipeline_create(traceShader);
        return tracePipeline.is_valid() ? Result::Ok :
            fail(error, "Could not create LGPK execution-evidence pipeline", Result::NotReady);
    }

    auto bindSelectedPresentation(Emitter& candidate, String& error) -> Result
    {
        if (!candidate.selectedPresentation)
        {
            return Result::Ok;
        }
        if (!selectedPublishPipeline.is_valid())
        {
            if (!selectedPublishShader.is_valid())
            {
                auto source = Ref<RDShaderSource>{};
                source.instantiate();
                source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE,
                    String(publishSource).replace("#version 450", "#version 450\n#define LIBRA_GPU_SELECTED_IMAGE 1"));
                const auto spirv = device->shader_compile_spirv_from_source(source);
                if (spirv.is_null())
                {
                    return fail(error, "Could not compile selected image publication", Result::NotReady);
                }
                const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
                if (!message.is_empty())
                {
                    return fail(error, "Selected image publication: " + message, Result::NotReady);
                }
                selectedPublishShader = device->shader_create_from_spirv(spirv, "LibraFX selected image publication");
            }
            if (!selectedPublishShader.is_valid())
            {
                return fail(error, "Could not create selected image publication shader", Result::NotReady);
            }
            selectedPublishPipeline = device->compute_pipeline_create(selectedPublishShader);
            if (!selectedPublishPipeline.is_valid())
            {
                return fail(error, "Could not create selected image publication pipeline", Result::NotReady);
            }
        }
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, candidate.particles));
        auto image = Ref<RDUniform>{};
        image.instantiate();
        image->set_uniform_type(RenderingDevice::UNIFORM_TYPE_IMAGE);
        image->set_binding(1);
        image->add_id(candidate.output);
        bindings.append(image);
        bindings.append(storageUniform(2, candidate.customStorage));
        bindings.append(storageUniform(3, candidate.particleReceipt));
        bindings.append(storageUniform(4, candidate.frameSelector));
        bindings.append(storageUniform(5, candidate.renderOutputs));
        bindings.append(imageUniform(6, candidate.renderOutput));
        const auto uniforms = device->uniform_set_create(bindings, selectedPublishShader, 0);
        if (!uniforms.is_valid())
        {
            return fail(error, "Could not bind selected receipt/image cohort", Result::NotReady);
        }
        device->free_rid(candidate.publishUniforms);
        candidate.publishUniforms = uniforms;
        return Result::Ok;
    }

    // Render-thread only. The sidecar and receipt are real candidate resources.
    auto setupRecordedReceipt(const Emitter& source, Emitter& candidate, String& error) -> Result
    {
        if (!receiptPipeline.is_valid())
        {
            if (!receiptShader.is_valid())
            {
                auto text = Ref<RDShaderSource>{};
                text.instantiate();
                text->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, recordedReceiptSource);
                const auto spirv = device->shader_compile_spirv_from_source(text);
                if (spirv.is_null())
                {
                    return fail(error, "Could not compile actual particle receipt", Result::NotReady);
                }
                const auto message = spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
                if (!message.is_empty())
                {
                    return fail(error, "Actual particle receipt: " + message, Result::NotReady);
                }
                receiptShader = device->shader_create_from_spirv(spirv, "LibraFX actual particle receipt");
            }
            if (!receiptShader.is_valid())
            {
                return fail(error, "Could not create actual receipt shader", Result::NotReady);
            }
            receiptPipeline = device->compute_pipeline_create(receiptShader);
            if (!receiptPipeline.is_valid())
            {
                return fail(error, "Could not create actual receipt pipeline", Result::NotReady);
            }
        }
        auto zero = PackedByteArray{};
        if (zero.resize(36) != OK)
        {
            return fail(error, "Could not stage particle receipt", Result::InsufficientWork);
        }
        zero.fill(0);
        candidate.identityIds = device->storage_buffer_create(candidate.capacity * 8u);
        candidate.expectedBirths = device->storage_buffer_create(candidate.capacity * 4u);
        candidate.particleReceipt = device->storage_buffer_create(36, zero);
        auto selectorZero = PackedByteArray{};
        if (selectorZero.resize(4) != OK)
        {
            return fail(error, "Could not stage frame selector", Result::InsufficientWork);
        }
        selectorZero.fill(0);
        candidate.frameSelector = device->storage_buffer_create(4, selectorZero);
        auto sourceIds = source.identityIds;
        auto sourceState = source.particleReceipt;
        if (!sourceState.is_valid())
        {
            candidate.emptyIdentity = device->storage_buffer_create(8);
            candidate.emptyReceipt = device->storage_buffer_create(36, zero);
            sourceIds = candidate.emptyIdentity;
            sourceState = candidate.emptyReceipt;
        }
        if (!candidate.identityIds.is_valid() || !candidate.expectedBirths.is_valid() ||
            !candidate.particleReceipt.is_valid() || !candidate.frameSelector.is_valid() ||
            !sourceIds.is_valid() || !sourceState.is_valid())
        {
            return fail(error, "Could not allocate identity-bound receipt", Result::NotReady);
        }
        auto bindings = TypedArray<RDUniform>{};
        const auto resources = std::array<RID, 9>{source.particles, candidate.particles,
            sourceIds, sourceState, candidate.executionTrace, candidate.identityIds,
            candidate.expectedBirths, candidate.particleReceipt, candidate.frameSelector};
        for (auto index = std::size_t{}; index < resources.size(); ++index)
        {
            bindings.append(storageUniform(static_cast<std::int32_t>(index), resources[index]));
        }
        candidate.receiptUniforms = device->uniform_set_create(bindings, receiptShader, 0);
        return candidate.receiptUniforms.is_valid() ? Result::Ok :
            fail(error, "Could not bind actual particle receipt", Result::NotReady);
    }


    void recordReceipt(std::int64_t list, const Emitter& candidate, std::uint32_t start,
        std::uint32_t count, std::uint32_t phase)
    {
        // Unique fixed-size storage was allocated before compute_list_begin.
        // Do not copy it here: ptrw() on a copy could allocate through COW.
        auto& values = receiptPush;
        auto* data = values.ptrw();
        // The generated push constants (std430): seven words, Scope at 32, Nonce, SourceNonce.
        const auto words = std::array<std::uint32_t, 14>{candidate.capacity, start, count,
            phase == 0 ? 1u : candidate.executionPasses,
            candidate.emptyReceipt.is_valid() ? 1u : 0u, candidate.recordedSourceSelector, phase, 0u,
            std::uint32_t(candidate.recordedScope), std::uint32_t(candidate.recordedScope >> 32),
            std::uint32_t(candidate.recordedNonce), std::uint32_t(candidate.recordedNonce >> 32),
            std::uint32_t(candidate.recordedParentNonce), std::uint32_t(candidate.recordedParentNonce >> 32)};
        for (auto index = std::size_t{}; index < words.size(); ++index)
        {
            putWord(data + index * 4, words[index]);
        }
        device->compute_list_bind_compute_pipeline(list, receiptPipeline);
        device->compute_list_bind_uniform_set(list, candidate.receiptUniforms, 0);
        device->compute_list_set_push_constant(list, values, 56);
        device->compute_list_dispatch(list, 1, 1, 1);
    }

    auto verifyActualRecordedReceipts(const Emitter& original, bool& scopeContract, String& error) -> bool
    {
        scopeContract = false;
        auto config = static_cast<const EmitterConfig&>(original);
        config.dynamicSpawnRate = false;
        config.spawnRate = 0;
        auto empty = makeEmitter(std::move(config));
        empty.privateValidation = true; // Fixture also records real GPU copies.
        empty.flowMaps = original.flowMaps;
        const auto setup = runOnRenderThread([&]() -> Result
        {
            const auto result = setupEmitter(*device, shader, publishShader, publishPipeline,
                fieldSampler, emptyField, renderShader, standIns, empty, error, &original.particleResources());
            if (result != Result::Ok)
            {
                return result;
            }
            return device->buffer_clear(empty.particles, 0, empty.capacity * particleStride) == OK ?
                Result::Ok : Result::NotReady;
        }, error);
        if (setup != Result::Ok)
        {
            return false;
        }
        auto inputs = static_cast<const EmitterFrame&>(empty);
        inputs.pendingBurst = 1;
        auto first = std::shared_ptr<Emitter>{}, second = std::shared_ptr<Emitter>{};
        if (recordInactiveFrame(empty, inputs, first, 1.0, 1.0 / 128.0, 0, error) != Result::Ok ||
            recordInactiveFrame(*first, static_cast<const EmitterFrame&>(*first), second,
                1.125, 1.0 / 128.0, 0, error) != Result::Ok)
        {
            return false;
        }
        const auto receiptsValid = runOnRenderThread([&]() -> Result
        {
            const auto a = device->buffer_get_data(first->particleReceipt);
            const auto b = device->buffer_get_data(second->particleReceipt);
            const auto ids = device->buffer_get_data(first->identityIds);
            const auto nextIds = device->buffer_get_data(second->identityIds);
            if (a.size() != 36 || b.size() != 36 || ids.size() != empty.capacity * 8u || ids != nextIds)
            {
                return Result::NotReady;
            }
            const auto valid = word(a.ptr()) == 1 && word(b.ptr()) == 1 &&
                word(a.ptr() + 12) == 1 && word(a.ptr() + 16) == 0 && word(a.ptr() + 20) == 1 &&
                word(a.ptr() + 24) == 2 && word(b.ptr() + 24) == 5 && word(b.ptr() + 12) == 1 &&
                word(b.ptr() + 20) == 0 && word(ids.ptr()) == 1 && word(ids.ptr() + 4) == 0 &&
                word(a.ptr() + 4) == word(b.ptr() + 4) && word(a.ptr() + 8) == word(b.ptr() + 8) &&
                (word(a.ptr() + 28) != word(b.ptr() + 28) || word(a.ptr() + 32) != word(b.ptr() + 32));
            return valid ? Result::Ok : Result::NotReady;
        }, error) == Result::Ok;
        if (!receiptsValid)
        {
            return false;
        }
        const auto parentTicket = gpu::captureGeneration(first->epoch);
        const auto descendantTicket = second->sourceTicket;
        auto parentLease = acquireRecordedConsumer(first);
        const auto beforeRetirement = strictRetirementsCompleted;
        first->retirePhysical(); // Deny admission now, retain leased bytes.
        first.reset(); // The CPU lease still owns the allocation.
        auto lease = acquireRecordedConsumer(second);
        if (parentTicket.isCurrent() || parentLease.isCurrent() ||
            strictRetirementsCompleted != beforeRetirement || !descendantTicket.isCurrent() || !lease.isCurrent())
        {
            return false;
        }
        parentLease.owner.reset(); // Final CPU lease -> validation GPU wait -> free.
        if (strictRetirementsCompleted != beforeRetirement + 1)
        {
            return false;
        }
        const auto savedSource = second->sourceTicket;
        const auto foreignScope = std::make_shared<gpu::GenerationEpoch>();
        second->sourceTicket = gpu::captureGeneration(foreignScope);
        auto foreignCandidate = std::shared_ptr<Emitter>{};
        const auto foreignRejected = !acquireRecordedConsumer(second).isCurrent() &&
            recordInactiveFrame(*second, static_cast<const EmitterFrame&>(*second), foreignCandidate,
                1.25, 1.0 / 128.0, 0, error) == Result::InvalidArgument && !foreignCandidate;
        second->sourceTicket = savedSource;
        if (!foreignRejected || !lease.isCurrent())
        {
            return false;
        }
        auto third = std::shared_ptr<Emitter>{};
        if (recordInactiveFrame(*second, static_cast<const EmitterFrame&>(*second), third,
                1.25, 1.0 / 128.0, 0, error) != Result::Ok)
        {
            return false;
        }
        const auto thirdReady = runOnRenderThread([&]() -> Result
        {
            const auto receipt = device->buffer_get_data(third->particleReceipt);
            return receipt.size() == 36 && word(receipt.ptr()) == 1 ? Result::Ok : Result::NotReady;
        }, error) == Result::Ok;
        empty.scopeEpoch->invalidate(); // Same revocation as ordinary advance.
        if (!thirdReady || descendantTicket.isCurrent() || lease.isCurrent() ||
            acquireRecordedConsumer(third).isCurrent())
        {
            return false;
        }
        auto rejected = std::shared_ptr<Emitter>{};
        if (recordInactiveFrame(*third, static_cast<const EmitterFrame&>(*third), rejected,
                1.375, 1.0 / 128.0, 0, error) != Result::InvalidArgument || rejected)
        {
            return false;
        }
        error = String{};
        auto afterAdvance = std::shared_ptr<Emitter>{};
        if (recordInactiveFrame(empty, inputs, afterAdvance, 1.5, 1.0 / 128.0, 0, error) != Result::Ok)
        {
            return false;
        }
        const auto readyAfterAdvance = runOnRenderThread([&]() -> Result
        {
            const auto receipt = device->buffer_get_data(afterAdvance->particleReceipt);
            return receipt.size() == 36 && word(receipt.ptr()) == 1 ? Result::Ok : Result::NotReady;
        }, error) == Result::Ok;
        auto stopLease = acquireRecordedConsumer(afterAdvance);
        if (!readyAfterAdvance || !stopLease.isCurrent())
        {
            return false;
        }
        const auto stopTicket = gpu::captureGeneration(empty.scopeEpoch);
        const auto rootPhysical = gpu::captureGeneration(empty.epoch);
        empty.releaseOwned(); // Physical retirement, not logical Stop.
        if (rootPhysical.isCurrent() || !stopTicket.isCurrent() || !stopLease.isCurrent())
        {
            return false;
        }
        empty.scopeEpoch->close(); // Controller stop/removal cancels separately.
        scopeContract = !stopTicket.isCurrent() && !stopLease.isCurrent() && empty.scopeEpoch->value() == 0;
        return scopeContract;
    }

    // Main-thread entry; commands go through the existing global render queue.
    // Inputs are already-sampled adapter settings and a pending CPU snapshot.
    // No host sampling, visual attachment, active clock update or publication.
    auto recordInactiveFrame(const Emitter& source, const EmitterFrame& frameInputs, std::shared_ptr<Emitter>& pending,
        double elapsed, double delta, double spawnPerSecond, String& error, bool rejectSealForVerification = false,
        std::shared_ptr<const void> preparedHost = {}) -> Result
    {
        error = String{};
        if (!Thread::is_main_thread() || stopping || pending || !device || !source.epoch || !source.scopeEpoch ||
            !gpu::captureGeneration(source.epoch).isCurrent() ||
            !gpu::captureGeneration(source.scopeEpoch).isCurrent() ||
            (source.sourceTicket.origin && source.sourceTicket.origin != source.scopeEpoch) ||
            (source.writeSealed && !source.particleReceipt.is_valid()) ||
            (source.sourceTicket.origin && !source.sourceTicket.isCurrent()) ||
            source.capacity == 0 || source.capacity > 4096 || source.presentationColumns == 0 ||
            frameInputs.cursor >= source.capacity || frameInputs.pendingBurst > source.capacity ||
            frameInputs.frame == std::numeric_limits<std::uint32_t>::max() ||
            (!frameInputs.emissionOpen && frameInputs.pendingBurst != 0) ||
            !std::isfinite(frameInputs.remainder) || frameInputs.remainder < 0 || frameInputs.remainder >= 1 ||
            !std::isfinite(frameInputs.lastBurstCounter) || !std::isfinite(frameInputs.sampledSpawnRate) ||
            frameInputs.sampledSpawnRate < 0 || !std::isfinite(frameInputs.emissionSeconds) || frameInputs.emissionSeconds < 0 ||
            !std::all_of(frameInputs.emitterTransform.begin(), frameInputs.emitterTransform.end(),
                [](auto value) { return std::isfinite(value); }) ||
            !source.particles.is_valid() || !source.output.is_valid() ||
            !source.customStorage.is_valid() || !source.fieldMappingStorage.is_valid() ||
            !std::isfinite(elapsed) || elapsed < 0 || elapsed > std::numeric_limits<float>::max() ||
            !std::isfinite(delta) || delta < 0 || delta > std::numeric_limits<float>::max() ||
            !std::isfinite(spawnPerSecond) || spawnPerSecond < 0)
        {
            return fail(error, "Inactive recording requires initialized storage and valid frame inputs", Result::InvalidArgument);
        }
        if (source.privateSelectionFixture && source.generatedTexture)
        {
            return fail(error, "Selected image staging cannot freeze borrowed generated-producer generations", Result::NotReady);
        }
        const auto sourcePhysical = gpu::captureGeneration(source.epoch);
        const auto presentationRows = (source.capacity + source.presentationColumns - 1u) / source.presentationColumns;
        const auto bytes = std::uint64_t{source.capacity} * particleStride +
            std::max(std::uint64_t{4}, std::uint64_t{source.capacity} * source.customFloatStride * 4) + 4096 +
            std::uint64_t{source.presentationColumns} * source.presentationStride * presentationRows * 16 +
            source.kernelResources[0].packetBytes + source.kernelResources[1].packetBytes +
            (std::uint64_t{source.capacity} + 1) * 8 + std::uint64_t{source.capacity} * 12 + 84 +
            std::uint64_t{source.capacity} * (source.registerCount * 16 + std::max(1u, source.renderStride) * 8) +
            (source.privateSelectionFixture ? std::uint64_t{source.presentationColumns} * source.presentationStride * 16 : 0);
        const auto pairBytes = 2*bytes;
        if (pairBytes > 128ull * 1024 * 1024)
        {
            return fail(error, "Active/inactive particle buffers and output exceed the per-pair budget", Result::InsufficientWork);
        }
        // A pending generation can outlive the controller and its vector. Its
        // final MAIN-THREAD lease deletes the emitter while Impl (the cleanup
        // callback target, shared FlowMaps and pipelines) is still alive.
        auto candidate = std::shared_ptr<Emitter>(
            new Emitter(makeEmitter(static_cast<const EmitterConfig&>(source))),
            [context = shared_from_this()](Emitter* emitter) mutable
            {
                delete emitter;
                // Weak diagnostic handles may retain the control block. They
                // must not retain the device context after its last CPU lease.
                context.reset();
            });
        candidate->scopeEpoch = source.scopeEpoch;
        candidate->privateValidation = true;
        candidate->privateSelectionFixture = source.privateSelectionFixture;
        candidate->verificationHost = std::move(preparedHost);
        candidate->sourceTicket = source.sourceTicket.origin ? source.sourceTicket : gpu::captureGeneration(source.scopeEpoch);
        candidate->recordedNonce = gpu::allocateRecordedNonce();
        candidate->recordedScope = source.particleReceipt.is_valid() ? source.recordedScope : candidate->recordedNonce;
        candidate->recordedParentNonce = source.recordedNonce;
        candidate->recordedSourceSelector = source.particleReceipt.is_valid() ?
            (((source.recordedSourceSelector >> 1u) + 1u) << 1u) | ((source.recordedSourceSelector & 1u) ^ 1u) : 2u;
        if (candidate->recordedNonce == 0 || (candidate->recordedSourceSelector >> 1u) == 0x7fffffffu)
        {
            return fail(error, "Private GPU receipt identity exhausted", Result::NotReady);
        }
        static_cast<EmitterFrame&>(*candidate) = frameInputs;
        const auto result = runOnRenderThread([&]() -> Result
        {
            // Freeze actual uploaded FlowMap texels, not a borrowed RID or an
            // asset reference which merely claims it has stayed unchanged.
            auto flowBytes = std::uint64_t{};
            for (const auto& texture : source.flowMaps)
            {
                if (!texture.is_valid()) continue;
                const auto format = device->texture_get_format(texture);
                flowBytes += format.is_valid() ? std::uint64_t{format->get_width()} * format->get_height() * 16 : 0;
            }
            if (flowBytes > maxFlowBytes || pairBytes + 2 * flowBytes > 128ull * 1024 * 1024)
            {
                return fail(error, "Frozen FlowMap input exceeds the candidate budget", Result::InsufficientWork);
            }
            const auto frozen = freezeFlowMaps(*device, source.flowMaps, candidate->frozenFlowMaps, error);
            if (frozen != Result::Ok)
            {
                return frozen;
            }
            candidate->flowMaps = candidate->frozenFlowMaps;
            const auto traced = ensureTracePipeline(error);
            if (traced != Result::Ok)
            {
                return traced;
            }
            const auto allocated = setupEmitter(*device, traceShader, publishShader, publishPipeline,
                fieldSampler, emptyField, renderShader, standIns, *candidate, error, &source.particleResources(), true);
            if (allocated != Result::Ok)
            {
                return allocated;
            }
            const auto receiptSetup = setupRecordedReceipt(source, *candidate, error);
            if (receiptSetup != Result::Ok)
            {
                return receiptSetup;
            }
            const auto imageSetup = bindSelectedPresentation(*candidate, error);
            if (imageSetup != Result::Ok)
            {
                return imageSetup;
            }
            if (receiptPush.resize(56) != OK)
            {
                return fail(error, "Could not allocate receipt push constants", Result::InsufficientWork);
            }
            if (device->buffer_update(candidate->fieldMappingStorage, 0, 4096, candidate->fieldMappingData) != OK)
            {
                return fail(error, "Could not upload inactive field mappings", Result::NotReady);
            }
            auto uniforms = PackedByteArray{};
            if (uniforms.resize(128) != OK)
            {
                return fail(error, "Could not allocate inactive particle uniforms", Result::InsufficientWork);
            }
            uniforms.fill(0);
            const auto list = device->compute_list_begin();
            if (list < 0)
            {
                return fail(error, "Could not begin inactive particle compute", Result::NotReady);
            }
            device->compute_list_bind_compute_pipeline(list, tracePipeline);
            const auto start = candidate->cursor;
            struct PrepareContext {
                Impl* owner;
                Emitter* candidate;
                std::int64_t list;
                std::uint32_t start, count;
            };
            auto prepare = PrepareContext{this, candidate.get(), list, start, 0};
            const auto recorded = recordParticleSimulation(*device, list, *candidate, candidate->particleResources(),
                uniforms, elapsed, delta, spawnPerSecond, [](void* opaque, std::uint32_t count)
                {
                    auto& context = *static_cast<PrepareContext*>(opaque);
                    context.count = count;
                    context.owner->recordReceipt(context.list, *context.candidate, context.start, count, 0);
                    context.owner->device->compute_list_add_barrier(context.list);
                    context.owner->device->compute_list_bind_compute_pipeline(context.list, context.owner->tracePipeline);
                }, &prepare, true); // Private zero-time control frames still run the real kernels.
            // Test-only GPU failure: seal recomputes a deliberately wrong
            // admission range after the REAL kernels. Not a forged CPU receipt.
            const auto sealedCount = rejectSealForVerification ?
                (prepare.count == candidate->capacity ? prepare.count - 1u : prepare.count + 1u) : prepare.count;
            recordReceipt(list, *candidate, start, sealedCount, 1);
            device->compute_list_add_barrier(list);
            recordReceipt(list, *candidate, start, prepare.count, 2);
            device->compute_list_add_barrier(list);
            candidate->recordedStart = start;
            candidate->recordedCount = prepare.count;
            device->compute_list_end();
            if (!recorded)
            {
                return fail(error, "Inactive GPU producer was sealed before recording", Result::NotReady);
            }
            if (!recordRenderGraph(*device, renderPipeline, *candidate))
            {
                return fail(error, "Could not record the inactive Render Graph", Result::NotReady);
            }
            if (!publishParticleTexture(*device,
                candidate->selectedPresentation ? selectedPublishPipeline : publishPipeline, *candidate))
            {
                return fail(error, "Could not record inactive presentation", Result::NotReady);
            }
            return Result::Ok;
        }, error);
        if (result == Result::Ok)
        {
            if (!sourcePhysical.isCurrent() || !candidate->sourceTicket.isCurrent())
            {
                return fail(error, "Inactive particle transaction was revoked while recording", Result::NotReady);
            }
            candidate->writeSealed = true; // CPU producer seal, not GPU completion.
            pending = std::move(candidate);
        }
        // Failed/aborted candidates use the existing render-thread RID cleanup.
        // This is NOT a fence-authorized reusable generation slot.
        return result;
    }
#endif

    void releaseResources(EmitterResources& emitter)
    {
        if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(emitter.visualId))) {
            node->hide();
            node->queue_free();
        }
        emitter.visualId = 0;
        if (emitter.outputTexture.is_valid())
        {
            emitter.outputTexture->set_texture_rd_rid(RID{});
        }
        if (!device)
        {
            return;
        }
        auto error = String{};
        const auto result = runOnRenderThread([&]() {
            if (!emitter.privateValidation && emitter.particleReceipt.is_valid())
            {
                // Production generation retirement is not supported.
                return Result::NotReady;
            }
            const auto frozenWitness = std::find_if(emitter.frozenFlowMaps.begin(), emitter.frozenFlowMaps.end(),
                [](const RID& texture) { return texture.is_valid(); });
            if (emitter.privateValidation && (emitter.particles.is_valid() || frozenWitness != emitter.frozenFlowMaps.end()))
            {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
                // Godot 4.7 buffer_get_data calls _flush_and_stall_for_all_frames,
                // including real driver fence waits. NOT force_sync or an
                // independent asynchronous sentinel. No new CPU consumers may
                // exist here: the final main-thread owner/lease is closing.
                // A frozen FlowMap can precede particle allocation; it is also
                // a real witness for uploads during partial setup failure.
                const auto completed = emitter.particles.is_valid() ? device->buffer_get_data(emitter.particles, 0, 4)
                    : device->texture_get_data(*frozenWitness, 0);
                if (completed.size() < 4)
                {
                    // Fail closed: leave native RIDs allocated, no reuse.
                    return Result::NotReady;
                }
                ++strictRetirementsCompleted;
#else
                // A production generation must supply asynchronous completion;
                // never promote the validation-only blocking drain to playback.
                return Result::NotReady;
#endif
            }
            if (emitter.receiptUniforms.is_valid() && device->uniform_set_is_valid(emitter.receiptUniforms))
            {
                device->free_rid(emitter.receiptUniforms);
            }
            emitter.receiptUniforms = RID{};
            for (auto* resource : {&emitter.identityIds, &emitter.expectedBirths, &emitter.particleReceipt,
                &emitter.emptyIdentity, &emitter.emptyReceipt, &emitter.frameSelector})
            {
                if (resource->is_valid())
                {
                    device->free_rid(*resource);
                    *resource = RID{};
                }
            }
            // Godot frees a uniform set with any resource it references: free only live sets.
            for (auto& kernel : emitter.kernelResources) {
                if (kernel.uniforms.is_valid() && device->uniform_set_is_valid(kernel.uniforms)) {
                    device->free_rid(kernel.uniforms);
                }
                kernel.uniforms = RID{};
                if (kernel.storage.is_valid()) {
                    device->free_rid(kernel.storage);
                    kernel.storage = RID{};
                }
                kernel.packetBytes = 0;
            }
            if (emitter.publishUniforms.is_valid() && device->uniform_set_is_valid(emitter.publishUniforms))
            {
                device->free_rid(emitter.publishUniforms);
                }
            emitter.publishUniforms = RID{};
            if (emitter.renderUniforms.is_valid() && device->uniform_set_is_valid(emitter.renderUniforms))
            {
                device->free_rid(emitter.renderUniforms);
            }
            emitter.renderUniforms = RID{};
            if (emitter.renderOutputTexture.is_valid())
            {
                emitter.renderOutputTexture->set_texture_rd_rid(RID{});
            }
            for (auto* resource : {&emitter.renderStorage, &emitter.renderRegisters,
                &emitter.renderOutputs, &emitter.renderParameters, &emitter.renderOutput, &emitter.registers})
            {
                if (resource->is_valid())
                {
                    device->free_rid(*resource);
                    *resource = RID{};
                }
            }
            if (emitter.particles.is_valid())
            {
                device->free_rid(emitter.particles);
                emitter.particles = RID{};
            }
            if (emitter.fieldMappingStorage.is_valid())
            {
                device->free_rid(emitter.fieldMappingStorage);
                emitter.fieldMappingStorage = RID{};
            }
            if (emitter.worldFields.is_valid())
            {
                device->free_rid(emitter.worldFields);
                emitter.worldFields = RID{};
            }
            emitter.worldFieldCapacity = 0;
            if (emitter.customStorage.is_valid())
            {
                device->free_rid(emitter.customStorage);
                emitter.customStorage = RID{};
            }
            for (auto& texture : emitter.frozenFlowMaps)
            {
                if (texture.is_valid())
                {
                    device->free_rid(texture);
                    texture = RID{};
                }
            }
            if (emitter.executionTrace.is_valid())
            {
                device->free_rid(emitter.executionTrace);
                emitter.executionTrace = RID{};
            }
            emitter.executionPasses = 0;
            if (emitter.output.is_valid())
            {
                device->free_rid(emitter.output);
                emitter.output = RID{};
            }
            return Result::Ok;
        }, error);
        if (result != Result::Ok)
        {
            // Never call a stale/global device from this thread on shutdown.
            UtilityFunctions::push_error("Godot GPU emitter cleanup could not reach the render thread: ", error);
        }
        emitter.flowMaps = {}; // Borrowed normal inputs OR the just-freed private snapshots.
        emitter.fieldMappingData = PackedByteArray{};
        emitter.outputTexture.unref();
        emitter.material.unref();
        emitter.multiMesh.unref();
        emitter.renderOutputTexture.unref();
    }

    void release(Emitter& emitter)
    {
        // Logical emitter removal/stop, not physical allocation retirement.
        if (emitter.scopeEpoch)
        {
            emitter.scopeEpoch->close();
        }
        emitter.releaseOwned();
    }

    static auto attachEmitter(godot::Node3D& root, Emitter& emitter, String& error) -> Result;

    // Called when the controller stops, even if a private generation still pins
    // Impl. Hide/detach normal visuals NOW; only shared GPU inputs outlive it.
    void stop()
    {
        if (stopping)
        {
            return;
        }
        stopping = true;
        fluids.reset();
        if (rootId != 0) {
            if (auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId))) {
                // Playback can end during its owner's tree-exit notification.
                // Hide immediately without changing the tree in that callback.
                root->hide();
                root->queue_free();
            }
        }
        rootId = 0;
        for (auto& emitter : emitters)
        {
            this->release(emitter);
        }
        emitters.clear();
    }

    ~Impl()
    {
        stop();
        if (!device) {
            return;
        }
        const auto release = [this](const godot::RID& resource) {
            if (resource.is_valid()) {
                device->free_rid(resource);
            }
        };
        auto error = String{};
        runOnRenderThread([&]() {
            for (const auto& texture : flowTextures)
            {
                release(texture);
            }
            for (const auto& buffer : standIns)
            {
                release(buffer);
            }
            release(renderPipeline);
            release(renderShader);
            release(publishPipeline);
            release(publishShader);
            release(selectedPublishPipeline);
            release(selectedPublishShader);
            release(fieldSampler);
            release(emptyField);
            release(pipeline);
            release(shader);
            release(tracePipeline);
            release(traceShader);
            release(receiptPipeline);
            release(receiptShader);
            return Result::Ok;
        }, error);
        // The RenderingServer owns the global device; never delete it.
    }
};

#ifdef LIBERAFX_GODOT_TEST_HOOKS
#include "LibraFxGodotGpuSpatialSession.inc"
#endif

PackageGpuRenderer::PackageGpuRenderer(std::shared_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

PackageGpuRenderer::~PackageGpuRenderer()
{
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    if (spatialControl_)
    {
        spatialControl_->cancelled = true;
        if (spatialControl_->session)
        {
            spatialControl_->session->revoke(); // No engine calls/reentry while cancelling.
        }
        if (!spatialControl_->busy)
        {
            spatialControl_->session.reset();
        }
        // An in-flight private call pins the control/Impl and tears down its
        // session at the outermost boundary, never on a deleted owner's stack.
        spatialControl_.reset();
    }
#endif
    impl_->stop();
}


auto PackageGpuRenderer::drawBindings(const std::array<std::uint8_t, 16>& container) const
    -> const std::vector<GeneratedGpuDrawTexture>&
{
    if (container == NodeId{})
    {
        return impl_->drawBindings;
    }
    for (const auto& definition : impl_->templates)
    {
        if (definition.containerId == container)
        {
            return definition.drawBindings;
        }
    }
    static const auto empty = std::vector<GeneratedGpuDrawTexture>{};
    return empty;
}

auto PackageGpuRenderer::outputTexture(const std::array<std::uint8_t, 16>& producer,
    const std::array<std::uint8_t, 16>& container, const std::uint64_t instance,
    const godot::String& output) const -> godot::Ref<godot::Texture2D>
{
    if (!impl_->fluids || (output != "DyeOutput" && output != "FieldOutput" && output != "ColorOutput"))
    {
        return {};
    }
    return impl_->fluids->outputTexture(producer, container, instance,
        output == "FieldOutput", output == "ColorOutput");
}

auto PackageGpuRenderer::create(const SpawnablePackage& package, const Textures& textureBindings,
    std::unique_ptr<PackageGpuRenderer>& out, godot::String& error) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || out) {
        return fail(error, "GPU playback must be created on Godot's main thread with an empty result",
            Result::Busy);
    }
    auto impl = std::make_shared<Impl>();
    auto rootFluids = std::vector<Fluid2DProgram>{};
    auto rootEmitters = std::vector<EmitterConfig>{};
    auto result = readEmitters(package.rootGpuContainersJson, package.rootGpuProgramsJson,
        package.rootRenderConfiguration, textureBindings, rootEmitters, rootFluids, error);
    if (result == Result::Ok)
    {
        result = readGeneratedDrawBindings(package.rootGpuProgramsJson, package.rootRenderConfiguration, rootFluids, impl->drawBindings, error);
    }
    if (result != Result::Ok) {
        return result;
    }
    for (auto& config : rootEmitters)
    {
        impl->emitters.push_back(impl->makeEmitter(std::move(config)));
    }
    if (package.autoDestroyWhenIdle && !package.dynamicEmissionKeepAlive &&
        (!impl->emitters.empty() || !rootFluids.empty())) {
        return fail(error, "Root GPU playback requires package AutoDestroyWhenIdle to be disabled",
            Result::UnsupportedBinary);
    }
    for (const auto& entry : package.templates) {
        auto definition = EmitterTemplate{};
        definition.containerId = entry.containerId;
        result = readEmitters(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration,
            textureBindings, definition.emitters, definition.fluids, error);
        if (result == Result::Ok)
        {
            result = readGeneratedDrawBindings(entry.gpuProgramsJson, entry.renderConfiguration, definition.fluids, definition.drawBindings, error);
        }
        if (result != Result::Ok) {
            return result;
        }
        if (!definition.emitters.empty() || !definition.fluids.empty()) {
            impl->templates.push_back(std::move(definition));
        }
    }
    auto fluidTemplates = std::vector<Fluid2DTemplate>{};
    for (const auto& definition : impl->templates) {
        if (!definition.fluids.empty()) {
            fluidTemplates.push_back({definition.containerId, definition.fluids});
        }
    }
    if (!rootFluids.empty() || !fluidTemplates.empty()) {
        result = PackageFluid2DRenderer::create(std::move(rootFluids), std::move(fluidTemplates),
            impl->fluids, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    if (impl->emitters.empty() && impl->templates.empty() && !impl->fluids) {
        return Result::Ok;
    }

    auto* server = godot::RenderingServer::get_singleton();
    const auto hasParticles = !impl->emitters.empty() ||
        std::any_of(impl->templates.begin(), impl->templates.end(),
            [](const auto& definition) { return !definition.emitters.empty(); });
    for (auto& emitter : impl->emitters)
    {
        result = resolveGeneratedEmitterTextures(emitter, impl->fluids.get(), error);
        if (result != Result::Ok) return result;
    }
    if (hasParticles) {
        result = impl->runOnRenderThread([&]() -> Result {
            impl->device = server ? server->get_rendering_device() : nullptr;
            if (!impl->device) {
                return fail(error, "Godot GPU particles require the global RenderingDevice; "
                    "Compatibility and headless/null devices are not supported", Result::NotReady);
            }
            auto sampler = Ref<RDSamplerState>{};
            sampler.instantiate(); sampler->set_min_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_mag_filter(RenderingDevice::SAMPLER_FILTER_LINEAR);
            sampler->set_repeat_u(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            sampler->set_repeat_v(RenderingDevice::SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE);
            impl->fieldSampler = impl->device->sampler_create(sampler);
            auto format = Ref<RDTextureFormat>{}; format.instantiate();
            format->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
            format->set_width(1); format->set_height(1); format->set_depth(1); format->set_array_layers(1);
            format->set_mipmaps(1); format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
            format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
            auto view = Ref<RDTextureView>{}; view.instantiate();
            auto blank = PackedByteArray{}; blank.resize(16); blank.fill(0);
            auto images = TypedArray<PackedByteArray>{}; images.append(blank);
            impl->emptyField = impl->device->texture_create(format, view, images);
            if (!impl->fieldSampler.is_valid() || !impl->emptyField.is_valid())
                return fail(error, "Could not create native generated-field sampling bindings", Result::NotReady);
            auto source = godot::Ref<godot::RDShaderSource>{};
            source.instantiate();
            source->set_stage_source(godot::RenderingDevice::SHADER_STAGE_COMPUTE, computeSource);
            const auto spirv = impl->device->shader_compile_spirv_from_source(source);
            if (spirv.is_null()) {
                return fail(error, "Godot could not compile the embedded LGPK compute shader", Result::NotReady);
            }
            const auto compileError = spirv->get_stage_compile_error(godot::RenderingDevice::SHADER_STAGE_COMPUTE);
            if (!compileError.is_empty()) {
                return fail(error, "LGPK compute shader: " + compileError, Result::NotReady);
            }
            impl->shader = impl->device->shader_create_from_spirv(spirv, "LibraFX LGPK v1");
            if (!impl->shader.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute shader", Result::NotReady);
            }
            impl->pipeline = impl->device->compute_pipeline_create(impl->shader);
            if (!impl->pipeline.is_valid()) {
                return fail(error, "Godot could not create the LGPK compute pipeline", Result::NotReady);
            }
            auto publishSourceObject = Ref<RDShaderSource>{};
            publishSourceObject.instantiate();
            publishSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, publishSource);
            const auto publishSpirv = impl->device->shader_compile_spirv_from_source(publishSourceObject);
            if (publishSpirv.is_null() || !publishSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile GPU particle presentation", Result::NotReady);
            }
            impl->publishShader = impl->device->shader_create_from_spirv(publishSpirv, "LibraFX GPU particle presentation");
            if (!impl->publishShader.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation shader", Result::NotReady);
            }
            impl->publishPipeline = impl->device->compute_pipeline_create(impl->publishShader);
            if (!impl->publishPipeline.is_valid())
            {
                return fail(error, "Godot could not create GPU particle presentation pipeline", Result::NotReady);
            }
            auto renderSourceObject = Ref<RDShaderSource>{};
            renderSourceObject.instantiate();
            renderSourceObject->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, renderGraphSource);
            const auto renderSpirv = impl->device->shader_compile_spirv_from_source(renderSourceObject);
            if (renderSpirv.is_null() || !renderSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            {
                return fail(error, "Godot could not compile the GPU Render Graph shader" + (renderSpirv.is_null() ? String{} :
                    ": " + renderSpirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
            }
            impl->renderShader = impl->device->shader_create_from_spirv(renderSpirv, "LibraFX GPU Render Graph");
            impl->renderPipeline = impl->renderShader.is_valid() ? impl->device->compute_pipeline_create(impl->renderShader) : RID{};
            if (!impl->renderPipeline.is_valid())
            {
                return fail(error, "Godot could not create the GPU Render Graph pipeline", Result::NotReady);
            }
            for (auto& standIn : impl->standIns)
            {
                auto zero = PackedByteArray{};
                zero.resize(32);
                zero.fill(0);
                standIn = impl->device->storage_buffer_create(32, zero);
                if (!standIn.is_valid())
                {
                    return fail(error, "Could not create GPU particle stand-in buffers", Result::NotReady);
                }
            }
            if (impl->parameters.resize(pushConstantBytes) != godot::OK) {
                return fail(error, "Could not allocate LGPK dispatch uniforms", Result::InsufficientWork);
            }
            auto flowBytes = std::uint64_t{};
            for (auto& definition : impl->templates) {
                definition.flowBindings.resize(definition.emitters.size());
                for (auto index = std::size_t{}; index < definition.emitters.size(); ++index) {
                    result = uploadFlowMaps(*impl->device, definition.emitters[index], definition.flowBindings[index],
                        impl->flowTextures, flowBytes, error);
                    if (result != Result::Ok) {
                        return result;
                    }
                }
            }
            for (auto& emitter : impl->emitters) {
                impl->activeCapacity += emitter.capacity;
                result = uploadFlowMaps(*impl->device, emitter, emitter.flowMaps,
                    impl->flowTextures, flowBytes, error);
                if (result == Result::Ok) {
                    result = setupEmitter(*impl->device, impl->shader, impl->publishShader, impl->publishPipeline,
                        impl->fieldSampler, impl->emptyField, impl->renderShader, impl->standIns, emitter, error);
                }
                if (result != Result::Ok) {
                    return result;
                }
            }
            return Result::Ok;
        }, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    out = std::unique_ptr<PackageGpuRenderer>(new PackageGpuRenderer(std::move(impl)));
    return Result::Ok;
}

auto PackageGpuRenderer::Impl::attachEmitter(godot::Node3D& root, Emitter& emitter, String& error) -> Result
{
        if (emitter.privateValidation || emitter.particleReceipt.is_valid() || emitter.writeSealed ||
            emitter.sourceTicket.origin)
        {
            return fail(error, "Selected GPU spatial draw requires final scene-consumer tracking and a host clock transaction; attachment rejected",
                Result::NotReady);
        }
        auto& resourceOwner = emitter.particleResources();
        const auto shader = makeParticleMaterialShader(emitter.additive, false);
        auto material = godot::Ref<godot::ShaderMaterial>{};
        material.instantiate();
        material->set_shader(shader);
        resourceOwner.material = material;
        resourceOwner.outputTexture.instantiate();
        resourceOwner.outputTexture->set_texture_rd_rid(resourceOwner.output);
        material->set_shader_parameter("particle_state", resourceOwner.outputTexture);
        material->set_shader_parameter("particle_state_columns", static_cast<int>(emitter.presentationColumns));
        material->set_shader_parameter("particle_state_stride", static_cast<int>(emitter.presentationStride));
        material->set_shader_parameter("particle_custom_stride", static_cast<int>(emitter.customFloatStride));
        if (resourceOwner.renderUniforms.is_valid())
        {
            resourceOwner.renderOutputTexture.instantiate();
            resourceOwner.renderOutputTexture->set_texture_rd_rid(resourceOwner.renderOutput);
            material->set_shader_parameter("render_graph", true);
            material->set_shader_parameter("render_state", resourceOwner.renderOutputTexture);
            material->set_shader_parameter("render_state_texels", static_cast<int>((emitter.renderStride + 3u) / 4u));
            material->set_shader_parameter("render_slots", Vector4i(emitter.renderSlots[0], emitter.renderSlots[1],
                emitter.renderSlots[2], emitter.renderSlots[3]));
            material->set_shader_parameter("render_color_slot", static_cast<int>(emitter.renderSlots[4]));
        }
        material->set_shader_parameter("particle_size_scale", emitter.sizeScale);
        material->set_shader_parameter("sprite_enabled", emitter.hasSpriteAnimation);
        if (emitter.hasSpriteAnimation && !emitter.spriteAnimation.values().empty())
        {
            const auto &source = emitter.spriteAnimation.values();
            const auto height = static_cast<int>((source.size() / 4 + 255) / 256);
            auto bytes = PackedByteArray{};
            bytes.resize(static_cast<int64_t>(256) * height * 16);
            auto *pixels = reinterpret_cast<float *>(bytes.ptrw());
            std::fill_n(pixels, 256 * height * 4, 0.0f);
            for (auto i = std::size_t{}; i < source.size(); ++i)
            {
                pixels[i] = static_cast<float>(source[i]);
            }
            auto image = Image::create_from_data(256, height, false, Image::FORMAT_RGBAF, bytes);
            material->set_shader_parameter("sprite_timeline", ImageTexture::create_from_image(image));
        }
        material->set_shader_parameter("use_draw_matrix", emitter.hasMatrix);
        material->set_shader_parameter("texture_premultiplied", emitter.generatedTexture && emitter.textureOutput == "DyeOutput");
        material->set_shader_parameter("texture_flip_y", emitter.generatedTexture && emitter.textureOutput != "ColorOutput");
        if (emitter.texture.is_valid()) {
            material->set_shader_parameter("particle_texture", emitter.texture);
            material->set_shader_parameter("use_particle_texture", true);
        }
        auto quad = godot::Ref<godot::QuadMesh>{};
        quad.instantiate();
        quad->set_size(godot::Vector2(2, 2));
        resourceOwner.multiMesh.instantiate();
        if (emitter.hasSpriteAnimation)
        {
            const auto parts = std::max(std::size_t{1}, emitter.spriteAnimation.partCount());
            auto vertices = godot::PackedVector3Array{};
            auto uv = godot::PackedVector2Array{}, ids = godot::PackedVector2Array{};
            auto indices = godot::PackedInt32Array{};
            const godot::Vector3 corners[] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
            const godot::Vector2 tex[] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
            const int triangles[] = {0, 1, 2, 0, 2, 3};
            for (auto part = std::size_t{}; part < parts; ++part)
            {
                for (auto i = 0; i < 4; ++i)
                {
                    vertices.push_back(corners[i]);
                    uv.push_back(tex[i]);
                    ids.push_back(godot::Vector2(part, 0));
                }
                for (auto i : triangles)
                {
                    indices.push_back(static_cast<int32_t>(part * 4 + i));
                }
            }
            auto arrays = Array{};
            arrays.resize(godot::Mesh::ARRAY_MAX);
            arrays[godot::Mesh::ARRAY_VERTEX] = vertices;
            arrays[godot::Mesh::ARRAY_TEX_UV] = uv;
            arrays[godot::Mesh::ARRAY_TEX_UV2] = ids;
            arrays[godot::Mesh::ARRAY_INDEX] = indices;
            auto mesh = Ref<godot::ArrayMesh>{};
            mesh.instantiate();
            mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
            resourceOwner.multiMesh->set_mesh(mesh);
        }
        else
        {
            resourceOwner.multiMesh->set_mesh(quad);
        }
        resourceOwner.multiMesh->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        resourceOwner.multiMesh->set_use_colors(false);
        resourceOwner.multiMesh->set_use_custom_data(false);
        resourceOwner.multiMesh->set_instance_count(emitter.capacity);
        for (auto index = 0u; index < emitter.capacity; ++index)
        {
            resourceOwner.multiMesh->set_instance_transform(index, Transform3D{});
        }
        resourceOwner.multiMesh->set_visible_instance_count(emitter.capacity);
        auto* node = memnew(godot::MultiMeshInstance3D);
        node->set_as_top_level(emitter.hasMatrix);
        node->set_multimesh(resourceOwner.multiMesh);
        node->set_material_override(material);
        // The GPU owns particle positions; no CPU readback is used to recompute bounds.
        // Keep the single emitter draw eligible for rendering; dead slots are discarded in the shader.
        if (auto* server = godot::RenderingServer::get_singleton())
        {
            server->instance_set_ignore_culling(node->get_instance(), true);
        }
        resourceOwner.visualId = node->get_instance_id();
        root.add_child(node);
        return Result::Ok;
}

auto PackageGpuRenderer::attach(godot::Node& owner, godot::String& error) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() || !owner.is_inside_tree() ||
        impl_->rootId != 0) {
        return fail(error, "GPU playback requires an active scene owner on Godot's main thread",
            Result::NotReady);
    }
    if (impl_->device != nullptr) {
        auto* root = memnew(godot::Node3D);
        root->set_name("LibraFxGpuRoot");
        for (auto& emitter : impl_->emitters) {
            const auto result = Impl::attachEmitter(*root, emitter, error);
            if (result != Result::Ok)
            {
                memdelete(root);
                return result;
            }
        }
        const auto rootId = root->get_instance_id();
        owner.add_child(root, true);
        auto* attached = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId));
        if (!attached || attached->get_parent() != &owner) {
            if (attached) {
                attached->hide();
                attached->queue_free();
            }
            return fail(error, "Godot could not attach the GPU billboard nodes", Result::NotReady);
        }
        impl_->rootId = rootId;
    }
    if (impl_->fluids && !impl_->fluids->isEmpty()) {
        const auto result = impl_->fluids->attach(owner, error);
        if (result != Result::Ok) {
            return result;
        }
    }
    return Result::Ok;
}

auto PackageGpuRenderer::handleEvent(const SpawnableHostEvent& event, godot::String& error) -> Result
{
    error = godot::String{};
    auto containerId = NodeId{};
    std::copy_n(event.containerId, containerId.size(), containerId.data());
    auto matches = [&](const Emitter& emitter) {
        return emitter.instanceId == event.instanceId && emitter.containerId == containerId;
    };
    if (event.kind == SpawnableHostEventKind::Spawn) {
        if (impl_->fluids)
        {
            const auto result = impl_->fluids->handleEvent(event, error);
            if (result != Result::Ok)
            {
                return result;
            }
        }
        auto definition = std::find_if(impl_->templates.begin(), impl_->templates.end(),
            [&](const auto& item) { return item.containerId == containerId; });
        if (definition != impl_->templates.end() && !definition->emitters.empty()) {
            auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(impl_->rootId));
            if (!root || event.instanceId == 0 || !std::isfinite(event.time) ||
                std::any_of(impl_->emitters.begin(), impl_->emitters.end(), matches)) {
                return fail(error, "Invalid GPU child scope");
            }
            auto capacity = impl_->activeCapacity;
            for (const auto& source : definition->emitters) {
                if (source.capacity > maxParticles - capacity) {
                    return fail(error, "Active Godot GPU particle capacity exceeds 1000000",
                        Result::InsufficientWork);
                }
                capacity += source.capacity;
            }
            if (definition->flowBindings.size() != definition->emitters.size())
            {
                return fail(error, "GPU child FlowMap bindings are not initialized", Result::NotReady);
            }
            // Until the complete child scope is ready, local move-only owners
            // clean up partial setup (including earlier emitters) on any return.
            auto children = std::vector<Emitter>{};
            children.reserve(definition->emitters.size());
            impl_->emitters.reserve(impl_->emitters.size() + definition->emitters.size());
            for (auto index = std::size_t{}; index < definition->emitters.size(); ++index) {
                const auto& source = definition->emitters[index];
                children.push_back(impl_->makeEmitter(source));
                auto& emitter = children.back();
                emitter.flowMaps = definition->flowBindings[index];
                emitter.containerId = containerId;
                emitter.instanceId = event.instanceId;
                emitter.startTime = event.time;
                auto resolved = resolveGeneratedEmitterTextures(emitter, impl_->fluids.get(), error);
                if (resolved != Result::Ok)
                {
                    return resolved;
                }
                emitter.seed ^= static_cast<std::uint32_t>(event.seed ^ (event.seed >> 32));
                auto result = impl_->runOnRenderThread([&]() {
                    return setupEmitter(*impl_->device, impl_->shader, impl_->publishShader,
                        impl_->publishPipeline, impl_->fieldSampler, impl_->emptyField, impl_->renderShader, impl_->standIns, emitter, error);
                }, error);
                if (result != Result::Ok) {
                    return result;
                }
                result = Impl::attachEmitter(*root, emitter, error);
                if (result != Result::Ok)
                {
                    return result;
                }
            }
            for (auto& emitter : children)
            {
                impl_->emitters.push_back(std::move(emitter));
            }
            impl_->activeCapacity = capacity;
        }
    } else if (event.kind == SpawnableHostEventKind::Stop ||
        event.kind == SpawnableHostEventKind::Destroy ||
        event.kind == SpawnableHostEventKind::ForceTerminated) {
        auto all = event.kind == SpawnableHostEventKind::ForceTerminated && event.instanceId == 0;
        auto retired = std::remove_if(impl_->emitters.begin(), impl_->emitters.end(), [&](auto& emitter) {
            if (!all && !matches(emitter)) {
                return false;
            }
            impl_->activeCapacity -= emitter.capacity;
            impl_->release(emitter);
            return true;
        });
        impl_->emitters.erase(retired, impl_->emitters.end());
    }
    return event.kind != SpawnableHostEventKind::Spawn && impl_->fluids
        ? impl_->fluids->handleEvent(event, error) : Result::Ok;
}

auto PackageGpuRenderer::bindProceduralMaterials(ProceduralPackageRenderer& procedural) -> Result
{
    for (auto& emitter : impl_->emitters)
    {
        if (emitter.proceduralMaterial.empty() || emitter.material.is_null())
        {
            continue;
        }
        emitter.scopeEpoch->invalidate();
        if (!procedural.bindMaterial(emitter.instanceId == 0 ? nullptr : emitter.containerId.data(),
                emitter.instanceId, emitter.proceduralMaterial, emitter.material))
        {
            godot::UtilityFunctions::push_error(godot::String("GPU Procedural Material is unavailable in this scope: ") + emitter.proceduralMaterial.c_str());
            return Result::InvalidBinary;
        }
    }
    return Result::Ok;
}

// Render Graph view rows: the current camera in effect world space (the space of the draw rows),
// by the same basis conjugation as the CPU Render Graph. Effect world is the host scene under an
// authored draw Matrix, else the GPU root's local space. Without a camera the rows stay as they were.
static auto updateRenderView(Emitter& emitter, SpawnableHost& host, const Node3D* root, double elapsed, String& error) -> Result
{
    emitter.renderTime = static_cast<float>(std::max(0.0, elapsed - emitter.startTime));
    auto* viewport = root ? root->get_viewport() : nullptr;
    auto* camera = viewport ? viewport->get_camera_3d() : nullptr;
    if (!camera)
    {
        return Result::Ok;
    }
    auto local = camera->get_global_transform().orthonormalized();
    if (!emitter.hasMatrix && root) local = root->get_global_transform().affine_inverse() * local;
    auto lanes = std::array<double, 16>{};
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) lanes[row * 4 + column] = local.basis.rows[row][column];
        lanes[row * 4 + 3] = local.origin[row];
    }
    lanes[15] = 1;
    auto view = std::array<double, 16>{};
    const auto converted = renderViewFromHost(host.coordinateBasis(), lanes.data(), view.data());
    if (converted != Result::Ok) return fail(error, "GPU Render Graph camera conversion failed", converted);
    for (auto index = 0u; index < 16; ++index) emitter.renderRows[index] = static_cast<float>(view[index]);
    return Result::Ok;
}

auto PackageGpuRenderer::advance(SpawnableHost& host, double elapsed, double delta,
    godot::String& error, double spawnPerSecond) -> Result
{
    error = godot::String{};
    if (!godot::Thread::is_main_thread() ||
        (!impl_->emitters.empty() &&
            (impl_->rootId == 0 || !godot::ObjectDB::get_instance(impl_->rootId)))) {
        return fail(error, "GPU renderer is not attached on Godot's main thread", Result::NotReady);
    }
    if (!std::isfinite(elapsed) || elapsed < 0 || elapsed > std::numeric_limits<float>::max() ||
        !std::isfinite(delta) || delta < 0 || delta > std::numeric_limits<float>::max() ||
        !std::isfinite(spawnPerSecond) || spawnPerSecond < 0) {
        return fail(error, "Invalid GPU playback time, delta or spawn rate", Result::InvalidArgument);
    }
    if (host.rootFinished()) {
        return Result::Ok;
    }
    // Same rule in every engine adapter: births are limited to the part of
    // [previous, current] before the host emission end; a step that starts at or
    // after it neither samples emission inputs nor emits. Released child scopes
    // whose Stop is still queued are treated as already ended.
    for (auto& emitter : impl_->emitters)
    {
        emitter.epoch->invalidate();
        emitter.scopeEpoch->invalidate();
        auto scope = SpawnableScope{};
        if (emitter.instanceId != 0) {
            scope.kind = SpawnableScopeKind::Instance;
            std::copy(emitter.containerId.begin(), emitter.containerId.end(), scope.containerId);
            scope.instanceId = emitter.instanceId;
        }
        auto endTime = 0.0;
        const auto endResult = host.scopeEmissionEnd(scope, endTime);
        if (endResult == Result::InvalidHandle && emitter.instanceId != 0)
            endTime = -std::numeric_limits<double>::infinity();
        else if (endResult != Result::Ok || std::isnan(endTime))
            return fail(error, "Could not read GPU scope emission end", endResult == Result::Ok ? Result::InvalidArgument : endResult);
        const auto previous = std::max(elapsed - delta, emitter.startTime);
        emitter.emissionOpen = previous < endTime;
        emitter.emissionSeconds = emitter.emissionOpen ? std::max(0.0, std::min(elapsed, endTime) - previous) : 0.0;
        if (!emitter.emissionOpen) emitter.pendingBurst = 0;
    }
    for (auto& emitter : impl_->emitters)
    {
        if (emitter.dynamicSpawnRate && emitter.emissionOpen) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = emitter.instanceId == 0 ? host.rootValue(emitter.spawnRateNode.data(), values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.spawnRateNode.data(), values.data(), width);
            if (result != Result::Ok || emitter.spawnRateComponent >= width)
                return fail(error, "Could not read GPU spawn rate", Result::InvalidValueType);
            const auto rate = values[emitter.spawnRateComponent];
            if (!std::isfinite(rate)) return fail(error, "GPU spawn rate is not finite", Result::NonFinite);
            if (rate < 0 || rate > 1000000) return fail(error, "GPU spawn rate is outside 0..1000000", Result::InvalidArgument);
            emitter.sampledSpawnRate = rate;
        }
    }
    if (impl_->fluids)
    {
        const auto result = impl_->fluids->advance(host, elapsed, delta, error);
        if (result != Result::Ok)
        {
            return result;
        }
    }
    if (impl_->emitters.empty()) {
        return Result::Ok;
    }
    auto* root = Object::cast_to<Node3D>(ObjectDB::get_instance(impl_->rootId));
    for (auto& emitter : impl_->emitters)
    {
        const auto presented = publishParticles(emitter, host, error);
        if (presented != Result::Ok) return presented;
        const auto viewed = updateRenderView(emitter, host, root, elapsed, error);
        if (viewed != Result::Ok) return viewed;
        // W6-1/W8: the World Fields this scope reads, as of this frame's native advance.
        auto& resourceOwner = emitter.particleResources();
        auto scope = SpawnableScope{};
        if (emitter.instanceId != 0)
        {
            scope.kind = SpawnableScopeKind::Instance;
            std::memcpy(scope.containerId, emitter.containerId.data(), 16);
            scope.instanceId = emitter.instanceId;
        }
        const std::uint32_t* words = nullptr;
        auto wordCount = std::size_t{};
        const auto fields = host.worldFieldGpuData(scope, words, wordCount);
        if (fields == Result::InvalidHandle || wordCount == 0) resourceOwner.worldFieldWords = 0;
        else if (fields != Result::Ok || wordCount > (1u << 26)) return fail(error, "Cannot read the World Fields of GPU particles", fields);
        else
        {
            if (resourceOwner.worldFieldBytes.size() < static_cast<std::int64_t>(wordCount * 4) &&
                resourceOwner.worldFieldBytes.resize(static_cast<std::int64_t>(wordCount * 4)) != OK)
                return fail(error, "Could not stage World Fields", Result::InsufficientWork);
            std::memcpy(resourceOwner.worldFieldBytes.ptrw(), words, wordCount * 4);
            resourceOwner.worldFieldWords = static_cast<std::uint32_t>(wordCount);
        }
    }
    if (delta == 0)
    {
        return Result::Ok;
    }
    for (auto& emitter : impl_->emitters) {
        if (emitter.hasBurstTrigger && emitter.emissionOpen) {
            auto countVals = std::array<double, 4>{};
            auto valVals = std::array<double, 4>{};
            auto countW = std::uint8_t{}, valW = std::uint8_t{};
            const auto r1 = emitter.instanceId == 0 ? host.rootValue(emitter.burstCountNode.data(), countVals.data(), countW)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.burstCountNode.data(), countVals.data(), countW);
            const auto r2 = emitter.instanceId == 0 ? host.rootValue(emitter.burstValueNode.data(), valVals.data(), valW)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.burstValueNode.data(), valVals.data(), valW);
            if (r1 == Result::Ok && r2 == Result::Ok && countW >= 1 && valW >= 1) {
                const auto total = std::floor(countVals[0]);
                const auto triggers = std::max(0.0, total - emitter.lastBurstCounter);
                emitter.lastBurstCounter = total;
                const auto perTrigger = std::isfinite(valVals[0]) && valVals[0] > 0.0 ? std::floor(valVals[0]) : 0.0;
                const auto add = static_cast<std::uint32_t>(std::min(double(emitter.capacity), triggers * perTrigger));
                if (add > 0) {
                    const auto room = emitter.capacity > emitter.pendingBurst ? emitter.capacity - emitter.pendingBurst : 0u;
                    emitter.pendingBurst += std::min(room, add);
                }
            }
        }
        if (!emitter.hasEmitterMatrix) continue;
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = emitter.instanceId == 0 ? host.rootValue(emitter.emitterRows[row].data(), values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, emitter.emitterRows[row].data(), values.data(), width);
            if (result != Result::Ok || width != 4) return fail(error, "Could not read Emitter Matrix", Result::InvalidValueType);
            for (auto column = 0u; column < 4; ++column) {
                if (!std::isfinite(values[column]) || std::abs(values[column]) > std::numeric_limits<float>::max())
                    return fail(error, "Emitter Matrix is not finite", Result::NonFinite);
                if (row == 3 && std::abs(values[column] - (column == 3 ? 1.0 : 0.0)) > 1e-5)
                    return fail(error, "Emitter Matrix must be affine", Result::InvalidArgument);
                emitter.emitterTransform[row * 4 + column] = static_cast<float>(values[column]);
            }
        }
    }
    const auto dispatchResult = impl_->runOnRenderThread([&]() -> Result {
        auto& device = *impl_->device;
        for (auto& emitter : impl_->emitters)
        {
            auto& resourceOwner = emitter.particleResources();
            if (device.buffer_update(resourceOwner.fieldMappingStorage, 0, 4096, resourceOwner.fieldMappingData) != OK)
            {
                return fail(error, "Could not upload generated field coordinates", Result::NotReady);
            }
            if (!uploadWorldFields(device, impl_->shader, impl_->fieldSampler, impl_->emptyField, impl_->standIns, resourceOwner))
            {
                return fail(error, "Could not upload World Fields", Result::NotReady);
            }
        }
        const auto list = device.compute_list_begin();
        if (list < 0) {
            return fail(error, "Godot could not begin LGPK compute", Result::NotReady);
        }
        device.compute_list_bind_compute_pipeline(list, impl_->pipeline);
        for (auto& emitter : impl_->emitters) {
            auto& resourceOwner = emitter.particleResources();
            if (!recordParticleSimulation(device, list, emitter, resourceOwner, impl_->parameters, elapsed, delta, spawnPerSecond))
            {
                device.compute_list_end();
                return fail(error, "Cannot mutate a sealed or retired GPU generation", Result::NotReady);
            }
        }
        device.compute_list_end();
        for (const auto& emitter : impl_->emitters)
        {
            if (!recordRenderGraph(device, impl_->renderPipeline, emitter))
            {
                return fail(error, "Could not evaluate the GPU Render Graph", Result::NotReady);
            }
            if (!publishParticleTexture(device, impl_->publishPipeline, emitter))
            {
                return fail(error, "Could not publish GPU particle presentation", Result::NotReady);
            }
        }
        return Result::Ok;
    }, error);
    if (dispatchResult != Result::Ok)
    {
        return dispatchResult;
    }
    return Result::Ok;
}

void PackageGpuRenderer::setPreviewOffset(const godot::Vector3& offset)
{
    for (auto& emitter : impl_->emitters)
    {
        emitter.scopeEpoch->invalidate();
    }
    if (auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(impl_->rootId)))
        root->set_position(offset);
    if (impl_->fluids) impl_->fluids->setPreviewOffset(offset);
}

auto PackageGpuRenderer::emitterCount() const noexcept -> std::size_t
{
    return impl_->emitters.size();
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto PackageGpuRenderer::testReadParticleState(std::size_t emitterIndex,
    godot::Dictionary& fields, godot::String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || emitterIndex >= impl_->emitters.size())
    {
        return fail(error, "Particle diagnostic readback requires an active emitter", Result::InvalidArgument);
    }
    const auto& emitter = impl_->emitters[emitterIndex];
    const auto& resourceOwner = emitter.particleResources();
    auto bytes = PackedByteArray{};
    const auto result = impl_->runOnRenderThread([&]() {
        bytes = impl_->device->buffer_get_data(resourceOwner.particles);
        return bytes.size() == emitter.capacity * particleStride ? Result::Ok : Result::NotReady;
    }, error);
    if (result != Result::Ok)
    {
        return result;
    }
    auto values = PackedFloat32Array{};
    if (values.resize(emitter.capacity * 20) != OK)
    {
        return fail(error, "Could not allocate particle diagnostic data", Result::InsufficientWork);
    }
    std::memcpy(values.ptrw(), bytes.ptr(), bytes.size());
    fields["capacity"] = static_cast<std::int64_t>(emitter.capacity);
    fields["state"] = values;
    fields["ownership_contract"] = verifyEmitterOwnership();
    // Test-hook-only GPU work: record the real adapter's inactive branch, then
    // observe it by readback. This is not a production completion receipt.
    auto pending = std::shared_ptr<Emitter>{};
    auto stageError = String{};
    const auto savedFrame = static_cast<const EmitterFrame&>(emitter);
    auto requestedFrame = savedFrame;
    auto birthIndex = emitter.capacity;
    for (auto index = 0u; index < emitter.capacity; ++index)
    {
        auto alive = std::uint32_t{};
        std::memcpy(&alive, bytes.ptr() + index * particleStride + 68, 4);
        if (alive == 0 && requestedFrame.emissionOpen)
        {
            birthIndex = index;
            requestedFrame.cursor = index;
            requestedFrame.pendingBurst = std::max(1u, requestedFrame.pendingBurst);
            break;
        }
    }
    auto beforeCustom = PackedByteArray{};
    auto beforeMappings = PackedByteArray{};
    auto contract = impl_->runOnRenderThread([&]() -> Result
    {
        beforeCustom = impl_->device->buffer_get_data(resourceOwner.customStorage);
        beforeMappings = impl_->device->buffer_get_data(resourceOwner.fieldMappingStorage);
        return beforeCustom.size() > 0 && beforeMappings.size() == 4096 ? Result::Ok : Result::NotReady;
    }, stageError) == Result::Ok;
    if (contract)
    {
        contract = impl_->recordInactiveFrame(emitter, savedFrame, pending, -1.0, 0.125, 0, stageError) == Result::InvalidArgument &&
            !pending && !stageError.is_empty();
    }
    stageError = String{};
    if (contract)
    {
        contract = impl_->recordInactiveFrame(emitter, requestedFrame, pending, emitter.startTime + 1.0,
            1.0 / 128.0, 0, stageError) == Result::Ok;
    }
    auto advanced = false;
    auto born = false;
    auto failedClosed = false;
    auto leased = false;
    auto readLease = Impl::RecordedConsumerLease{};
    if (contract)
    {
        contract = pending && pending->particles != resourceOwner.particles &&
            pending->customStorage != resourceOwner.customStorage &&
            pending->fieldMappingStorage != resourceOwner.fieldMappingStorage &&
            pending->output != resourceOwner.output && pending->publishUniforms != resourceOwner.publishUniforms &&
            pending->visualId == 0 && pending->material.is_null() && pending->multiMesh.is_null() &&
            pending->outputTexture.is_null();
    }
    if (contract)
    {
        readLease = impl_->acquireRecordedConsumer(pending);
        contract = readLease.isCurrent();
    }
    if (contract)
    {
        contract = impl_->runOnRenderThread([&]() -> Result
        {
            auto& device = *impl_->device;
            const auto& captured = *readLease.owner;
            const auto staged = device.buffer_get_data(captured.particles);
            const auto after = device.buffer_get_data(resourceOwner.particles);
            const auto output = device.texture_get_data(captured.output, 0);
            const auto trace = device.buffer_get_data(captured.executionTrace);
            const auto sealed = device.buffer_get_data(captured.particleReceipt);
            auto sourceHadLive = false;
            for (auto index = 0u; index < emitter.capacity; ++index)
            {
                sourceHadLive = sourceHadLive || word(bytes.ptr() + index * particleStride + 68) != 0u;
            }
            if (sealed.size() != 36 || (sourceHadLive && (word(sealed.ptr()) & 2u) == 0u))
            {
                return Result::NotReady;
            }
            const auto rows = (pending->capacity + pending->presentationColumns - 1u) / pending->presentationColumns;
            const auto outputBytes = std::uint64_t{pending->presentationColumns} * pending->presentationStride * rows * 16;
            if (staged.size() != bytes.size() || after != bytes || output.size() != outputBytes ||
                trace.size() != (std::uint64_t{emitter.capacity} + 1) * 8 ||
                pending->executionPasses == 0 || resourceOwner.executionTrace.is_valid() ||
                device.buffer_get_data(resourceOwner.customStorage) != beforeCustom ||
                device.buffer_get_data(resourceOwner.fieldMappingStorage) != beforeMappings ||
                device.buffer_get_data(pending->fieldMappingStorage) != pending->fieldMappingData)
            {
                return Result::NotReady;
            }
            auto failure = std::uint32_t{};
            auto reserved = std::uint32_t{};
            std::memcpy(&failure, trace.ptr() + emitter.capacity * 8, 4);
            std::memcpy(&reserved, trace.ptr() + emitter.capacity * 8 + 4, 4);
            if (failure != 0 || reserved != 0)
            {
                return Result::NotReady;
            }
            for (auto index = std::size_t{}; index < emitter.kernels.size(); ++index)
            {
                const auto& original = resourceOwner.kernelResources[index];
                const auto& copy = pending->kernelResources[index];
                if (original.storage == copy.storage || original.uniforms == copy.uniforms ||
                    original.packetBytes != copy.packetBytes ||
                    device.buffer_get_data(original.storage) != device.buffer_get_data(copy.storage))
                {
                    return Result::NotReady;
                }
            }
            for (auto index = 0u; index < emitter.capacity; ++index)
            {
                const auto offset = index * particleStride;
                auto alive = std::uint32_t{};
                auto age = float{};
                auto nextAge = float{};
                std::memcpy(&alive, bytes.ptr() + offset + 68, 4);
                auto pass = std::uint32_t{};
                auto births = std::uint32_t{};
                std::memcpy(&pass, trace.ptr() + index * 8, 4);
                std::memcpy(&births, trace.ptr() + index * 8 + 4, 4);
                if (pass != pending->executionPasses || births > 1 || (alive != 0 && births != 0) ||
                    (index == birthIndex && births != 1))
                {
                    return Result::NotReady;
                }
                std::memcpy(&age, bytes.ptr() + offset + 12, 4);
                std::memcpy(&nextAge, staged.ptr() + offset + 12, 4);
                advanced = advanced || (alive != 0 && nextAge > age);
                if (index == birthIndex)
                {
                    auto nextAlive = std::uint32_t{};
                    std::memcpy(&nextAlive, staged.ptr() + offset + 68, 4);
                    born = nextAlive != 0;
                }
            }
            // Close the read-only borrow before deliberately corrupting scratch.
            // pending still pins the allocation; this is NOT its final release.
            readLease = {};
            // Replay an acknowledged ordinal through the real interpreter.
            // The candidate can change; no source or attached output may change.
            auto replay = PackedByteArray{};
            if (replay.resize(128) != OK)
            {
                return Result::InsufficientWork;
            }
            replay.fill(0);
            const auto list = device.compute_list_begin();
            if (list < 0)
            {
                return Result::NotReady;
            }
            --pending->executionPasses;
            // Explicit test-only fault injection AFTER all const leases close.
            // Ordinary adapter entry points must never reopen a producer seal.
            pending->epoch->invalidate();
            pending->writeSealed = false;
            device.compute_list_bind_compute_pipeline(list, impl_->tracePipeline);
            const auto recorded = recordParticleSimulation(device, list, *pending, pending->particleResources(), replay,
                emitter.startTime + 1.125, 1.0 / 128.0, 0);
            device.compute_list_end();
            if (!recorded)
            {
                return Result::NotReady;
            }
            const auto failed = device.buffer_get_data(pending->executionTrace);
            if (failed.size() == trace.size())
            {
                std::memcpy(&failure, failed.ptr() + emitter.capacity * 8, 4);
                failedClosed = failure != 0 && device.buffer_get_data(resourceOwner.particles) == bytes &&
                    device.buffer_get_data(resourceOwner.customStorage) == beforeCustom &&
                    device.buffer_get_data(resourceOwner.fieldMappingStorage) == beforeMappings;
            }
            return Result::Ok;
        }, stageError) == Result::Ok;
    }
    readLease = {};
    if (contract)
    {
        pending->writeSealed = true; // End the explicit test-only fault injection.
        auto retained = impl_->acquireRecordedConsumer(pending);
        const auto weak = std::weak_ptr<Emitter>(pending);
        leased = retained.isCurrent();
        pending.reset();
        // Same admission revocation primitive used before normal advance.
        // Actual Stop/erase additionally closes the source epoch permanently.
        emitter.epoch->invalidate();
        emitter.scopeEpoch->invalidate();
        leased = leased && !weak.expired() && !retained.isCurrent();
        if (leased)
        {
            leased = impl_->runOnRenderThread([&]() -> Result
            {
                const auto data = impl_->device->buffer_get_data(retained.owner->particles);
                return data.size() == bytes.size() && retained.owner->writeSealed &&
                    impl_->device->buffer_get_data(resourceOwner.particles) == bytes ? Result::Ok : Result::NotReady;
            }, stageError) == Result::Ok;
        }
        const auto finalTicket = retained.ticket;
        const auto retiredBefore = impl_->strictRetirementsCompleted;
        retained = {}; // Main-thread final lease; cleanup still has a live Impl.
        leased = leased && weak.expired() && !finalTicket.isCurrent() &&
            impl_->strictRetirementsCompleted == retiredBefore + 1;
    }
    contract = contract && emitter.cursor == savedFrame.cursor && emitter.frame == savedFrame.frame &&
        emitter.remainder == savedFrame.remainder && emitter.pendingBurst == savedFrame.pendingBurst &&
        emitter.lastBurstCounter == savedFrame.lastBurstCounter &&
        emitter.emitterTransform == savedFrame.emitterTransform &&
        emitter.emissionOpen == savedFrame.emissionOpen && emitter.emissionSeconds == savedFrame.emissionSeconds;
    fields["inactive_recording_contract"] = contract;
    fields["inactive_execution_observed"] = contract;
    fields["inactive_failure_observed"] = failedClosed;
    fields["inactive_lease_contract"] = leased;
    auto identityError = String{};
    auto scopeContract = false;
    fields["inactive_identity_receipt_contract"] = impl_->verifyActualRecordedReceipts(emitter, scopeContract, identityError);
    fields["inactive_scope_lifetime_contract"] = scopeContract;
    fields["inactive_identity_receipt_error"] = identityError;
    auto selectedError = String{};
    const auto selectedContract = impl_->verifySelectedCommit(fields, selectedError);
    fields["selected_frame_commit_contract"] = selectedContract;
    if (!selectedContract && selectedError.is_empty())
    {
        selectedError = "Selected frame commit/readback invariant failed";
    }
    fields["selected_frame_commit_error"] = selectedError;
    fields["inactive_update_observed"] = advanced;
    fields["inactive_birth_requested"] = birthIndex < emitter.capacity;
    fields["inactive_birth_observed"] = born;
    if (!contract && stageError.is_empty())
    {
        stageError = "Inactive recording invariant/readback check failed";
    }
    fields["inactive_recording_error"] = stageError;
    return Result::Ok;
}

auto PackageGpuRenderer::testReadFluidFields(godot::Dictionary& fields,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testReadFields(fields, error);
}

auto PackageGpuRenderer::testDisableFluidSourceAndZeroForces(godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testDisableSourceAndZeroForces(error);
}

auto PackageGpuRenderer::testSetFluidPressureIterations(std::uint32_t iterations,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetPressureIterations(iterations, error);
}

auto PackageGpuRenderer::testSetFluidDrawMatrix(const godot::PackedFloat64Array& values,
    godot::String& error) -> Result
{
    if (!impl_ || !impl_->fluids) {
        return fail(error, "Test package has no Fluid2D renderer", Result::NotReady);
    }
    return impl_->fluids->testSetDrawMatrix(values, error);
}
#endif

}
