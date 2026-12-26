// #151 fix 2b: CPU sprites through Godot's GPU sprite chain (LiberaFxGodotGpuCpuSprites.h).
#include "LiberaFxGodotGpuCpuSpritesState.h"

namespace liberafx::godot_adapter {
namespace gpu_detail {
using namespace godot;
using namespace gpu_runtime_detail;

namespace cpu_sprite_gpu_detail {

// Work for the render thread, drained in order (as LiberaFxGodotFluidPool.cpp does): no queue object whose lifetime
// a task could end.
auto taskLock() -> std::mutex&
{
    static auto lock = std::mutex{};
    return lock;
}

auto taskList() -> std::deque<std::function<void()>>&
{
    static auto tasks = std::deque<std::function<void()>>{};
    return tasks;
}

void drainTasks()
{
    for (;;)
    {
        auto task = std::function<void()>{};
        {
            std::lock_guard<std::mutex> guard(taskLock());
            if (taskList().empty()) return;
            task = std::move(taskList().front());
            taskList().pop_front();
        }
        task();
    }
}

auto enqueue(std::function<void()> task) -> bool
{
    auto* server = RenderingServer::get_singleton();
    if (!server) return false;
    {
        std::lock_guard<std::mutex> guard(taskLock());
        taskList().push_back(std::move(task));
    }
    server->call_on_render_thread(callable_mp_static(&drainTasks));
    return true;
}

auto sharedPipelines() -> std::weak_ptr<Pipelines>&
{
    static auto pipelines = std::weak_ptr<Pipelines>{};
    return pipelines;
}

auto storage(RenderingDevice& device, std::uint64_t bytes) -> RID
{
    auto zero = PackedByteArray{};
    zero.resize(static_cast<std::int64_t>(std::max<std::uint64_t>(bytes, 16)));
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(zero.size()), zero);
}

auto texture(RenderingDevice& device, RenderingDevice::DataFormat format, std::uint32_t width, std::uint32_t height) -> RID
{
    auto description = Ref<RDTextureFormat>{};
    description.instantiate();
    description->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
    description->set_format(format);
    description->set_width(width);
    description->set_height(height);
    description->set_depth(1);
    description->set_array_layers(1);
    description->set_mipmaps(1);
    description->set_usage_bits(RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice::TEXTURE_USAGE_STORAGE_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_UPDATE_BIT | RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT |
        RenderingDevice::TEXTURE_USAGE_CAN_COPY_TO_BIT);
    auto view = Ref<RDTextureView>{};
    view.instantiate();
    const auto rid = device.texture_create(description, view);
    if (rid.is_valid()) device.texture_clear(rid, Color(0, 0, 0, 0), 0, 1, 0, 1);
    return rid;
}

void freeRid(RenderingDevice& device, RID& rid, bool uniformSet)
{
    if (rid.is_valid() && (!uniformSet || device.uniform_set_is_valid(rid))) device.free_rid(rid);
    rid = RID{};
}

} // namespace cpu_sprite_gpu_detail

using namespace cpu_sprite_gpu_detail;

namespace {
auto onGpuFlag() -> std::atomic<bool>&
{
    static auto flag = std::atomic<bool>(OS::get_singleton() == nullptr ||
        OS::get_singleton()->get_environment("LIBERAFX_CPU_SPRITES_GPU") != "0");
    return flag;
}
} // namespace

auto cpuSpritesOnGpu() -> bool
{
    return onGpuFlag().load(std::memory_order_relaxed);
}

void setCpuSpritesOnGpu(bool enabled)
{
    onGpuFlag().store(enabled, std::memory_order_relaxed);
}

namespace cpu_sprite_gpu_detail {

// #310: what gpu-instance-reach left: 0 when no instance was drawn, else the bits of the reach + 1; then (#375, when it
// was downloaded) the bits of the longest World Offset.
auto decodeReach(const PackedByteArray& bytes) -> double
{
    auto word = std::uint32_t{};
    if (bytes.size() >= 4) std::memcpy(&word, bytes.ptr(), 4);
    if (word == 0) return -1.0;
    --word;
    auto reach = 0.0f;
    std::memcpy(&reach, &word, 4);
    auto offset = 0.0f;
    if (bytes.size() >= 8) std::memcpy(&offset, bytes.ptr() + 4, 4);
    return double{reach} + offset;
}

class ReachCallable final : public CallableCustom {
public:
    explicit ReachCallable(const std::shared_ptr<CpuSpriteGpu::State>& state) : state_(state) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX CPU sprite bounds readback"; }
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
        const auto state = state_.lock();
        if (!state) return;
        const auto reach = count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY
            ? decodeReach(PackedByteArray(*arguments[0])) : -1.0;
        std::lock_guard<std::mutex> guard(state->lock);
        --state->pending;
        state->reach.add(reach);
    }

private:
    std::weak_ptr<CpuSpriteGpu::State> state_;
};

} // namespace cpu_sprite_gpu_detail

