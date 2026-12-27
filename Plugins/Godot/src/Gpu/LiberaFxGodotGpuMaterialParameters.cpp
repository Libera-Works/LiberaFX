// #300 material parameter values on the GPU (LiberaFxGodotGpuMaterialParameters.h).
#include "LiberaFxGodotGpuMaterialParameters.h"
#include "LiberaFxGodotGpuCpuSpritesState.h"
#include "LiberaFxGodotShaderCache.h"
#include "../Renderer/LiberaFxGodotMaterialParameters.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"

#include <cmath>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;

namespace {

using material_parameters::kLbTextureWidth;
constexpr auto kLbModule = static_cast<std::uint32_t>(gpu_work::Module::InstanceParameters);
constexpr auto kLbChannelsSlot = 2u; // GpuInstanceParameters.shader.json: Channels

// count rows of blocks texels each, from SourceStride apart to TargetStride apart.
constexpr const char* kLbParameterCopySource = R"LFX(
#version 450
layout(local_size_x = 64) in;
layout(set = 0, binding = 0, std430) restrict readonly buffer SourceBlock { vec4 _Source[]; };
layout(set = 0, binding = 1, rgba32f) uniform restrict writeonly image2D _Target;
layout(push_constant, std430) uniform Push { uint Count; uint Blocks; uint SourceStride; uint TargetStride; uint Target; uint Width; uint First; uint Pad; } pc;
void main()
{
    uint i = gl_GlobalInvocationID.x + pc.First;
    if (i >= pc.Count) return;
    for (uint b = 0u; b < pc.Blocks; ++b)
    {
        uint texel = pc.Target + i * pc.TargetStride + b;
        imageStore(_Target, ivec2(int(texel % pc.Width), int(texel / pc.Width)), _Source[i * pc.SourceStride + b]);
    }
}
)LFX";

// Render thread.
struct ParameterStore final {
    RenderingDevice* device = nullptr;
    GpuWorkPrograms programs; // gpu-instance-parameters: Write, and WriteWorld once a draw passes a world port
    RID copyShader, copyPipeline;
    RID scratch, image, oldImage, scratchSet;
    std::uint32_t scratchTexels = 0, rows = 0;
    bool failed = false;

    // #304: shared with every player and owned by sharedCompute.
    auto createPrograms(RenderingDevice& on, String& error) -> bool
    {
        return programs.create(on, gpu_work::Module::InstanceParameters, error, 1u) == Result::Ok &&
            (copyPipeline.is_valid() || sharedCompute(on, kLbParameterCopySource, "LiberaFX instance parameter copy",
                copyShader, copyPipeline, error));
    }

    // #375: the kernel of a draw that passes a world port, compiled the first time one does.
    auto createWorld(RenderingDevice& on, String& error) -> bool
    {
        return programs.create(on, gpu_work::Module::InstanceParameters, error, 2u) == Result::Ok;
    }

    auto ready(bool worldPorts = false) -> bool
    {
        if (failed || !image.is_valid()) return false;
        auto error = String{};
        failed = !createPrograms(*device, error) || (worldPorts && !createWorld(*device, error));
        if (failed) UtilityFunctions::push_error("LiberaFX: ", error);
        return !failed;
    }

    auto copySet(const RID& source) -> RID
    {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, source));
        bindings.append(imageUniform(1, image));
        return device->uniform_set_create(bindings, copyShader, 0);
    }

    // One scratch buffer for every draw: each one's passes are done with it before the next one's write it.
    auto reserve(std::uint64_t texels) -> bool
    {
        if (texels > scratchTexels || !scratch.is_valid())
        {
            if (texels * 16 > 0xffffffffull) return false;
            cpu_sprite_gpu_detail::freeRid(*device, scratchSet, true);
            cpu_sprite_gpu_detail::freeRid(*device, scratch);
            auto size = std::uint64_t{1024};
            while (size < texels) size *= 2;
            if (size * 16 > 0xffffffffull) size = texels;
            scratch = cpu_sprite_gpu_detail::storage(*device, size * 16);
            scratchTexels = scratch.is_valid() ? static_cast<std::uint32_t>(size) : 0;
        }
        if (scratch.is_valid() && !(scratchSet.is_valid() && device->uniform_set_is_valid(scratchSet))) scratchSet = copySet(scratch);
        return scratchSet.is_valid();
    }

    void release()
    {
        if (!device) return;
        for (auto* rid : {&scratchSet}) cpu_sprite_gpu_detail::freeRid(*device, *rid, true);
        for (auto* rid : {&scratch, &image, &oldImage}) cpu_sprite_gpu_detail::freeRid(*device, *rid);
        scratchTexels = rows = 0;
        failed = false;
    }
};

