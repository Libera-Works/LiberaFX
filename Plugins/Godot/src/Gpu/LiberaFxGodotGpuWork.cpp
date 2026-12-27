// #574 the executor of Core's GPU work lists (LiberaFxGodotGpuWork.h).
#include "LiberaFxGodotGpuWork.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"

#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;

namespace {
constexpr auto kLbStandInModule = 0xffffffffu; // the name of the buffer for bindings that a kernel does not read

auto refuse(const char* what) -> bool
{
    UtilityFunctions::push_error("LiberaFX: a GPU work list asks for ", what, ".");
    return false;
}

auto moduleOf(gpu_work::Module module) -> const GpuWorkModule&
{
    static const GpuWorkModule* const modules[]{&gpuParticleSortModule()}; // in the order of gpu_work::Module
    return *modules[static_cast<std::uint32_t>(module)];
}
} // namespace

auto GpuWorkPrograms::create(RenderingDevice& device, gpu_work::Module module, String& error) -> Result
{
    if (ready()) return Result::Ok;
    const auto& known = moduleOf(module);
    auto madeShaders = std::vector<RID>(known.kernelCount), madePipelines = std::vector<RID>(known.kernelCount);
    for (auto index = 0u; index < known.kernelCount; ++index)
        if (!sharedCompute(device, known.kernels[index].source, known.kernels[index].name, madeShaders[index], madePipelines[index], error))
            return Result::NotReady;
    shaders = std::move(madeShaders);
    pipelines = std::move(madePipelines);
    return Result::Ok;
}

auto GpuKeptBuffers::get(RenderingDevice& device, std::uint32_t module, std::uint32_t slot, std::uint32_t stride, std::uint32_t count) -> RID
{
    auto bytes = std::uint64_t{stride} * std::max(1u, count);
    auto found = std::find_if(kept.begin(), kept.end(), [&](const Buffer& item) { return item.module == module && item.slot == slot; });
    if (found != kept.end() && found->bytes >= bytes) return found->buffer;
    if (found != kept.end())
    {
        auto larger = std::uint64_t{16};
        while (larger < bytes) larger <<= 1;
        bytes = larger;
    }
    if (bytes > 0xffffffffu) return RID{};
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(bytes)) != OK) return RID{};
    zero.fill(0);
    const auto made = device.storage_buffer_create(static_cast<std::uint32_t>(bytes), zero);
    if (!made.is_valid()) return RID{};
    if (found == kept.end())
        kept.push_back({module, slot, bytes, made});
    else
    {
        // The sets that name the old buffer go with it.
        const auto gone = std::remove_if(sets.begin(), sets.end(), [&](const Set& item) {
            if (std::find(item.buffers.begin(), item.buffers.end(), found->buffer) == item.buffers.end()) return false;
            if (device.uniform_set_is_valid(item.set)) device.free_rid(item.set);
            return true;
        });
        sets.erase(gone, sets.end());
        device.free_rid(found->buffer);
        found->bytes = bytes;
        found->buffer = made;
    }
    return made;
}

auto GpuKeptBuffers::uniforms(RenderingDevice& device, const RID& shader, std::vector<RID>& buffers) -> RID
{
    for (auto& buffer : buffers)
        if (!buffer.is_valid()) buffer = get(device, kLbStandInModule, 0, 16, 1);
    const auto found = std::find_if(sets.begin(), sets.end(), [&](const Set& item) { return item.shader == shader && item.buffers == buffers; });
    if (found != sets.end() && device.uniform_set_is_valid(found->set)) return found->set;
    // A set goes with any of its buffers, also one that is not ours.
    sets.erase(std::remove_if(sets.begin(), sets.end(), [&](const Set& item) { return !device.uniform_set_is_valid(item.set); }), sets.end());
    auto bindings = TypedArray<RDUniform>{};
    for (auto slot = std::size_t{}; slot < buffers.size(); ++slot)
        bindings.append(gpu_runtime_detail::storageUniform(static_cast<std::int32_t>(slot), buffers[slot]));
    const auto made = device.uniform_set_create(bindings, shader, 0);
    if (made.is_valid()) sets.push_back({shader, made, buffers});
    return made;
}

void GpuKeptBuffers::release(RenderingDevice& device)
{
    for (auto& item : sets)
        if (device.uniform_set_is_valid(item.set)) device.free_rid(item.set);
    for (auto& item : kept) device.free_rid(item.buffer);
    sets.clear();
    kept.clear();
}