auto CpuSpriteGpu::State::beginReach(const RID& buffer, const CpuSpriteGpuFrame& frame) -> bool
{
    if (!frame.positions.valid) return false;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (pending >= 2) return false; // every download in flight: skip, never wait
    }
    if (buffer != reachBuffer || !reachUniforms.is_valid() || !device->uniform_set_is_valid(reachUniforms))
    {
        freeRid(*device, reachUniforms, true);
        freeRid(*device, reachWorldUniforms, true);
        // gpu-instance-reach: 0 Instances, 1 Reach, 2 Outputs; the constants are push constants.
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(storageUniform(0, buffer));
        bindings.append(storageUniform(1, reachWord));
        bindings.append(storageUniform(2, outputs));
        reachUniforms = device->uniform_set_create(bindings, pipelines->reachShader, 0);
        reachBuffer = reachUniforms.is_valid() ? buffer : RID{};
        if (!reachUniforms.is_valid()) return false;
        if (worldOffsetSlot() >= 0 && pipelines->createReachWorld())
            reachWorldUniforms = device->uniform_set_create(bindings, pipelines->reachWorldShader, 0);
    }
    if (worldOffsetSlot() >= 0 && !reachWorldUniforms.is_valid())
    {
        reachBuffer = RID{}; // the scene-wide box stays, and the next frame tries again
        return false;
    }
    auto zero = PackedByteArray{};
    zero.resize(8);
    zero.fill(0);
    return device->buffer_update(reachWord, 0, 8, zero) == OK;
}

constexpr auto kLbReachConstants = 80u; // bytes

void CpuSpriteGpu::State::recordReach(std::int64_t list, std::uint32_t instances, const CpuSpriteGpuFrame& frame)
{
    const auto& positions = frame.positions;
    // std430: InstanceCount, OutputStride, OffsetSlot, Units, BoxMin, BoxMax, MeshCentre, MeshExtent (a sprite's quad is 0 +- (0.5, 0.5, 0)).
    auto push = PackedByteArray{};
    push.resize(kLbReachConstants);
    push.fill(0);
    auto* data = push.ptrw();
    putWord(data, instances);
    for (auto axis = 0u; axis < 3; ++axis)
    {
        putFloat(data + 16 + axis * 4, static_cast<float>(positions.min[axis]));
        putFloat(data + 32 + axis * 4, static_cast<float>(positions.max[axis]));
        putFloat(data + 48 + axis * 4, static_cast<float>(config.meshCentre[axis]));
        putFloat(data + 64 + axis * 4, static_cast<float>(config.meshExtent[axis]));
    }
    device->compute_list_add_barrier(list);
    device->compute_list_bind_compute_pipeline(list, pipelines->reachPipeline);
    device->compute_list_bind_uniform_set(list, reachUniforms, 0);
    device->compute_list_set_push_constant(list, push, kLbReachConstants);
    device->compute_list_dispatch(list, (instances + 63) / 64, 1, 1);
    if (const auto offset = worldOffsetSlot(); offset >= 0)
    {
        // A metre is at most this long on an axis of the instance's space.
        auto units = 0.0f;
        for (auto row = 0u; row < 3; ++row)
            units = std::max(units, std::hypot(frame.instanceRows[row * 4], frame.instanceRows[row * 4 + 1], frame.instanceRows[row * 4 + 2]));
        push = push.duplicate();
        data = push.ptrw();
        putWord(data, frame.count);
        putWord(data + 4, config.program->program->stride);
        putWord(data + 8, static_cast<std::uint32_t>(offset));
        putFloat(data + 12, units);
        device->compute_list_add_barrier(list);
        device->compute_list_bind_compute_pipeline(list, pipelines->reachWorldPipeline);
        device->compute_list_bind_uniform_set(list, reachWorldUniforms, 0);
        device->compute_list_set_push_constant(list, push, kLbReachConstants);
        device->compute_list_dispatch(list, (frame.count + 63) / 64, 1, 1);
    }
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    reachPositions = positions;
#endif
}

