// GPU resources of one emitter on the shared interpreter: uniform sets, flow maps, World Fields,
// setup, and the recording of simulation, Render Graph and presentation passes.
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuEventSpawn.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Gpu/LbGpuBatch.h"
#include <atomic>

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {

namespace
{
std::atomic<std::uint64_t> gpuLists{0}, gpuDispatches{0}, gpuUploads{0}; // #274
std::atomic<std::uint64_t> gpuGroups{0}; // #309
std::atomic<bool> liveOnlyEnabled{true};
}

void setGpuLiveOnly(bool enabled) noexcept
{
    liveOnlyEnabled = enabled;
}

auto gpuLiveOnly() noexcept -> bool
{
    return liveOnlyEnabled.load();
}

void countGpuDispatch(std::uint64_t lists, std::uint64_t dispatches, std::uint64_t uploads, std::uint64_t groups) noexcept
{
    gpuGroups += groups;
    gpuLists += lists;
    gpuDispatches += dispatches;
    gpuUploads += uploads;
}

auto takeGpuDispatchCounts() noexcept -> GpuDispatchCounts
{
    return {gpuLists.exchange(0), gpuDispatches.exchange(0), gpuUploads.exchange(0), gpuGroups.exchange(0)};
}
using namespace godot;
using namespace gpu_detail;
using liberafx::gpu::Fluid2DSettings;

auto makeParticleMaterialShader(bool selectedImage) -> Ref<Shader>
{
    auto shader = Ref<Shader>{};
    shader.instantiate();
    shader->set_code(String("shader_type spatial;\n"
        "render_mode unshaded, cull_disabled, shadows_disabled, depth_draw_never, skip_vertex_transform, blend_mix;\n") +
        (selectedImage ? "#define LIBERA_GPU_SELECTED_IMAGE 1\n" : "") +
        kLbParticleCustomSource + procedural_shader::kLbMaterial + kLbParticleSpriteSource +
        liberafx::gpu::shaders::kLbParticleSprite + kLbBillboardSource);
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

auto verifyEmitterOwnership() -> bool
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

auto uploadFlowMap(RenderingDevice& device, const Ref<Texture2D>& texture, RID& rid, std::uint64_t& bytesUsed, String& error) -> Result
{
    const auto width = texture->get_width();
    const auto height = texture->get_height();
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        return fail(error, "Invalid Godot GPU FlowMap dimensions");
    }
    const auto bytes = static_cast<std::uint64_t>(width) * height * 16;
    if (bytes + bytesUsed > kLbMaxFlowBytes) {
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
    rid = device.texture_create(format, view, data);
    if (!rid.is_valid()) {
        return fail(error, "Could not upload Godot GPU FlowMap texture", Result::NotReady);
    }
    bytesUsed += bytes;
    return Result::Ok;
}

auto uploadFlowMaps(RenderingDevice& device, EmitterConfig& emitter, std::array<RID, kLbMaxFlowResources>& flowMaps,
    std::vector<RID>& owned, std::uint64_t& bytesUsed, String& error) -> Result
{
    flowMaps = {};
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot) {
        auto& texture = emitter.flowTextures[slot];
        if (texture.is_null()) {
            continue;
        }
        auto rid = RID{};
        if (const auto uploaded = uploadFlowMap(device, texture, rid, bytesUsed, error); uploaded != Result::Ok) return uploaded;
        owned.push_back(rid);
        flowMaps[slot] = rid;
        texture.unref();
    }
    // Field2D slots keep the producer texture resolved for this scope (borrowed, never owned).
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
        if (emitter.fieldTextures[slot].is_valid()) flowMaps[slot] = emitter.fieldTextures[slot]->get_texture_rd_rid();
    return Result::Ok;
}

auto freezeFlowMaps(RenderingDevice& device, const std::array<RID, kLbMaxFlowResources>& source,
    std::array<RID, kLbMaxFlowResources>& frozen, String& error) -> Result
{
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot) {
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
    if (resourceOwner.writeSealed || !gpu::generationOpen(resourceOwner.epoch) ||
        !gpu::generationOpen(resourceOwner.scopeEpoch))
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
    putWord(parameters.ptrw() + 24, resourceOwner.drawBase()); // #278: the particles drawn start here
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
    return packet.size() >= kLbPacketHeaderBytes ? word(packet.ptr() + 16) : 0u;
}

auto createKernelUniforms(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, const EmitterResources& resourceOwner,
    const RID& packet) -> RID
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, resourceOwner.particles));
    bindings.append(storageUniform(1, resourceOwner.customStorage));
    bindings.append(storageUniform(2, resourceOwner.registers));
    bindings.append(storageUniform(3, packet));
    bindings.append(storageUniform(4, resourceOwner.volumeFields.is_valid() ? resourceOwner.volumeFields : standIns[0]));
    bindings.append(storageUniform(5, resourceOwner.worldFields.is_valid() ? resourceOwner.worldFields : standIns[1]));
    bindings.append(storageUniform(6, resourceOwner.events));
    bindings.append(storageUniform(7, resourceOwner.boundTrace ? resourceOwner.executionTrace : standIns[2]));
    bindings.append(storageUniform(8, resourceOwner.fieldMappingStorage));
    bindings.append(storageUniform(9, resourceOwner.fieldMappingStorage)); // #274 Instances: not read by one system
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
    {
        bindings.append(samplerUniform(kLbFlowMapBinding + static_cast<std::int32_t>(slot), fieldSampler,
            resourceOwner.flowMaps[slot].is_valid() ? resourceOwner.flowMaps[slot] : emptyField));
    }
    bindings.append(storageUniform(14, resourceOwner.spawnState)); // #212 SpawnState
    return device.uniform_set_create(bindings, shader, 0);
}