auto recordGpuWork(RenderingDevice& device, const GpuWorkPrograms& programs, const gpu_work::List& work, const RID* given,
    std::uint32_t givenCount, GpuKeptBuffers& kept, std::uint32_t result, RID& resultBuffer) -> bool
{
    if (work.dispatchCount == 0 || !programs.ready()) return false;
    if (work.repeatCount != 0) return refuse("a repeat");
    if (work.readbackCount != 0) return refuse("a read-back");
    const auto& module = moduleOf(static_cast<gpu_work::Module>(work.dispatches[0].module));
    // All buffers first: one that grows takes its sets along, and contents cannot be uploaded inside a compute list.
    auto& buffers = kept.listBuffers; // reused: a RID is not a plain number here, each copy and comparison is a call into the engine
    buffers.clear();
    for (auto index = 0u; index < work.resourceCount; ++index)
    {
        const auto& resource = work.resources[index];
        const auto own = resource.external == gpu_work::kLbUnbound;
        if (resource.kind != 0) return refuse("a resource that this executor does not know");
        if (!own && resource.clear != 0) return refuse("the clearing of a buffer that is not its own");
        if (!own && resource.external >= givenCount) return false;
        buffers.push_back(own ? kept.get(device, resource.module, resource.slot, resource.stride, resource.count) : given[resource.external]);
        if (!buffers.back().is_valid()) return false;
        if (own && resource.clear != 0 && device.buffer_clear(buffers[index], 0, resource.stride * resource.count) != OK) return false;
        if (!own || resource.dataSize == 0) continue;
        if (kept.upload.size() < resource.dataSize && kept.upload.resize(resource.dataSize) != OK) return false;
        std::memcpy(kept.upload.ptrw(), work.data + resource.dataOffset, resource.dataSize);
        if (device.buffer_update(buffers[index], 0, resource.dataSize, kept.upload) != OK) return false;
    }
    // The dispatches of a run have one kernel and one set: all steps of an exact sort are one.
    const auto continues = [&](std::uint32_t index) {
        const auto* now = &work.dispatches[index];
        return index > 0 && now[0].kernel == now[-1].kernel && now[0].bindings == now[-1].bindings;
    };
    auto& sets = kept.listSets;
    auto& bound = kept.bound;
    sets.clear();
    bound.resize(module.resources);
    for (auto index = 0u; index < work.dispatchCount; ++index)
    {
        const auto& dispatch = work.dispatches[index];
        if (dispatch.indirect != gpu_work::kLbUnbound) return refuse("an indirect dispatch");
        if (dispatch.module != work.dispatches[0].module || dispatch.kernel >= programs.shaders.size() || dispatch.constantsSize != module.constantsSize)
            return false;
        if (continues(index)) continue;
        for (auto slot = 0u; slot < module.resources; ++slot)
        {
            const auto resource = work.bindings[dispatch.bindings + slot];
            bound[slot] = resource == gpu_work::kLbUnbound ? RID{} : buffers[resource];
        }
        sets.push_back(kept.uniforms(device, programs.shaders[dispatch.kernel], bound));
        if (!sets.back().is_valid()) return false;
    }
    auto& push = kept.push;
    if (push.size() != module.constantsSize && push.resize(module.constantsSize) != OK) return false;
    auto* pushed = push.ptrw(); // once: this too is a call into the engine
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    for (auto index = 0u, run = 0u; index < work.dispatchCount; ++index)
    {
        const auto& dispatch = work.dispatches[index];
        const auto* before = index > 0 ? &work.dispatches[index - 1] : nullptr;
        // The dispatches of one step never read what another of them writes.
        if (before && (before->stage != dispatch.stage || before->step != dispatch.step)) device.compute_list_add_barrier(list);
        if (!before || before->kernel != dispatch.kernel) device.compute_list_bind_compute_pipeline(list, programs.pipelines[dispatch.kernel]);
        if (!continues(index)) device.compute_list_bind_uniform_set(list, sets[run++], 0);
        std::memcpy(pushed, work.data + dispatch.constants, module.constantsSize);
        device.compute_list_set_push_constant(list, push, module.constantsSize);
        device.compute_list_dispatch(list, dispatch.groups[0], dispatch.groups[1], dispatch.groups[2]);
    }
    device.compute_list_end();
    if (result != gpu_work::kLbUnbound) resultBuffer = buffers[result];
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