void CpuSpriteGpu::State::readReach(const std::shared_ptr<State>& self)
{
    {
        std::lock_guard<std::mutex> guard(lock);
        ++pending;
    }
    if (device->buffer_get_data_async(reachWord, Callable(memnew(ReachCallable(self))), 0, worldOffsetSlot() >= 0 ? 8 : 4) != OK)
    {
        std::lock_guard<std::mutex> guard(lock);
        --pending;
    }
}

void CpuSpriteGpu::State::record(const RID& multiMesh, const RID& mirrorMultiMesh, const CpuSpriteGpuFrame& frame,
    const std::shared_ptr<State>& self)
{
    auto* server = RenderingServer::get_singleton();
    if (!device || !server || capacity < frame.count || frame.count == 0) return;
    const auto& program = *config.program->program;
    const auto layout = config.program->particleLayout; // #394: which rows the uploaded particles have
    const auto count = frame.count;
    const auto instances = count * parts();
    const auto buffer = server->multimesh_get_buffer_rd_rid(multiMesh);
    const auto mirror = config.model && mirrorMultiMesh.is_valid() ? server->multimesh_get_buffer_rd_rid(mirrorMultiMesh) : RID{};
    if (!buffer.is_valid() || (config.model ? !mirror.is_valid() || !bindModel(buffer, mirror) : !bindInstances(buffer))) return;
    const auto batch = !frame.members.empty();
    if (batch)
    {
        // #265: each member's packed particles and custom words copied once, at its offset; each particle's member.
        const auto members = static_cast<std::uint32_t>(frame.members.size());
        if (!bindBatch(members) || frame.segments.size() != std::size_t{members} * kLbSegmentVectors * 4) return;
        segmentOfBytes.resize(static_cast<std::int64_t>(count) * 4);
        auto* of = reinterpret_cast<std::uint32_t*>(segmentOfBytes.ptrw());
        auto first = 0u;
        const auto customBytes = config.program->customStride * 4u;
        const auto particleBytes = gpu::gpuUploadWords(layout) * 4u;
        particleUploads.begin(*device, particles);
        customUploads.begin(*device, custom);
        for (auto index = 0u; index < members; ++index)
        {
            const auto& member = *frame.members[index];
            if (first + member.count > count) break;
            particleUploads.add(first * particleBytes, member.count * particleBytes, member.particles);
            if (customBytes != 0) customUploads.add(first * customBytes, member.count * customBytes, member.custom);
            std::fill(of + first, of + first + member.count, index);
            first += member.count;
        }
        particleUploads.end();
        customUploads.end();
        if (first != count) return;
        if (frame.valueParts != 0) recordValues(frame);
        device->buffer_update(segmentOf, 0, count * 4, segmentOfBytes);
        auto segmentBytes = PackedByteArray{};
        segmentBytes.resize(static_cast<std::int64_t>(frame.segments.size() * 4));
        std::memcpy(segmentBytes.ptrw(), frame.segments.data(), frame.segments.size() * 4);
        device->buffer_update(segments, 0, static_cast<std::uint32_t>(segmentBytes.size()), segmentBytes);
        // Push constants (std430): Capacity, OutputStride, Time, pad, ViewProjection, PositionSlot, ParticleLayout, padded to 48 bytes.
        auto push = PackedByteArray{};
        push.resize(48);
        push.fill(0);
        auto* bytes = push.ptrw();
        putWord(bytes, count);
        putWord(bytes + 4, program.stride);
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(bytes + 16 + lane * 4, frame.projection[lane]);
        putWord(bytes + 32, static_cast<std::uint32_t>(std::max(program.slots[0], 0)));
        putWord(bytes + 36, layout);
        auto list = device->compute_list_begin();
        if (list < 0) return;
        device->compute_list_bind_compute_pipeline(list, pipelines->batchPipeline);
        device->compute_list_bind_uniform_set(list, batchUniforms, 0);
        device->compute_list_set_push_constant(list, push, 40); // the declared block's size (std430, no tail padding)
        device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
        device->compute_list_end();
    }
    else
    {
        device->buffer_update(particles, 0, static_cast<std::uint32_t>(frame.particles.size()), frame.particles);
        if (!frame.custom.is_empty()) device->buffer_update(custom, 0, static_cast<std::uint32_t>(frame.custom.size()), frame.custom);
        if (frame.valueParts != 0) recordValues(frame); // #265 a batch of one
        // The Render Graph (gpu-render-graph Parameters): the CPU evaluator's view, draw context, size scale, tier and
        // time.
        auto parameters = PackedByteArray{};
        parameters.resize(kLbRenderParameterBytes);
        parameters.fill(0);
        auto* data = parameters.ptrw();
        putWord(data, count);
        putWord(data + 4, program.stride);
        putFloat(data + 8, frame.time);
        putFloat(data + 12, frame.sizeScale);
        for (auto index = 0u; index < frame.renderRows.size(); ++index) putFloat(data + 16 + index * 4, frame.renderRows[index]);
        putWord(data + 144, frame.qualityTier);
        for (auto lane = 0u; lane < 2u; ++lane) putFloat(data + 152 + lane * 4, frame.finish[lane]);
        for (auto lane = 0u; lane < 4u; ++lane) putFloat(data + 160 + lane * 4, frame.projection[lane]);
        putWord(data + 176, layout);
        device->buffer_update(renderParameters, 0, kLbRenderParameterBytes, parameters);
        auto list = device->compute_list_begin();
        if (list < 0) return;
        device->compute_list_bind_compute_pipeline(list, pipelines->renderPipeline);
        device->compute_list_bind_uniform_set(list, renderUniforms, 0);
        device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
        device->compute_list_end();
    }
    // #168 the renderer's Sort Mode over this frame's particles (#226 Cells / Buckets over its Fixed box).
    auto sortedFrame = false;
    if (sort.size != 0 && count > 1 &&
        createSortUniforms(*device, pipelines->sort, particles, outputs, sort.order, sort, sort.uniforms))
    {
        const auto& view = frame.renderRows;
        const float camera[6]{view[3], view[7], view[11], view[2], view[6], view[10]};
        auto digits = 0u;
        if (sort.digitCount > 0)
        {
            double cameraToWorld[16];
            for (auto index = 0; index < 16; ++index) cameraToWorld[index] = view[index];
            auto plan = GpuParticleSortPlan{};
            const auto settings = ParticleSortSettings{static_cast<ParticleSortMode>(config.sortMode),
                static_cast<ParticleSortMethod>(config.sortMethod), config.sortResolution};
            if (particleSortPlan(settings, cameraToWorld, config.sortCenter.data(), config.sortExtent.data(), plan) ==
                    Result::Ok && plan.digits == sort.digitCount)
            {
                auto words = PackedByteArray{};
                words.resize(528 * 4);
                words.fill(0);
                auto* bytes = words.ptrw();
                const std::uint32_t header[4]{plan.method, plan.digits, plan.cellsPerAxis, plan.mode};
                std::memcpy(bytes, header, 16);
                std::memcpy(bytes + 16, plan.boxMin, 12);
                std::memcpy(bytes + 28, plan.invCell, 12);
                std::memcpy(bytes + 40, &plan.keyMin, 4);
                std::memcpy(bytes + 44, &plan.keyScale, 4);
                std::memcpy(bytes + 64, plan.cellRanks, sizeof plan.cellRanks);
                if (device->buffer_update(sort.plan, 0, static_cast<std::uint32_t>(words.size()), words) == OK) digits = plan.digits;
            }
        }
        sortedFrame = recordSortPasses(*device, pipelines->sort, sort.uniforms, count, program.stride,
            static_cast<std::uint32_t>(std::max(program.slots[0], 0)), config.sortMode, sortTableSize(count), camera, digits, 0, layout);
    }
    if (config.model)
    {
        recordModel(buffer, mirror, frame, sortedFrame, self);
        return;
    }
    // gpu-sprite-instances Parameters: Capacity, OutputStride, Slots (position, right, up), MoreSlots (size, color, the
    // CPU flag), SpriteInfo (parts, frame blending, has a timeline, sorted), Rows 0-2 (effect world to the instance's
    // space) and 3-5 (the quad's own axes: its Z toward the viewer).
    auto sprite = PackedByteArray{};
    sprite.resize(kLbSpriteParameterBytes);
    sprite.fill(0);
    auto* data = sprite.ptrw();
    putWord(data, count);
    putWord(data + 4, program.stride);
    putWord(data + 12, layout);
    for (auto slot = 0u; slot < 3; ++slot) putWord(data + 16 + slot * 4, static_cast<std::uint32_t>(std::max(program.slots[slot], 0)));
    putWord(data + 32, static_cast<std::uint32_t>(std::max(program.slots[3], 0)));
    putWord(data + 36, static_cast<std::uint32_t>(std::max(program.slots[4], 0)));
    putWord(data + 40, 1u);
    putWord(data + 48, parts());
    putWord(data + 52, config.frameBlend ? 1u : 0u);
    putWord(data + 56, config.timeline.empty() ? 0u : 1u);
    putWord(data + 60, sortedFrame ? 1u : 0u);
    for (auto index = 0u; index < 12; ++index) putFloat(data + 64 + index * 4, frame.instanceRows[index]);
    for (auto row = 0u; row < 3; ++row) putFloat(data + 112 + (row * 4 + row) * 4, row == 2 ? sprites::quadNormalSign(frame.instanceRows.data()) : 1.0f);
    device->buffer_update(spriteParameters, 0, kLbSpriteParameterBytes, sprite);
    auto push = PackedByteArray{};
    push.resize(16);
    push.fill(0);
    putWord(push.ptrw(), instances);
    const auto measures = beginReach(buffer, frame);
    auto list = device->compute_list_begin();
    if (list < 0) return;
    device->compute_list_bind_compute_pipeline(list, pipelines->spritePipeline);
    device->compute_list_bind_uniform_set(list, spriteUniforms, 0);
    device->compute_list_dispatch(list, (instances + 63) / 64, 1, 1);
    if (config.channelImage)
    {
        device->compute_list_add_barrier(list);
        device->compute_list_bind_compute_pipeline(list, pipelines->channelPipeline);
        device->compute_list_bind_uniform_set(list, channelUniforms, 0);
        device->compute_list_set_push_constant(list, push, 16);
        device->compute_list_dispatch(list, (instances * 4 + 63) / 64, 1, 1);
    }
    if (measures) recordReach(list, instances, frame);
    device->compute_list_end();
    if (measures) readReach(self);
    recordParameters(frame, sortedFrame);
}