auto store() -> ParameterStore&
{
    static auto value = ParameterStore{};
    return value;
}

std::atomic<std::uint64_t> dispatches{0};

struct Copy final { std::uint32_t count, blocks, sourceStride, targetStride, target; };

auto copyConstants(const Copy& copy, std::uint32_t first) -> PackedByteArray
{
    auto push = PackedByteArray{};
    push.resize(32);
    push.fill(0);
    auto* bytes = push.ptrw();
    const std::uint32_t words[]{copy.count, copy.blocks, copy.sourceStride, copy.targetStride, copy.target, kLbTextureWidth, first};
    for (auto index = 0u; index < 7; ++index) putWord(bytes + index * 4, words[index]);
    return push;
}

void bindCopy(RenderingDevice& device, std::int64_t list, const RID& set, const Copy& copy, std::uint32_t first = 0)
{
    device.compute_list_bind_compute_pipeline(list, store().copyPipeline);
    device.compute_list_bind_uniform_set(list, set, 0);
    device.compute_list_set_push_constant(list, copyConstants(copy, first), 32);
}

auto sameSet(RenderingDevice& device, const RID& set) -> bool { return set.is_valid() && device.uniform_set_is_valid(set); }

} // namespace

auto worldAxes(const std::array<float, 12>& effectToHost) -> WorldAxes
{
    auto axes = WorldAxes{};
    for (auto index = std::size_t{}; index < axes.size(); ++index) axes[index] = effectToHost[index / 3 * 4 + index % 3];
    return axes;
}

auto worldAxes(const CoordinateBasis& basis) -> WorldAxes
{
    auto axes = WorldAxes{};
    const auto host = EffectToHost{basis};
    for (auto index = std::size_t{}; index < axes.size(); ++index) axes[index] = host.axes[index / 3][index % 3] * host.unitsPerMetre;
    return axes;
}

auto recordMaterialParameters(RenderingDevice& device, GpuParameterPass& pass, const GpuParameterDraw& draw) -> bool
{
    auto& state = store();
    const auto& layout = *draw.layout;
    const auto blocks = static_cast<std::uint32_t>(layout.parameters.blocks.size());
    const auto own = layout.ownBlocks();
    const auto instances = std::uint64_t{draw.capacity} * draw.parts;
    if (instances == 0 || layout.texels() == 0) return true;
    const auto world = layout.parameters.world();
    if (!state.ready(world) || !state.reserve(instances * std::max(blocks, 1u))) return false;
    if (own != 0 && (pass.channels != draw.channels || !sameSet(device, pass.ownSet)))
    {
        cpu_sprite_gpu_detail::freeRid(device, pass.ownSet, true);
        pass.ownSet = state.copySet(draw.channels);
        if (!pass.ownSet.is_valid()) return false;
        pass.channels = draw.channels;
    }
    const auto groups = static_cast<std::uint32_t>((instances + 63) / 64);
    auto list = std::int64_t{-1};
    if (blocks != 0)
    {
        auto from = liberafx::draw::MaterialParameterPass{};
        from.blocks = layout.parameters.blocks.data();
        from.blockCount = blocks;
        from.firstChannel = layout.parameters.firstChannel;
        from.animation = layout.parameters.animation();
        from.capacity = draw.capacity;
        from.outputStride = draw.outputStride;
        from.parts = draw.parts;
        from.partMajor = draw.partMajor;
        from.ordered = draw.ordered;
        from.effectToHost = draw.axes.data();
        from.effectToHostStride = 3;
        static thread_local auto builder = gpu_work::Builder{};
        builder.reset();
        const auto live = draw.live && draw.live->enabled;
        const auto made = gpu_work::addInstanceParameters(builder, from, 0, 1,
            live ? gpu_work::IndirectGroups{2, kLbLiveInstanceGroups} : gpu_work::IndirectGroups{});
        const RID given[]{draw.outputs, draw.order, live ? draw.live->counts : RID{}};
        pass.work.lend(kLbModule, kLbChannelsSlot, std::uint64_t{state.scratchTexels} * 16, state.scratch);
        auto channels = RID{};
        if (made == gpu_work::kLbUnbound || !recordGpuWork(device, state.programs, builder.view(), given, 3, pass.work, made, channels, &list)) return false;
    }
    else list = device.compute_list_begin();
    if (list < 0) return false;
    const auto dispatch = [&]() {
        if (draw.live) dispatchInstances(device, list, *draw.live, kLbLiveInstanceGroups, groups);
        else device.compute_list_dispatch(list, groups, 1, 1);
    };
    const auto count = static_cast<std::uint32_t>(instances);
    if (blocks != 0)
    {
        device.compute_list_add_barrier(list);
        bindCopy(device, list, state.scratchSet, {count, blocks, blocks, layout.texels(), draw.firstTexel + own});
        dispatch();
    }
    if (own != 0)
    {
        bindCopy(device, list, pass.ownSet, {count, own, own, layout.texels(), draw.firstTexel});
        dispatch();
    }
    device.compute_list_end();
    ++dispatches;
    return true;
}

