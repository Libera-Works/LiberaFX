// #168 GPU per-particle sort in Godot (LiberaFxGodotGpuSort.h, docs/design/particle-sort.md).
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"

#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;

constexpr auto kLbSortKeysSlot = 2u; // GpuParticleSort.shader.json: Keys

auto GpuParticleSortResources::prepare(RenderingDevice& device, bool sorted, std::uint32_t count) -> bool
{
    size = sorted ? gpu_work::sortTableSize(count) : 0u;
    // The instance kernels' sets bind it once, so it has the full size from the start.
    order = buffers.get(device, static_cast<std::uint32_t>(gpu_work::Module::ParticleSort), kLbSortKeysSlot, 8, std::max(1u, size));
    return order.is_valid();
}

auto GpuParticleSortResources::record(RenderingDevice& device, const GpuWorkPrograms& programs, const RID& particles, const RID& outputs,
    gpu_work::SortInput& input, const float* rows) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    std::copy(rows, rows + 16, input.view);
    builder.reset();
    const auto keys = gpu_work::addParticleSort(builder, input, 0, 1);
    const RID given[]{particles, outputs};
    auto sorted = RID{};
    return keys != gpu_work::kLbUnbound && recordGpuWork(device, programs, builder.view(), given, 2, buffers, keys, sorted) && sorted == order;
}

} // namespace gpu_detail