void CpuSpriteGpu::State::recordParameters(const CpuSpriteGpuFrame& frame, bool sortedFrame)
{
    if (!config.parameters || !frame.parameterRange) return;
    auto draw = GpuParameterDraw{};
    draw.layout = config.parameters.get();
    draw.firstTexel = frame.parameterRange->first();
    draw.capacity = frame.count;
    draw.parts = config.model ? 1u : parts();
    draw.outputStride = config.program->program->stride;
    draw.partMajor = !config.model;
    draw.ordered = sortedFrame;
    draw.outputs = outputs;
    draw.order = sort.order;
    draw.channels = spriteCustom;
    draw.axes = frame.worldAxes;
    recordMaterialParameters(*device, parameterPass, draw);
}

namespace cpu_sprite_gpu_detail {

// #285 stage 2: whether the mirror pass moved a member (the seen word), read back without waiting.
class MirrorCallable final : public CallableCustom {
public:
    explicit MirrorCallable(const std::shared_ptr<CpuSpriteGpu::State>& state) : state_(state) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX CPU model mirror readback"; }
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
        const auto state = state_.lock();
        if (!state) return;
        if (count >= 1 && arguments[0]->get_type() == Variant::PACKED_BYTE_ARRAY)
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            auto seen = std::uint32_t{};
            if (bytes.size() >= 4) std::memcpy(&seen, bytes.ptr(), 4);
            state->mirrored = seen != 0;
            state->mirrorRead = true;
        }
        state->mirrorPending = false;
    }