void releaseParameterPass(RenderingDevice& device, GpuParameterPass& pass)
{
    pass.work.release(device);
    cpu_sprite_gpu_detail::freeRid(device, pass.ownSet, true);
    pass = {};
}

auto growParameterTexture(std::uint32_t rows) -> RID
{
    auto made = RID{};
    if (!cpu_sprite_gpu_detail::enqueue([&made, rows]() {
            auto& state = store();
            auto* server = RenderingServer::get_singleton();
            state.device = server ? server->get_rendering_device() : nullptr;
            if (!state.device) return;
            const auto image = cpu_sprite_gpu_detail::texture(*state.device, RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT, kLbTextureWidth, rows);
            if (!image.is_valid()) return;
            if (state.image.is_valid())
                state.device->texture_copy(state.image, image, Vector3(), Vector3(),
                    Vector3(static_cast<real_t>(kLbTextureWidth), static_cast<real_t>(state.rows), 1), 0, 0, 0, 0);
            cpu_sprite_gpu_detail::freeRid(*state.device, state.oldImage);
            state.oldImage = state.image;
            state.image = image;
            state.rows = rows;
            cpu_sprite_gpu_detail::freeRid(*state.device, state.scratchSet, true);
            made = image;
        }))
        return {};
    if (auto* server = RenderingServer::get_singleton()) server->force_sync();
    return made;
}

void releaseOldParameterTexture()
{
    // Freeing it also ends the bindings made with it (each draw's ownSet), so they are made again.
    cpu_sprite_gpu_detail::enqueue([]() {
        if (store().device) cpu_sprite_gpu_detail::freeRid(*store().device, store().oldImage);
    });
}

void uploadParameterValues(std::uint32_t firstTexel, const PackedByteArray& values)
{
    cpu_sprite_gpu_detail::enqueue([firstTexel, values]() {
        auto& state = store();
        const auto texels = static_cast<std::uint32_t>(values.size() / 16);
        if (texels == 0 || !state.ready() || !state.reserve(texels) ||
            state.device->buffer_update(state.scratch, 0, static_cast<std::uint32_t>(values.size()), values) != OK)
            return;
        const auto list = state.device->compute_list_begin();
        if (list < 0) return;
        constexpr auto kLbMostGroups = 65535u; // a dispatch's limit
        for (auto first = 0u; first < texels; first += kLbMostGroups * 64)
        {
            bindCopy(*state.device, list, state.scratchSet, {texels, 1, 1, 1, firstTexel}, first);
            state.device->compute_list_dispatch(list, std::min((texels - first + 63) / 64, kLbMostGroups), 1, 1);
        }
        state.device->compute_list_end();
    });
}

void releaseParameterStore()
{
    cpu_sprite_gpu_detail::enqueue([]() { store().release(); });
}

auto prepareParameterPrograms(RenderingDevice& device, bool worldPorts, String& error) -> Result
{
    return store().createPrograms(device, error) && (!worldPorts || store().createWorld(device, error)) ? Result::Ok : Result::NotReady;
}

auto parameterDispatches() -> std::uint64_t { return dispatches.load(); }

} // namespace liberafx::godot_adapter::gpu_detail
