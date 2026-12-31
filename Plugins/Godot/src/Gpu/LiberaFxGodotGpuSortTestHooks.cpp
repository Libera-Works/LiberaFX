// Verification only: one particle sort on a device of its own. Compiled with LIBERAFX_GODOT_TEST_HOOKS alone.
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"

#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/classes/rendering_server.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {
namespace gpu_runtime_detail {
using namespace godot;
using namespace gpu_detail;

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

} // namespace gpu_runtime_detail
} // namespace liberafx::godot_adapter