private:
    std::weak_ptr<CpuSpriteGpu::State> state_;
};

} // namespace cpu_sprite_gpu_detail

// #285 stage 2: gpu-model-instances writes each particle's Transform3D (effect world to the instance's space through
// the model: Rows 0-2 times M times Rows 3-5) and colour into the MultiMesh buffer, in draw order when sorted; the
// mirror pass then moves the mirrored members.
void CpuSpriteGpu::State::recordModel(const RID& buffer, const RID& mirror, const CpuSpriteGpuFrame& frame, bool sortedFrame,
    const std::shared_ptr<State>& self)
{
    const auto& program = *config.program->program;
    const auto layout = config.program->particleLayout; // #394: which rows the uploaded particles have
    const auto count = frame.count;
    auto parameters = PackedByteArray{};
    parameters.resize(kLbModelParameterBytes);
    parameters.fill(0);
    auto* data = parameters.ptrw();
    const auto slot = [&](std::size_t index) { return static_cast<std::uint32_t>(std::max(program.slots[index], 0)); };
    putWord(data, count);
    putWord(data + 4, program.stride);
    putWord(data + 12, layout);
    for (auto index = 0u; index < 4; ++index) putWord(data + 16 + index * 4, slot(index)); // position, X, Y, Z axes
    putWord(data + 32, slot(4)); // scale
    putWord(data + 36, slot(5)); // colour
    putWord(data + 40, sortedFrame ? 1u : 0u);
    for (auto index = 0u; index < 12; ++index) putFloat(data + 48 + index * 4, frame.instanceRows[index]);
    for (auto index = 0u; index < 12; ++index) putFloat(data + 96 + index * 4, frame.modelRows[index]);
    device->buffer_update(modelParameters, 0, kLbModelParameterBytes, parameters);
    auto zero = PackedByteArray{};
    zero.resize(16);
    zero.fill(0);
    device->buffer_update(mirrorSeen, 0, 16, zero);
    auto push = PackedByteArray{};
    push.resize(16);
    push.fill(0);
    putWord(push.ptrw(), count);
    const auto measures = beginReach(buffer, frame);
    const auto list = device->compute_list_begin();
    if (list < 0) return;
    device->compute_list_bind_compute_pipeline(list, pipelines->modelPipeline);
    device->compute_list_bind_uniform_set(list, modelUniforms, 0);
    device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
    if (measures) recordReach(list, count, frame); // before the mirror pass takes the mirrored members away
    device->compute_list_add_barrier(list);
    device->compute_list_bind_compute_pipeline(list, pipelines->mirrorPipeline);
    device->compute_list_bind_uniform_set(list, mirrorUniforms, 0);
    device->compute_list_set_push_constant(list, push, 16);
    device->compute_list_dispatch(list, (count + 63) / 64, 1, 1);
    device->compute_list_end();
    if (measures) readReach(self);
    recordParameters(frame, sortedFrame);
    if (!mirrorPending.exchange(true) &&
        device->buffer_get_data_async(mirrorSeen, Callable(memnew(cpu_sprite_gpu_detail::MirrorCallable(self))), 0, 16) != OK)
        mirrorPending = false;
}


} // namespace gpu_detail
} // namespace liberafx::godot_adapter
