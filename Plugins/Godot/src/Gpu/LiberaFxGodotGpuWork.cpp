// #574 the executor of Core's GPU work lists (LiberaFxGodotGpuWork.h).
#include "LiberaFxGodotGpuWork.h"
#include "LiberaFxGodotRaster.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotShaderCache.h"
#include "liberafx/engine/Gpu/LbReadbacks.h"

#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;

namespace {
constexpr auto kLbPushConstantBytes = 128u; // GlslDialect.PushConstantLimit: more is a uniform buffer after the module's buffers
constexpr auto kLbStandInModule = 0xffffffffu; // the name of the buffer for bindings that a kernel does not read

auto refuse(const char* what) -> bool
{
    UtilityFunctions::push_error("LiberaFX: a GPU work list asks for ", what, ".");
    return false;
}

// nullptr: nothing in Godot asks for this module.
auto moduleOf(std::uint32_t module) -> const GpuWorkModule*
{
    static const auto modules = [] {
        auto known = std::array<const GpuWorkModule*, static_cast<std::size_t>(gpu_work::Module::Fluid3DLightPoints) + 1>{};
        const auto add = [&](gpu_work::Module name, const GpuWorkModule& value) { known[static_cast<std::size_t>(name)] = &value; };
        add(gpu_work::Module::ParticleSort, gpuParticleSortModule());
        add(gpu_work::Module::InstanceParameters, gpuParametersModule());
        add(gpu_work::Module::SpriteInstances, gpuSpriteModule());
        add(gpu_work::Module::ModelInstances, gpuModelModule());
        add(gpu_work::Module::RenderGraph, gpuRenderModule());
        add(gpu_work::Module::RenderGraphBatch, gpuRenderBatchModule());
        add(gpu_work::Module::PointSetParticles, gpuPointSetParticlesModule());
        add(gpu_work::Module::PointSetTopology, gpuPointSetTopologyModule());
        add(gpu_work::Module::PointSetInstall, gpuPointSetInstallModule());
        add(gpu_work::Module::Constraint, gpuConstraintModule());
        add(gpu_work::Module::FieldReduce, gpuFieldReduceModule());
        add(gpu_work::Module::FieldGather, gpuFieldGatherModule());
        add(gpu_work::Module::Topology, gpuTopologyModule());
        add(gpu_work::Module::TopologyJoined, gpuTopologyJoinedModule());
        add(gpu_work::Module::TopologyCustom, gpuTopologyCustomModule());
        add(gpu_work::Module::TopologyInterpolate, gpuTopologyInterpolateModule());
        add(gpu_work::Module::TopologyRender, gpuTopologyRenderModule());
        add(gpu_work::Module::TopologySurface, gpuTopologySurfaceModule());
        add(gpu_work::Module::DrawBox, gpuDrawBoxModule());
        add(gpu_work::Module::StripBox, gpuStripBoxModule());
        add(gpu_work::Module::Metaball, gpuMetaballModule());
        add(gpu_work::Module::ParticleBlend, gpuParticleBlendModule());
        add(gpu_work::Module::Reach, gpuReachModule());
        add(gpu_work::Module::Particles, gpuParticleModule());
        add(gpu_work::Module::FakeLightRows, fakeLightRowsModule());
        add(gpu_work::Module::Fluid3D, fluid3DModule());
        add(gpu_work::Module::Fluid3DSurfaceEvents, fluid3DSurfaceEventsModule());
        add(gpu_work::Module::Fluid3DVolumeTexture, fluid3DTextureModule());
        add(gpu_work::Module::Fluid2D, fluidModule());
        add(gpu_work::Module::Fluid3DLight, fluid3DLightModule());
        add(gpu_work::Module::Fluid3DLightPoints, fluid3DLightPointsModule());
        add(gpu_work::Module::Procedural, proceduralModule());
        add(gpu_work::Module::LiveInstances, gpuLiveModule());
        add(gpu_work::Module::MirroredModels, gpuMirroredModule());
        return known;
    }();
    return module < modules.size() ? modules[module] : nullptr;
}
} // namespace

