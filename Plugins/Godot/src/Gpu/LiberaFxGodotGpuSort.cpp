// #168 GPU per-particle sort in Godot (LiberaFxGodotGpuSort.h, docs/design/particle-sort.md).
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "Shaders/LiberaGpuParticleSort.h"

#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;


auto GpuParticleSortResources::prepare(RenderingDevice& device, bool sorted, std::uint32_t count) -> bool
{
    size = sorted ? gpu_work::sortTableSize(count) : 0u;
    // The instance kernels' sets bind it once, so it has the full size from the start.
    order = buffers.get(device, gpu_work::Module::ParticleSort, gpu::shaders::GpuParticleSortSlot::Keys, 8, std::max(1u, size));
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

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