auto uploadWorldFields(RenderingDevice& device, const RID& shader, const RID& fieldSampler,
    const RID& emptyField, const std::array<RID, 3>& standIns, EmitterResources& resourceOwner) -> bool
{
    // A new Scene Depth texture (W7c): rebind the kernels.
    if (resourceOwner.sceneDepthStale)
    {
        resourceOwner.sceneDepthStale = false;
        for (auto& kernel : resourceOwner.kernelResources)
        {
            if (kernel.uniforms.is_valid() && device.uniform_set_is_valid(kernel.uniforms)) device.free_rid(kernel.uniforms);
            kernel.uniforms = RID{};
            if (!kernel.storage.is_valid()) continue;
            kernel.uniforms = createKernelUniforms(device, shader, fieldSampler, emptyField, standIns, resourceOwner, kernel.storage);
            if (!kernel.uniforms.is_valid()) return false;
        }
    }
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
        // GPU-written Point Set regions (#140) start zeroed; the uploads below never reach them.
        if (device.buffer_clear(resourceOwner.worldFields, 0, resourceOwner.worldFieldCapacity * 4u) != OK) return false;
        for (auto& kernel : resourceOwner.kernelResources)
        {
            if (!kernel.storage.is_valid()) continue;
            kernel.uniforms = createKernelUniforms(device, shader, fieldSampler, emptyField, standIns, resourceOwner, kernel.storage);
            if (!kernel.uniforms.is_valid()) return false;
        }
    }
    // #140: header word 27 is the first GPU-written word (0 = none); only the words before it come from the CPU.
    auto upload = resourceOwner.worldFieldUpload;
    if (upload > liberafx::point_set::kLbGpuTailWord)
    {
        auto tail = std::uint32_t{};
        std::memcpy(&tail, resourceOwner.worldFieldBytes.ptr() + liberafx::point_set::kLbGpuTailWord * 4u, 4);
        if (tail != 0 && tail < upload) upload = tail;
    }
    return uploadWorldFieldWords(device, resourceOwner.worldFields, resourceOwner.worldFieldBytes, resourceOwner.worldFieldUpload, upload,
        resourceOwner.worldFieldFrame, false);
}