auto GpuWorkPrograms::create(RenderingDevice& device, gpu_work::Module name, String& error, std::uint32_t kernels, const GpuWorkKernel* first) -> Result
{
    const auto* found = moduleOf(static_cast<std::uint32_t>(name));
    if (!found) return Result::NotReady;
    module = name;
    const auto& known = *found;
    shaders.resize(known.kernelCount);
    pipelines.resize(known.kernelCount);
    for (auto index = 0u; index < known.kernelCount; ++index)
    {
        const auto& kernel = index == 0 && first ? *first : known.kernels[index];
        if ((kernels >> index & 1u) != 0 && !pipelines[index].is_valid() &&
            !sharedCompute(device, kernel.source, kernel.name, shaders[index], pipelines[index], error))
        {
            pipelines.clear();
            shaders.clear();
            return Result::NotReady;
        }
    }
    return Result::Ok;
}

auto GpuKeptBuffers::numbered(RenderingDevice& device, std::uint32_t module, std::uint32_t slot, std::uint32_t stride, std::uint32_t count) -> RID
{
    auto bytes = std::uint64_t{stride} * std::max(1u, count);
    auto found = std::find_if(kept.begin(), kept.end(), [&](const Buffer& item) { return item.module == module && item.slot == slot; });
    if (found != kept.end() && (found->lent || found->bytes >= bytes)) return found->bytes >= bytes ? found->buffer : RID{};
    if (found != kept.end())
    {
        auto larger = std::uint64_t{16};
        while (larger < bytes) larger <<= 1;
        bytes = larger;
    }
    if (bytes > 0xffffffffu) return RID{};
    const auto made = device.storage_buffer_create(static_cast<std::uint32_t>(bytes));
    if (!made.is_valid()) return RID{};
    if (found == kept.end())
        kept.push_back({module, slot, bytes, made, false});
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

void GpuKeptBuffers::lendNumbered(std::uint32_t module, std::uint32_t slot, std::uint64_t bytes, const RID& buffer)
{
    auto found = std::find_if(kept.begin(), kept.end(), [&](const Buffer& item) { return item.module == module && item.slot == slot; });
    if (found == kept.end()) kept.push_back({module, slot, bytes, buffer, true});
    else if (found->lent)
    {
        found->bytes = bytes;
        found->buffer = buffer;
    }
}

auto GpuKeptBuffers::constants(RenderingDevice& device, std::uint32_t module, std::uint32_t number, const std::uint8_t* values, std::uint32_t bytes) -> RID
{
    auto found = std::find_if(uniformBuffers.begin(), uniformBuffers.end(),
        [&](const Constants& item) { return item.module == module && item.number == number && item.values.size() == bytes; });
    if (found != uniformBuffers.end() && std::memcmp(found->values.data(), values, bytes) == 0) return found->buffer;
    if (found == uniformBuffers.end())
    {
        auto contents = PackedByteArray{};
        if (contents.resize(bytes) != OK) return RID{};
        std::memcpy(contents.ptrw(), values, bytes);
        const auto made = device.uniform_buffer_create(bytes, contents);
        if (made.is_valid()) uniformBuffers.push_back({module, number, {values, values + bytes}, made});
        return made;
    }
    if (upload.size() < bytes && upload.resize(bytes) != OK) return RID{};
    std::memcpy(upload.ptrw(), values, bytes);
    if (device.buffer_update(found->buffer, 0, bytes, upload) != OK) return RID{};
    std::memcpy(found->values.data(), values, bytes);
    return found->buffer;
}

auto GpuKeptBuffers::uniforms(RenderingDevice& device, const RID& shader, std::vector<RID>& buffers, const RID& parameters,
    const GpuWorkSlot* slots) -> RID
{
    // Two textures: Godot refuses one that a set reads and writes.
    const auto texture = [&](RID& made, std::int64_t usage) {
        if (made.is_valid()) return made;
        return made = raster::texture(device, RenderingDevice::DATA_FORMAT_R16G16B16A16_SFLOAT, usage);
    };
    for (auto slot = std::size_t{}; slot < buffers.size(); ++slot)
    {
        const auto kind = slots ? slots[slot] : GpuWorkSlot::Buffer;
        if (kind == GpuWorkSlot::Sampler || buffers[slot].is_valid()) continue;
        buffers[slot] = kind == GpuWorkSlot::Texture ? texture(noTexture, RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT)
            : kind == GpuWorkSlot::Image ? texture(noImage, RenderingDevice::TEXTURE_USAGE_STORAGE_BIT) : numbered(device, kLbStandInModule, 0, 16, 1);
    }
    const auto found = std::find_if(sets.begin(), sets.end(),
        [&](const Set& item) { return item.shader == shader && item.parameters == parameters && item.buffers == buffers; });
    if (found != sets.end() && device.uniform_set_is_valid(found->set)) return found->set;
    // A set goes with any of its buffers, also one that is not ours.
    sets.erase(std::remove_if(sets.begin(), sets.end(), [&](const Set& item) { return !device.uniform_set_is_valid(item.set); }), sets.end());
    auto bindings = TypedArray<RDUniform>{};
    auto binding = std::int32_t{};
    for (auto slot = std::size_t{}; slot < buffers.size(); ++slot)
    {
        const auto kind = slots ? slots[slot] : GpuWorkSlot::Buffer;
        if (kind == GpuWorkSlot::Sampler) continue;
        bindings.append(kind == GpuWorkSlot::Texture ? gpu_runtime_detail::samplerUniform(binding, sampler, buffers[slot])
            : kind == GpuWorkSlot::Image ? gpu_runtime_detail::imageUniform(binding, buffers[slot])
            : gpu_runtime_detail::storageUniform(binding, buffers[slot]));
        ++binding;
    }
    if (parameters.is_valid()) bindings.append(raster::uniform(RenderingDevice::UNIFORM_TYPE_UNIFORM_BUFFER, binding, parameters));
    const auto made = raster::uniformSet(device, bindings, shader);
    if (made.is_valid()) sets.push_back({shader, made, parameters, buffers});
    return made;
}

auto GpuKeptBuffers::bytes() const -> std::uint64_t
{
    auto sum = std::uint64_t{};
    for (const auto& item : kept)
        if (!item.lent) sum += item.bytes;
    return sum;
}

void GpuKeptBuffers::release(RenderingDevice& device)
{
    for (auto& item : sets)
        if (device.uniform_set_is_valid(item.set)) device.free_rid(item.set);
    for (auto& item : kept)
        if (!item.lent) device.free_rid(item.buffer);
    for (auto& item : uniformBuffers) device.free_rid(item.buffer);
    for (auto* item : {&noTexture, &noImage})
    {
        if (item->is_valid()) device.free_rid(*item);
        *item = RID{};
    }
    sets.clear();
    kept.clear();
    uniformBuffers.clear();
}

namespace {
// The module of a dispatch and its programs: they change a few times in a list at most.
struct Entered {
    GpuWorkProgramSpan programs;
    const GpuWorkModule* module = nullptr;
    const GpuWorkPrograms* program = nullptr;
    bool pushes = false;

    auto enter(std::uint32_t name) -> bool
    {
        if (program && static_cast<std::uint32_t>(program->module) == name) return true;
        program = nullptr;
        for (auto index = 0u; index < programs.count; ++index)
            if (programs.first[index].ready() && static_cast<std::uint32_t>(programs.first[index].module) == name) program = &programs.first[index];
        module = program ? moduleOf(name) : nullptr;
        pushes = module && module->constantsSize <= kLbPushConstantBytes;
        return module != nullptr;
    }
    // The dispatches of a run have one kernel and one set: all steps of an exact sort are one.
    auto continues(const gpu_work::List& work, std::uint32_t index) const -> bool
    {
        const auto* now = &work.dispatches[index];
        return pushes && index > 0 && now[0].module == now[-1].module && now[0].kernel == now[-1].kernel && now[0].bindings == now[-1].bindings;
    }
};

auto numberOf(GpuKeptBuffers& kept, std::uint32_t constants) -> std::uint32_t
{
    auto& known = kept.listConstants;
    const auto found = std::find(known.begin(), known.end(), constants);
    if (found != known.end()) return static_cast<std::uint32_t>(found - known.begin());
    known.push_back(constants);
    return static_cast<std::uint32_t>(known.size() - 1);
}

// Dispatches begin to end into a compute list. run: the next set of the list; further: of the constants, in a round of a Repeat.
void dispatchRange(RenderingDevice& device, Entered& entered, const gpu_work::List& work, GpuKeptBuffers& kept, std::int64_t list,
    std::uint32_t begin, std::uint32_t end, std::uint32_t& run, std::uint32_t further)
{
    auto* pushed = kept.push.ptrw(); // once: this too is a call into the engine
    for (auto index = begin; index < end; ++index)
    {
        const auto& dispatch = work.dispatches[index];
        const auto* before = index > begin ? &work.dispatches[index - 1] : nullptr;
        entered.enter(dispatch.module); // it did for the sets
        const auto same = before && before->module == dispatch.module;
        // The dispatches of one step never read what another of them writes. Each module counts its own steps.
        if (before && (!same || before->stage != dispatch.stage || before->step != dispatch.step)) device.compute_list_add_barrier(list);
        if (!same || before->kernel != dispatch.kernel) device.compute_list_bind_compute_pipeline(list, entered.program->pipelines[dispatch.kernel]);
        const auto continues = entered.continues(work, index);
        if (!continues) ++run;
        if (!continues || !before) device.compute_list_bind_uniform_set(list, kept.listSets[run - 1], 0);
        if (entered.pushes)
        {
            std::memcpy(pushed, work.data + dispatch.constants + further, entered.module->declaredSize);
            device.compute_list_set_push_constant(list, kept.push, entered.module->declaredSize);
        }
        if (dispatch.indirect != gpu_work::kLbUnbound) device.compute_list_dispatch_indirect(list, kept.listBuffers[dispatch.indirect], dispatch.indirectOffset);
        else device.compute_list_dispatch(list, dispatch.groups[0], dispatch.groups[1], dispatch.groups[2]);
    }
}

// A list with Repeats or read-backs: a compute list for each part between them and for each round, as neither an upload of constants nor a
// copy can be inside one. Godot sets the barriers between compute lists.
auto dispatchParts(RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, GpuKeptBuffers& kept) -> bool
{
    auto entered = Entered{programs};
    auto run = 0u, repeat = 0u, copy = 0u;
    const auto copies = [&](std::uint32_t after) {
        for (; copy < work.readbackCount && work.readbacks[copy].after <= after; ++copy)
            copyForCpu(device, kept.listBuffers[work.readbacks[copy].resource], work.readbacks[copy].bytes, work.readbacks[copy].tag);
    };
    const auto part = [&](std::uint32_t begin, std::uint32_t end, std::uint32_t further) {
        const auto list = device.compute_list_begin();
        if (list < 0) return false;
        dispatchRange(device, entered, work, kept, list, begin, end, run, further);
        device.compute_list_end();
        return true;
    };
    for (auto index = 0u; index < work.dispatchCount;)
    {
        copies(index);
        if (repeat < work.repeatCount && work.repeats[repeat].first == index)
        {
            const auto& repeated = work.repeats[repeat++];
            const auto end = index + repeated.count, sets = run;
            for (auto round = 0u; round < repeated.rounds; ++round)
            {
                const auto further = round * repeated.constantsStride;
                if (further != 0)
                    for (auto at = index; at < end; ++at)
                    {
                        const auto& dispatch = work.dispatches[at];
                        if (!entered.enter(dispatch.module)) return false;
                        // The buffer is the one of round 0: the sets name it.
                        if (!entered.pushes && (at == index || dispatch.constants != work.dispatches[at - 1].constants) &&
                            !kept.constants(device, dispatch.module, numberOf(kept, dispatch.constants), work.data + dispatch.constants + further, dispatch.constantsSize).is_valid())
                            return false;
                    }
                run = sets;
                if (!part(index, end, further)) return false;
            }
            index = end;
            continue;
        }
        auto end = work.dispatchCount;
        if (repeat < work.repeatCount) end = std::min(end, work.repeats[repeat].first);
        if (copy < work.readbackCount) end = std::min(end, work.readbacks[copy].after);
        if (!part(index, end, 0)) return false;
        index = end;
    }
    copies(work.dispatchCount);
    return true;
}
} // namespace

auto prepareGpuWork(RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, const RID* given, std::uint32_t givenCount,
    GpuKeptBuffers& kept, bool contents) -> bool
{
    if (!contents && (work.repeatCount != 0 || work.readbackCount != 0)) return refuse("a repeat or a read-back inside a compute list");
    if (work.dispatchCount == 0 && std::none_of(work.resources, work.resources + work.resourceCount, [](const auto& item) { return item.clear != 0; })) return false;
    // All buffers first: one that grows takes its sets along, and contents cannot be uploaded inside a compute list.
    auto& buffers = kept.listBuffers; // reused: a RID is not a plain number here, each copy and comparison is a call into the engine
    buffers.clear();
    for (auto index = 0u; index < work.resourceCount; ++index)
    {
        const auto& resource = work.resources[index];
        const auto own = resource.external == gpu_work::kLbUnbound;
        if (resource.kind > gpu_work::kLbTexture || (resource.kind != 0 && (own || resource.clear != 0))) return refuse("a resource that this executor does not know");
        if (resource.clear != 0 && resource.stride * resource.count == 0) return refuse("a clear without a size");
        if (!contents && (resource.clear != 0 || resource.dataSize != 0)) return refuse("contents of a buffer inside a compute list");
        if (!own && resource.external >= givenCount)
        {
            UtilityFunctions::push_error("LiberaFX: resource ", index, " of a GPU work list is the external buffer ", resource.external, " of ", givenCount,
                " (shader module ", resource.module, ", slot ", resource.slot, ").");
            return false;
        }
        buffers.push_back(own ? kept.numbered(device, resource.module, resource.slot, resource.stride, resource.count) : given[resource.external]);
        if (!buffers.back().is_valid()) return false;
        if (resource.clear != 0 && device.buffer_clear(buffers[index], 0, resource.stride * resource.count) != OK) return false;
        if (!own || resource.dataSize == 0) continue;
        if (kept.upload.size() < resource.dataSize && kept.upload.resize(resource.dataSize) != OK) return false;
        std::memcpy(kept.upload.ptrw(), work.data + resource.dataOffset, resource.dataSize);
        if (device.buffer_update(buffers[index], 0, resource.dataSize, kept.upload) != OK) return false;
    }
    auto entered = Entered{programs};
    auto& sets = kept.listSets;
    auto& bound = kept.bound;
    sets.clear();
    kept.listConstants.clear();
    for (auto index = 0u; index < work.dispatchCount; ++index)
    {
        const auto& dispatch = work.dispatches[index];
        if (!entered.enter(dispatch.module)) return false;
        const auto& module = *entered.module;
        const auto& program = *entered.program;
        if (dispatch.kernel >= program.shaders.size() || !program.pipelines[dispatch.kernel].is_valid() || dispatch.constantsSize != module.constantsSize ||
            (dispatch.indirect != gpu_work::kLbUnbound && dispatch.indirect >= work.resourceCount))
            return false;
        if (entered.continues(work, index)) continue;
        auto parameters = RID{};
        if (!entered.pushes)
        {
            parameters = kept.constants(device, dispatch.module, numberOf(kept, dispatch.constants), work.data + dispatch.constants, module.constantsSize);
            if (!parameters.is_valid()) return false;
        }
        bound.resize(module.resources);
        for (auto slot = 0u; slot < module.resources; ++slot)
        {
            const auto resource = work.bindings[dispatch.bindings + slot];
            bound[slot] = resource == gpu_work::kLbUnbound ? RID{} : buffers[resource];
        }
        sets.push_back(kept.uniforms(device, program.shaders[dispatch.kernel], bound, parameters, module.slots));
        if (!sets.back().is_valid()) return false;
    }
    return kept.push.size() >= kLbPushConstantBytes || kept.push.resize(kLbPushConstantBytes) == OK;
}

auto dispatchGpuWork(RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, GpuKeptBuffers& kept, std::int64_t list,
    bool barrier) -> bool
{
    if (list < 0) return false;
    if (work.repeatCount != 0 || work.readbackCount != 0) return refuse("a repeat or a read-back inside a compute list");
    auto entered = Entered{programs};
    auto run = 0u;
    dispatchRange(device, entered, work, kept, list, 0, work.dispatchCount, run, 0);
    if (barrier) device.compute_list_add_barrier(list);
    return true;
}

namespace {
auto record(RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, const RID* given, std::uint32_t givenCount,
    GpuKeptBuffers& kept, std::int64_t* open, std::int64_t into) -> bool
{
    const auto parts = work.repeatCount != 0 || work.readbackCount != 0;
    if (parts && (open || into >= 0)) return refuse("a repeat or a read-back inside a compute list");
    if (!prepareGpuWork(device, programs, work, given, givenCount, kept, into < 0)) return false;
    if (parts) return dispatchParts(device, programs, work, kept);
    if (work.dispatchCount == 0) return true; // it only clears
    const auto list = into >= 0 ? into : device.compute_list_begin();
    if (!dispatchGpuWork(device, programs, work, kept, list, into >= 0)) return false;
    if (into >= 0) return true;
    if (open) *open = list;
    else device.compute_list_end();
    return true;
}

// The callback of a copy. Godot owns it, so it outlives whoever asked; the tag then finds nobody.
class CopyCallable final : public CallableCustom {
public:
    explicit CopyCallable(std::uint32_t tag) : tag_(tag) {}
    uint32_t hash() const override { return tag_; }
    String get_as_text() const override { return "LiberaFX readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        auto bytes = PackedByteArray{};
        if (count > 0 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY) bytes = *arguments[0];
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        if (loseReadbacks.load() > 0)
        {
            --loseReadbacks;
            bytes = {};
        }
#endif
        liberafx::gpu::loneReadbacks()->give(tag_, bytes.is_empty() ? nullptr : bytes.ptr(), static_cast<std::size_t>(bytes.size()));
    }

private:
    std::uint32_t tag_;
};
} // namespace

auto copyForCpu(RenderingDevice& device, const RID& buffer, std::uint32_t bytes, std::uint32_t tag) -> bool
{
    if (buffer.is_valid() && device.buffer_get_data_async(buffer, Callable(memnew(CopyCallable(tag))), 0, bytes) == OK) return true;
    liberafx::gpu::loneReadbacks()->give(tag, nullptr, 0);
    return false;
}

auto recordGpuWork(RenderingDevice& device, GpuWorkProgramSpan programs, const gpu_work::List& work, const RID* given,
    std::uint32_t givenCount, GpuKeptBuffers& kept, std::uint32_t result, RID& resultBuffer, std::int64_t* open, std::int64_t into) -> bool
{
    if (!record(device, programs, work, given, givenCount, kept, open, into))
    {
        for (auto index = 0u; index < work.readbackCount; ++index) liberafx::gpu::loneReadbacks()->give(work.readbacks[index].tag, nullptr, 0);
        return false;
    }
    if (result != gpu_work::kLbUnbound) resultBuffer = kept.listBuffers[result];
    return true;
}

} // namespace liberafx::godot_adapter::gpu_detail
