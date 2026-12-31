// GPU resources of one emitter on the shared interpreter: uniform sets, flow maps, World Fields,
// setup, and the recording of simulation, Render Graph and presentation passes.
#include "LiberaFxGodotGpuPool.h"
#include "LiberaFxGodotRaster.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotGpuEventSpawn.h"
#include "LiberaFxGodotGpuInstances.h"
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

auto storageUniform(std::int32_t binding, const RID& resource) -> Ref<RDUniform>
{
    return raster::uniform(RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, binding, resource);
}

auto verifyEmitterOwnership() -> bool
{
    auto config = EmitterConfig{};
    config.capacity = 4;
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
        ok = ok && !first.particles.is_valid() &&
            !first.kernelResources[0].storage.is_valid() && !first.outputTexture.is_valid();
        first.kernels[0].packet.ptrw()[0] = 99;
        ok = ok && config.kernels[0].packet[0] == 17;
        const auto firstTicket = gpu::captureGeneration(first.epoch);
        const auto firstScope = gpu::captureGeneration(first.scopeEpoch);
        auto sibling = Emitter(config);
        const auto& consumer = std::as_const(first).particleResources();
        ok = ok && sibling.visualId == 0 && !sibling.cleanup &&
            !sibling.particles.is_valid() && !sibling.publishUniforms.is_valid() &&
            sibling.kernels[0].packet[0] == 17 &&
            &consumer == &first.particleResources() && &consumer != &sibling.particleResources() &&
            sibling.epoch != first.epoch && sibling.scopeEpoch != first.scopeEpoch;
        auto moved = Emitter(std::move(first));
        ok = ok && !first.cleanup && first.visualId == 0 &&
            moved.visualId == 1 && firstTicket.isCurrent();
        auto replacement = make(2);
        replacement = std::move(moved);
        ok = ok && releases[2] == 1 && !moved.cleanup && moved.visualId == 0 &&
            replacement.visualId == 1 && replacement.capacity == 4;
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
    rid = raster::texture(device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT, {width, height}, samples);
    if (!rid.is_valid()) {
        return fail(error, "Could not upload Godot GPU FlowMap texture", Result::NotReady);
    }
    bytesUsed += bytes;
    return Result::Ok;
}

auto publishParticleTexture(RenderingDevice& device, const RID& pipeline, const Emitter& emitter) -> bool
{
    const auto& resourceOwner = emitter.particleResources();
    if (!gpu::generationOpen(resourceOwner.epoch) || !gpu::generationOpen(resourceOwner.scopeEpoch))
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
    putWord(parameters.ptrw() + 8, emitter.presentationColumns);
    putWord(parameters.ptrw() + 12, emitter.presentationStride);
    // The Render Graph output rows: floats per particle and RGBA32F texels per particle (0 = none).
    putWord(parameters.ptrw() + 16, resourceOwner.renderStorage.is_valid() ? emitter.renderStride : 0u);
    putWord(parameters.ptrw() + 20, (emitter.renderStride + 3u) / 4u);
    putWord(parameters.ptrw() + 24, resourceOwner.drawBase()); // #278: the particles drawn start here
    putWord(parameters.ptrw() + 28, emitter.particleLayout);
    device.compute_list_set_push_constant(list, parameters, 32);
    device.compute_list_dispatch(list, (emitter.capacity + 63) / 64, 1, 1);
    device.compute_list_end();
    return true;
}

auto samplerUniform(std::int32_t binding, const RID& sampler, const RID& texture) -> Ref<RDUniform>
{
    return raster::uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, binding, sampler, texture);
}

auto imageUniform(std::int32_t binding, const RID& texture) -> Ref<RDUniform>
{
    return raster::uniform(RenderingDevice::UNIFORM_TYPE_IMAGE, binding, texture);
}

auto packetRegisters(const PackedByteArray& packet) -> std::uint32_t
{
    return packet.size() >= kLbPacketHeaderBytes ? word(packet.ptr() + 16) : 0u;
}