auto setupEmitter(RenderingDevice& device, const RID& shader, const RID& publishShader,
    const RID& publishPipeline, const RID& fieldSampler, const RID& emptyField, const RID& renderShader,
    const std::array<RID, 3>& standIns, Emitter& emitter, String& error,
    const EmitterResources* copySource, bool captureExecution) -> Result
{
    auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.writeSealed)
    {
        return fail(error, "Cannot reinitialize a sealed GPU generation", Result::NotReady);
    }
    auto initial = PackedByteArray{};
    const auto bytes = emitter.capacity * kLbParticleStride;
    if (initial.resize(bytes) != OK) {
        return fail(error, "Could not allocate Godot GPU particle staging storage", Result::InsufficientWork);
    }
    initial.fill(0);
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
    // #278: a batchable system lives in a slot of the shared pool of its program content (LiberaFxGodotGpuPool.h).
    const auto pooled = gpu_runtime_detail::canPoolEmitter(emitter, captureExecution, copySource != nullptr) &&
        gpu_runtime_detail::allocateGpuPoolSlot(device, emitter, resourceOwner.registerCount, resourceOwner);
    if (!pooled)
    {
        resourceOwner.particles = device.storage_buffer_create(bytes, initial);
        if (!resourceOwner.particles.is_valid()) {
            return fail(error, "Could not allocate Godot particle storage buffer", Result::NotReady);
        }
    }
    // #250: a fixed-step effect's draws read their own copy (the mix of the last two steps); allocated before the
    // draw-side uniform sets bind it.
    if (emitter.renderBlend)
    {
        resourceOwner.previousParticles = device.storage_buffer_create(bytes, initial);
        resourceOwner.drawnParticles = device.storage_buffer_create(bytes, initial);
        resourceOwner.previousValid = false;
        if (!resourceOwner.previousParticles.is_valid() || !resourceOwner.drawnParticles.is_valid())
            return fail(error, "Could not allocate the GPU particles drawn between steps", Result::InsufficientWork);
    }
    const auto customBytes = std::max(std::uint64_t{4}, std::uint64_t{emitter.capacity} * emitter.customFloatStride * sizeof(float));
    if (initial.resize(customBytes) != OK)
    {
        return fail(error, "Could not stage custom particle storage", Result::InsufficientWork);
    }
    initial.fill(0);
    if (!pooled)
    {
        resourceOwner.customStorage = device.storage_buffer_create(static_cast<std::uint32_t>(customBytes), initial);
        if (!resourceOwner.customStorage.is_valid())
        {
            return fail(error, "Could not allocate Godot custom particle storage", Result::InsufficientWork);
        }
    }
    else if (emitter.renderBlend)
    {
        // #278: the drawn custom data beside drawnParticles (LiberaFxGodotGpuBlend.cpp), so the draws read both at 0.
        resourceOwner.drawnCustom = device.storage_buffer_create(static_cast<std::uint32_t>(customBytes), initial);
        if (!resourceOwner.drawnCustom.is_valid())
            return fail(error, "Could not allocate the drawn custom particle data", Result::InsufficientWork);
    }
    const auto registerBytes = std::uint64_t{emitter.capacity} * resourceOwner.registerCount * 4; // #225: register words
    if (registerBytes > 512ull * 1024 * 1024)
    {
        return fail(error, "GPU particle register budget exceeded", Result::InsufficientWork);
    }
    resourceOwner.registers = device.storage_buffer_create(static_cast<std::uint32_t>(registerBytes));
    if (!resourceOwner.registers.is_valid())
    {
        return fail(error, "Could not allocate GPU particle registers", Result::InsufficientWork);
    }
    if (resourceOwner.fieldMappingData.resize(kLbFieldMappingBytes) != OK)
    {
        return fail(error, "Could not stage field mappings", Result::InsufficientWork);
    }
    resourceOwner.fieldMappingData.fill(0);
    writeEffectValues(emitter); // #128: rows 16-21, the emitter's current Owner Discontinuity rows
    resourceOwner.fieldMappingStorage = device.storage_buffer_create(kLbFieldMappingBytes, resourceOwner.fieldMappingData);
    if (!resourceOwner.fieldMappingStorage.is_valid())
    {
        return fail(error, "Could not allocate field mappings", Result::NotReady);
    }
    // #175: the Event Points copies (cleared before every frame's first step), or one zeroed copy for binding 6.
    resourceOwner.eventCopies = 0;
    for (const auto& publish : emitter.pointSetPublishes)
        if (publish.events != 0) resourceOwner.eventCopies = std::max(resourceOwner.eventCopies, gpu_point_set::publishCopies(publish.events));
    const auto eventBytes = std::max(emitter.capacity * resourceOwner.eventCopies, 1u) * kLbParticleStride;
    resourceOwner.events = device.storage_buffer_create(eventBytes);
    if (!resourceOwner.events.is_valid() || device.buffer_clear(resourceOwner.events, 0, eventBytes) != OK)
    {
        return fail(error, "Could not allocate GPU Event Points", Result::InsufficientWork);
    }
    resourceOwner.spawnState = createSpawnState(device, emitter); // #212
    if (!resourceOwner.spawnState.is_valid()) return fail(error, "Could not allocate the GPU spawn state", Result::InsufficientWork);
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
        const auto renderRegisterBytes = std::uint64_t{emitter.capacity} * renderRegisterCount * 4;
        if (renderRegisterBytes > 512ull * 1024 * 1024)
        {
            return fail(error, "GPU Render Graph register budget exceeded", Result::InsufficientWork);
        }
        resourceOwner.renderStorage = device.storage_buffer_create(static_cast<std::uint32_t>(emitter.renderPacket.size()),
            emitter.renderPacket);
        resourceOwner.renderRegisters = device.storage_buffer_create(static_cast<std::uint32_t>(renderRegisterBytes));
        resourceOwner.renderParameters = device.uniform_buffer_create(kLbRenderParameterBytes);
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
        // gpu-render-graph@4: 0 Particles, 1 CustomData (#127, Render Particle Orientation), 2 Instructions,
        // 3 Registers, 4 Outputs, 5 Parameters. #250: the particles drawn.
        bindings.append(storageUniform(0, resourceOwner.drawParticles()));
        bindings.append(storageUniform(1, resourceOwner.drawCustom()));
        bindings.append(storageUniform(2, resourceOwner.renderStorage));
        bindings.append(storageUniform(3, resourceOwner.renderRegisters));
        bindings.append(storageUniform(4, resourceOwner.renderOutputs));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(5);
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
    if (!emitter.model)
    {
        // GPU sprites: the timeline records (one dummy record without one), channels 4-19 of every quad
        // instance and their RGBA32F data texture (sprites::kLbInstancesPerRow instances per row).
        const auto instances = std::max(1u, emitter.capacity * std::max(1u, spriteParts(emitter)));
        const auto rows = sprites::channelRows(instances);
        if (rows > std::uint64_t(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
            return fail(error, "GPU sprite instances exceed this device's texture limits", Result::InsufficientWork);
        const auto& records = emitter.spriteAnimation.values();
        auto timeline = PackedByteArray{};
        timeline.resize(static_cast<std::int64_t>(std::max<std::size_t>(4, (records.size() + 3) / 4 * 4) * sizeof(float)));
        timeline.fill(0);
        for (auto index = std::size_t{}; emitter.hasSpriteAnimation && index < records.size(); ++index)
            putFloat(timeline.ptrw() + index * 4, static_cast<float>(records[index]));
        resourceOwner.spriteTimeline = device.storage_buffer_create(static_cast<std::uint32_t>(timeline.size()), timeline);
        auto custom = PackedByteArray{};
        custom.resize(static_cast<std::int64_t>(instances) * 64);
        custom.fill(0);
        resourceOwner.spriteCustom = device.storage_buffer_create(static_cast<std::uint32_t>(custom.size()), custom);
        auto channelFormat = Ref<RDTextureFormat>{};
        channelFormat.instantiate();
        channelFormat->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        channelFormat->set_format(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
        channelFormat->set_width(sprites::kLbInstancesPerRow * 4u);
        channelFormat->set_height(rows);
        channelFormat->set_depth(1);
        channelFormat->set_array_layers(1);
        channelFormat->set_mipmaps(1);
        channelFormat->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
        auto channelView = Ref<RDTextureView>{};
        channelView.instantiate();
        resourceOwner.spriteChannels = device.texture_create(channelFormat, channelView);
        if (!resourceOwner.spriteTimeline.is_valid() || !resourceOwner.spriteCustom.is_valid() ||
            !resourceOwner.spriteChannels.is_valid() ||
            device.texture_clear(resourceOwner.spriteChannels, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
            return fail(error, "Could not allocate the GPU sprite channels", Result::InsufficientWork);
    }
    if (const auto sorted = setupParticleSort(device, emitter, error); sorted != Result::Ok) return sorted; // #168
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, resourceOwner.drawParticles())); // #250: the presentation materials read
    bindings.append(imageUniform(1, resourceOwner.output));
    bindings.append(storageUniform(2, resourceOwner.drawCustom()));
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
        // #278: a pooled source's slot.
        const auto customSlotBytes = std::uint64_t{emitter.capacity} * emitter.customFloatStride * 4u;
        if (device.buffer_copy(copySource->particles, resourceOwner.particles, copySource->particleBase * kLbParticleStride, 0,
                bytes) != OK ||
            device.buffer_copy(copySource->customStorage, resourceOwner.customStorage,
                static_cast<std::uint32_t>(copySource->particleBase * std::uint64_t{emitter.customFloatStride} * 4u), 0,
                static_cast<std::uint32_t>(copySource->pooled() ? std::max<std::uint64_t>(4, customSlotBytes) : customBytes)) != OK ||
            device.buffer_copy(copySource->fieldMappingStorage, resourceOwner.fieldMappingStorage, 0, 0, kLbFieldMappingBytes) != OK)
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

auto resolveGeneratedEmitterTextures(Emitter& emitter, PackageFluid2DRenderer* fluids, PackageFluid3DRenderer* volumes,
    String& error, const std::vector<std::pair<NodeId, std::uint64_t>>& scopes) -> Result
{
    auto own = std::vector<std::pair<NodeId, std::uint64_t>>{{emitter.containerId, emitter.instanceId}};
    const auto& candidates = scopes.empty() ? own : scopes;
    // The first scope (own, then the ancestors) that runs the producer.
    const auto find = [&](const NodeId& producer, bool fields, bool straight, NodeId& scope, std::uint64_t& instance) {
        if (!fluids) return Ref<Texture2D>{};
        for (const auto& [container, id] : candidates)
        {
            auto texture = fluids->outputTexture(producer, container, id, fields, straight);
            if (texture.is_valid()) { scope = container; instance = id; return texture; }
        }
        return Ref<Texture2D>{};
    };

    // Field2D slots (#82) borrow their producer's FieldOutput texture from this scope or an ancestor's.
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
    {
        if (!emitter.fieldSlots[slot]) continue;
        if (emitter.fieldVolumes[slot])
        {
            // Fluid 3D (§6.1): the producer's Published grid at binding 4, from this scope or an ancestor's.
            auto published = RID{};
            for (const auto& [container, id] : candidates)
            {
                published = volumes ? volumes->published(emitter.fieldProducers[slot], container, id) : RID{};
                if (published.is_valid()) { emitter.fieldScopes[slot] = container; emitter.fieldInstances[slot] = id; break; }
            }
            if (!published.is_valid()) return fail(error, "The Fluid 3D Field producer is unavailable in this scope", Result::NotReady);
            emitter.volumeFields = published;
            continue;
        }
        const auto texture = find(emitter.fieldProducers[slot], true, false, emitter.fieldScopes[slot], emitter.fieldInstances[slot]);
        auto* native = Object::cast_to<Texture2DRD>(texture.ptr());
        if (!native || !native->get_texture_rd_rid().is_valid())
            return fail(error, "The Field producer is unavailable in this scope", Result::NotReady);
        emitter.fieldTextures[slot] = Ref<Texture2DRD>(native);
        emitter.flowMaps[slot] = native->get_texture_rd_rid();
    }
    return Result::Ok;
}

auto updateFieldMappings(Emitter& emitter, PackageFluid2DRenderer* fluids, PackageFluid3DRenderer* volumes, Node3D* root,
    Transform3D consumer, String& error) -> Result
{
    // Each Field2D slot's plane mapping (#82), as Unreal: simulation space → producer uv (rows 0-1, w = offset)
    // and the producer's grid axes in simulation space (rows 2-3, w = grid width / height).
    const auto any = [](const auto& slots) { return std::any_of(slots.begin(), slots.end(), [](bool slot) { return slot; }); };
    if (!any(emitter.fieldSlots) && !any(emitter.sceneDepthSlots)) return Result::Ok;
    auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.fieldMappingData.size() < static_cast<std::int64_t>(kLbFieldMappingBytes)) return fail(error, "GPU field mappings are not allocated", Result::NotReady);
    // Scene Depth slots (W7c): the captured depth texture and simulation → view rows.
    if (any(emitter.sceneDepthSlots))
    {
        ensureSceneDepthCapture(root ? root->get_viewport() : nullptr);
        auto rows = std::array<Vector4, 4>{};
        const auto valid = sceneDepthMapping(consumer, emitter.originHost, rows);
        const auto& depth = kLbSceneDepth();
        for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
        {
            if (!emitter.sceneDepthSlots[slot]) continue;
            for (auto row = 0u; row < 4; ++row)
                for (auto lane = 0u; lane < 4; ++lane)
                    putFloat(resourceOwner.fieldMappingData.ptrw() + (slot * 16 + row * 4 + lane) * 4, valid ? static_cast<float>(rows[row][lane]) : 0.0f);
            const auto texture = valid ? depth.texture : RID{};
            if (resourceOwner.flowMaps[slot] != texture) { resourceOwner.flowMaps[slot] = texture; resourceOwner.sceneDepthStale = true; }
        }
        if (valid && resourceOwner.sceneDepthGeneration != depth.generation)
        {
            resourceOwner.sceneDepthGeneration = depth.generation;
            resourceOwner.sceneDepthStale = true;
        }
    }
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
    {
        if (!emitter.fieldSlots[slot]) continue;
        auto mapping = std::array<Vector4, 4>{};
        const auto mapped = emitter.fieldVolumes[slot]
            ? volumes ? volumes->fieldMapping(emitter.fieldProducers[slot], emitter.fieldScopes[slot], emitter.fieldInstances[slot],
                consumer, mapping, error) : fail(error, "The Fluid 3D Field producer is unavailable in this scope", Result::NotReady)
            : fluids ? fluids->fieldMapping(emitter.fieldProducers[slot], emitter.fieldScopes[slot], emitter.fieldInstances[slot],
                consumer, mapping, error) : fail(error, "The Field producer is unavailable in this scope", Result::NotReady);
        if (mapped != Result::Ok) return mapped;
        for (auto row = 0u; row < 4; ++row)
            for (auto lane = 0u; lane < 4; ++lane)
                putFloat(resourceOwner.fieldMappingData.ptrw() + (slot * 16 + row * 4 + lane) * 4, static_cast<float>(mapping[row][lane]));
    }
    return Result::Ok;
}

auto publishParticles(Emitter& emitter, SpawnableHost& host, String& error, Transform3D* drawTransform) -> Result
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
    // #144 stage 5: GPU values are relative to the instance origin O; the writers add it through anchoredRows.
    if (host.hostOrigin(emitter.originHost.data()) != Result::Ok) emitter.originHost = {};
    for (auto row = 0; row < 3; ++row)
    {
        for (auto column = 0; column < 3; ++column) emitter.effectToHost[row * 4 + column] = static_cast<float>(effectBasis.basis.rows[row][column]);
        emitter.effectToHost[row * 4 + 3] = static_cast<float>(effectBasis.origin[row]);
    }
    // #219: the built-in sprite material's soft particles and camera fade are in metres; the scene depth is in host units.
    if (resourceOwner.material.is_valid() && emitter.spriteMaterial.kind == sprites::MaterialKind::Default &&
        emitter.spriteMaterial.soft.enabled())
    {
        const auto units = host.coordinateBasis().unitsPerMetre;
        resourceOwner.material->set_shader_parameter("libera_metres_per_unit", units > 0.0 ? 1.0 / units : 1.0);
    }
    if (resourceOwner.material.is_valid() && resourceOwner.selectedPresentation) // The diagnostics billboard only.
    {
        const auto origin = effectOriginOf(host);
        auto placedBasis = Transform3D{}, placedDraw = Transform3D{};
        effectToHost(host.coordinateBasis(), Transform3D{}, placedBasis, origin.data());
        effectToHost(host.coordinateBasis(), Transform3D(basis, Vector3(matrix[3], matrix[7], matrix[11])), placedDraw, origin.data());
        resourceOwner.material->set_shader_parameter("effect_to_host", placedBasis);
        resourceOwner.material->set_shader_parameter("draw_matrix", placedDraw);
        resourceOwner.material->set_shader_parameter("draw_is_world", true);
    }
    // #92: topologies are built in effect world and drawn under the coordinate basis only. #286: one Draw Matrix per
    // point, the drawer's: a Direct Draw's card builds with its own Draw Matrix alone, any other with this system's.
    for (auto index = std::size_t{}; index < resourceOwner.topologies.size() && index < emitter.topologyDraws.size(); ++index)
    {
        const auto& draw = emitter.topologyDraws[index];
        auto own = std::array<double, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (auto row = 0u; row < 3 && draw.hasDrawRows; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = emitter.instanceId == 0 ? host.rootValue(draw.drawRows[row].data(), values.data(), width)
                : host.childValue(emitter.containerId.data(), emitter.instanceId, draw.drawRows[row].data(), values.data(), width);
            if (result != Result::Ok || width != 4)
                return fail(error, "Could not read GPU topology Draw Matrix from its execution scope", Result::InvalidValueType);
            for (auto column = 0u; column < 4; ++column)
            {
                if (!std::isfinite(values[column]) || std::abs(values[column]) > std::numeric_limits<float>::max())
                    return fail(error, "GPU topology Draw Matrix exceeds the render coordinate range", Result::NonFinite);
                own[row * 4 + column] = values[column];
            }
        }
        auto& rows = resourceOwner.topologies[index].pointsToEffect;
        for (auto row = 0u; row < 3; ++row)
            for (auto column = 0u; column < 4; ++column)
            {
                auto value = column == 3 ? own[row * 4 + 3] : 0.0;
                for (auto k = 0u; k < 3; ++k) value += own[row * 4 + k] * (draw.direct ? (k == column ? 1.0 : 0.0) : matrix[k * 4 + column]);
                rows[row * 4 + column] = static_cast<float>(value);
            }
    }
    {
        // Relative to the sort anchor, O - anchor in double (#144 stage 5).
        const auto rows = anchoredRows(emitter);
        setTopologyTransform(resourceOwner.topologies, Transform3D(effectBasis.basis, Vector3(rows[3], rows[7], rows[11])));
        setTopologySurfaceView(resourceOwner.topologies, rows, emitter.renderRows.data(), emitter.renderProjection[0] > 0.5f);
    }
    publishInstanceCount(emitter);
    return Result::Ok;
}

auto prepareParticleStep(Emitter& emitter, double elapsed, double delta, double spawnPerSecond, bool recordEmptyStep,
    GpuParticleStep& out) -> bool
{
    const auto localTime = std::max(0.0, elapsed - emitter.startTime);
    const auto localDelta = std::min(delta, localTime);
    if (localDelta == 0 && emitter.pendingBurst == 0 && !recordEmptyStep)
    {
        return false;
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
    out.spawnStart = emitter.cursor;
    out.count = count;
    out.spawnTotal = emitter.spawnTotal;
    out.delta = static_cast<float>(localDelta);
    out.time = static_cast<float>(localTime);
    ++emitter.frame;
    emitter.spawnTotal += count;
    emitter.cursor = (emitter.cursor + count) % emitter.capacity;
    if (emitter.constraints.enabled)
    {
        emitter.constraintSpawnTotal = gpuConstraintSpawnTotal(emitter.constraintSpawnTotal, out.spawnStart, count, emitter.capacity);
    }
    return true;
}

auto recordParticleSimulation(RenderingDevice& device, std::int64_t list, Emitter& emitter,
    EmitterResources& resourceOwner, PackedByteArray& uniforms, double elapsed, double delta,
    double spawnPerSecond, void (*beforeSimulation)(void*, std::uint32_t),
    void* prepareContext, bool recordEmptyStep, const GpuConstraintPipelines* constraints,
    const RID& interpreterPipeline, const GpuEventSpawnPipeline* eventSpawnPipeline) -> bool
{
    if (resourceOwner.writeSealed)
    {
        return false;
    }
    auto step = GpuParticleStep{};
    if (!prepareParticleStep(emitter, elapsed, delta, spawnPerSecond, recordEmptyStep, step))
    {
        return true;
    }
    const auto count = step.count;
    const auto localDelta = double{step.delta};
    // gpu-particle push constants (std430, 128 bytes): Capacity, SpawnStart, SpawnCount, DeltaTime,
    // Time, EmitterSeed, SpawnTotal (#213), WorldFieldWordCount, TracePass, TraceCount, QualityTier (#109, tier + 1),
    // EmitterPosition at 48, EmitterRows at 64. The spawn range wraps around the ring in one dispatch.
    // Simulation is emitter-local (EmitterPosition stays zero); the authored Matrix applies only to presentation.
    auto* parameters = uniforms.ptrw();
    std::fill_n(parameters, kLbPushConstantBytes, std::uint8_t{0});
    putWord(parameters, emitter.capacity);
    putWord(parameters + 4, step.spawnStart);
    putWord(parameters + 8, count);
    putFloat(parameters + 12, step.delta);
    putFloat(parameters + 16, step.time);
    putWord(parameters + 20, emitter.seed);
    putWord(parameters + 24, step.spawnTotal);
    putWord(parameters + 28, resourceOwner.worldFieldWords);
    putWord(parameters + 40, emitter.qualityTier);
    putWord(parameters + 44, resourceOwner.particleBase); // #278: ParticleBase, the pool slot's first particle
    const auto solve = constraints && constraints->ready() && emitter.constraints.enabled &&
        resourceOwner.constraintSolver.ready() && interpreterPipeline.is_valid();
    const auto constraintStep = GpuConstraintStep{emitter.capacity, emitter.customFloatStride, emitter.constraintSpawnTotal,
        static_cast<float>(localDelta)};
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
        device.compute_list_set_push_constant(list, uniforms, kLbPushConstantBytes);
    };
    const auto groups = (emitter.capacity + 63) / 64;
    // #212: the GPU decides the range from the installed Event Points (SpawnCount 0xffffffff from here).
    const auto eventSpawn = !traced && eventSpawnPipeline &&
        recordPrepareSpawn(device, list, *eventSpawnPipeline, emitter, resourceOwner, uniforms, count, interpreterPipeline);
    if (count != 0 || eventSpawn)
    {
        // #309: a host range takes one thread a spawn; a range decided on the GPU and a recorded frame (it counts every
        // slot) take one a slot.
        const auto range = gpuLiveOnly() && !eventSpawn && !traced;
        const auto spawnGroups = range ? (liberafx::gpu_batch::spawnThreads(count, emitter.capacity) + 63) / 64 : groups;
        device.compute_list_bind_uniform_set(list, resourceOwner.kernelResources[0].uniforms, 0);
        if (range) putWord(parameters + 32, liberafx::gpu_batch::kLbSpawnRangePass);
        beginPass();
        if (range) putWord(parameters + 32, 0);
        device.compute_list_dispatch(list, spawnGroups, 1, 1);
        countGpuDispatch(0, 1, 0, spawnGroups);
        device.compute_list_add_barrier(list);
    }
    if (solve)
    {
        // #108: Begin binds this step's spawns to their spawn ids and stores the step-start positions.
        recordConstraintBegin(device, list, *constraints, emitter.constraints, resourceOwner.constraintSolver, constraintStep);
        device.compute_list_bind_compute_pipeline(list, interpreterPipeline);
    }
    device.compute_list_bind_uniform_set(list, resourceOwner.kernelResources[1].uniforms, 0);
    beginPass();
    device.compute_list_dispatch(list, groups, 1, 1);
    countGpuDispatch(0, 1, 0, groups);
    device.compute_list_add_barrier(list);
    if (solve)
    {
        // Solve x (Substeps * Iterations) and Finish, so every later pass sees the constrained particles.
        recordConstraintSolve(device, list, *constraints, emitter.constraints, resourceOwner.constraintSolver, constraintStep);
        device.compute_list_bind_compute_pipeline(list, interpreterPipeline);
    }
    return true;
}

// GPU Model Renderer: the Render Graph outputs become the MultiMesh's instances, written straight
// into its GPU buffer by the shader SDK's gpu-model-instances kernel (no readback, no CPU copy).
auto recordModelInstances(RenderingDevice& device, const RID& shader, const RID& pipeline, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto* server = RenderingServer::get_singleton();
    if (!emitter.model || resourceOwner.multiMesh.is_null() || !server) return true;
    if (!resourceOwner.modelUniforms.is_valid())
    {
        const auto instances = server->multimesh_get_buffer_rd_rid(resourceOwner.multiMesh->get_rid());
        resourceOwner.modelParameters = device.uniform_buffer_create(kLbModelParameterBytes);
        if (!instances.is_valid() || !resourceOwner.modelParameters.is_valid()) return false;
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, resourceOwner.drawParticles())); // #250
        bindings.append(storageUniform(1, resourceOwner.renderOutputs));
        bindings.append(storageUniform(2, instances));
        bindings.append(storageUniform(3, resourceOwner.drawOrder()));
        auto parameters = Ref<RDUniform>{};
        parameters.instantiate();
        parameters->set_uniform_type(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER);
        parameters->set_binding(4);
        parameters->add_id(resourceOwner.modelParameters);
        bindings.append(parameters);
        resourceOwner.modelUniforms = device.uniform_set_create(bindings, shader, 0);
        if (!resourceOwner.modelUniforms.is_valid()) return false;
    }
    auto parameters = PackedByteArray{};
    if (parameters.resize(kLbModelParameterBytes) != OK) return false;
    parameters.fill(0);
    auto* data = parameters.ptrw();
    putWord(data, emitter.capacity);
    putWord(data + 4, emitter.renderStride);
    putWord(data + 8, resourceOwner.drawBase()); // #278 ParticleBase
    for (auto slot = 0u; slot < 4; ++slot) putWord(data + 16 + slot * 4, emitter.modelSlots[slot]);
    putWord(data + 32, emitter.modelSlots[4]);
    putWord(data + 36, emitter.modelSlots[5]);
    putWord(data + 40, resourceOwner.ordered() ? 1u : 0u); // MoreSlots.z: sorted
    // Rows 0-2: effect to host (affine); rows 3-5: its inverse's linear part (host model space to effect).
    const auto e = anchoredRows(emitter); // relative to the sort anchor, where the node sits (sort-order.md)
    const auto basis = Basis(Vector3(e[0], e[1], e[2]), Vector3(e[4], e[5], e[6]), Vector3(e[8], e[9], e[10]));
    const auto inverse = basis.inverse();
    for (auto index = 0u; index < 12; ++index) putFloat(data + 48 + index * 4, e[index]);
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column)
            putFloat(data + 96 + (row * 4 + column) * 4, static_cast<float>(inverse.rows[row][column]));
    if (device.buffer_update(resourceOwner.modelParameters, 0, kLbModelParameterBytes, parameters) != OK) return false;
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    device.compute_list_bind_compute_pipeline(list, pipeline);
    device.compute_list_bind_uniform_set(list, resourceOwner.modelUniforms, 0);
    dispatchInstances(device, list, resourceOwner.live, kLbLiveInstanceGroups, (emitter.capacity + 63) / 64);
    device.compute_list_end();
    return recordEmitterParameters(device, emitter) && recordLiveCommands(device, emitter);
}

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