namespace gpu_runtime_detail {
using namespace godot;
using namespace gpu_detail;

auto setupParticleSort(RenderingDevice& device, Emitter& emitter, String& error) -> Result
{
    auto& sort = emitter.particleResources().particleSort;
    const auto sorted = emitter.sortMode > 0 && emitter.sortMode < 5 && emitter.capacity > 1 && !emitter.metaball;
    if (!sort.prepare(device, sorted, emitter.capacity))
        return fail(error, "Could not allocate the GPU particle draw order", Result::InsufficientWork);
    if (emitter.model || emitter.metaball || emitter.withoutNode()) return Result::Ok;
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
    sort.buffers.release(device);
    sort.order = RID{};
    for (auto* resource : {&sort.drawnSlots, &sort.slotImage})
    {
        if (resource->is_valid()) device.free_rid(*resource);
        *resource = RID{};
    }
    sort.size = 0;
}

auto recordParticleSort(RenderingDevice& device, const GpuWorkPrograms& programs, Emitter& emitter) -> bool
{
    auto& resourceOwner = emitter.particleResources();
    auto& sort = resourceOwner.particleSort;
    if (sort.size == 0 || !sort.order.is_valid()) return true;
    if (!resourceOwner.renderOutputs.is_valid()) return false;
    auto input = gpu_work::SortInput{};
    input.count = emitter.capacity;
    input.particleBase = resourceOwner.drawBase(); // #278
    input.particleLayout = emitter.particleLayout;
    input.outputStride = emitter.renderStride;
    input.positionSlot = emitter.model ? emitter.modelSlots[0] : emitter.renderSlots[0];
    input.mode = emitter.sortMode;
    input.method = emitter.sortMethod;
    input.resolution = emitter.sortResolution;
    input.hasBox = emitter.bounds.present && emitter.bounds.fixed && !emitter.bounds.camera;
    std::copy_n(emitter.bounds.center.data(), 3, input.boxCenter);
    std::copy_n(emitter.bounds.extent.data(), 3, input.boxExtent);
    return sort.record(device, programs, resourceOwner.drawParticles(), resourceOwner.renderOutputs, input, emitter.renderRows.data());
}

#ifdef LIBERAFX_GODOT_TEST_HOOKS
auto testParticleSort(const PackedByteArray& particles, const PackedFloat32Array& outputs, const PackedFloat32Array& camera,
    std::uint32_t capacity, std::uint32_t stride, std::uint32_t positionOffset, std::uint32_t mode, PackedInt64Array& order,
    String& error, const PackedInt64Array* plan) -> Result
{
    auto* server = RenderingServer::get_singleton();
    auto* device = server ? server->create_local_rendering_device() : nullptr;
    if (!device) return fail(error, "No local RenderingDevice", Result::NotReady);
    if (capacity < 2 || camera.size() != 6 || particles.size() != static_cast<std::int64_t>(capacity) * liberafx::gpu::kLbGpuFullParticleBytes ||
        outputs.size() != static_cast<std::int64_t>(capacity) * stride)
    {
        memdelete(device);
        return fail(error, "Invalid particle sort case", Result::InvalidArgument);
    }
    auto programs = GpuWorkPrograms{};
    auto result = programs.create(*device, gpu_work::Module::ParticleSort, error);
    auto outputBytes = PackedByteArray{};
    outputBytes.resize(outputs.size() * 4);
    std::memcpy(outputBytes.ptrw(), outputs.ptr(), outputBytes.size());
    const auto particleBuffer = device->storage_buffer_create(static_cast<std::uint32_t>(particles.size()), particles);
    const auto outputBuffer = device->storage_buffer_create(static_cast<std::uint32_t>(outputBytes.size()), outputBytes);
    auto input = gpu_work::SortInput{};
    input.count = capacity;
    input.particleLayout = liberafx::gpu::kLbGpuFullParticleLayout;
    input.outputStride = stride;
    input.positionSlot = positionOffset;
    input.mode = mode;
    // #226 a Cells / Buckets case brings its plan.
    auto words = std::array<std::uint32_t, gpu_work::kLbSortPlanWords>{};
    if (plan && plan->size() == std::int64_t(words.size()))
    {
        for (auto index = std::size_t{}; index < words.size(); ++index) words[index] = std::uint32_t((*plan)[index]);
        input.plan = words.data();
    }
    const float rows[16]{1, 0, camera[3], camera[0], 0, 1, camera[4], camera[1], 0, 0, camera[5], camera[2], 0, 0, 0, 1};
    auto sort = GpuParticleSortResources{};
    if (result == Result::Ok && !sort.prepare(*device, true, capacity)) result = fail(error, "Could not allocate the order", Result::InsufficientWork);
    // Twice: the buffers are kept, and what they held before must not matter.
    for (auto round = 0; result == Result::Ok && round < 2; ++round)
    {
        if (!sort.record(*device, programs, particleBuffer, outputBuffer, input, rows))
        {
            result = fail(error, "Could not record the particle sort", Result::NotReady);
            break;
        }
        device->submit();
        device->sync();
        const auto table = device->buffer_get_data(sort.order);
        const auto before = order;
        order.clear();
        for (auto rank = 0u; rank < sort.size; ++rank)
        {
            auto slot = std::uint32_t{};
            std::memcpy(&slot, table.ptr() + rank * 8 + 4, 4);
            if (slot < capacity) order.push_back(slot);
        }
        if (round == 1 && before != order) result = fail(error, "The second sort with the same buffers differs", Result::NotReady);
    }
    // A list may use one shader with two sets of buffers in turn: neither set may push the other out.
    if (result == Result::Ok)
    {
        const auto& shader = programs.shaders[0];
        auto one = std::vector<RID>{particleBuffer, outputBuffer, sort.order, RID{}, RID{}, RID{}}, two = one;
        std::swap(two[0], two[1]);
        const auto first = sort.buffers.uniforms(*device, shader, one), second = sort.buffers.uniforms(*device, shader, two);
        if (!first.is_valid() || !second.is_valid() || first == second || !device->uniform_set_is_valid(first) ||
            sort.buffers.uniforms(*device, shader, one) != first || sort.buffers.uniforms(*device, shader, two) != second)
            result = fail(error, "Two sets of one shader are not both kept", Result::NotReady);
    }
    releaseParticleSort(*device, sort);
    for (const auto& buffer : {particleBuffer, outputBuffer})
        if (buffer.is_valid()) device->free_rid(buffer);
    releaseSharedCompute(*device); // this device's programs, before it goes
    memdelete(device);
    return result;
}
#endif

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
