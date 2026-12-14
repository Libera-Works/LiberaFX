// #168 GPU per-particle sort in Godot (LiberaFxGodotGpuSort.h, docs/design/particle-sort.md).
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuParticleSort.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;

auto GpuParticleSortPipelines::create(RenderingDevice& device, String& error) -> Result
{
    if (ready()) return Result::Ok;
    const char* sources[] = {liberafx::gpu::shaders::kLbGpuParticleSortKeys, liberafx::gpu::shaders::kLbGpuParticleSortStep};
    const char* names[] = {"GPU particle sort Keys", "GPU particle sort Step"};
    for (auto index = 0u; index < Count; ++index)
    {
        auto source = Ref<RDShaderSource>{};
        source.instantiate();
        source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, sources[index]);
        const auto spirv = device.shader_compile_spirv_from_source(source);
        if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE).is_empty())
            return fail(error, String("Godot could not compile the ") + names[index] + (spirv.is_null() ? String{} :
                ": " + spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE)), Result::NotReady);
        shaders[index] = device.shader_create_from_spirv(spirv, String("LiberaFX ") + names[index]);
        pipelines[index] = shaders[index].is_valid() ? device.compute_pipeline_create(shaders[index]) : RID{};
        if (!pipelines[index].is_valid())
            return fail(error, String("Godot could not create the ") + names[index], Result::NotReady);
    }
    return Result::Ok;
}

void GpuParticleSortPipelines::release(RenderingDevice& device)
{
    for (auto index = 0u; index < Count; ++index)
    {
        if (pipelines[index].is_valid()) device.free_rid(pipelines[index]);
        if (shaders[index].is_valid()) device.free_rid(shaders[index]);
        pipelines[index] = shaders[index] = RID{};
    }
}
} // namespace gpu_detail

namespace gpu_runtime_detail {
using namespace godot;
using namespace gpu_detail;

auto sortTableSize(std::uint32_t capacity) -> std::uint32_t
{
    auto size = 1u;
    while (size < capacity) size <<= 1;
    return size;
}

auto setupParticleSort(RenderingDevice& device, Emitter& emitter, String& error) -> Result
{
    auto& sort = emitter.particleResources().particleSort;
    const auto sorted = emitter.sortMode > 0 && emitter.sortMode < 5 && emitter.capacity > 1 && !emitter.metaball;
    sort.size = sorted ? sortTableSize(emitter.capacity) : 0u;
    auto zero = PackedByteArray{};
    zero.resize(static_cast<std::int64_t>(std::max(1u, sort.size)) * 8);
    zero.fill(0);
    sort.order = device.storage_buffer_create(static_cast<std::uint32_t>(zero.size()), zero);
    if (!sort.order.is_valid()) return fail(error, "Could not allocate the GPU particle draw order", Result::InsufficientWork);
    if (emitter.model || emitter.metaball || emitter.decal) return Result::Ok;
    // A sprite: the slot each quad instance draws and its R32F copy (sprites::kLbInstancesPerRow per row).
    const auto instances = std::max(1u, emitter.capacity * std::max(1u, spriteParts(emitter)));
    auto slots = PackedByteArray{};
    slots.resize(static_cast<std::int64_t>(instances) * 4);
    slots.fill(0);
    sort.drawnSlots = device.storage_buffer_create(static_cast<std::uint32_t>(slots.size()), slots);
    auto format = Ref<RDTextureFormat>{};
    format.instantiate();
    format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    format->set_format(RenderingDevice::DATA_FORMAT_R32_SFLOAT);
    format->set_width(sprites::kLbInstancesPerRow);
    format->set_height(static_cast<std::uint32_t>(sprites::channelRows(instances)));
    format->set_depth(1);
    format->set_array_layers(1);
    format->set_mipmaps(1);
    format->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    sort.slotImage = device.texture_create(format, view);
    if (!sort.drawnSlots.is_valid() || !sort.slotImage.is_valid() ||
        device.texture_clear(sort.slotImage, Color(0, 0, 0, 0), 0, 1, 0, 1) != OK)
        return fail(error, "Could not allocate the GPU sprite drawn slots", Result::InsufficientWork);
    return Result::Ok;
}

void releaseParticleSort(RenderingDevice& device, GpuParticleSortResources& sort)
{
    if (sort.slotTexture.is_valid()) sort.slotTexture->set_texture_rd_rid(RID{});
    for (auto& set : sort.uniforms)
    {
        if (set.is_valid() && device.uniform_set_is_valid(set)) device.free_rid(set);
        set = RID{};
    }
    for (auto* resource : {&sort.order, &sort.drawnSlots, &sort.slotImage})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
    sort.size = 0;
}

// The Keys pass and the bitonic Step passes over a table of size entries, in one compute list. camera: position xyz,
// then forward xyz (effect space, the Render View).
auto recordSortPasses(RenderingDevice& device, const GpuParticleSortPipelines& pipelines,
    const std::array<RID, GpuParticleSortPipelines::Count>& uniforms, std::uint32_t capacity, std::uint32_t stride,
    std::uint32_t positionOffset, std::uint32_t mode, std::uint32_t size, const float camera[6]) -> bool
{
    auto push = PackedByteArray{};
    if (push.resize(kLbParticleSortPushBytes) != OK) return false;
    push.fill(0);
    auto* data = push.ptrw();
    // Capacity; Info (stride, position offset, mode, table size); Pass (j, k); Camera[0] position, Camera[1] forward.
    putWord(data, capacity);
    putWord(data + 16, stride);
    putWord(data + 20, positionOffset);
    putWord(data + 24, mode);
    putWord(data + 28, size);
    for (auto lane = 0u; lane < 3; ++lane)
    {
        putFloat(data + 48 + lane * 4, camera[lane]);
        putFloat(data + 64 + lane * 4, camera[3 + lane]);
    }
    const auto groups = (size + 63) / 64;
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[GpuParticleSortPipelines::Keys]);
    device.compute_list_bind_uniform_set(list, uniforms[GpuParticleSortPipelines::Keys], 0);
    device.compute_list_set_push_constant(list, push, kLbParticleSortPushBytes);
    device.compute_list_dispatch(list, groups, 1, 1);
    device.compute_list_add_barrier(list);
    device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[GpuParticleSortPipelines::Step]);
    device.compute_list_bind_uniform_set(list, uniforms[GpuParticleSortPipelines::Step], 0);
    // log2(N)(log2(N)+1)/2 compare-exchange passes of the bitonic network.
    for (auto k = 2u; k <= size; k <<= 1)
        for (auto j = k >> 1; j > 0; j >>= 1)
        {
            putWord(data + 32, j);
            putWord(data + 36, k);
            device.compute_list_set_push_constant(list, push, kLbParticleSortPushBytes);
            device.compute_list_dispatch(list, groups, 1, 1);
            device.compute_list_add_barrier(list);
        }
    device.compute_list_end();
    return true;
}