auto uploadWorldFields(RenderingDevice& device, EmitterResources& resourceOwner) -> bool
{
    if (resourceOwner.worldFieldWords == 0) return true;
    if (resourceOwner.worldFieldWords > resourceOwner.worldFieldCapacity)
    {
        if (resourceOwner.worldFields.is_valid()) device.free_rid(resourceOwner.worldFields); // its uniform sets go with it
        resourceOwner.worldFieldCapacity = std::max({resourceOwner.worldFieldWords, resourceOwner.worldFieldCapacity * 2, 1024u});
        resourceOwner.worldFields = device.storage_buffer_create(resourceOwner.worldFieldCapacity * 4u);
        if (!resourceOwner.worldFields.is_valid()) { resourceOwner.worldFieldCapacity = 0; return false; }
        // GPU-written Point Set regions (#140) start zeroed; the uploads below never reach them.
        if (device.buffer_clear(resourceOwner.worldFields, 0, resourceOwner.worldFieldCapacity * 4u) != OK) return false;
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

// What the draws of an emitter need besides its particles.
static auto setupPresentation(RenderingDevice& device, const RID& publishShader, const RID& publishPipeline, Emitter& emitter, String& error) -> Result;

auto setupEmitter(RenderingDevice& device, const RID& publishShader, const RID& publishPipeline, Emitter& emitter, const Emitter* lender,
    String& error) -> Result
{
    auto& resourceOwner = emitter.particleResources();
    auto initial = PackedByteArray{};
    const auto bytes = emitter.capacity * emitter.particleStride();
    if (lender) // #562: it draws the particles of another emitter
    {
        const auto& owned = lender->particleResources();
        resourceOwner.borrowed = true;
        resourceOwner.particles = owned.particles;
        resourceOwner.drawnParticles = owned.drawnParticles;
        resourceOwner.particleBase = owned.particleBase;
        return setupPresentation(device, publishShader, publishPipeline, emitter, error);
    }
    if (initial.resize(bytes) != OK) {
        return fail(error, "Could not allocate Godot GPU particle staging storage", Result::InsufficientWork);
    }
    initial.fill(0);
    // One SSA register file shared by the Spawn and Update packets (the larger one decides).
    resourceOwner.registerCount = 1;
    for (const auto& kernel : emitter.kernels)
        resourceOwner.registerCount = std::max(resourceOwner.registerCount, packetRegisters(kernel.packet));
    // #278: a batchable system lives in a slot of the shared pool of its program content (LiberaFxGodotGpuPool.h).
    const auto pooled = gpu_runtime_detail::canPoolEmitter(emitter) &&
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
    resourceOwner.fieldMappingStorage = device.storage_buffer_create(kLbFieldMappingBytes, resourceOwner.fieldMappingData);
    if (!resourceOwner.fieldMappingStorage.is_valid())
    {
        return fail(error, "Could not allocate field mappings", Result::NotReady);
    }
    // #175: the Event Points copies (cleared before every frame's first step), or one zeroed copy for binding 5.
    resourceOwner.eventCopies = 0;
    for (const auto& publish : emitter.simulated().pointSetPublishes)
        if (gpu_point_set::eventKinds(publish.events) != 0) resourceOwner.eventCopies = std::max(resourceOwner.eventCopies, gpu_point_set::publishCopies(publish.events));
    const auto eventBytes = std::max(emitter.capacity * resourceOwner.eventCopies, 1u) * liberafx::gpu::kLbGpuFullParticleBytes;
    resourceOwner.events = device.storage_buffer_create(eventBytes);
    if (!resourceOwner.events.is_valid() || device.buffer_clear(resourceOwner.events, 0, eventBytes) != OK)
    {
        return fail(error, "Could not allocate GPU Event Points", Result::InsufficientWork);
    }
    resourceOwner.spawnState = createSpawnState(device, emitter); // #212
    if (!resourceOwner.spawnState.is_valid()) return fail(error, "Could not allocate the GPU spawn state", Result::InsufficientWork);
    for (auto index = std::size_t{}; index < emitter.kernels.size(); ++index) {
        auto& kernel = emitter.kernels[index];
        auto& resources = resourceOwner.kernelResources[index];
        resources.packetBytes = static_cast<std::uint32_t>(kernel.packet.size());
        if (resources.packetBytes == 0)
        {
            return fail(error, "LGPK packet storage size is unavailable", Result::NotReady);
        }
        resources.storage = device.storage_buffer_create(resources.packetBytes, kernel.packet);
        if (!resources.storage.is_valid()) {
            return fail(error, "Could not upload LGPK packet " + kernel.id, Result::NotReady);
        }
        kernel.packet.clear();
    }
    return setupPresentation(device, publishShader, publishPipeline, emitter, error);
}

static auto setupPresentation(RenderingDevice& device, const RID& publishShader, const RID& publishPipeline, Emitter& emitter, String& error) -> Result
{
    auto& resourceOwner = emitter.particleResources();
    // Render Graph: packet, registers and output rows; the list's passes use them (#574). Fixtures without a sprite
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
        if (!resourceOwner.renderStorage.is_valid() ||
            !gpu_detail::reserveGraph(device, resourceOwner.graphWork, emitter.capacity, renderRegisterCount))
        {
            return fail(error, "Could not allocate GPU Render Graph storage", Result::InsufficientWork);
        }
    }
    resourceOwner.renderOutputs = device.storage_buffer_create(static_cast<std::uint32_t>(renderBytes));
    if (!resourceOwner.renderOutputs.is_valid())
    {
        return fail(error, "Could not allocate GPU Render Graph outputs", Result::InsufficientWork);
    }
    const auto usage = RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT;
    if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage))
    {
        return fail(error, "GPU particle presentation requires RGBA32Float storage and sampling", Result::UnsupportedBinary);
    }
    emitter.presentationColumns = liberafx::gpu::gpuPresentationColumns(emitter.capacity, emitter.particleLayout,
        device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));
    emitter.presentationStride = liberafx::gpu::gpuPresentationStride(emitter.particleLayout);
    if (!emitter.presentationColumns) return fail(error, "GPU particle data exceeds this device's texture limits", Result::InsufficientWork);
    const auto height = (emitter.capacity + emitter.presentationColumns - 1u) / emitter.presentationColumns;
    resourceOwner.output = raster::texture(device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, usage,
        {emitter.presentationStride * emitter.presentationColumns, height});
    if (!resourceOwner.output.is_valid())
    {
        return fail(error, "Could not allocate GPU particle presentation texture", Result::InsufficientWork);
    }
    // Render Graph rows for the billboard material: ceil(stride / 4) texels per particle in the
    // same column layout as the particle state.
    const auto renderTexels = std::max(1u, (emitter.renderStride + 3u) / 4u);
    const auto renderWidth = std::uint64_t{renderTexels} * emitter.presentationColumns;
    if (renderWidth > std::uint64_t(device.limit_get(RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)))
    {
        return fail(error, "GPU Render Graph rows exceed this device's texture limits", Result::InsufficientWork);
    }
    resourceOwner.renderOutput = raster::texture(device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT,
        RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT,
        {static_cast<std::uint32_t>(renderWidth), (emitter.capacity + emitter.presentationColumns - 1u) / emitter.presentationColumns});
    if (!resourceOwner.renderOutput.is_valid() ||
        device.texture_clear(resourceOwner.renderOutput, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
    {
        return fail(error, "Could not allocate the GPU Render Graph presentation texture", Result::InsufficientWork);
    }
    if (!emitter.model && !emitter.nothing)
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
        custom.resize(static_cast<std::int64_t>(instances) * gpu::kLbSpriteChannelsBytes);
        custom.fill(0);
        resourceOwner.spriteCustom = device.storage_buffer_create(static_cast<std::uint32_t>(custom.size()), custom);
        resourceOwner.spriteChannels = raster::texture(device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT,
            RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
            RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT, {sprites::kLbInstancesPerRow * gpu::kLbSpriteChannelsRowCount, rows});
        if (!resourceOwner.spriteTimeline.is_valid() || !resourceOwner.spriteCustom.is_valid() ||
            !resourceOwner.spriteChannels.is_valid() ||
            device.texture_clear(resourceOwner.spriteChannels, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
            return fail(error, "Could not allocate the GPU sprite channels", Result::InsufficientWork);
    }
    if (const auto sorted = setupParticleSort(device, emitter, error); sorted != Result::Ok) return sorted; // #168
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(storageUniform(0, resourceOwner.drawParticles())); // #250: the presentation materials read
    bindings.append(imageUniform(1, resourceOwner.output));
    bindings.append(storageUniform(5, resourceOwner.renderOutputs));
    bindings.append(imageUniform(6, resourceOwner.renderOutput));
    resourceOwner.publishUniforms = device.uniform_set_create(bindings, publishShader, 0);
    if (!resourceOwner.publishUniforms.is_valid())
    {
        return fail(error, "Could not bind GPU particle presentation texture", Result::NotReady);
    }
    if (!publishParticleTexture(device, publishPipeline, emitter))
    {
        return fail(error, "Could not initialize GPU particle presentation", Result::NotReady);
    }
    return Result::Ok;
}

auto updateFieldMappings(Emitter& emitter, const SpawnableHost& host, Node3D* root, String& error) -> Result
{
    if (std::none_of(emitter.sceneDepthSlots.begin(), emitter.sceneDepthSlots.end(), [](bool slot) { return slot; })) return Result::Ok;
    auto& resourceOwner = emitter.particleResources();
    if (resourceOwner.fieldMappingData.size() < static_cast<std::int64_t>(kLbFieldMappingBytes)) return fail(error, "GPU field mappings are not allocated", Result::NotReady);
    // Scene Depth slots (W7c): the captured depth texture and Core's rows for it.
    ensureSceneDepthCapture(root ? root->get_viewport() : nullptr);
    float rows[16];
    const auto texture = sceneDepthRows(host, emitter.renderRows.data() + 16, rows) ? kLbSceneDepth().texture : RID{};
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
    {
        if (!emitter.sceneDepthSlots[slot]) continue;
        std::memcpy(resourceOwner.fieldMappingData.ptrw() + slot * sizeof rows, rows, sizeof rows);
        if (resourceOwner.flowMaps[slot] != texture) resourceOwner.flowMaps[slot] = texture;
    }
    return Result::Ok;
}

auto publishParticles(Emitter& emitter, SpawnableHost& host, String& error) -> Result
{
    auto& resourceOwner = emitter.particleResources();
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
    // #92: topologies are built in effect world and drawn under the coordinate basis only.
    for (auto index = std::size_t{}; index < resourceOwner.topologies.size() && index < emitter.topologyDraws.size(); ++index)
    {
        const auto& draw = emitter.topologyDraws[index];
        if (draw.surfaceSet >= 0) // #479
        {
            auto& topology = resourceOwner.topologies[index];
            auto edges = std::shared_ptr<const point_set::SurfaceEdges>{};
            const auto read = host.cpuSurfaceEdges(scopeOf(emitter.containerId, emitter.instanceId), static_cast<std::size_t>(draw.surfaceSet), edges);
            if (read != Result::Ok || !edges) return fail(error, "Could not read the surface of a GPU ribbon", read != Result::Ok ? read : Result::NotReady);
            if (edges != topology.surfaceEdges)
            {
                auto packed = std::vector<float>{};
                if (const auto result = point_set::packSurface(*edges, packed); result != Result::Ok)
                    return fail(error, "The surface of a GPU ribbon has too many points", result);
                if (topology.cornerRows.resize(static_cast<std::int64_t>(packed.size() * sizeof(float))) != OK)
                    return fail(error, "Could not stage the surface of a GPU ribbon", Result::InsufficientWork);
                std::memcpy(topology.cornerRows.ptrw(), packed.data(), packed.size() * sizeof(float));
                topology.surfaceEdges = std::move(edges);
                topology.surfaceStale = true;
            }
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

auto stepInput(const Emitter& emitter) -> gpu_work::ParticleStepInput
{
    auto input = gpu_work::ParticleStepInput{};
    static_assert(sizeof input == sizeof emitter.step->values); // one record, for C and for C++ (LbInteropGpuWork.cpp)
    std::memcpy(&input, &emitter.step->values, sizeof input);
    input.fieldMappings = nullptr; // the frame goes back before a step that is put off runs: staged, with the scene depth (stage)
    input.particleBase = emitter.particleResources().particleBase; // #278
    input.clearEvents = 0; // cleared already: nothing can be cleared inside a compute list
    input.spawnPerSlot = gpuLiveOnly() ? 0u : 1u;
    return input;
}

auto stepBuffers(const EmitterResources& resources, const GpuStepContext& context) -> std::array<RID, GivenStepBuffers>
{
    auto given = std::array<RID, GivenStepBuffers>{resources.particles, resources.registers,
        resources.worldFields.is_valid() ? resources.worldFields : context.emptyWorldFields, resources.kernelResources[0].storage,
        resources.kernelResources[1].storage};
    for (auto slot = 0u; slot < kLbMaxFlowResources; ++slot)
        given[GivenTextures + slot] = resources.flowMaps[slot].is_valid() ? resources.flowMaps[slot] : context.emptyField;
    given[GivenEvents] = resources.events;
    given[GivenSpawnState] = resources.spawnState;
    given[GivenFieldMappings] = resources.fieldMappingStorage;
    return given;
}

void countStepDispatches(const gpu_work::List& work) noexcept
{
    for (auto index = 0u; index < work.dispatchCount; ++index)
        if (work.dispatches[index].kernel == 0) countGpuDispatch(0, 1, 0, work.dispatches[index].groups[0]);
}

auto recordParticleStep(RenderingDevice& device, std::int64_t& list, const GpuStepContext& context, Emitter& emitter,
    const gpu_work::ParticleStepInput& input, gpu_work::ParticleStepPart part) -> bool
{
    auto& resources = emitter.particleResources();
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    gpu_work::addParticleStep(builder, input, kLbStepBuffers, part);
    const auto work = builder.view();
    if (work.dispatchCount == 0) return part == gpu_work::ParticleStepPart::Spawn; // without births
    const auto given = stepBuffers(resources, context);
    auto unused = RID{};
    resources.stepWork.sampler = context.sampler;
    countStepDispatches(work);
    return recordGpuWork(device, *context.programs, work, given.data(), static_cast<std::uint32_t>(given.size()), resources.stepWork,
        gpu_work::kLbUnbound, unused, nullptr, list);
}

auto recordParticleSimulation(RenderingDevice& device, std::int64_t& list, const GpuStepContext& context, Emitter& emitter, double elapsed,
    const GpuWorkPrograms* constraints, const GpuTopologyPipelines* topologies) -> bool
{
    auto& resources = emitter.particleResources();
    const auto input = stepInput(emitter);
    resources.eventsTaken = resources.eventsTaken || input.takeEvents != 0; // #212
    const auto record = [&](gpu_work::ParticleStepPart part) { return recordParticleStep(device, list, context, emitter, input, part); };
    if (!constraints || !constraints->ready() || !topologies || emitter.simulated().constraints.empty() || !resources.constraintSolver.ready())
        return record(gpu_work::ParticleStepPart::All);

    // #108: Begin binds this step's spawns to their spawn ids and stores the step-start positions; the first Constraint's
    // links are made there, where new particles stand at their birth (#469).
    const auto constraintStep = GpuConstraintStep{emitter.capacity, emitter.particleLayout, emitter.step->constraintTotal, input.spawnCount, input.deltaTime};
    const auto linkConstraint = [&](std::size_t constraint)
    {
        return recordConstraintLinks(device, list, *constraints, *topologies, *emitter.program, constraint, resources.constraintSolver,
            constraintStep, static_cast<float>(elapsed), emitter.topologyDraws, resources.topologies);
    };
    if (!record(gpu_work::ParticleStepPart::Spawn) ||
        !recordConstraintBegin(device, list, *constraints, *emitter.program, resources.constraintSolver, constraintStep) || !linkConstraint(0) ||
        !record(gpu_work::ParticleStepPart::Update))
        return false;
    // Each Constraint, a further one behind its links, so every later pass sees the constrained particles.
    for (auto constraint = std::size_t{}; constraint < emitter.program->constraints.size(); ++constraint)
        if ((constraint > 0 && !linkConstraint(constraint)) ||
            !recordConstraintSolve(device, list, *constraints, *emitter.program, constraint, resources.constraintSolver, constraintStep))
            return false;
    return true;
}

auto instancesInput(const Emitter& emitter) -> gpu_work::InstancesInput
{
    const auto& resources = emitter.particleResources();
    auto input = gpu_work::InstancesInput{};
    input.count = emitter.capacity;
    input.particleBase = resources.drawBase(); // #278
    input.particleLayout = emitter.particleLayout;
    input.outputStride = emitter.renderStride;
    input.sorted = resources.ordered() ? 1u : 0u;
    return input;
}

auto instanceBuffers(const EmitterResources& resources, const RID& instances) -> GpuInstanceBuffers
{
    auto buffers = GpuInstanceBuffers{};
    buffers.particles = resources.drawParticles(); // #250
    buffers.outputs = resources.renderOutputs;
    buffers.order = resources.drawOrder();
    buffers.instances = instances;
    if (resources.live.enabled) buffers.groups = resources.live.counts; // #295
    buffers.groupsOffset = kLbLiveInstanceGroups;
    return buffers;
}

// GPU Model Renderer: the Render Graph outputs become the MultiMesh's instances, written straight
// into its GPU buffer by the gpu-model-instances kernel (no readback, no CPU copy).
auto recordModelInstances(RenderingDevice& device, const GpuWorkPrograms& programs, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto* server = RenderingServer::get_singleton();
    if (!emitter.model || resourceOwner.multiMesh.is_null() || !server) return true;
    auto input = instancesInput(emitter);
    const auto slot = [&](std::size_t index) { return static_cast<std::int32_t>(emitter.modelSlots[index]); };
    input.position = slot(0);
    input.right = slot(1);
    input.up = slot(2);
    input.zAxis = slot(3);
    input.scale = slot(4);
    input.color = slot(5);
    // Rows 0-2: effect to host (affine); rows 3-5: its inverse's linear part (host model space to effect).
    const auto e = anchoredRows(emitter); // relative to the sort anchor, where the node sits (sort-order.md)
    const auto inverse = Basis(Vector3(e[0], e[1], e[2]), Vector3(e[4], e[5], e[6]), Vector3(e[8], e[9], e[10])).inverse();
    std::copy(e.begin(), e.end(), input.rows[0]);
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column) input.rows[3 + row][column] = static_cast<float>(inverse.rows[row][column]);
    return recordInstances(device, programs, gpu_work::Module::ModelInstances, input,
               instanceBuffers(resourceOwner, server->multimesh_get_buffer_rd_rid(resourceOwner.multiMesh->get_rid())), resourceOwner.instanceWork) &&
        recordEmitterParameters(device, emitter) && recordLiveCommands(device, emitter);
}

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