auto createSortUniforms(RenderingDevice& device, const GpuParticleSortPipelines& pipelines, const RID& particles,
    const RID& outputs, const RID& order, std::array<RID, GpuParticleSortPipelines::Count>& uniforms) -> bool
{
    for (auto kernel = 0u; kernel < GpuParticleSortPipelines::Count; ++kernel)
    {
        if (uniforms[kernel].is_valid()) continue;
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, particles));
        bindings.append(storageUniform(1, outputs));
        bindings.append(storageUniform(2, order));
        uniforms[kernel] = device.uniform_set_create(bindings, pipelines.shaders[kernel], 0);
        if (!uniforms[kernel].is_valid()) return false;
    }
    return true;
}

auto recordParticleSort(RenderingDevice& device, const GpuParticleSortPipelines& pipelines, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto& sort = resourceOwner.particleSort;
    if (sort.size == 0 || !sort.order.is_valid()) return true;
    if (!pipelines.ready() || !resourceOwner.renderOutputs.is_valid() ||
        !createSortUniforms(device, pipelines, resourceOwner.particles, resourceOwner.renderOutputs, sort.order, sort.uniforms))
        return false;
    // The Render View (row-major, columns Right, Up, Forward, Position).
    const auto& view = emitter.renderRows;
    const float camera[6]{view[3], view[7], view[11], view[2], view[6], view[10]};
    return recordSortPasses(device, pipelines, sort.uniforms, emitter.capacity, emitter.renderStride,
        emitter.model ? emitter.modelSlots[0] : emitter.renderSlots[0], emitter.sortMode, sort.size, camera);
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto testParticleSort(const PackedByteArray& particles, const PackedFloat32Array& outputs, const PackedFloat32Array& camera,
    std::uint32_t capacity, std::uint32_t stride, std::uint32_t positionOffset, std::uint32_t mode, PackedInt64Array& order,
    String& error) -> Result
{
    auto* server = RenderingServer::get_singleton();
    auto* device = server ? server->create_local_rendering_device() : nullptr;
    if (!device) return fail(error, "No local RenderingDevice", Result::NotReady);
    if (capacity < 2 || camera.size() != 6 || particles.size() != static_cast<std::int64_t>(capacity) * kLbParticleStride ||
        outputs.size() != static_cast<std::int64_t>(capacity) * stride)
    {
        memdelete(device);
        return fail(error, "Invalid particle sort case", Result::InvalidArgument);
    }
    auto pipelines = GpuParticleSortPipelines{};
    auto result = pipelines.create(*device, error);
    const auto size = sortTableSize(capacity);
    auto outputBytes = PackedByteArray{};
    outputBytes.resize(outputs.size() * 4);
    std::memcpy(outputBytes.ptrw(), outputs.ptr(), outputBytes.size());
    auto zero = PackedByteArray{};
    zero.resize(static_cast<std::int64_t>(size) * 8);
    zero.fill(0);
    const auto particleBuffer = device->storage_buffer_create(static_cast<std::uint32_t>(particles.size()), particles);
    const auto outputBuffer = device->storage_buffer_create(static_cast<std::uint32_t>(outputBytes.size()), outputBytes);
    const auto orderBuffer = device->storage_buffer_create(static_cast<std::uint32_t>(zero.size()), zero);
    auto uniforms = std::array<RID, GpuParticleSortPipelines::Count>{};
    const float view[6]{camera[0], camera[1], camera[2], camera[3], camera[4], camera[5]};
    if (result == Result::Ok && (!createSortUniforms(*device, pipelines, particleBuffer, outputBuffer, orderBuffer, uniforms) ||
            !recordSortPasses(*device, pipelines, uniforms, capacity, stride, positionOffset, mode, size, view)))
        result = fail(error, "Could not record the particle sort", Result::NotReady);
    if (result == Result::Ok)
    {
        device->submit();
        device->sync();
        const auto table = device->buffer_get_data(orderBuffer);
        order.clear();
        for (auto rank = 0u; rank < size; ++rank)
        {
            auto slot = std::uint32_t{};
            std::memcpy(&slot, table.ptr() + rank * 8 + 4, 4);
            if (slot < capacity) order.push_back(slot);
        }
    }
    for (auto& set : uniforms)
        if (set.is_valid()) device->free_rid(set);
    for (const auto& buffer : {particleBuffer, outputBuffer, orderBuffer})
        if (buffer.is_valid()) device->free_rid(buffer);
    pipelines.release(*device);
    memdelete(device);
    return result;
}
#endif

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
